//
// Mp4 splitting spike for Quarry. The plan it settles is docs/design/title-split.md.
//
// Asks whether one recorded mp4 can be cut into several with Media Foundation alone, without
// re-encoding, and whether the pieces stay in step with a wav that was cut separately.
//
// It draws its own frames and computes its own sound. Nothing is captured from the screen, no
// window opens and nothing is played. Every frame carries its own number as a bar code, and at
// known frames a white square flashes and the sound has a click, so what comes back out of a
// file can be checked against what went in.
//
// Usage:
//   split_spike [--dir folder] [--path gpu-hw|gpu-sw|cpu-sw|all] [--size WxH] [--rate 44100|48000]
//               [--shift S]       move both cuts by S seconds
//               [--default-gop]   record without setting the keyframe spacing, for comparison
//               [--still]         a picture that hardly moves, like a desktop
//               [--mbps N]        override the bitrate, to make a reference to compare against
//               [--record-only]   stop after recording
//
// Exits 0 when every check passed. check_with_ffmpeg.py reads the same files with other decoders.
//
// RESULTS (2026-12-23, RTX 5090, Windows 11 build 26300, 14 s at 60 fps):
//
//   Yes, it works. The checks passed on the NVIDIA encoder and on Windows' software encoder, from
//   GPU textures and from memory; at 640x360, 1366x768, 1920x1080 and 3840x2160 (the last on the
//   NVIDIA encoder only); at 44.1 and 48 kHz. ffmpeg agreed on every file it was given.
//
//   - The pieces hold the recording's own bytes. Each took 20 to 60 ms to cut.
//   - Flash and click stay together to within a sample, in both Windows' decoders and ffmpeg. Two
//     samples is what the checks allow.
//   - Every frame and every sound packet of the recording is in a piece. Pieces share the frames
//     and packets either side of a cut, by up to about 550 ms.
//   - Keyframe spacing and "no B-frames" are honoured by both encoders when they are passed as
//     encoding parameters with the video stream's input type. MF_SINK_WRITER_ENCODER_CONFIG was
//     not needed, and not tried.
//   - The mp4 writer does keep a sound stream that starts a little after the picture.
//
//   Four things the cut has to do, all found by getting them wrong first (see cut()):
//
//   - Seek twice. After one seek the sound can start later than the picture's keyframe, 100 ms
//     in one run, and the piece opens without it.
//   - Start on the first whole sound packet that begins with the picture or after it. Moving an
//     earlier one to zero makes the whole piece's sound late, 8 ms in one run.
//   - Choose a keyframe two sound packets before the cut, or an exact cut on a keyframe opens with
//     a moment of silence where the sound should be (--shift 0.75077 lost a click to it).
//   - Keep the packet that crosses the end. Leaving it to the next piece can leave it to nobody
//     (--shift -0.03 lost a click, --shift 0.25077 a packet at the join).
//
//   Run those three shifts at both rates after any change to cut(). Run again after the last two
//   were added: 640x360 at both rates with each shift and with none, and 1920x1080, on all three
//   encoder paths, and 3840x2160 on the NVIDIA encoder.
//
//   What half-second keyframes cost, as luma PSNR against a high bitrate copy, at the app's
//   target bitrate (file sizes still vary, by about 10% for the software encoder's still). Both encoders default to one second:
//
//                          moving picture        still picture
//     NVIDIA               40.6 to 39.1 dB       42.5 to 39.6 dB
//     software             40.7 to 39.3 dB       46.6 to 34.5 dB
//
//   The still picture is a hard case, with fine grain over all of it. By default the software
//   encoder also starts the picture one frame late; with these settings it does not.
//
// NOT TESTED: other makers' encoders, long recordings, a real captured window, and how the pieces
// play in Chrome and in Windows' own player.
//

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS

#include <windows.h>

