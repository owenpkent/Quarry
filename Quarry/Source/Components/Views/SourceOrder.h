//
// The order of the Sample page's window list, apart from the page so it can be tested.
//

#ifndef SourceOrder_h
#define SourceOrder_h

#include <JuceHeader.h>

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

/**
 * Where each row of the window list goes, refresh after refresh.
 *
 * The list is re-enumerated four times a second and used to be re-sorted from scratch each time:
 * by live peak, and within an application in z-order. With the whole desktop in the list, that
 * moved rows under the pointer while it scrolled. So the order now has memory:
 *
 *  - Applications rank audible first, then by name. Audible is a yes or no the caller holds for a
 *    few seconds after the sound stops, not a level, so two playing applications do not trade
 *    places and a gap between notes moves nothing. Holding an audio session ranks only among the
 *    silent ones: a session can drop for a refresh while its application is still audible.
 *  - Inside an application, a window keeps the place it had. Only a window not seen before goes
 *    to the end of its application's rows.
 *  - While the pointer is over the list (`hold`), the list is exactly what it was, minus anything
 *    that closed. A row not seen before is left out until the pointer leaves, because adding it
 *    anywhere but the end would push down the row under the pointer, and adding it at the end
 *    would split its application.
 *
 * Rows are matched across refreshes by key(), not by process. One window can be reported under
 * two pids: the desktop pass gives its owner, and the session pass gives the child process that
 * holds the audio session (a browser's audio process, say). Keyed by pid, a tab starting to play
 * would look like every one of the browser's windows closing and new ones opening.
 */
namespace SourceOrder
{

/** What a row is matched on from one refresh to the next. */
using Key = std::pair<juce::uint32, juce::uint64>;

/** The window when there is one, which is the same window whichever pid reported it; the pid
    only for a session that showed no window. */
inline Key key(juce::uint32 processId, juce::uint64 windowHandle)
{
    return windowHandle != 0 ? Key((juce::uint32) 0, windowHandle) : Key(processId, (juce::uint64) 0);
}

/** A row's sound history, carried from refresh to refresh. */
struct Hearing
{
    /** The last refresh had a level above silence. */
    bool sounding = false;

    /** When it first went quiet after that, by Time::getMillisecondCounter. Zero: never heard. */
    juce::uint32 quietSinceMs = 0;
};

/** The history after one more refresh. Timed from the first silent refresh, not the last loud
    one, so `audible` holds for the full hold after the sound stops, not some part of it. */
inline Hearing hear(Hearing was, bool loud, juce::uint32 nowMs)
{
    if (loud)
        return {true, was.quietSinceMs};

    if (was.sounding)
        return {false, nowMs == 0 ? 1u : nowMs}; // Zero means never heard.

    return was;
}

inline bool audible(Hearing hearing, juce::uint32 nowMs, juce::uint32 holdMs)
{
    return hearing.sounding || (hearing.quietSinceMs != 0 && nowMs - hearing.quietSinceMs < holdMs);
}

struct Entry
{
    juce::uint32 processId = 0;
    juce::uint64 windowHandle = 0;

    /** Heard recently, as the caller defines it. The order never looks at the level itself. */
    bool audible = false;

    bool hasAudioSession = false;
    juce::String name;
};

/**
 * The rows in list order, as indices into `rows`. `previous` is the last refresh's order as keys;
 * empty on the first one. Not held, every index appears once and an application's rows are
 * adjacent. Held, only the rows `previous` already had appear, in its order.
 */
inline std::vector<size_t> order(const std::vector<Entry>& rows, const std::vector<Key>& previous, bool hold)
{
    constexpr auto unseen = std::numeric_limits<size_t>::max();

    const auto previousIndexOf = [&](const Entry& row) {
        const auto found = std::find(previous.begin(), previous.end(), key(row.processId, row.windowHandle));
        return found == previous.end() ? unseen : (size_t) std::distance(previous.begin(), found);
    };

    std::vector<size_t> ordered;
    ordered.reserve(rows.size());

    if (hold)
    {
        for (size_t i = 0; i < rows.size(); ++i)
            if (previousIndexOf(rows[i]) != unseen)
                ordered.push_back(i);

        std::sort(ordered.begin(), ordered.end(),
                  [&](size_t a, size_t b) { return previousIndexOf(rows[a]) < previousIndexOf(rows[b]); });

        return ordered;
    }

    struct Application
    {
        juce::uint32 processId = 0;
        bool audible = false;
        bool hasAudioSession = false;
        juce::String name;
        std::vector<size_t> rows;
    };

    std::vector<Application> applications;

    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto& row = rows[i];

        auto existing = std::find_if(applications.begin(), applications.end(),
                                     [&](const Application& a) { return a.processId == row.processId; });

        if (existing == applications.end())
        {
            applications.push_back({row.processId, false, false, row.name.toLowerCase(), {}});
            existing = std::prev(applications.end());
        }

        existing->audible |= row.audible;
        existing->hasAudioSession |= row.hasAudioSession;
        existing->rows.push_back(i);
    }

    // Down to the pid, so two applications with one name cannot swap on a refresh either.
    std::sort(applications.begin(), applications.end(), [](const Application& a, const Application& b) {
        if (a.audible != b.audible)
            return a.audible;

        if (! a.audible && a.hasAudioSession != b.hasAudioSession)
            return a.hasAudioSession;

        if (a.name != b.name)
            return a.name < b.name;

        return a.processId < b.processId;
    });

    for (auto& application : applications)
    {
        // Stable, so windows not seen before keep the order they were found in, after the rest.
        std::stable_sort(application.rows.begin(), application.rows.end(),
                         [&](size_t a, size_t b) { return previousIndexOf(rows[a]) < previousIndexOf(rows[b]); });

        ordered.insert(ordered.end(), application.rows.begin(), application.rows.end());
    }

    return ordered;
}

} // namespace SourceOrder

#endif // SourceOrder_h
