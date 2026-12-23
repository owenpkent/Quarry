#pragma once

#include "NewestJob.h"
#include "SampleMetadata.h"
#include "SourceIdentity.h"
#include "TakeAudio.h"
#include "TakeFiler.h"
#include "TitleSplit.h"
#include "VideoSplit.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

//
// One take: arm a source, record, stop, and files land on disk.
//
// Windows only, like the capture underneath it, so callers guard with JUCE_WINDOWS rather
// than an okstudio- or quarry-specific macro. The Sample page hides itself elsewhere.
//

#if JUCE_WINDOWS

#include <okstudio/WasapiProcessLoopback.h>

#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace quarry::sampler
{

/**
 * Records one application to a float32 WAV plus a JSON sidecar.
 *
 * Nothing runs until start(). There is no rolling buffer: this is explicit record and stop,
 * so an armed source costs nothing until it is recording.
 *
 * Threading: start(), stop() and discard() are message thread. Audio arrives on the capture
 * thread, which is the only thread that touches the held sound while recording. stop() joins
 * that thread before reading anything, so the processing afterwards needs no lock.
 */
class SampleRecorder : private okstudio::capture::LoopbackSink
{
public:
    using Written = FiledTake;
    using CompanionVideo = quarry::sampler::CompanionVideo;

    SampleRecorder();
    ~SampleRecorder() override;

    /** Opens `source` and begins recording into memory. `libraryRoot` is where the dated
        folders live; it is created if it is not there.

        `windowHandle` is which of the application's windows this take is of, from
        windowsOfSource(). Zero leaves it to be guessed, which is what it was before there was
        anything to pass. */
    juce::Result start(const okstudio::capture::AudioSession& source, const juce::File& libraryRoot,
                       juce::uint64 windowHandle = 0);

    /**
     * Records the whole playback endpoint instead of one application.
     *
     * For a Windows too old for process loopback, and for the times you actually want
     * everything the machine is mixing. What it costs is the thing the rest of this was
     * built for: the source can only be guessed at, so the loudest session at the moment the
     * take starts is written down as a guess and the sidecar says `isolation: endpoint` so
     * nothing downstream mistakes it for a fact.
     */
    juce::Result startEndpoint(const juce::File& libraryRoot);

    /**
     * Records everything the machine plays except `excludedProcessId` and its children.
     *
     * What "everything" has to mean inside a plugin host. The endpoint there carries the
     * host's own output, this plugin's audition voice included, so startEndpoint() would
     * record the session back into itself. Pass the host's pid and the take is the rest of
     * the machine. The source is a guess exactly as it is for startEndpoint(), and is
     * written down the same way.
     *
     * Needs process loopback; fails with the reason on a Windows that has none.
     */
    juce::Result startEverythingExcept(juce::uint32 excludedProcessId, const juce::File& libraryRoot);

    /** Stops accepting audio and joins the capture thread, and nothing else: no trimming and
        no files. This is the point where the take's sound ends, so it is called the moment
        Stop is pressed, before anything slow such as finishing a picture. stop() then writes
        what was captured. Safe to call when not recording, and when already called. After it
        isRecording() is false but stop() still files the take. */
    void endCapture();

    /** Stops, trims, measures, and writes. Safe to call when not recording: it reports that
        rather than throwing. Calls endCapture() first if that has not been done.

        With a `video`, the picture is moved to `<stem>.mp4` beside the wav and named in the
        sidecar. If the take is not written, the video's temp file is deleted, so a caller
        that hands one over never has to clean up after a failure. */
    Written stop(const CompanionVideo* video = nullptr);

    /** Whether the next start() watches the window's title, so that stopPieces() can divide the
        take where it changed. Only a take of one chosen window can be watched: recording
        everything reads no titles, on purpose, and nor does a take with no window. */
    void setSplitOnTitle(bool shouldSplit) noexcept { splitOnTitle = shouldSplit; }

    /** Looks at the title. Call it on the message thread, from a timer, while recording; it
        decides for itself how often to really look. */
    void watchTitle();

    /** How many title changes this take has seen settle so far. */
    int titleChanges() const noexcept { return (int) marks.size(); }

    /**
     * stop(), but one take for each thing the window showed, in order. With no title changes,
     * or with setSplitOnTitle() off, that is the same one take stop() would have written.
     *
     * Every piece is filed on its own: one that cannot be written says so in its own result and
     * does not stop the others.
     *
     * With a `video` and more than one piece, the picture is put beside the first as a whole and
     * `picture` says how it is to be divided, which takes a while and is for a VideoSplitter to
     * do. With one piece the video is simply that take's, as with stop().
     */
    struct Pieces
    {
        std::vector<Written> takes;  // in order, never empty
        juce::File wholeVideo;       // set when the picture is waiting to be divided
        VideoSplitPlan picture;      // no pieces when it cannot be
    };

    Pieces stopPieces(const CompanionVideo* video = nullptr);

    /** How many frames this take has kept, the block being delivered to the tap included. For
        ScreenRecorder::Options::takeFrames. */
    const std::atomic<juce::int64>& frameCounter() const noexcept { return totalFrames; }

    /** Sends a copy of every block to `tap` as well, for the picture's soundtrack. Only legal
        while not recording.

        No atomic is needed: the tap is set before the stream opens and cleared after stop()
        or discard() has joined the capture thread, so the capture thread only ever sees it
        unchanged, and starting and joining that thread is what orders the write against its
        reads. The tap's loopbackBlock runs on the capture thread and must not block. */
    void setTap(okstudio::capture::LoopbackSink* newTap);

    /** The rate of the stream that is open, in Hz. Valid once start() or startEndpoint()
        has returned ok. */
    double sampleRate() const noexcept { return capturedRate; }

    /** Stops and keeps nothing. */
    void discard();

    bool isRecording() const noexcept { return recording.load(); }

    /** How much has been captured, for a clock on screen. */
    double recordedSeconds() const noexcept;

    /** The loudest sample on each side since the last read. */
    struct Peaks
    {
        float left = 0.0f;
        float right = 0.0f;
    };

    /** Loudest sample per side since the last call, for a meter. Reading resets, so exactly
        one caller may use it.

        A mono source reports the same level on both sides rather than silence on the right,
        because what a meter means by an empty channel is "nothing came in on it", and that
        would be a lie about a source that has only one. */
    Peaks readPeaks() noexcept;

    /** Both sides at once, for callers that only want to know how loud it got. Reads, and so
        resets, exactly as readPeaks() does. */
    float readPeak() noexcept;

    /** Non-empty when the stream died under us mid-take. */
    juce::String streamFailure() const;

private:
    //==========================================================================
    void loopbackBlock(const float* const* channels, int numChannels, int numSamples) override;
    void loopbackBlockAt(const float* const* channels, int numChannels, int numSamples,
                         const okstudio::capture::LoopbackBlockTime& when) override;
    void loopbackFailed() override;

    /** Everything loopbackBlock did before there was a tap. */
    void recordBlock(const float* const* channels, int numChannels, int numSamples);

    okstudio::capture::LoopbackSink* tap = nullptr;

    void reset();

    /** Ends the capture and gives the rate it ran at, or 0 with the reason in `result` when
        there is nothing to file. */
    double _finishCapture(Written& result);

    /** Stops whichever of the two streams is running. */
    void _stopStream();

    /** Fills `pending` for a take that is not one application: the loudest session at this
        moment, written down as a guess. `excludedProcessId` is never the guess; 0 excludes
        nothing. */
    void _describeGuessedSource(juce::uint32 excludedProcessId);

    okstudio::capture::WasapiProcessLoopback loopback;
    okstudio::capture::WasapiLoopback endpointLoopback;
    bool usingEndpoint = false;

    /** The capture thread's alone while recording; anybody's once it has been joined. */
    TakeAudio audio;
    double capturedRate = 0.0;

    /** Longest take held in memory: two hours, which at 48 kHz stereo float is about 2.8 GB. */
    static constexpr double maxTakeSeconds = 2.0 * 60.0 * 60.0;

    std::atomic<bool> limitHit { false };
    std::atomic<bool> recording { false };

    /** Set by endCapture() and cleared by reset(): the stream is stopped but the take has not
        been filed yet. Message thread only. */
    bool captureEnded = false;

    std::atomic<juce::int64> totalFrames { 0 };
    std::atomic<float> peakSinceRead[2] { { 0.0f }, { 0.0f } };

    juce::CriticalSection failureLock;
    juce::String failure;

    SampleMetadata pending;
    juce::File root;

    // Taken when the take starts and written when it ends. By then the window may show
    // something else entirely, and the sample records what was playing.
    juce::Image sourceImage;

    //==========================================================================
    // Splitting on the title. Message thread only, except where it says otherwise.
    bool splitOnTitle = false;
    std::unique_ptr<WindowLifetime> watched;    // set only while a take is being watched
    std::optional<TitleWatch> titleWatch;
    juce::uint32 lastLookMs = 0;
    std::vector<TitleMark> marks;

    /** What each mark's window was showing, by mark, from 1. Shared with the jobs that fill it
        in, so one that answers after its take is over writes to that take's map and not to the
        next one's. */
    struct Readings
    {
        juce::CriticalSection lock;
        std::map<int, PinnedReading> byMark;
    };

    std::shared_ptr<Readings> readings;

    /** Last, so that it is the first to go: its jobs outlive nothing they use. */
    NewestJob reader;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SampleRecorder)
};

} // namespace quarry::sampler

#endif // JUCE_WINDOWS