#include <codecapi.h>
#include <d3d11.h>
#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace
{

//==============================================================================
// Small helpers

void check(HRESULT hr, const char* what)
{
    if (FAILED(hr))
    {
        char buf[256];
        std::snprintf(buf, sizeof(buf), "%s failed, HRESULT 0x%08lX", what, static_cast<unsigned long>(hr));
        throw std::runtime_error(buf);
    }
}

constexpr int64_t ticksPerSecond = 10000000; // Media Foundation's 100 ns units
constexpr int64_t packetSamples = 1024;       // in one AAC packet
constexpr double clickTolerance = 2.0;        // samples: the tone under a click moves its peak by one

int64_t timeOf(int64_t n, int64_t perSecond) { return n * ticksPerSecond / perSecond; }
double seconds(int64_t t) { return static_cast<double>(t) / ticksPerSecond; }

int failures = 0;

void expect(bool ok, const std::string& what)
{
    std::printf("    %s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    failures += ok ? 0 : 1;
}

std::string text(const char* format, ...)
{
    char buf[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);
    return buf;
}

//==============================================================================
// The recording: what is in it, and when

constexpr int fps = 60;
constexpr int gopFrames = 30;
constexpr int totalFrames = 14 * fps;

// The wav starts first and the mp4 this much later, as in the app. Deliberately not a whole
// number of frames or of audio packets.
constexpr double mp4LeadSeconds = 1.30077;

// Cuts, in the original recording's time (the wav's). Both fall between keyframes of the mp4.
// --shift moves both, which changes how the sound's packets fall against the keyframes: as they
// stand the first packet of a piece begins just after its picture, and at 0.5 just before.
double cutTimes[] = { 5.90, 10.55 };

// Frames of the mp4 that flash and click. 274 and 545 fall between a piece's first keyframe and
// the cut, so they belong to both pieces' pictures and only to the earlier piece's wav.
constexpr int events[] = { 45, 200, 274, 290, 400, 545, 600, 800 };

bool isEvent(int64_t frame)
{
    return std::find(std::begin(events), std::end(events), frame) != std::end(events);
}

double eventTime(int frame) { return mp4LeadSeconds + static_cast<double>(frame) / fps; }

struct Options
{
    fs::path dir = "tools/split_spike/build/out";
    std::string path = "all";
    int w = 1920, h = 1080;
    int rate = 48000;
    bool setGop = true;
    bool still = false;
    double mbps = 0.0;
    bool recordOnly = false;
};

/** The whole take's sound, mono content on both sides: a quiet tone with a click at each event,
    and silence for half a second after the first cut so that piece's wav is trimmed. */
std::vector<float> makeSound(int rate)
{
    const auto count = static_cast<size_t>((mp4LeadSeconds + static_cast<double>(totalFrames) / fps) * rate);
    std::vector<float> out(count);

    for (size_t i = 0; i < count; ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        const auto silent = t >= cutTimes[0] && t < cutTimes[0] + 0.5;
        out[i] = silent ? 0.0f : static_cast<float>(0.1 * std::sin(2.0 * 3.14159265358979 * 440.0 * t));
    }

    // One millisecond, raised cosine, so its peak is a single findable sample.
    const auto half = rate / 2000;

    for (const auto frame : events)
    {
        const auto centre = static_cast<int64_t>(std::llround(eventTime(frame) * rate));

        for (int64_t i = -half; i <= half; ++i)
            if (centre + i >= 0 && centre + i < static_cast<int64_t>(count))
                out[static_cast<size_t>(centre + i)] += static_cast<float>(
                    0.4 * (1.0 + std::cos(3.14159265358979 * static_cast<double>(i) / half)));
    }

    return out;
}

/** Draws frame n. The bar code is 16 cells along the top, low bit first. */
class Painter
{
public:
    Painter(int width, int height, bool stillPicture) : w(width), h(height), still(stillPicture)
    {
        // Blocks, lines and grain, wider than the frame so it can be panned across.
        backing.resize(static_cast<size_t>(w + pan) * static_cast<size_t>(h));
        uint32_t seed = 12345;

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w + pan; ++x)
            {
                seed = seed * 1664525u + 1013904223u;
                const auto block = ((x / 48) * 73 + (y / 32) * 151) & 0x7f;
                const auto line = (y % 24 < 2 || x % 90 < 2) ? 60 : 0;
                const auto grain = static_cast<int>(seed >> 28);
                const auto v = static_cast<uint32_t>(std::min(255, 30 + block + line + grain));
                backing[static_cast<size_t>(y) * static_cast<size_t>(w + pan) + static_cast<size_t>(x)]
                    = 0xff000000u | (v << 16) | (((v * 7) / 8) << 8) | ((v * 3) / 4);
            }

        pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    }

    const std::vector<uint32_t>& paint(int64_t n)
    {
        const auto offset = still ? 0 : static_cast<int>((n * 3) % pan);

        for (int y = 0; y < h; ++y)
            std::memcpy(pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w),
                        backing.data() + static_cast<size_t>(y) * static_cast<size_t>(w + pan) + offset,
                        static_cast<size_t>(w) * 4);

        const auto cell = w / 16;

        for (int bit = 0; bit < 16; ++bit)
            fill(bit * cell, 0, cell, 48, ((n >> bit) & 1) != 0 ? 0xffffffffu : 0xff000000u);

        fill(0, h - 160, 160, 160, isEvent(n) ? 0xffffffffu : 0xff000000u);
        return pixels;
    }

private:
    void fill(int x0, int y0, int fw, int fh, uint32_t colour)
    {
        for (int y = y0; y < y0 + fh; ++y)
            std::fill_n(pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w) + x0, fw, colour);
    }

    static constexpr int pan = 960;
    int w, h;
    bool still;
    std::vector<uint32_t> backing, pixels;
};

//==============================================================================
// Recording: the app's encoder settings (Quarry/Source/Sampler/ScreenRecorder.cpp), plus the
// keyframe spacing

struct EncoderPath { const char* name; bool gpu; bool hardware; };
constexpr EncoderPath encoderPaths[] = { { "gpu-hw", true, true }, { "gpu-sw", true, false }, { "cpu-sw", false, false } };

