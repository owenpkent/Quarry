//
// The order of the Sample page's window list, apart from the page so it can be tested.
//

#ifndef SourceOrder_h
#define SourceOrder_h

#include <JuceHeader.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

/**
 * Where each row of the window list goes, refresh after refresh.
 *
 * The list is re-enumerated four times a second and used to be re-sorted from scratch each time:
 * by live peak, and within an application in z-order. With the whole desktop in the list, that
 * moved rows under the pointer while it scrolled. So the order now has memory, and the list the
 * pointer is on does not move at all:
 *
 *  - Applications rank audible first, then by name. Audible is a yes or no the caller holds for a
 *    few seconds after the sound stops, not a level, so two playing applications do not trade
 *    places and a gap between notes moves nothing. Holding an audio session ranks only among the
 *    silent ones: a session can drop for a refresh while its application is still audible.
 *  - An application is the process that owns the window, and its name is that process's name. Not
 *    the process holding the audio session: a browser's windows are reported under its audio child
 *    while a tab plays and under the browser itself when the child's session drops for a refresh,
 *    and ranking by the reporter would swap two applications with it.
 *  - Inside an application, a window keeps the place it had. Only a window not seen before goes
 *    to the end of its application's rows.
 *  - While the pointer is over the list, the visible rows are frozen (shown()). The order above is
 *    computed on every refresh regardless; what the pointer sees is a list of slots, each naming
 *    the row that was in that position, so nothing the refresh does to the ranking, the filter or
 *    the keys can change which window a position selects. It is applied to the visible rows and
 *    not to the ordering because those are rebuilt after it (filter, merged sessions, a key
 *    changing when a windowless session gets its first window), and each of those used to shift
 *    indices under the pointer.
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

    /** The process that owns the window, or for a session with no window the session's own. This
        is what rows are grouped and ranked by, not `processId`, which is who makes the sound. */
    juce::uint32 ownerPid = 0;
    juce::String ownerName;
};

/**
 * The rows in list order, as indices into `rows`. `previous` is the last refresh's order as keys;
 * empty on the first one. Every index appears once and an application's rows are adjacent.
 */
inline std::vector<size_t> order(const std::vector<Entry>& rows, const std::vector<Key>& previous)
{
    constexpr auto unseen = std::numeric_limits<size_t>::max();

    const auto previousIndexOf = [&](const Entry& row) {
        const auto found = std::find(previous.begin(), previous.end(), key(row.processId, row.windowHandle));
        return found == previous.end() ? unseen : (size_t) std::distance(previous.begin(), found);
    };

    std::vector<size_t> ordered;
    ordered.reserve(rows.size());

    struct Application
    {
        juce::uint32 ownerPid = 0;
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
                                     [&](const Application& a) { return a.ownerPid == row.ownerPid; });

        if (existing == applications.end())
        {
            applications.push_back({row.ownerPid, false, false, row.ownerName.toLowerCase(), {}});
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

        return a.ownerPid < b.ownerPid;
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

/** A slot whose row is no longer there. */
constexpr size_t gone = std::numeric_limits<size_t>::max();

/**
 * The visible list as indices into the (already ordered) rows. Not held: every row whose
 * `matches` is true, in order. Held: one entry per slot in `heldSlots`, in that order, being the
 * first row whose key equals the slot, or `gone` when no row has it. The filter is ignored while
 * held, and a row with no slot is left out until release. So a position names one window for as
 * long as the pointer is on the list, whatever opens, closes, matches or re-ranks meanwhile.
 */
inline std::vector<size_t> shown(const std::vector<Key>& rowKeys, const std::vector<bool>& matches,
                                 const std::vector<Key>& heldSlots, bool hold)
{
    std::vector<size_t> out;

    if (! hold)
    {
        for (size_t i = 0; i < rowKeys.size(); ++i)
            if (i < matches.size() && matches[i])
                out.push_back(i);

        return out;
    }

    out.reserve(heldSlots.size());

    for (const auto& slot : heldSlots)
    {
        const auto found = std::find(rowKeys.begin(), rowKeys.end(), slot);
        out.push_back(found == rowKeys.end() ? gone : (size_t) std::distance(rowKeys.begin(), found));
    }

    return out;
}

/** No row. Same value as `gone`, named for the other question. */
constexpr size_t none = std::numeric_limits<size_t>::max();

/**
 * The row a selection names, as an index into `rowKeys`, or `none`. `selected` is a display
 * identity (key()): the window when one was chosen, the pid only for a windowless session. A
 * windowed choice therefore keeps resolving when the audio pid reporting its window changes, and
 * when the window closes it resolves to nothing: a sibling of the same application is another
 * window, not the one that was chosen. `isGone` marks placeholders, which never resolve.
 *
 * The owner has to match as well (`rowOwners`, `selectedOwner`: the process owning the window,
 * or the session's own pid for a windowless one). Windows reuses window handles, so a handle that
 * comes back under another application is another window. The owner does not change when a
 * browser's audio child starts or stops, so that still resolves.
 */
inline size_t resolve(const std::vector<Key>& rowKeys, const std::vector<juce::uint32>& rowOwners,
                      const std::vector<bool>& isGone, const Key& selected, juce::uint32 selectedOwner)
{
    for (size_t i = 0; i < rowKeys.size(); ++i)
        if (rowKeys[i] == selected && i < rowOwners.size() && rowOwners[i] == selectedOwner
            && ! (i < isGone.size() && isGone[i]))
            return i;

    return none;
}

/**
 * Which of the processes reporting one window's audio the row carries. `reporters` are the pids
 * of this refresh's sessions for the key, in the order they arrived (loudest first).
 * `previous` is the pid the row carried last refresh, if any. It keeps it while it still reports,
 * so two children behind one window do not swap the row's pid when their levels reverse;
 * otherwise the first reporter. `reporters` must not be empty.
 */
inline juce::uint32 bindPid(const std::vector<juce::uint32>& reporters, std::optional<juce::uint32> previous)
{
    if (previous.has_value() && std::find(reporters.begin(), reporters.end(), *previous) != reporters.end())
        return *previous;

    return reporters.front();
}

} // namespace SourceOrder

#endif // SourceOrder_h
