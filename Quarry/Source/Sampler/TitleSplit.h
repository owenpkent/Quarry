#pragma once

#include "SampleMath.h"
#include "TakeAudio.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <vector>

//
// Deciding where a recording is divided because the window's title changed.
//
// The recording is never interrupted. While it runs, TitleWatch turns the titles it is shown
// into marks. After Stop, planPieces() moves each mark to a quiet moment and settles which
// pieces are worth a file. The design, and the reasons, are in docs/design/title-split.md.
//
// No clock and no Windows in here: times are always passed in, so all of it is tested in
// Tests/title_split_test.h.
//

namespace quarry::sampler
{

/** The window started showing something else. */
struct TitleMark
{
    double atSeconds = 0.0;   // in the recording, when the new title was first seen
    juce::String title;       // as the window gave it
};

/** The times a split is decided by. Starting points, to be tuned on real recordings. */
struct SplitTiming
{
    double settleSeconds = 2.0;       // how long a title holds before it counts
    double quietSearchSeconds = 2.0;  // how far a cut may move to find a gap in the sound
    double shortestSeconds = 5.0;     // anything shorter joins its neighbour
};

//==============================================================================
/**
 * Watches one window's title and reports each change once it has settled.
 *
 * Titles are compared as the library would show them, so "(413)" becoming "(414)" is the same
 * title. A title that comes and goes inside the settling time never happened. An empty title is
 * not a change: it is what a window says while it is busy, or gone.
 */
class TitleWatch
{
public:
    TitleWatch(juce::String sourceName, const juce::String& startingTitle, SplitTiming timing = {})
        : source(std::move(sourceName)), times(timing), current(tidied(startingTitle))
    {
    }

    /** Shows it the title at this moment. A mark comes back when a change is accepted, which is
        settleSeconds after the moment the mark names. */
    std::optional<TitleMark> see(const juce::String& title, double atSeconds)
    {
        const auto shown = tidied(title);

        if (shown.isEmpty())
            return {};

        if (shown == current)
        {
            candidate = {};
            return {};
        }

        if (! candidate || tidied(candidate->title) != shown)
        {
            candidate = TitleMark { atSeconds, title };
            return {};
        }

        if (atSeconds - candidate->atSeconds < times.settleSeconds)
            return {};

        const auto accepted = *candidate;
        current = shown;
        candidate = {};
        return accepted;
    }

private:
    juce::String tidied(const juce::String& title) const { return tidyWindowTitle(title, source); }