void record(const Options& options, const EncoderPath& path, const fs::path& file, const std::vector<float>& sound)
{
    const auto w = options.w, h = options.h;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                            D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                            nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context), "D3D11CreateDevice");

    ComPtr<ID3D11Multithread> multithread;
    if (SUCCEEDED(device.As(&multithread)))
        multithread->SetMultithreadProtected(TRUE);

    ComPtr<IMFAttributes> attributes;
    check(MFCreateAttributes(&attributes, 6), "MFCreateAttributes");
    attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, path.hardware ? TRUE : FALSE);
    attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);

    // Off in the app, where frames come at 60 a second. Here they come as fast as they are drawn:
    // the texture pool holds the GPU paths back, and the writer itself has to hold back the other.
    attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, path.gpu ? TRUE : FALSE);

    ComPtr<IMFDXGIDeviceManager> manager;

    if (path.gpu)
    {
        UINT token = 0;
        check(MFCreateDXGIDeviceManager(&token, &manager), "MFCreateDXGIDeviceManager");
        check(manager->ResetDevice(device.Get(), token), "ResetDevice");
        attributes->SetUnknown(MF_SINK_WRITER_D3D_MANAGER, manager.Get());
    }

    ComPtr<IMFSinkWriter> writer;
    check(MFCreateSinkWriterFromURL(file.c_str(), nullptr, attributes.Get(), &writer), "MFCreateSinkWriterFromURL");

    const auto wanted = options.mbps > 0.0 ? options.mbps * 1.0e6
                                           : std::clamp(static_cast<double>(w) * h * fps * 0.05, 4.0e6, 30.0e6);

    DWORD videoStream = 0, audioStream = 0;

    ComPtr<IMFMediaType> videoOut;
    check(MFCreateMediaType(&videoOut), "MFCreateMediaType");
    videoOut->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    videoOut->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    videoOut->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(wanted));
    videoOut->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    videoOut->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    MFSetAttributeSize(videoOut.Get(), MF_MT_FRAME_SIZE, w, h);
    MFSetAttributeRatio(videoOut.Get(), MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(videoOut.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    check(writer->AddStream(videoOut.Get(), &videoStream), "AddStream(video)");

    ComPtr<IMFMediaType> videoIn;
    check(MFCreateMediaType(&videoIn), "MFCreateMediaType");
    videoIn->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    videoIn->SetGUID(MF_MT_SUBTYPE, path.gpu ? MFVideoFormat_ARGB32 : MFVideoFormat_RGB32);
    videoIn->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    videoIn->SetUINT32(MF_MT_DEFAULT_STRIDE, static_cast<UINT32>(w * 4));
    MFSetAttributeSize(videoIn.Get(), MF_MT_FRAME_SIZE, w, h);
    MFSetAttributeRatio(videoIn.Get(), MF_MT_FRAME_RATE, fps, 1);
    MFSetAttributeRatio(videoIn.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

    // The one addition. Given to this stream's encoder with its input type, so the sound's
    // encoder never sees it.
    ComPtr<IMFAttributes> encoding;

    if (options.setGop)
    {
        check(MFCreateAttributes(&encoding, 2), "MFCreateAttributes");
        encoding->SetUINT32(CODECAPI_AVEncMPVGOPSize, gopFrames);
        encoding->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    }

    check(writer->SetInputMediaType(videoStream, videoIn.Get(), encoding.Get()), "SetInputMediaType(video)");

    ComPtr<IMFMediaType> audioOut;
    check(MFCreateMediaType(&audioOut), "MFCreateMediaType");
    audioOut->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    audioOut->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
    audioOut->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    audioOut->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, options.rate);
    audioOut->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    audioOut->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
    audioOut->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);
    audioOut->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29);
    check(writer->AddStream(audioOut.Get(), &audioStream), "AddStream(audio)");

    ComPtr<IMFMediaType> audioIn;
    check(MFCreateMediaType(&audioIn), "MFCreateMediaType");
    audioIn->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    audioIn->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    audioIn->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    audioIn->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, options.rate);
    audioIn->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    audioIn->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    audioIn->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, options.rate * 4);
    check(writer->SetInputMediaType(audioStream, audioIn.Get(), nullptr), "SetInputMediaType(audio)");

    ComPtr<IMFVideoSampleAllocatorEx> allocator;

    if (path.gpu)
    {
        check(MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(&allocator)), "MFCreateVideoSampleAllocatorEx");
        check(allocator->SetDirectXManager(manager.Get()), "SetDirectXManager");
        ComPtr<IMFAttributes> a;
        check(MFCreateAttributes(&a, 3), "MFCreateAttributes");
        a->SetUINT32(MF_SA_D3D11_BINDFLAGS, D3D11_BIND_SHADER_RESOURCE);
        a->SetUINT32(MF_SA_D3D11_USAGE, D3D11_USAGE_DEFAULT);
        a->SetUINT32(MF_SA_BUFFERS_PER_SAMPLE, 1);
        check(allocator->InitializeSampleAllocatorEx(4, 12, a.Get(), videoIn.Get()), "InitializeSampleAllocatorEx");
    }

    check(writer->BeginWriting(), "BeginWriting");

    {
        ComPtr<IMFSinkWriterEx> ex;
        std::string names;

        if (SUCCEEDED(writer.As(&ex)))
            for (DWORD i = 0; i < 4; ++i)
            {
                GUID category{};
                ComPtr<IMFTransform> transform;
                if (FAILED(ex->GetTransformForStream(videoStream, i, &category, &transform)))
                    break;

                ComPtr<IMFAttributes> a;
                wchar_t name[128] = L"(software or unnamed)";
                if (SUCCEEDED(transform->GetAttributes(&a)) && a)
                    a->GetString(MFT_FRIENDLY_NAME_Attribute, name, 128, nullptr);

                char narrow[256];
                WideCharToMultiByte(CP_UTF8, 0, name, -1, narrow, sizeof(narrow), nullptr, nullptr);
                names += std::string(names.empty() ? "" : " -> ") + narrow;
            }

        std::printf("  transforms: %s\n", names.c_str());
    }

    // The mp4 hears the take from its own start.
    const auto lead = static_cast<int64_t>(std::llround(mp4LeadSeconds * options.rate));
    int64_t audioWritten = 0;
    Painter painter(w, h, options.still);

    for (int64_t n = 0; n < totalFrames; ++n)
    {
        const auto& pixels = painter.paint(n);
        ComPtr<IMFSample> sample;
        ComPtr<IMFMediaBuffer> buffer;
        const auto bytes = static_cast<DWORD>(w * h * 4);

        if (path.gpu)
        {
            HRESULT hr = E_FAIL;

            for (int tries = 0; tries < 5000 && FAILED(hr); ++tries)
                if (hr = allocator->AllocateSample(&sample); FAILED(hr))
                    Sleep(1);

            check(hr, "AllocateSample");
            check(sample->GetBufferByIndex(0, &buffer), "GetBufferByIndex");
            ComPtr<IMFDXGIBuffer> dxgi;
            check(buffer.As(&dxgi), "QI IMFDXGIBuffer");
            ComPtr<ID3D11Texture2D> texture;
            check(dxgi->GetResource(IID_PPV_ARGS(&texture)), "GetResource");
            UINT sub = 0;
            dxgi->GetSubresourceIndex(&sub);
            context->UpdateSubresource(texture.Get(), sub, nullptr, pixels.data(), w * 4, 0);
            context->Flush();
        }
        else
        {
            check(MFCreateMemoryBuffer(bytes, &buffer), "MFCreateMemoryBuffer");
            BYTE* dst = nullptr;
            check(buffer->Lock(&dst, nullptr, nullptr), "Lock");
            std::memcpy(dst, pixels.data(), bytes);
            buffer->Unlock();
            check(MFCreateSample(&sample), "MFCreateSample");
            sample->AddBuffer(buffer.Get());
        }

        buffer->SetCurrentLength(bytes);
        sample->SetSampleTime(timeOf(n, fps));
        sample->SetSampleDuration(timeOf(n + 1, fps) - timeOf(n, fps));
        check(writer->WriteSample(videoStream, sample.Get()), "WriteSample(video)");

        const auto audioEnd = (n + 1) * options.rate / fps;
        const auto frames = static_cast<DWORD>(audioEnd - audioWritten);
        ComPtr<IMFMediaBuffer> pcm;
        check(MFCreateMemoryBuffer(frames * 4, &pcm), "MFCreateMemoryBuffer(audio)");
        BYTE* raw = nullptr;
        check(pcm->Lock(&raw, nullptr, nullptr), "Lock(audio)");
        auto* out = reinterpret_cast<int16_t*>(raw);

        for (DWORD i = 0; i < frames; ++i)
        {
            const auto at = static_cast<size_t>(lead + audioWritten + i);
            const auto v = static_cast<int16_t>(std::lround((at < sound.size() ? sound[at] : 0.0f) * 32767.0f));
            out[i * 2] = v;
            out[i * 2 + 1] = v;
        }

        pcm->Unlock();
        pcm->SetCurrentLength(frames * 4);
        ComPtr<IMFSample> audio;
        check(MFCreateSample(&audio), "MFCreateSample");
        audio->AddBuffer(pcm.Get());
        audio->SetSampleTime(timeOf(audioWritten, options.rate));
        audio->SetSampleDuration(timeOf(audioEnd, options.rate) - timeOf(audioWritten, options.rate));
        check(writer->WriteSample(audioStream, audio.Get()), "WriteSample(audio)");
        audioWritten = audioEnd;
    }

    check(writer->Finalize(), "Finalize");
}

