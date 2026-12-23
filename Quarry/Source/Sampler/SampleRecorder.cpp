//
// Recording one application to a float32 WAV plus its sidecar.
//

// Before SampleRecorder.h, deliberately: that header reaches the Windows audio stack, and
// windows.h defines a Rectangle() that makes juce::Rectangle ambiguous in anything parsed
// after it. Same reasoning as AudioInputManager.cpp.
#include <juce_audio_formats/juce_audio_formats.h>

#include "SampleRecorder.h"

#if JUCE_WINDOWS

#include <okstudio/CaptureMath.h>

#include <cstring>
#include <limits>

namespace quarry::sampler
{

//==============================================================================
SampleRecorder::SampleRecorder() = default;

SampleRecorder::~SampleRecorder()
{
    discard();
}

void SampleRecorder::reset()
{
    chunks.clear();
    captureEnded = false;
    framesInLastChunk = 0;
    capturedChannels = 0;
    capturedRate = 0.0;
    totalFrames.store(0);
    limitHit.store(false);
    peakSinceRead[0].store(0.0f);
    peakSinceRead[1].store(0.0f);
    sourceImage = juce::Image();

    const juce::ScopedLock lock(failureLock);
    failure.clear();
}

juce::Result SampleRecorder::start(const okstudio::capture::AudioSession& source, const juce::File& libraryRoot,
                                   juce::uint64 windowHandle, juce::uint32 ownerPid)
{
    if (recording.load())
        return juce::Result::fail("Already recording");

    // Checked with Windows now, before anything is opened. Only a chosen window can fail here;
    // a choice with no window (a session) is audio only and has nothing to check.
    if (describesWindow(windowHandle))
    {
        switch (checkPickedWindow(windowHandle, ownerPid))
        {
            case PickedWindow::usable:     break;
            case PickedWindow::notShowing: return juce::Result::fail("The window you picked is not showing. Record waits for it.");
            case PickedWindow::gone:       return juce::Result::fail("The window you picked closed. Pick another.");
        }
    }

    reset();
    root = libraryRoot;

    pending = SampleMetadata();
    pending.capturedAt = juce::Time::getCurrentTime();
    pending.source.isolatedToProcess = true;
    pending.source.processId = source.processId;
    pending.source.processName = source.processName;
    pending.source.processPath = source.executablePath;
    pending.source.sessionVolume = source.volume;

    // Asked once, at the start. The window may be showing something else by the time this
    // take ends, and what a sample records is what was playing. Only for a window somebody chose:
    // a session pick is audio only, and a title, address or screenshot found by guessing would
    // describe a window nobody picked (one that opened since the list was drawn, or an ancestor's).
    if (describesWindow(windowHandle))
    {
        const auto identity = identifySource(source.processId, windowHandle, ownerPid);
        pending.source.windowTitle = identity.windowTitle;
        pending.source.url = identity.url;

        sourceImage = captureWindowImage(source.processId, windowHandle, ownerPid);
    }

    usingEndpoint = false;

    // Armed before the stream opens, not after: the capture thread starts delivering the
    // moment Start() returns, and a flag set afterwards would throw the first blocks away.
    recording.store(true);

    const auto opened = loopback.start(source.processId, *this);

    if (opened.failed())
    {
        recording.store(false);
        return opened;
    }

    capturedRate = loopback.sampleRate();
    return juce::Result::ok();
}

juce::Result SampleRecorder::startEndpoint(const juce::File& libraryRoot)
{
    if (recording.load())
        return juce::Result::fail("Already recording");

    reset();
    root = libraryRoot;

    _describeGuessedSource(0);

    usingEndpoint = true;
    recording.store(true);

    // An empty endpoint id means the default playback device, and a channel cap of 2 keeps a
    // 5.1 output from becoming a six channel sample nobody asked for.
    const auto opened = endpointLoopback.start({}, *this, 2);

    if (opened.failed())
    {
        recording.store(false);
        usingEndpoint = false;
        return opened;
    }

    capturedRate = endpointLoopback.sampleRate();
    return juce::Result::ok();
}

juce::Result SampleRecorder::startEverythingExcept(juce::uint32 excludedProcessId, const juce::File& libraryRoot)
{
    if (recording.load())
        return juce::Result::fail("Already recording");

    reset();
    root = libraryRoot;

    _describeGuessedSource(excludedProcessId);

    // The process stream, pointed at the one tree to leave out. Same channel cap as the
    // endpoint path, for the same reason.
    usingEndpoint = false;
    recording.store(true);

    const auto opened = loopback.start(excludedProcessId, *this,
                                       okstudio::capture::WasapiProcessLoopback::Scope::everythingElse, 2);

    if (opened.failed())
    {
        recording.store(false);
        return opened;
    }

    capturedRate = loopback.sampleRate();
    return juce::Result::ok();
}

void SampleRecorder::_describeGuessedSource(juce::uint32 excludedProcessId)
{
    pending = SampleMetadata();
    pending.capturedAt = juce::Time::getCurrentTime();
    pending.source.isolatedToProcess = false;
    pending.source.processName = "System audio";

    // The source is a guess in this mode, so it is made once, out loud, and marked as one:
    // the loudest thing playing when the take starts. Everything written about it below is
    // qualified by isolation being "endpoint" in the sidecar.
    const okstudio::capture::AudioSession* loudest = nullptr;
    const auto sessions = okstudio::capture::WasapiProcessLoopback::sessions();

    for (const auto& session : sessions)
    {
        // Whatever is left out of the take cannot be what the take is of.
        if (excludedProcessId != 0 && session.processId == excludedProcessId)
            continue;

        if (loudest == nullptr || session.peak > loudest->peak)
            loudest = &session;
    }

    if (loudest != nullptr && loudest->peak > 0.0001f)
    {
        pending.source.processId = loudest->processId;
        pending.source.processName = loudest->processName;
        pending.source.processPath = loudest->executablePath;
        pending.source.sessionVolume = loudest->volume;
    }

    // Name only. Deliberately no window title, no URL and no screenshot, unlike the
    // per-application path.
    //
    // There the target is the one thing the person picked off a list, so describing it is
    // describing what they asked for. Here the program chose it, out of windows they never
    // saw, on the strength of being loudest for one instant. "Record everything this
    // computer plays" is consent about audio; reading the address bar of whatever happened
    // to be making noise, and photographing it, is not covered by it. A banking tab that
    // beeped at the wrong moment would end up as a URL and a picture on disk, and would
    // travel with any sample pack built from that folder.
}

void SampleRecorder::_stopStream()
{
    if (usingEndpoint)
        endpointLoopback.stop();
    else
        loopback.stop();
}

void SampleRecorder::discard()
{
    recording.store(false);
    _stopStream();
    reset();
}

//==============================================================================
void SampleRecorder::loopbackBlock(const float* const* channels, int numChannels, int numSamples)
{
    loopbackBlockAt(channels, numChannels, numSamples, okstudio::capture::LoopbackBlockTime());
}

void SampleRecorder::loopbackBlockAt(const float* const* channels, int numChannels, int numSamples,
                                     const okstudio::capture::LoopbackBlockTime& when)
{
    recordBlock(channels, numChannels, numSamples);

    // After this recorder's own work, so a slow tap can never delay what the wav keeps. The
    // tap sees every block while the take is open, including the ones past the length cap,
    // and with the time each was captured, which is what it lines the picture up by.
    if (tap != nullptr && recording.load())
        tap->loopbackBlockAt(channels, numChannels, numSamples, when);
}

void SampleRecorder::setTap(okstudio::capture::LoopbackSink* newTap)
{
    jassert(! recording.load());
    tap = newTap;
}

void SampleRecorder::recordBlock(const float* const* channels, int numChannels, int numSamples)
{
    if (! recording.load() || channels == nullptr || numChannels <= 0 || numSamples <= 0)
        return;

    // Memory is the only thing a take is held in, and nothing else bounds how long one runs.
    // Past the cap the audio is dropped and the failure is raised, which is the path the page
    // already watches to end a take and keep what was captured. The same Limits the kit uses
    // for files decides when, so the wording matches what a time limit says elsewhere.
    if (capturedRate > 0.0 && ! limitHit.load())
    {
        okstudio::capture::Limits limits;
        limits.maxSeconds = maxTakeSeconds;

        if (okstudio::capture::limitReached(limits, 0, (double) totalFrames.load() / capturedRate, -1)
            == okstudio::capture::StopReason::durationLimit)
        {
            limitHit.store(true);

            const juce::ScopedLock lock(failureLock);
            failure = okstudio::capture::describe(okstudio::capture::StopReason::durationLimit);
        }
    }

    if (limitHit.load())
        return;

    // Taken from the callback rather than from the stream, so the first block is never
    // dropped waiting for the message thread to write down what the format turned out to be.
    if (capturedChannels == 0)
        capturedChannels = numChannels;

    const auto usable = juce::jmin(numChannels, capturedChannels);

    float blockPeak[2] = { 0.0f, 0.0f };

    for (int ch = 0; ch < usable; ++ch)
    {
        // Anything past the second channel folds onto the nearer side, so a source with more
        // than two still meters all of what arrived rather than the first two channels of it.
        auto& into = blockPeak[ch & 1];

        for (int i = 0; i < numSamples; ++i)
            into = juce::jmax(into, std::fabs(channels[ch][i]));
    }

    if (usable == 1)
        blockPeak[1] = blockPeak[0];

    // Raised, never lowered: the reader is what clears these, so a quiet block between two
    // loud ones cannot erase the peak that has not been shown yet.
    const auto raise = [](std::atomic<float>& held, float value) noexcept
    {
        auto previous = held.load();

        while (value > previous && ! held.compare_exchange_weak(previous, value))
        {
        }
    };

    raise(peakSinceRead[0], blockPeak[0]);
    raise(peakSinceRead[1], blockPeak[1]);

    int done = 0;

    while (done < numSamples)
    {
        if (chunks.empty() || framesInLastChunk >= chunkFrames)
        {
            auto chunk = std::make_unique<Chunk>();
            chunk->data.assign((size_t) capturedChannels * (size_t) chunkFrames, 0.0f);
            chunks.push_back(std::move(chunk));
            framesInLastChunk = 0;
        }

        const auto room = chunkFrames - framesInLastChunk;
        const auto taking = juce::jmin(room, numSamples - done);
        auto& chunk = *chunks.back();

        for (int ch = 0; ch < usable; ++ch)
            std::memcpy(chunk.data.data() + (size_t) ch * (size_t) chunkFrames + (size_t) framesInLastChunk,
                        channels[ch] + done,
                        (size_t) taking * sizeof(float));

        framesInLastChunk += taking;
        done += taking;
        totalFrames.fetch_add(taking);
    }
}

void SampleRecorder::loopbackFailed()
{
    const juce::ScopedLock lock(failureLock);
    failure = "The audio stream stopped: the application may have closed.";
}

//==============================================================================
double SampleRecorder::recordedSeconds() const noexcept
{
    return capturedRate > 0.0 ? (double) totalFrames.load() / capturedRate : 0.0;
}

SampleRecorder::Peaks SampleRecorder::readPeaks() noexcept
{
    return { peakSinceRead[0].exchange(0.0f), peakSinceRead[1].exchange(0.0f) };
}

float SampleRecorder::readPeak() noexcept
{
    const auto peaks = readPeaks();
    return juce::jmax(peaks.left, peaks.right);
}

juce::String SampleRecorder::streamFailure() const
{
    const juce::ScopedLock lock(failureLock);
    return failure;
}

juce::AudioBuffer<float> SampleRecorder::flatten() const
{
    const auto captured = totalFrames.load();

    // Parenthesised because windows.h, which the capture header drags in, defines max as a
    // macro and would otherwise eat this call.
    const auto frameLimit = (juce::int64) (std::numeric_limits<int>::max)();
    const auto frames = (int) juce::jlimit((juce::int64) 0, frameLimit, captured);

    juce::AudioBuffer<float> buffer(juce::jmax(1, capturedChannels), juce::jmax(1, frames));
    buffer.clear();

    int written = 0;

    for (size_t index = 0; index < chunks.size() && written < frames; ++index)
    {
        const auto isLast = index + 1 == chunks.size();
        const auto available = isLast ? framesInLastChunk : chunkFrames;
        const auto taking = juce::jmin(available, frames - written);

        for (int ch = 0; ch < capturedChannels; ++ch)
            buffer.copyFrom(ch, written,
                            chunks[index]->data.data() + (size_t) ch * (size_t) chunkFrames,
                            taking);

        written += taking;
    }

    return buffer;
}

//==============================================================================
void SampleRecorder::endCapture()
{
    if (! recording.load())
        return;

    // The flag first: from here the capture thread keeps nothing and forwards nothing to the
    // tap, so the sound ends at this call however long the join below takes.
    recording.store(false);
    _stopStream();
    captureEnded = true;
}

SampleRecorder::Written SampleRecorder::stop(const CompanionVideo* video)
{
    Written result;

    // The picture's temp file belongs to this call from here on. Whatever way it returns, a
    // file still sitting at the temp path was not filed, and is deleted rather than left in
    // the library folder for someone to find. A successful move leaves nothing to delete.
    struct TempVideoGuard
    {
        const CompanionVideo* video;
        ~TempVideoGuard()
        {
            if (video != nullptr)
                video->tempFile.deleteFile();
        }
    } tempVideoGuard { video };

    if (! recording.load() && ! captureEnded)
    {
        result.message = "Not recording";
        return result;
    }

    // A no-op when endCapture() already did it. Either way the capture thread is joined, so
    // everything below runs with the chunk list to itself.
    endCapture();

    const auto rate = capturedRate > 0.0
                        ? capturedRate
                        : (usingEndpoint ? endpointLoopback.sampleRate() : loopback.sampleRate());

    if (totalFrames.load() <= 0 || capturedChannels <= 0 || rate <= 0.0)
    {
        result.message = "Nothing was captured. The application may not have played anything.";
        reset();
        return result;
    }

    auto captured = flatten();
    const auto originalFrames = captured.getNumSamples();

    // Trim to where the sound is. A capture with no sound keeps its whole range rather than
    // collapsing to nothing, and says so, because a zero length file downstream reads as a
    // bug rather than as an empty take.
    const auto padding = (int) (rate * 0.002);
    const auto bounds = findTrimBounds(captured.getArrayOfReadPointers(),
                                       captured.getNumChannels(),
                                       originalFrames,
                                       -60.0f,
                                       padding);

    juce::AudioBuffer<float> trimmed(captured.getNumChannels(), juce::jmax(1, bounds.length()));
    for (int ch = 0; ch < captured.getNumChannels(); ++ch)
        trimmed.copyFrom(ch, 0, captured, ch, bounds.startSample, bounds.length());

    const auto loudness = measureLoudness(trimmed.getArrayOfReadPointers(),
                                          trimmed.getNumChannels(),
                                          trimmed.getNumSamples(),
                                          rate);

    pending.audio.sampleRate  = rate;
    pending.audio.channels    = trimmed.getNumChannels();
    pending.audio.durationSec = (double) trimmed.getNumSamples() / rate;
    pending.audio.loudness    = loudness;

    pending.trim.foundSound          = bounds.foundSound;
    pending.trim.startSec            = (double) bounds.startSample / rate;
    pending.trim.endSec              = (double) bounds.endSample / rate;
    pending.trim.originalDurationSec = (double) originalFrames / rate;

    //==========================================================================
    // Where it goes.
    const auto folder = root.getChildFile(dateFolder(pending.capturedAt));

    if (! folder.createDirectory())
    {
        result.message = "Could not create " + folder.getFullPathName();
        reset();
        return result;
    }

    const auto titleForName = pending.media.known && pending.media.title.isNotEmpty()
                                ? pending.media.title
                                : pending.source.windowTitle;

    const auto stem = uniqueStem(sampleStem(pending.capturedAt, pending.source.processName, titleForName,
                                              pending.source.url),
                                 [&folder](const juce::String& candidate)
                                 {
                                     return folder.getChildFile(candidate + ".wav").existsAsFile();
                                 });

    auto audioFile   = folder.getChildFile(stem + ".wav");
    auto sidecarFile = folder.getChildFile(stem + ".json");

    // The picture, if there is one. Written before the sidecar so the sidecar only ever
    // names a file that is already there.
    if (sourceImage.isValid())
    {
        auto imageFile = folder.getChildFile(stem + ".png");
        juce::FileOutputStream imageStream(imageFile);

        if (imageStream.openedOk())
        {
            juce::PNGImageFormat png;

            if (png.writeImageToStream(sourceImage, imageStream))
                pending.source.screenshotFile = imageFile.getFileName();
            else
                imageFile.deleteFile();
        }
    }

    //==========================================================================
    // The audio. Float32 straight through: what loopback handed us is what lands on disk,
    // with no conversion, no dither and no decision about peaks over 0 dBFS.
    juce::StringPairArray tags;
    tags.set(juce::WavAudioFormat::bwavDescription, pending.description());
    tags.set(juce::WavAudioFormat::bwavOriginator, "Quarry");
    tags.set(juce::WavAudioFormat::bwavOriginationDate, pending.capturedAt.formatted("%Y-%m-%d"));
    tags.set(juce::WavAudioFormat::bwavOriginationTime, pending.capturedAt.formatted("%H:%M:%S"));
    tags.set(juce::WavAudioFormat::riffInfoSoftware, "Quarry");
    tags.set(juce::WavAudioFormat::riffInfoSource, pending.source.processName);

    if (pending.source.windowTitle.isNotEmpty())
        tags.set(juce::WavAudioFormat::riffInfoTitle, pending.source.windowTitle);

    if (pending.media.known && pending.media.artist.isNotEmpty())
        tags.set(juce::WavAudioFormat::riffInfoArtist, pending.media.artist);

    auto stream = std::make_unique<juce::FileOutputStream>(audioFile);

    if (! stream->openedOk())
    {
        result.message = "Could not write " + audioFile.getFullPathName();
        reset();
        return result;
    }

    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer(
            wav.createWriterFor(stream.get(), rate, (unsigned int) trimmed.getNumChannels(), 32, tags, 0));

        if (writer == nullptr)
        {
            result.message = "Could not write a wav for this capture";
            reset();
            return result;
        }

        // The writer owns the stream from here, and must be destroyed before the file is
        // read back, which is what this scope is for.
        stream.release();
        writer->writeFromAudioSampleBuffer(trimmed, 0, trimmed.getNumSamples());
    }

