//
// The order of the Sample page's window list, apart from the page so it can be tested.
//

#ifndef SourceOrder_h
#define SourceOrder_h

#include <JuceHeader.h>

#include <algorithm>
#include <limits>
#include <tuple>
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
 * What a row is. A row is one window of one application, or a session with no window, and it is
 * recorded by one process: its capture root, which is what Record hands the recorder. Process
 * loopback captures a process and everything it started, so the root decides what ends up in the
 * take:
 *
 *  - A session whose window is owned by a process running the same executable as the session
 *    (rootOf below) is recorded from that owner. A browser or an Electron app plays from a utility
 *    child of the process that owns the window, and the child comes and goes; capturing the
 *    owner's tree records that window's application whichever child plays. Two children behind one
 *    window (150 and 151 under owner 100) are one row, rooted at 100.
 *  - Any other session is recorded from its own pid. The window owner may be a different program
 *    (a windowless helper whose window search climbs to explorer.exe, a game started by a
 *    launcher), and capturing the owner would record the wrong application. That session is its own
 *    row and the owner's window keeps its own silent row beside it. The same executable is decided
 *    by full image path, compared without case; if either path cannot be read it counts as
 *    different, because a wrong merge records another program and a wrong split only costs a row.
 *  - A window with no session is recorded from its owner, as a silent window always was.
 *
 * What this gives up: a window records everything its application launched, as OBS's application
 * capture does, so one same-executable helper can no longer be recorded without its siblings.
 *
 * Rows are matched across refreshes by key(): (owner pid, window handle, capture root). The owner
 * is part of it because Windows reuses window handles, so a handle that comes back under another
 * application is another row and a held slot or a dropdown item cannot select it by mistake. The
 * root is part of it so a different program on the same window is a different row. The audio child
 * that happens to be playing is not part of it, so a tab starting to play moves nothing.
 */
namespace SourceOrder
{

/** What a row is matched on from one refresh to the next. */
struct Key
{
    juce::uint32 ownerPid = 0;
    juce::uint64 windowHandle = 0;
    juce::uint32 root = 0;

    bool operator==(const Key& other) const
    {
        return ownerPid == other.ownerPid && windowHandle == other.windowHandle && root == other.root;
    }

    bool operator!=(const Key& other) const { return ! (*this == other); }

    bool operator<(const Key& other) const
    {
        return std::tie(ownerPid, windowHandle, root) < std::tie(other.ownerPid, other.windowHandle, other.root);
    }
};

inline Key key(juce::uint32 ownerPid, juce::uint64 windowHandle, juce::uint32 root)
{
    return {ownerPid, windowHandle, root};
}

/** A session with no window: the pid is its owner and its root. */
inline Key windowlessKey(juce::uint32 pid)
{
    return {pid, 0, pid};
}

/** What Record captures for a session. `sameExecutable` is the caller's answer for the session's
    process and the owner of its window (false when either path was unreadable). */
inline juce::uint32 rootOf(juce::uint32 sessionPid, juce::uint64 windowHandle, juce::uint32 ownerPid,
                           bool sameExecutable)
{
    return windowHandle != 0 && ownerPid != 0 && sameExecutable ? ownerPid : sessionPid;
}

/** One audio session as enumerated, with the window it reported (0 for none) and that window's
    owner (the session's own pid for none). */
struct SessionReport
{
    juce::uint32 pid = 0;
    juce::uint64 window = 0;
    juce::uint32 owner = 0;
    bool sameExecutable = false;
    float peak = 0.0f;
    float volume = 1.0f;
    bool playing = false;
};

/** The sessions of one key, as one row. */
struct SessionRow
{
    Key key;

    /** What Record captures. */
    juce::uint32 root = 0;

    /** Every session pid behind the row, in the order first seen, each once. */
    std::vector<juce::uint32> audioPids;

    /** The loudest of them, so the meter and the ranking hear every session that Record's capture
        takes. */
    float peak = 0.0f;

    /** The quietest, because that is what is baked into the take. */
    float volume = 1.0f;

    bool playing = false;
};

/** Sessions with one key become one row, in order of first appearance. */
inline std::vector<SessionRow> mergeSessions(const std::vector<SessionReport>& reports)
{
    std::vector<SessionRow> rows;

    for (const auto& report : reports)
    {
        const auto root = rootOf(report.pid, report.window, report.owner, report.sameExecutable);
        const auto owner = report.window != 0 ? report.owner : report.pid;
        const auto rowKey = key(owner, report.window, root);

        auto found = std::find_if(rows.begin(), rows.end(), [&](const SessionRow& r) { return r.key == rowKey; });

        if (found == rows.end())
        {
            rows.push_back({rowKey, root, {}, 0.0f, report.volume, false});
            found = std::prev(rows.end());
        }

        if (std::find(found->audioPids.begin(), found->audioPids.end(), report.pid) == found->audioPids.end())
            found->audioPids.push_back(report.pid);

        found->peak = std::max(found->peak, report.peak);
        found->volume = std::min(found->volume, report.volume);
        found->playing = found->playing || report.playing;
    }

    return rows;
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
    /** The capture root. */
    juce::uint32 processId = 0;
    juce::uint64 windowHandle = 0;

    /** Heard recently, as the caller defines it. The order never looks at the level itself. */
    bool audible = false;

    bool hasAudioSession = false;

    /** The process that owns the window, or for a session with no window the session's own. This
        is what rows are grouped and ranked by, not `processId`, which is what gets recorded. */
    juce::uint32 ownerPid = 0;
    juce::String ownerName;
};

inline Key keyOf(const Entry& row)
{
    return key(row.ownerPid, row.windowHandle, row.processId);
}

/**
 * The rows in list order, as indices into `rows`. `previous` is the last refresh's order as keys;
 * empty on the first one. Every index appears once and an application's rows are adjacent.
 */
inline std::vector<size_t> order(const std::vector<Entry>& rows, const std::vector<Key>& previous)
{
    constexpr auto unseen = std::numeric_limits<size_t>::max();

    const auto previousIndexOf = [&](const Entry& row) {
        const auto found = std::find(previous.begin(), previous.end(), keyOf(row));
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
 * The row a selection names, as an index into `rowKeys`, or `none`. `selected` is a row's key:
 * owner, window and capture root, so a handle that comes back under another application, or a
 * different program on the same window, is another row. When the window closes the choice resolves
 * to nothing: a sibling of the same application is another window, not the one that was chosen.
 * `isGone` marks placeholders, which never resolve.
 */
inline size_t resolve(const std::vector<Key>& rowKeys, const std::vector<bool>& isGone, const Key& selected)
{
    for (size_t i = 0; i < rowKeys.size(); ++i)
        if (rowKeys[i] == selected && ! (i < isGone.size() && isGone[i]))
            return i;

    return none;
}

} // namespace SourceOrder

#endif // SourceOrder_h