//==============================================================================
// Cutting. This is the part the app would take.

struct Reader
{
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> videoType, audioType;
    DWORD video = 0, audio = 0;
};

/** Opens an mp4 to hand over its samples as they are stored, still compressed. */
Reader openCompressed(const fs::path& file)
{
    Reader r;
    check(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &r.reader), "MFCreateSourceReaderFromURL");

    for (DWORD i = 0;; ++i)
    {
        ComPtr<IMFMediaType> type;
        if (FAILED(r.reader->GetNativeMediaType(i, 0, &type)))
            break;

        GUID major{};
        type->GetGUID(MF_MT_MAJOR_TYPE, &major);
        check(r.reader->SetCurrentMediaType(i, nullptr, type.Get()), "SetCurrentMediaType(native)");
        check(r.reader->SetStreamSelection(i, TRUE), "SetStreamSelection");

        if (major == MFMediaType_Video) { r.video = i; r.videoType = type; }
        if (major == MFMediaType_Audio) { r.audio = i; r.audioType = type; }
    }

    if (! r.videoType || ! r.audioType)
        throw std::runtime_error("expected one picture and one sound stream");

    return r;
}

/**
 * Copies [from, to) of `source` into `target` without decoding anything. Times are in the source
 * mp4's own time. Returns where in the source the new file starts.
 *
 * It starts at the last keyframe that is at least two sound packets before `from`. A new file's
 * sound can only open on a whole packet, so up to one packet after its picture, and a packet with
 * none before it does not decode to full sound. Starting that much earlier puts both of those
 * before `from`, where nothing was asked for.
 *
 * It ends with the last sound packet that begins before `to`, so up to one packet late. The next
 * piece holds every packet that begins after its own start, so between them none is left out.
 */
