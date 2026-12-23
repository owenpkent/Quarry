//
// Cutting a stretch out of an mp4 with Media Foundation, without decoding it.
//
// tools/split_spike is where this was worked out, with the measurements.
//

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
 #define NOMINMAX
#endif

#include <windows.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include "VideoCut.h"

#if JUCE_WINDOWS

#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace quarry::sampler
{
namespace
{
using Microsoft::WRL::ComPtr;

constexpr juce::int64 unitsPerSecond = 10000000; // Media Foundation counts in 100 ns

struct Stopped {};

void need(HRESULT hr, const char* what)
{
    if (FAILED(hr))
    {
        char buffer[256];
        std::snprintf(buffer, sizeof(buffer), "%s failed, HRESULT 0x%08lX", what, static_cast<unsigned long>(hr));
        throw std::runtime_error(buffer);
    }
}

/** One sample out of the source, still compressed. */
struct Read
{
    DWORD stream = 0;
    bool ended = false;
    LONGLONG time = 0;
    ComPtr<IMFSample> sample;
};

class Source
{
public:
    explicit Source(const juce::File& file)
    {
        need(MFCreateSourceReaderFromURL(file.getFullPathName().toWideCharPointer(), nullptr, &reader), "opening the picture");

        for (DWORD i = 0;; ++i)
        {
            ComPtr<IMFMediaType> type;

            if (FAILED(reader->GetNativeMediaType(i, 0, &type)))
                break;

            GUID major {};
            type->GetGUID(MF_MT_MAJOR_TYPE, &major);

            // Asking for the type it is stored in is what leaves it undecoded.
            need(reader->SetCurrentMediaType(i, nullptr, type.Get()), "reading the picture as stored");
            need(reader->SetStreamSelection(i, TRUE), "choosing a stream");

            if (major == MFMediaType_Video) { video = i; videoType = type; }
            if (major == MFMediaType_Audio) { audio = i; audioType = type; }
        }

        if (! videoType || ! audioType)
            throw std::runtime_error("the picture has a stream missing");
    }

    void seek(juce::int64 time)
    {
        PROPVARIANT position;
        PropVariantInit(&position);
        position.vt = VT_I8;
        position.hVal.QuadPart = std::max<juce::int64>(0, time);
        need(reader->SetCurrentPosition(GUID_NULL, position), "seeking");
    }

    Read next(DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_ANY_STREAM))
    {
        Read out;
        DWORD flags = 0;
        need(reader->ReadSample(stream, 0, &out.stream, &flags, &out.time, &out.sample), "reading");
        out.ended = (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0;
        return out;
    }

    DWORD video = 0, audio = 0;
    ComPtr<IMFMediaType> videoType, audioType;

private:
    ComPtr<IMFSourceReader> reader;
};

CutVideo cutWithMediaFoundation(const juce::File& sourceFile, const juce::File& target, juce::int64 from, juce::int64 to,
                                const std::function<bool()>& shouldStop)
{
    Source source(sourceFile);

    ComPtr<IMFAttributes> attributes;
    need(MFCreateAttributes(&attributes, 2), "MFCreateAttributes");
    attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    // Said outright, because the part file's name does not end in mp4.
    attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);

    ComPtr<IMFSinkWriter> writer;
    need(MFCreateSinkWriterFromURL(target.getFullPathName().toWideCharPointer(), nullptr, attributes.Get(), &writer),
         "making the new file");

    // The same type in as out is what makes this a copy and not an encode.
    DWORD videoOut = 0, audioOut = 0;
    need(writer->AddStream(source.videoType.Get(), &videoOut), "AddStream(video)");
    need(writer->SetInputMediaType(videoOut, source.videoType.Get(), nullptr), "SetInputMediaType(video)");
    need(writer->AddStream(source.audioType.Get(), &audioOut), "AddStream(audio)");
    need(writer->SetInputMediaType(audioOut, source.audioType.Get(), nullptr), "SetInputMediaType(audio)");
    need(writer->BeginWriting(), "BeginWriting");

    // The first seek only asks where the keyframe is. A seek puts the picture on its keyframe but
    // may start the sound nearer the time asked for, 100 ms after the picture in one run, so the
    // copy starts from a second seek to well before the keyframe and drops what is early.
    //
    // Two sound packets early: the sound opens on the first whole packet after the picture does,
    // and that packet is not at full strength with none before it to lean on. Both then fall
    // before `from`, and not in what was asked for.
    UINT32 soundRate = 0;
    need(source.audioType->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &soundRate), "reading the sound's rate");
    source.seek(from - 2 * 1024 * unitsPerSecond / std::max<juce::int64>(1, soundRate));
    juce::int64 start = -1;

    while (start < 0)
    {
        const auto read = source.next(source.video);

        if (read.sample)
        {
            UINT32 clean = FALSE;
            read.sample->GetUINT32(MFSampleExtension_CleanPoint, &clean);

            if (! clean)
                throw std::runtime_error("no place to start the picture was found");

            start = read.time;
        }
        else if (read.ended)
            throw std::runtime_error("the picture ends before that");
    }

    source.seek(start - unitsPerSecond / 4);

    auto videoDone = false, audioDone = false;
    juce::int64 last = -1, end = start;

    while (! videoDone || ! audioDone)
    {
        if (shouldStop())
            throw Stopped();

        const auto read = source.next();

        if (read.ended)
            (read.stream == source.video ? videoDone : audioDone) = true;

        if (! read.sample || read.time < start)
            continue;

        if (read.stream == source.audio)
        {
            if (audioDone && ! read.ended)
                continue;

            // The packet that crosses the end is kept. The next piece holds only packets that
            // begin after its own start, so nobody else would have it.
            if (read.time >= to)
            {
                audioDone = true;
                continue;
            }

            // Whole packets, from the first that begins with the picture or after it. Moving one
            // that began before to zero would make every later one late by the difference.
            read.sample->SetSampleTime(read.time - start);
            need(writer->WriteSample(audioOut, read.sample.Get()), "writing the sound");
            continue;
        }

        if (videoDone && ! read.ended)
            continue;

        if (read.time >= to)
        {
            videoDone = true;
            continue;
        }

        // The recorder asks for frames in the order they are shown, which is what lets a piece
        // end on any of them. An encoder that ignored that cannot be cut this way.
        if (read.time <= last)
            throw std::runtime_error("the picture is stored out of order");

        last = read.time;
        LONGLONG length = 0;
        read.sample->GetSampleDuration(&length);
        end = read.time + length;
        read.sample->SetSampleTime(read.time - start);

        UINT64 decodeTime = 0;

        if (SUCCEEDED(read.sample->GetUINT64(MFSampleExtension_DecodeTimestamp, &decodeTime)))
            read.sample->SetUINT64(MFSampleExtension_DecodeTimestamp, decodeTime - static_cast<UINT64>(start));

        need(writer->WriteSample(videoOut, read.sample.Get()), "writing the picture");
    }

    need(writer->Finalize(), "finishing the file");

    CutVideo done;
    done.ok = true;
    done.startSec = static_cast<double>(start) / unitsPerSecond;
    done.durationSec = static_cast<double>(end - start) / unitsPerSecond;
    return done;
}
} // namespace

CutVideo cutVideo(const juce::File& source, const juce::File& target, double fromSec, double toSec,
                  const std::function<bool()>& shouldStop)
{
    CutVideo result;
    const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto started = MFStartup(MF_VERSION);

    try
    {
        need(started, "MFStartup");

        const auto units = [](double seconds) { return static_cast<juce::int64>(seconds * unitsPerSecond + 0.5); };
        result = cutWithMediaFoundation(source, target, units(std::max(0.0, fromSec)), units(toSec), shouldStop);
    }
    catch (const Stopped&)
    {
        result.message = "stopped";
    }
    catch (const std::exception& e)
    {
        result.message = e.what();
    }

    if (SUCCEEDED(started))
        MFShutdown();

    if (SUCCEEDED(com))
        CoUninitialize();

    if (! result.ok)
        target.deleteFile();

    return result;
}

} // namespace quarry::sampler

#endif // JUCE_WINDOWS

#endif // _WIN32
