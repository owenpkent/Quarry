#pragma once

#include <juce_core/juce_core.h>

#include <deque>
#include <functional>
#include <vector>

//
// Giving each piece of a divided recording its own part of the picture.
//
// The wavs and sidecars are already filed by the time any of this runs, and the whole mp4 is on
// disk under a name of its own that no take claims. It stays there until every piece has its own
// video, so whatever interrupts this, nothing has been lost and nothing needs repairing.
//
// juce_core only. What does the cutting is passed in, so the order of things, and what is left
// behind when something fails, can be tested without a video.
//

namespace quarry::sampler
{

/** How the name of a whole recording's picture ends while its pieces are owed their parts. */
static constexpr const char* wholeVideoSuffix = "-whole.mp4";

/** What cutting one stretch produced. */
struct CutVideo
{
    bool ok = false;
    juce::String message;       // why not
    double startSec = 0.0;      // where the new file starts, in the source's time
    double durationSec = 0.0;
};

/** One take that is owed a video, and where in the whole mp4 it lies. */
struct VideoSplitPiece
{
    juce::File audioFile;
    juce::File sidecarFile;
    double fromSec = 0.0;
    double toSec = 0.0;
};

struct VideoSplitPlan
{
    juce::File whole;
    double wholeStartSec = 0.0; // where the whole mp4 starts in the recording
    int width = 0;
    int height = 0;
    double fps = 0.0;
    std::vector<VideoSplitPiece> pieces;

    /** Something of the recording could not be saved, so the whole stays whatever comes of this. */
    bool keepWhole = false;
};

/** A stretch of the whole mp4, in its own time. */
struct PictureRange
{
    double fromSec = 0.0;
    double toSec = 0.0;

    bool isEmpty() const noexcept { return toSec <= fromSec; }
};

/**
 * Shares out a picture of `durationSec` between pieces that start at `starts`, in order.
 *
 * Every moment of it goes to a piece: each runs until the next begins, the first from the very
 * start and the last to the very end. One that would get less than a tenth of a second, because
 * the picture had not begun or was already over, gets none, and its neighbour gets that instead.
 */
std::vector<PictureRange> dividePicture(const std::vector<double>& starts, double durationSec);

struct VideoSplitResult
{
    bool ok = false;            // every take that still exists has its own video
    juce::String message;
};

/** (source, target, fromSec, toSec, shouldStop) */
using CutFunction = std::function<CutVideo(const juce::File&, const juce::File&, double, double,
                                           const std::function<bool()>&)>;

/**
 * Cuts every piece, then puts them in place, then removes the whole.
 *
 * Nothing is put in place until all of the cuts have succeeded. When anything goes wrong the
 * whole mp4 stays, and the message names it.
 *
 * A take whose wav and sidecar are both gone was deleted, and is passed over; the whole then goes
 * to the recycle bin and is not deleted outright. With only one of the two gone there is no
 * telling what happened, and the whole stays.
 */
VideoSplitResult splitVideo(const VideoSplitPlan& plan, const CutFunction& cut, const std::function<bool()>& shouldStop);

/** Deletes what a crash part way through a cut left in `folder`: hidden part files more than a
    day old, so never one that another Quarry is still writing. */
void removeStaleParts(const juce::File& folder);

/** The name a part file goes by until it is finished. Hidden from the library and Explorer. */
juce::File newPartFile(const juce::File& folder);

/** Runs splitVideo() for one recording at a time on its own thread. Destroying it stops the one
    in hand and forgets the rest, whose whole mp4s stay where they are. */
class VideoSplitter : private juce::Thread
{
public:
    explicit VideoSplitter(CutFunction cutter) : juce::Thread("Quarry video split"), cut(std::move(cutter)) {}
    ~VideoSplitter() override;

    /** Called on the worker thread as each recording is finished with. Set before add(). */
    std::function<void(const VideoSplitResult&)> onDone;

    void add(VideoSplitPlan plan);

private:
    void run() override;

    CutFunction cut;
    juce::CriticalSection mutex;
    std::deque<VideoSplitPlan> plans;
    juce::WaitableEvent wake;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(VideoSplitter)
};

} // namespace quarry::sampler