int64_t cut(const fs::path& source, const fs::path& target, int64_t from, int64_t to)
{
    auto in = openCompressed(source);

    ComPtr<IMFAttributes> attributes;
    check(MFCreateAttributes(&attributes, 2), "MFCreateAttributes");
    attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);

    ComPtr<IMFSinkWriter> writer;
    check(MFCreateSinkWriterFromURL(target.c_str(), nullptr, attributes.Get(), &writer), "MFCreateSinkWriterFromURL(cut)");

    // The same type in as out is what makes this a copy.
    DWORD videoOut = 0, audioOut = 0;
    check(writer->AddStream(in.videoType.Get(), &videoOut), "AddStream(cut video)");
    check(writer->SetInputMediaType(videoOut, in.videoType.Get(), nullptr), "SetInputMediaType(cut video)");
    check(writer->AddStream(in.audioType.Get(), &audioOut), "AddStream(cut audio)");
    check(writer->SetInputMediaType(audioOut, in.audioType.Get(), nullptr), "SetInputMediaType(cut audio)");
    check(writer->BeginWriting(), "BeginWriting(cut)");

    const auto seek = [&](int64_t t)
    {
        PROPVARIANT position;
        PropVariantInit(&position);
        position.vt = VT_I8;
        position.hVal.QuadPart = std::max<int64_t>(0, t);
        check(in.reader->SetCurrentPosition(GUID_NULL, position), "SetCurrentPosition");
    };

    // The first seek only asks where the keyframe is. A seek puts the picture on its keyframe
    // but may start the sound nearer the time asked for, 100 ms after the picture in one run, so
    // the copy starts from a second seek to well before the keyframe and drops what is early.
    UINT32 audioRate = 0;
    check(in.audioType->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &audioRate), "the sound's rate");
    int64_t start = -1;
    seek(from - 2 * packetSamples * ticksPerSecond / audioRate);

    while (start < 0)
    {
        DWORD stream = 0, flags = 0;
        LONGLONG t = 0;
        ComPtr<IMFSample> sample;
        check(in.reader->ReadSample(in.video, 0, &stream, &flags, &t, &sample), "ReadSample(first)");

        if (sample)
        {
            UINT32 clean = FALSE;
            sample->GetUINT32(MFSampleExtension_CleanPoint, &clean);
            if (! clean)
                throw std::runtime_error("the seek did not land on a keyframe");
            start = t;
        }
        else if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
            throw std::runtime_error("nothing to cut there");
    }

    seek(start - ticksPerSecond / 4);

    bool videoDone = false, audioDone = false;

    const auto writeAudio = [&](IMFSample* sample)
    {
        LONGLONG t = 0;
        sample->GetSampleTime(&t);

        // Whole packets only, from the first that begins with the picture or after it. One that
        // began before would have to be moved to zero, and every later one would play late by
        // the difference. This way the sound opens up to one packet (about 21 ms) late instead,
        // and stays exactly in step.
        if (t < start)
            return;

        if (t >= to)
        {
            audioDone = true;
            return;
        }

        sample->SetSampleTime(t - start);
        check(writer->WriteSample(audioOut, sample), "WriteSample(cut audio)");
    };

    while (! videoDone || ! audioDone)
    {
        DWORD stream = 0, flags = 0;
        LONGLONG t = 0;
        ComPtr<IMFSample> sample;
        check(in.reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_ANY_STREAM), 0, &stream, &flags, &t, &sample), "ReadSample");

        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
            (stream == in.video ? videoDone : audioDone) = true;

        if (! sample)
            continue;

        if (stream == in.audio)
        {
            if (! audioDone)
                writeAudio(sample.Get());
            continue;
        }

        if (videoDone || t < start)
            continue;

        if (t >= to)
        {
            videoDone = true;
            continue;
        }

        sample->SetSampleTime(t - start);

        UINT64 decode = 0;
        if (SUCCEEDED(sample->GetUINT64(MFSampleExtension_DecodeTimestamp, &decode)))
            sample->SetUINT64(MFSampleExtension_DecodeTimestamp, decode - static_cast<UINT64>(start));

        check(writer->WriteSample(videoOut, sample.Get()), "WriteSample(cut video)");
    }

    check(writer->Finalize(), "Finalize(cut)");
    return start;
}

//==============================================================================
// Looking at what came out

struct Packet { int64_t time; bool key; uint64_t hash; };
struct Packets { std::vector<Packet> video, audio; };

/** Every stored sample, with a hash of its bytes, in the order the file holds them. */
Packets packetsOf(const fs::path& file)
{
    auto in = openCompressed(file);
    Packets out;

    for (const auto stream : { in.video, in.audio })
        for (;;)
        {
            DWORD actual = 0, flags = 0;
            LONGLONG t = 0;
            ComPtr<IMFSample> sample;
            check(in.reader->ReadSample(stream, 0, &actual, &flags, &t, &sample), "ReadSample(packets)");

            if (sample)
            {
                ComPtr<IMFMediaBuffer> buffer;
                check(sample->ConvertToContiguousBuffer(&buffer), "ConvertToContiguousBuffer");
                BYTE* data = nullptr;
                DWORD length = 0;
                check(buffer->Lock(&data, nullptr, &length), "Lock");
                uint64_t hash = 1469598103934665603ull;
                for (DWORD i = 0; i < length; ++i)
                    hash = (hash ^ data[i]) * 1099511628211ull;
                buffer->Unlock();

                UINT32 clean = FALSE;
                sample->GetUINT32(MFSampleExtension_CleanPoint, &clean);
                (stream == in.video ? out.video : out.audio).push_back({ t, clean != FALSE, hash });
            }

            if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
                break;
        }

    return out;
}

struct Frame { int64_t time; int number; bool flash; };
struct Decoded { std::vector<Frame> frames; std::vector<float> sound; int64_t soundStart = 0; };

/** Plays the file through Windows' own decoders and writes down what each frame says it is. */
Decoded decode(const fs::path& file)
{
    ComPtr<IMFSourceReader> reader;
    check(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &reader), "MFCreateSourceReaderFromURL(decode)");

    const auto video = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    const auto audio = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);

    ComPtr<IMFMediaType> nv12;
    check(MFCreateMediaType(&nv12), "MFCreateMediaType");
    nv12->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    nv12->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    check(reader->SetCurrentMediaType(video, nullptr, nv12.Get()), "SetCurrentMediaType(NV12)");

    ComPtr<IMFMediaType> pcm;
    check(MFCreateMediaType(&pcm), "MFCreateMediaType");
    pcm->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    pcm->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    pcm->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    check(reader->SetCurrentMediaType(audio, nullptr, pcm.Get()), "SetCurrentMediaType(PCM)");

    ComPtr<IMFMediaType> actualType;
    check(reader->GetCurrentMediaType(video, &actualType), "GetCurrentMediaType");
    UINT32 w = 0, h = 0;
    MFGetAttributeSize(actualType.Get(), MF_MT_FRAME_SIZE, &w, &h);

    // The decoder may pad the picture to a multiple of 16; what is shown is the bar code's size.
    UINT32 shownW = w, shownH = h;
    MFVideoArea area{};
    if (SUCCEEDED(actualType->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof(area), nullptr)))
    {
        shownW = static_cast<UINT32>(area.Area.cx);
        shownH = static_cast<UINT32>(area.Area.cy);
    }

    Decoded out;

    for (;;)
    {
        DWORD actual = 0, flags = 0;
        LONGLONG t = 0;
        ComPtr<IMFSample> sample;
        check(reader->ReadSample(video, 0, &actual, &flags, &t, &sample), "ReadSample(decode)");

        if (sample)
        {
            // Lines can be longer in memory than in the picture, so ask how long they are.
            ComPtr<IMFMediaBuffer> buffer;
            ComPtr<IMF2DBuffer> lines;
            check(sample->GetBufferByIndex(0, &buffer), "GetBufferByIndex");
            check(buffer.As(&lines), "QI IMF2DBuffer");
            BYTE* data = nullptr;
            LONG pitch = 0;
            check(lines->Lock2D(&data, &pitch), "Lock2D");

            const auto luma = [&](UINT32 x, UINT32 y) { return data[static_cast<ptrdiff_t>(y) * pitch + x]; };
            Frame frame{ t, 0, luma(80, shownH - 80) > 128 };
            const auto cell = shownW / 16;

            for (UINT32 bit = 0; bit < 16; ++bit)
                if (luma(bit * cell + cell / 2, 24) > 128)
                    frame.number |= 1 << bit;

            lines->Unlock2D();
            out.frames.push_back(frame);
        }

        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
            break;
    }

    for (;;)
    {
        DWORD actual = 0, flags = 0;
        LONGLONG t = 0;
        ComPtr<IMFSample> sample;
        check(reader->ReadSample(audio, 0, &actual, &flags, &t, &sample), "ReadSample(decode audio)");

        if (sample)
        {
            if (out.sound.empty())
                out.soundStart = t;

            ComPtr<IMFMediaBuffer> buffer;
            check(sample->ConvertToContiguousBuffer(&buffer), "ConvertToContiguousBuffer");
            BYTE* data = nullptr;
            DWORD length = 0;
            check(buffer->Lock(&data, nullptr, &length), "Lock");
            const auto* s = reinterpret_cast<const int16_t*>(data);
            for (DWORD i = 0; i + 1 < length / 2; i += 2)
                out.sound.push_back(static_cast<float>(s[i]) / 32768.0f);
            buffer->Unlock();
        }

        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
            break;
    }

    return out;
}

