#pragma once

#include "NewestJob.h"
#include "NowPlaying.h"
#include "SampleMetadata.h"
#include "SourceIdentity.h"
#include "TakeAudio.h"
#include "TakeFiler.h"
#include "TitleSplit.h"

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

    /** The window whose title the next start() watches, so that stopPieces() can divide the take
        where it changed, or null for a take that is not divided. It has to be the one start() is
        given, tagged when it was picked. Recording everything reads no titles, on purpose. */
    void setSplitWindow(std::shared_ptr<const WindowTag> picked) noexcept { splitWindow = std::move(picked); }

    /** Looks at the title. Call it on the message thread, from a timer, while recording; it
        decides for itself how often to really look. */
    void watchTitle();

    /** True once the application has said what it is playing, from when on that is what divides the
        take, and not the window's title. */
    bool followsNowPlaying() const noexcept { return following; }

    /** How many changes of song or title this take has seen settle so far. */
    int titleChanges() const noexcept { return (int) marks.size(); }

    /**
     * stop(), but one take for each thing the window showed, in order. With no title changes,
     * or with no setSplitWindow(), that is the same one take stop() would have written.
     *
     * Every piece is filed on its own: one that cannot be written says so in its own result and
     * does not stop the others. Never empty. The picture is not divided yet, so there is no
     * video to pass.
     */
    std::vector<Written> stopPieces();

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
    std::shared_ptr<const WindowTag> splitWindow; // for the next take
    std::shared_ptr<const WindowTag> watched;     // set only while a take is being watched
    std::optional<TitleWatch> titleWatch;
    juce::uint32 lastLookMs = 0;
    std::vector<TitleMark> marks;
    juce::String startingTitle;                   // what the first piece goes by, as marks' titles are

    /** What the application says it is playing. A take goes by the window's title until it says
        something, and never again after: a browser's title is the tab in front, and falling back to
        it between two songs would divide the take by whatever that was. */
    std::unique_ptr<NowPlaying> nowPlaying;
    bool following = false;
    std::map<juce::String, PlayingTrack> tracks;  // by the title they were watched under

    /** The address and picture of the window as the take began, which is all that is ever read of it
        apart from its title. They belong to the first piece, and only if that goes by the window's
        title: which page a song is playing in, nobody can say.

        Shared with the job that fills it in, so one that answers after its take is over writes to
        that take's and not to the next one's. */
    struct OpeningPage
    {
        juce::CriticalSection lock;
        PinnedReading reading;
    };
    std::shared_ptr<OpeningPage> openingPage;

    void _readOpeningPage(const juce::String& title);
    void _addOpeningPage(SampleMetadata& about, juce::Image& picture) const;

    /** One for each take that is watched. A window that never answers then costs its own take the
        address and picture, and not every take after it. */
    std::unique_ptr<NewestJob> reader;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SampleRecorder)
};

} // namespace quarry::sampler

#endif // JUCE_WINDOWS