    juce::String source;
    SplitTiming times;
    juce::String current;
    std::optional<TitleMark> candidate;
};

//==============================================================================
/** One stretch of the recording that becomes a file. */
struct SplitPiece
{
    std::int64_t from = 0;   // frames in the recording
    std::int64_t to = 0;     // one past the last
    int titleIndex = 0;      // which title it goes by: 0 the first, n the nth mark's
};

/**
 * The frame nearest `mark` where the sound has a gap, or `mark` itself.
 *
 * A title can change a little before or after the sound does. The search looks for the quietest
 * twentieth of a second in reach, and only trusts it when it is far below what surrounds it:
 * in music that runs on without a gap, the quietest moment is just a quiet moment, and the title
 * is the better guide.
 */
inline std::int64_t quietestNear(const TakeAudio& audio, std::int64_t mark, std::int64_t earliest,
                                 std::int64_t latest, double sampleRate)
{
    const auto window = (std::int64_t) juce::jmax(1.0, sampleRate * 0.05);

    earliest = juce::jmax((std::int64_t) 0, earliest);
    latest = juce::jmin(audio.frames(), latest);

    if (latest - earliest < window * 4 || mark < earliest || mark > latest)
        return mark;

    // Mean power of each window, laid end to end from `earliest`.
    std::vector<double> power;
    double sum = 0.0;
    std::int64_t inWindow = 0;

    audio.forEachRun(earliest, latest, [&](const float* const* run, int count)
    {
        for (int i = 0; i < count; ++i)
        {
            for (int ch = 0; ch < audio.channels(); ++ch)
                sum += (double) run[ch][i] * (double) run[ch][i];

            if (++inWindow == window)
            {
                power.push_back(sum / (double) window);
                sum = 0.0;
                inWindow = 0;
            }
        }

        return true;
    });

    double total = 0.0;
    double quietest = power.front();

    for (const auto p : power)
    {
        total += p;
        quietest = juce::jmin(quietest, p);
    }

    const auto average = total / (double) power.size();

    // 20 dB below the average round it, as power.
    if (average <= 0.0 || quietest > average * 0.01)
        return mark;

    // Several windows can be as good as each other: a second of silence is twenty of them. The
    // one nearest the title change wins. "As good" is within 3 dB, or as near silent as makes
    // no difference (-90 dBFS).
    const auto goodEnough = juce::jmax(quietest * 2.0, 1.0e-9);
    auto best = mark;
    auto bestDistance = (std::numeric_limits<std::int64_t>::max)(); // parenthesised against windows.h

    for (size_t i = 0; i < power.size(); ++i)
    {
        if (power[i] > goodEnough)
            continue;

        const auto centre = earliest + (std::int64_t) i * window + window / 2;
        const auto distance = std::abs(centre - mark);

        if (distance < bestDistance)
        {
            bestDistance = distance;
            best = centre;
        }
    }

    return best;
}

/**
 * Turns marks into the pieces to file, in order.
 *
 * `titles` holds the starting title and then each mark's, tidied, so titles.size() is
 * marks.size() + 1. There is always at least one piece, unless nothing was recorded.
 *
 *  - A piece with no sound is dropped: some players retitle their window when paused.
 *  - The same title either side of a dropped piece is one piece, with the pause left in it.
 *  - A piece too short to be worth a file joins its neighbour, and the longer one names it.
 *  - If one piece is all there is, it is the whole recording.
 *  - If nothing had sound the whole recording is one piece, as it is without splitting.
 */
inline std::vector<SplitPiece> planPieces(const TakeAudio& audio, const std::vector<TitleMark>& marks,
                                          const juce::StringArray& titles, double sampleRate,
                                          SplitTiming times = {})
{
    jassert(titles.size() == (int) marks.size() + 1);

    const auto total = audio.frames();

    if (total <= 0 || sampleRate <= 0.0)
        return {};

    const SplitPiece everything { 0, total, 0 };

    //==========================================================================
    // Where the cuts fall. Each is kept between the one before it and the next change, so
    // moving to a quiet moment can never put two of them out of order.
    const auto frameOf = [&](double seconds)
    {
        return juce::jlimit((std::int64_t) 0, total, (std::int64_t) std::llround(seconds * sampleRate));
    };

    std::vector<SplitPiece> pieces;
    std::int64_t from = 0;
    const auto reach = (std::int64_t) (times.quietSearchSeconds * sampleRate);

    for (size_t i = 0; i < marks.size(); ++i)
    {
        const auto mark = juce::jmax(from, frameOf(marks[i].atSeconds));
        const auto next = i + 1 < marks.size() ? frameOf(marks[i + 1].atSeconds) : total;
        const auto cut = quietestNear(audio, mark, juce::jmax(from, mark - reach),
                                      juce::jmin(next, mark + reach), sampleRate);

        pieces.push_back({ from, cut, (int) i });
        from = cut;
    }

    pieces.push_back({ from, total, (int) marks.size() });

    //==========================================================================
    // What had sound. Not judged against the loudest thing in the recording: next to a loud track,
    // a quiet one is not nothing. The pieces are trimmed by the same measure.
    const auto sameTitle = [&](const SplitPiece& a, const SplitPiece& b)
    {
        return titles[a.titleIndex] == titles[b.titleIndex];
    };

    std::vector<SplitPiece> heard;

    for (const auto& piece : pieces)
    {
        if (piece.to <= piece.from || audio.peak(piece.from, piece.to) < silenceFloor)
            continue;

        if (! heard.empty() && sameTitle(heard.back(), piece))
            heard.back().to = piece.to;
        else
            heard.push_back(piece);
    }

    //==========================================================================
    // Short ones join the piece before, or after if there is none before.
    const auto shortest = (std::int64_t) (times.shortestSeconds * sampleRate);
    const auto length = [](const SplitPiece& p) { return p.to - p.from; };

    const auto join = [&](const SplitPiece& a, const SplitPiece& b)
    {
        return SplitPiece { a.from, b.to, length(b) > length(a) ? b.titleIndex : a.titleIndex };
    };

    std::vector<SplitPiece> kept;

    for (const auto& piece : heard)
    {
        // The first can be short when the next arrives, and then it is the one that joins.
        if (! kept.empty()
            && (length(piece) < shortest || length(kept.back()) < shortest || sameTitle(kept.back(), piece)))
            kept.back() = join(kept.back(), piece);
        else
            kept.push_back(piece);
    }

    if (kept.empty())
        return { everything };

    // One piece is an undivided take, and has nowhere to say it began part way in. So it does
    // not: any silence either side is trimmed off it like any other take's, and written down.
    if (kept.size() == 1)
        return { { 0, total, kept.front().titleIndex } };

    return kept;
}

/** What is known about a take that is about to start, for whyOneTake(). */
struct SplitChances
{
    bool everything = false;   // the whole machine, whose titles are never read
    bool hasWindow = false;
    bool withPicture = false;
    bool tagged = false;       // the window took a tag when it was picked
    bool stillOpen = false;    // and has it now
};

/** Why a take that was asked to be divided cannot be, for the status line, or empty if it can. */
inline juce::String whyOneTake(const SplitChances& chances)
{
    if (chances.everything)
        return "everything is always one take";

    if (! chances.hasWindow)
        return "this source has no window";

    if (chances.withPicture)
        return "the picture cannot be split yet";

    if (! chances.tagged)
        return "this window cannot be followed";

    if (! chances.stillOpen)
        return "the window you picked has closed";

    return {};
}

} // namespace quarry::sampler
