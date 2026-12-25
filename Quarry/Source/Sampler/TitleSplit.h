#pragma once

#include "NowPlaying.h"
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

/** Something else started: another title on the window, or another song. */
struct TitleMark
{
    double atSeconds = 0.0;            // in the recording, when it was first seen
    juce::String title;                // as the window gave it, and empty for a song
    std::optional<PlayingTrack> song;  // as the application gave it
};

/**
 * What a mark is told from another by.
 *
 * A song is its artist and its title, always both. What it is called on screen will not do: that
 * leaves the artist out of some, and then two artists' songs can be called the same.
 */
inline juce::String identityOf(const TitleMark& mark, const juce::String& sourceName)
{
    return mark.song ? mark.song->artist + "\n" + mark.song->title : tidyWindowTitle(mark.title, sourceName);
}

/** The times a split is decided by. Starting points, to be tuned on real recordings. */
struct SplitTiming
{
    double settleSeconds = 2.0;       // how long a title holds before it counts
    double quietSearchSeconds = 2.0;  // how far a cut may move to find a gap in the sound
    double shortestSeconds = 5.0;     // anything shorter joins its neighbour
};

//==============================================================================
/**
 * Watches one window's title, or the songs an application plays, and reports each change once it
 * has settled.
 *
 * Titles are compared as the library would show them, so "(413)" becoming "(414)" is the same
 * title. Songs are compared by artist and title. What comes and goes inside the settling time never
 * happened. An empty title is not a change: it is what a window says while it is busy, or gone.
 */
class TitleWatch
{
public:
    TitleWatch(juce::String sourceName, const TitleMark& start, SplitTiming timing = {})
        : source(std::move(sourceName)), times(timing), current(identityOf(start, source))
    {
    }

    TitleWatch(juce::String sourceName, const juce::String& startingTitle, SplitTiming timing = {})
        : TitleWatch(std::move(sourceName), TitleMark { 0.0, startingTitle, {} }, timing)
    {
    }

    /** Shows it the title at this moment. A mark comes back when a change is accepted, which is
        settleSeconds after the moment the mark names. */
    std::optional<TitleMark> see(const juce::String& title, double atSeconds)
    {
        return see(TitleMark { atSeconds, title, {} });
    }

    std::optional<TitleMark> see(const TitleMark& now)
    {
        const auto shown = identityOf(now, source);

        if (shown.isEmpty())
            return {};

        if (shown == current)
        {
            candidate = {};
            return {};
        }

        if (! candidate || identityOf(*candidate, source) != shown)
        {
            candidate = now;
            return {};
        }

        if (now.atSeconds - candidate->atSeconds < times.settleSeconds)
            return {};

        const auto accepted = *candidate;
        current = shown;
        candidate = {};
        return accepted;
    }

private:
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
 * `titles` holds what the take started with and then each mark's, by identityOf(), so titles.size()
 * is marks.size() + 1. There is always at least one piece, unless nothing was recorded.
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

/**
 * Whether `now` says what the take started with, and is not a change.
 *
 *  - The window had no title when Record was pressed. The first thing it is seen to show, or to play,
 *    is what the sound until then goes by, however long that took.
 *  - The application is heard of for the first time (`firstSong`) in the first two seconds. It takes a
 *    moment to be told what is playing, and until then the take went by the window.
 */
inline bool namesOpening(const TitleMark& opening, bool noMarksYet, bool firstSong, const TitleMark& now,
                         const juce::String& sourceName)
{
    if (! noMarksYet || identityOf(now, sourceName).isEmpty())
        return false;

    return identityOf(opening, sourceName).isEmpty() || (firstSong && now.atSeconds < 2.0);
}

/** What is known about a take that is about to start, for whyOneTake(). */
struct SplitChances
{
    bool everything = false;   // the whole machine, whose titles are never read
    bool hasWindow = false;
    bool withPicture = false;
    bool tagged = false;       // the window took a tag when it was picked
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

    return {};
}

/** How a take that is being divided is getting on, for the status line. `watching` is false once
    its window has gone, from when on nothing more is divided. */
inline juce::String splitProgress(bool watching, bool goesBySong, int changes)
{
    if (! watching)
        return ", window closed: the rest stays in this take";

    return (goesBySong ? ", song " : ", title ") + juce::String(changes + 1)
           + (goesBySong ? " (now playing)" : " (window title)");
}

} // namespace quarry::sampler