    //==========================================================================
    // The picture, beside the wav and named for it. Moved rather than copied because it can
    // be large; a copy and delete is the fallback for a temp file on another volume.
    if (video != nullptr && video->tempFile.existsAsFile())
    {
        const auto videoFile = folder.getChildFile(stem + ".mp4");

        if (video->tempFile.moveFileTo(videoFile)
            || (video->tempFile.copyFileTo(videoFile) && video->tempFile.deleteFile()))
        {
            pending.video.file = videoFile.getFileName();
            pending.video.width = video->width;
            pending.video.height = video->height;
            pending.video.fps = video->fps;
            pending.video.durationSec = video->durationSec;
            result.videoFile = videoFile;
        }
    }

    //==========================================================================
    // The sidecar, which is the complete record and the thing a browser reads.
    if (! sidecarFile.replaceWithText(pending.toJson()))
    {
        result.message = "Wrote the audio but could not write " + sidecarFile.getFileName();
        result.audioFile = audioFile;
        reset();
        return result;
    }

    result.ok = true;
    result.audioFile = audioFile;
    result.sidecarFile = sidecarFile;
    result.metadata = pending;
    result.message = bounds.foundSound
                       ? juce::String("Kept ") + juce::String(pending.audio.durationSec, 2) + " s"
                       : "Kept a take with no sound in it";

    reset();
    return result;
}

} // namespace quarry::sampler

#endif // JUCE_WINDOWS