/** Where the loudest sample is within 60 ms of `expected`, in seconds, or -1 if no click. */
double clickNear(const std::vector<float>& sound, double soundStart, double expected, int rate)
{
    const auto centre = static_cast<int64_t>((expected - soundStart) * rate);
    const auto reach = static_cast<int64_t>(rate) * 60 / 1000;
    float best = 0.0f;
    int64_t at = -1;

    for (auto i = std::max<int64_t>(0, centre - reach); i < std::min<int64_t>(static_cast<int64_t>(sound.size()), centre + reach); ++i)
        if (sound[static_cast<size_t>(i)] > best)
        {
            best = sound[static_cast<size_t>(i)];
            at = i;
        }

    return best > 0.4f ? soundStart + static_cast<double>(at) / rate : -1.0;
}

/** 16 bit mono, enough to listen to a piece beside its mp4. */
void writeWav(const fs::path& file, const float* data, size_t count, int rate)
{
    std::vector<int16_t> pcm(count);
    for (size_t i = 0; i < count; ++i)
        pcm[i] = static_cast<int16_t>(std::lround(std::clamp(data[i], -1.0f, 1.0f) * 32767.0f));

    FILE* f = _wfopen(file.c_str(), L"wb");
    if (f == nullptr)
        throw std::runtime_error("could not write a wav");

    const auto put32 = [f](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    const auto put16 = [f](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    const auto bytes = static_cast<uint32_t>(count * 2);
    std::fwrite("RIFF", 1, 4, f); put32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    put32(16); put16(1); put16(1); put32(static_cast<uint32_t>(rate)); put32(static_cast<uint32_t>(rate) * 2); put16(2); put16(16);
    std::fwrite("data", 1, 4, f); put32(bytes);
    std::fwrite(pcm.data(), 2, count, f);
    std::fclose(f);
}

//==============================================================================
void run(const Options& options, const EncoderPath& path)
{
    std::printf("\n%s, %dx%d, %d Hz%s%s\n", path.name, options.w, options.h, options.rate,
                options.setGop ? "" : ", default keyframes", options.still ? ", still" : "");

    const auto sound = makeSound(options.rate);
    const auto whole = options.dir / (std::string(path.name) + "-whole.mp4");
    record(options, path, whole, sound);
    std::printf("  recorded %.1f MB\n", static_cast<double>(fs::file_size(whole)) / 1.0e6);

    const auto source = packetsOf(whole);
    int widest = 0, last = 0, keys = 0;
    bool inOrder = true;

    for (int i = 0; i < static_cast<int>(source.video.size()); ++i)
    {
        if (source.video[static_cast<size_t>(i)].key) { widest = std::max(widest, i - last); last = i; ++keys; }
        if (i > 0 && source.video[static_cast<size_t>(i)].time <= source.video[static_cast<size_t>(i - 1)].time) inOrder = false;
    }

    widest = std::max(widest, static_cast<int>(source.video.size()) - last);
    std::printf("  %d keyframes, at most %d frames apart\n", keys, widest);

    if (options.recordOnly)
        return;

    std::printf("  whole recording\n");
    expect(widest <= gopFrames, "a keyframe at least every 30 frames");
    expect(inOrder, "stored in display order, so no B-frames");

    // The recording's own sync, before any cut. The cut cannot be better than this.
    double wholeOffset = 0.0;
    {
        const auto d = decode(whole);
        for (const auto e : events)
        {
            const auto expected = static_cast<double>(e) / fps;
            const auto click = clickNear(d.sound, seconds(d.soundStart), expected, options.rate);
            const auto shown = static_cast<size_t>(e) < d.frames.size() ? seconds(d.frames[static_cast<size_t>(e)].time) : -1.0;

            for (const auto off : { click - expected, click - shown })
                wholeOffset = std::abs(off) > std::abs(wholeOffset) ? off : wholeOffset;
        }
        expect(d.frames.size() == totalFrames, text("%d frames in, %d out", totalFrames, static_cast<int>(d.frames.size())));
        expect(std::abs(wholeOffset) * options.rate <= clickTolerance + 0.01,
               text("click is %+.1f samples from the flash at worst", wholeOffset * options.rate));
    }

    const auto end = mp4LeadSeconds + static_cast<double>(totalFrames) / fps;
    const double starts[] = { 0.0, cutTimes[0], cutTimes[1] };
    const double ends[] = { cutTimes[0], cutTimes[1], end };
    const auto packet = static_cast<double>(packetSamples) / options.rate;
    size_t nextPacket = 0; // the first of the recording's sound packets that no piece holds yet

    for (int p = 0; p < 3; ++p)
    {
        const auto name = std::string(path.name) + "-piece" + std::to_string(p + 1);
        const auto file = options.dir / (name + ".mp4");

        // From the original recording's time to the mp4's.
        const auto from = std::max<int64_t>(0, std::llround((starts[p] - mp4LeadSeconds) * ticksPerSecond));
        const auto to = p == 2 ? INT64_MAX / 2 : std::llround((ends[p] - mp4LeadSeconds) * ticksPerSecond);

        const auto before = std::chrono::steady_clock::now();
        const auto began = cut(whole, file, from, to);
        const auto took = std::chrono::duration<double>(std::chrono::steady_clock::now() - before).count();
        const auto mp4Start = mp4LeadSeconds + seconds(began);

        std::printf("  piece %d: wav from %.3f s, mp4 from %.3f s, %.1f MB in %.0f ms\n", p + 1, starts[p], mp4Start,
                    static_cast<double>(fs::file_size(file)) / 1.0e6, took * 1000.0);

        // The wav, trimmed as SampleRecorder::stop does: -60 dB, 2 ms kept either side.
        const auto first = static_cast<int64_t>(std::llround(starts[p] * options.rate));
        const auto stop = std::min(static_cast<int64_t>(sound.size()), static_cast<int64_t>(std::llround(ends[p] * options.rate)));
        auto heard = first;
        while (heard < stop && std::abs(sound[static_cast<size_t>(heard)]) < 0.001f)
            ++heard;
        const auto trim = std::max<int64_t>(0, heard - first - options.rate * 2 / 1000);
        const auto* wav = sound.data() + first + trim;
        const auto wavCount = static_cast<size_t>(stop - first - trim);
        writeWav(options.dir / (name + ".wav"), wav, wavCount, options.rate);

        expect(from - began >= 0 && seconds(from - began) < static_cast<double>(gopFrames) / fps + 2.0 * packet + 0.0005,
               text("starts %.0f ms before the cut, at most half a second and two packets", seconds(from - began) * 1000.0));

        // Nothing re-encoded: the bytes are the recording's bytes, in order. Looked for at the time
        // they should be from, so a run of packets that are alike cannot be mistaken for another.
        const auto pieces = packetsOf(file);
        const auto placeOf = [began](const std::vector<Packet>& part, const std::vector<Packet>& all)
        {
            if (part.empty())
                return all.size();

            const auto wanted = part.front().time + began;
            size_t at = 0;
            while (at < all.size() && all[at].time < wanted - ticksPerSecond / 2000)
                ++at;

            const auto same = at + part.size() <= all.size()
                           && std::equal(part.begin(), part.end(), all.begin() + static_cast<std::ptrdiff_t>(at),
                                         [](const Packet& a, const Packet& b) { return a.hash == b.hash; });
            return same ? at : all.size();
        };
        const auto soundAt = placeOf(pieces.audio, source.audio);
        expect(placeOf(pieces.video, source.video) < source.video.size(),
               text("%d pictures stored byte for byte", static_cast<int>(pieces.video.size())));
        expect(soundAt < source.audio.size(), text("%d sound packets stored byte for byte", static_cast<int>(pieces.audio.size())));

        // A piece can be whole in itself and still leave a packet out between it and the next.
        expect(soundAt <= nextPacket, text("sound packets %d to %d, none missing since the last piece's %d", static_cast<int>(soundAt),
                                           static_cast<int>(soundAt + pieces.audio.size()) - 1, static_cast<int>(nextPacket) - 1));
        nextPacket = soundAt + pieces.audio.size();

        if (p == 2)
            expect(nextPacket == source.audio.size(), "and the last piece runs to the last packet");

        const auto d = decode(file);
        const auto firstFrame = static_cast<int>(std::llround(seconds(began) * fps));
        const auto wantFrames = p == 2 ? totalFrames - firstFrame
                                       : static_cast<int>(std::ceil(seconds(to) * fps - 1.0e-6)) - firstFrame;
        auto consecutive = static_cast<int>(d.frames.size()) == wantFrames;
        auto onTime = true, flashes = true;

        for (size_t i = 0; i < d.frames.size(); ++i)
        {
            consecutive = consecutive && d.frames[i].number == firstFrame + static_cast<int>(i);
            onTime = onTime && std::abs(seconds(d.frames[i].time) - static_cast<double>(i) / fps) < 0.001;
            flashes = flashes && d.frames[i].flash == isEvent(d.frames[i].number);
        }

        expect(consecutive, text("frames %d to %d, each once, in order (%d of %d)", firstFrame, firstFrame + wantFrames - 1,
                                 static_cast<int>(d.frames.size()), wantFrames));
        expect(onTime && flashes, "every frame at its own time, flashes where they belong");

        // The bytes check cannot see sound missing from the front, and a click only shows it if
        // one happens to be there.
        const auto lateBy = pieces.audio.empty() ? 1.0 : seconds(pieces.audio.front().time);
        const auto endsAt = pieces.audio.empty() ? 0.0 : seconds(pieces.audio.back().time) + 1024.0 / options.rate;
        const auto length = p == 2 ? static_cast<double>(wantFrames) / fps : seconds(to - began);

        // Full sound from one packet in, and that has to be before what was asked for begins. The
        // recording itself has no earlier sound to open with, so its first piece is as it was.
        const auto fullFrom = p == 0 ? 0.0 : lateBy + packet;
        expect(p == 0 ? lateBy < 0.0005 : fullFrom <= seconds(from - began) + 0.0005,
               text("sound opens %.1f ms after the picture, %.1f ms before the cut", lateBy * 1000.0, (seconds(from - began) - lateBy) * 1000.0));
        expect(endsAt - length > (p == 2 ? -packet : -0.0005) && endsAt - length < packet + 0.0005,
               text("and ends %+.1f ms from the end asked for, never short of it", (endsAt - length) * 1000.0));

        double worst = 0.0;
        int clicks = 0, wavClicks = 0, beforeSound = 0;
        auto wavExact = true;

        for (const auto e : events)
        {
            const auto inMp4 = eventTime(e) - mp4Start;

            // Shown before the sound is full, which the check above has put before the cut.
            if (e >= firstFrame && e < firstFrame + wantFrames && inMp4 < fullFrom)
                ++beforeSound;
            else if (e >= firstFrame && e < firstFrame + wantFrames)
            {
                // Against when the flash is really shown and also where the formula puts it, so that
                // neither stream can be late without it showing.
                const auto frame = static_cast<size_t>(e - firstFrame);
                const auto shown = frame < d.frames.size() ? seconds(d.frames[frame].time) : -1.0;
                const auto click = clickNear(d.sound, seconds(d.soundStart), inMp4, options.rate);

                for (const auto off : { click < 0.0 ? 1.0 : click - inMp4, click < 0.0 || shown < 0.0 ? 1.0 : click - shown })
                    worst = std::abs(off) > std::abs(worst) ? off : worst;

                ++clicks;
            }

            if (eventTime(e) >= starts[p] && eventTime(e) < ends[p])
            {
                // Against where the same search finds it in the uncut sound: the tone under a click
                // moves its loudest sample by one, and that is not the cut's doing.
                const auto inWav = eventTime(e) - starts[p] - static_cast<double>(trim) / options.rate;
                const auto click = clickNear(std::vector<float>(wav, wav + wavCount), 0.0, inWav, options.rate);
                const auto uncut = clickNear(sound, 0.0, eventTime(e), options.rate);
                wavExact = wavExact && click >= 0.0
                        && std::llround(click * options.rate) + first + trim == std::llround(uncut * options.rate);
                ++wavClicks;
            }
        }

        // In samples, not frames: an error of a few milliseconds is a mistake in the cut, and a
        // frame's tolerance would hide it.
        expect(clicks > 0 && std::abs(worst) * options.rate <= clickTolerance + 0.01,
               text("%d clicks, %+.1f samples from the flash at worst (recording: %+.1f), %d flashes before the sound opens",
                    clicks, worst * options.rate, wholeOffset * options.rate, beforeSound));
        expect(wavExact && wavClicks > 0, text("%d clicks in the wav to the sample, %.0f ms trimmed from its start", wavClicks,
                                               1000.0 * static_cast<double>(trim) / options.rate));

        // How the sound opens. A jump far past what the tone does by itself is a click.
        if (p > 0 && ! d.sound.empty())
        {
            const auto count = std::min<size_t>(d.sound.size(), 2048);
            float jump = std::abs(d.sound[0]), peak = 0.0f; // the first step is up from silence
            for (size_t i = 1; i < count; ++i)
            {
                jump = std::max(jump, std::abs(d.sound[i] - d.sound[i - 1]));
                peak = std::max(peak, std::abs(d.sound[i]));
            }
            expect(jump < 0.03f, text("sound opens cleanly: biggest step %.4f, peak %.3f (the tone's own: %.4f, 0.100)",
                                      jump, peak, 0.1 * 2.0 * 3.14159265 * 440.0 / options.rate));
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Options options;

    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        const auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--dir") options.dir = next();
        else if (a == "--path") options.path = next();
        else if (a == "--size") { if (std::sscanf(next().c_str(), "%dx%d", &options.w, &options.h) != 2) return 2; }
        else if (a == "--rate") options.rate = std::atoi(next().c_str());
        else if (a == "--shift") { const auto by = std::atof(next().c_str()); for (auto& t : cutTimes) t += by; }
        else if (a == "--default-gop") options.setGop = false;
        else if (a == "--still") options.still = true;
        else if (a == "--mbps") options.mbps = std::atof(next().c_str());
        else if (a == "--record-only") options.recordOnly = true;
        else { std::printf("unknown option %s, see the top of split_spike.cpp\n", a.c_str()); return 2; }
    }

    const auto known = options.path == "all"
                    || std::any_of(std::begin(encoderPaths), std::end(encoderPaths), [&](const EncoderPath& p) { return options.path == p.name; });

    if (! known)
    {
        std::printf("unknown path %s: all, gpu-hw, gpu-sw or cpu-sw\n", options.path.c_str());
        return 2;
    }

    // Room for the 160 pixel square under the 48 rows of bar code, and an encoder's even sizes.
    if (options.w < 160 || options.h < 208 || options.w > 7680 || options.h > 4320 || options.w % 2 != 0 || options.h % 2 != 0)
    {
        std::printf("size must be even and from 160x208 to 7680x4320\n");
        return 2;
    }

    if (options.rate != 44100 && options.rate != 48000)
    {
        std::printf("rate must be 44100 or 48000\n");
        return 2;
    }

    try
    {
        fs::create_directories(options.dir);
        check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "CoInitializeEx");
        check(MFStartup(MF_VERSION), "MFStartup");

        for (const auto& path : encoderPaths)
            if (options.path == "all" || options.path == path.name)
            {
                try { run(options, path); }
                catch (const std::exception& e) { expect(false, e.what()); }
            }

        MFShutdown();
    }
    catch (const std::exception& e)
    {
        std::printf("error: %s\n", e.what());
        return 2;
    }

    std::printf("\n%s\n", failures == 0 ? "ALL PASSED" : text("%d FAILED", failures).c_str());
    return failures == 0 ? 0 : 1;
}
