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

#include <objbase.h>

namespace quarry::sampler
{

//==============================================================================
SampleRecorder::SampleRecorder() = default;

SampleRecorder::~SampleRecorder()
{
    // A read that is nearly done gets to end here. reset() waits for none.
    if (reader != nullptr)
        reader->waitUntilIdle(1000);

    discard();
}

void SampleRecorder::reset()
{
    audio.clear();
    captureEnded = false;
    capturedRate = 0.0;
    totalFrames.store(0);
    limitHit.store(false);
    peakSinceRead[0].store(0.0f);
    peakSinceRead[1].store(0.0f);
    sourceImage = juce::Image();
    watched.reset();
    titleWatch.reset();
    marks.clear();
    startingTitle = {};
    nowPlaying.reset();
    following = false;
    tracks.clear();
    readings.reset();
    reader.reset();

    const juce::ScopedLock lock(failureLock);
    failure.clear();
}

juce::Result SampleRecorder::start(const okstudio::capture::AudioSession& source, const juce::File& libraryRoot,
                                   juce::uint64 windowHandle)
{
    if (recording.load())
        return juce::Result::fail("Already recording");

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
    // take ends, and what a sample records is what was playing.
    //
    // Only a window somebody picked is watched. With none, the title is a guess, and a guess that
    // changed its mind would divide the take by something nobody was recording. A take that is to
    // be divided never guesses, not for its first piece either.
    if (splitWindow != nullptr && splitWindow->window().isSet())
    {
        jassert(splitWindow->window().handle == windowHandle);

        if (const auto title = titleOfPinned(splitWindow->window()); title.isNotEmpty())
        {
            pending.source.windowTitle = startingTitle = title;
            nowPlaying = std::make_unique<NowPlaying>(source.processName);
            watched = splitWindow;
            titleWatch.emplace(source.processName, title);
            readings = std::make_shared<Readings>();
            reader = std::make_unique<NewestJob>(keepThisModuleLoaded, 0);
            _readWindow(0, title);
        }
    }
    else
    {
        const auto identity = identifySource(source.processId, windowHandle);
        pending.source.windowTitle = identity.windowTitle;
        pending.source.url = identity.url;

        sourceImage = captureWindowImage(source.processId, windowHandle);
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
    if (audio.channels() == 0)
        audio.setChannels(numChannels);

    const auto usable = juce::jmin(numChannels, audio.channels());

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

    audio.append(channels, numChannels, numSamples);
    totalFrames.fetch_add(numSamples);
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

//==============================================================================
void SampleRecorder::watchTitle()
{
    if (! recording.load() || ! titleWatch || watched == nullptr)
        return;

    // Four times a second is plenty for something that has to hold for two.
    const auto now = juce::Time::getMillisecondCounter();

    if (now - lastLookMs < 250)
        return;

    lastLookMs = now;

    const auto title = titleOfPinned(watched->window());

    // For good. Whatever has its handle next is nobody's choice.
    if (! isStillOpen(watched->window()))
    {
        titleWatch.reset();
        return;
    }

    auto shown = title;

    if (const auto track = nowPlaying->now())
    {
        shown = mediaName(track->artist, track->title);
        tracks[shown] = *track;

        // It takes a moment to hear this for the first time. Until then the take went by the window,
        // which is not a change of anything.
        if (! std::exchange(following, true) && marks.empty() && recordedSeconds() < 2.0)
        {
            startingTitle = shown;
            titleWatch.emplace(pending.source.processName, shown);
            _readWindow(0, shown);
            return;
        }
    }
    else if (following)
    {
        // Paused, or between two songs.
        shown = {};
    }

    const auto mark = titleWatch->see(shown, recordedSeconds());

    if (! mark)
        return;

    marks.push_back(*mark);

    _readWindow((int) marks.size(), mark->title);
}

void SampleRecorder::_readWindow(int index, const juce::String& title)
{
    // Off this thread, because it waits on the other application, and only the newest question is
    // worth asking.
    const auto playing = tracks.find(title);
    reader->post([window = watched->window(), into = readings, index, source = pending.source.processName,
                  wanted = tidyWindowTitle(title, pending.source.processName),
                  track = playing != tracks.end() ? playing->second.title : juce::String()]
    {
        const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        auto reading = readPinned(window, [&](const juce::String& now)
        {
            // The tab in front need not be the one that is playing.
            return track.isNotEmpty() ? showsTrack(now, track, source) : tidyWindowTitle(now, source) == wanted;
        });

        if (SUCCEEDED(com))
            CoUninitialize();

        const juce::ScopedLock lock(into->lock);
        into->found[index] = std::move(reading);
    });
}

void SampleRecorder::_describe(int index, SampleMetadata& about, juce::Image& picture) const
{
    // A take that is not watched was described when it started.
    if (readings == nullptr)
        return;

    const juce::ScopedLock lock(readings->lock);
    const auto found = readings->found.find(index);
    const auto reading = found != readings->found.end() ? found->second : PinnedReading();
    about.source.url = reading.url;

    if (about.source.windowTitle.isEmpty())
        about.source.windowTitle = reading.title;

    picture = reading.image;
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

    const auto rate = _finishCapture(result);

    if (rate > 0.0)
    {
        _describe(0, pending, sourceImage);
        result = fileTake(audio, 0, audio.frames(), rate, pending, sourceImage, root, video);
    }

    reset();
    return result;
}

double SampleRecorder::_finishCapture(Written& result)
{
    if (! recording.load() && ! captureEnded)
    {
        result.message = "Not recording";
        return 0.0;
    }

    // A no-op when endCapture() already did it. Either way the capture thread is joined, so
    // everything after this has the sound to itself.
    endCapture();

    const auto rate = capturedRate > 0.0
                        ? capturedRate
                        : (usingEndpoint ? endpointLoopback.sampleRate() : loopback.sampleRate());

    if (audio.frames() <= 0 || audio.channels() <= 0 || rate <= 0.0)
    {
        result.message = "Nothing was captured. The application may not have played anything.";
        return 0.0;
    }

    return rate;
}

std::vector<SampleRecorder::Written> SampleRecorder::stopPieces()
{
    Written nothing;
    const auto rate = _finishCapture(nothing);

    if (rate <= 0.0)
    {
        reset();
        return { nothing };
    }

    juce::StringArray titles { tidyWindowTitle(startingTitle, pending.source.processName) };

    for (const auto& mark : marks)
        titles.add(tidyWindowTitle(mark.title, pending.source.processName));

    const auto pieces = planPieces(audio, marks, titles, rate);

    // By whether the title changed, and not by how many pieces came of it: a quiet track that was
    // too short for a file is at the end of the only piece there is.
    const auto trim = marks.empty() ? Trim::farBelowPeak : Trim::silenceOnly;

    const auto recordingId = juce::Uuid().toDashedString();
    std::vector<Written> filed;

    for (size_t i = 0; i < pieces.size(); ++i)
    {
        const auto& piece = pieces[i];
        auto about = pending;
        auto picture = sourceImage;

        const auto& title = piece.titleIndex > 0 ? marks[(size_t) piece.titleIndex - 1].title : startingTitle;

        if (watched != nullptr)
            about.source.windowTitle = title;

        if (const auto track = tracks.find(title); track != tracks.end())
        {
            about.media.known = true;
            about.media.title = track->second.title;
            about.media.artist = track->second.artist;
            about.media.album = track->second.album;

            // The window's own title only if it was showing this song, which the reading has settled.
            // Otherwise it is of some other page, which has nothing to do with the sound.
            about.source.windowTitle = {};
        }

        _describe(piece.titleIndex, about, picture);

        if (pieces.size() > 1)
        {
            about.capturedAt = pending.capturedAt + juce::RelativeTime((double) piece.from / rate);
            about.split.recording = recordingId;
            about.split.index = (int) i + 1;
            about.split.count = (int) pieces.size();
            about.split.startSec = (double) piece.from / rate;
            about.split.endSec = (double) piece.to / rate;
        }

        filed.push_back(fileTake(audio, piece.from, piece.to, rate, about, picture, root, nullptr, trim));
    }

    reset();
    return filed;
}

} // namespace quarry::sampler

#endif // JUCE_WINDOWS
