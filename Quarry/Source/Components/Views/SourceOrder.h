//
// The order of the Sample page's window list, apart from the page so it can be tested.
//

#ifndef SourceOrder_h
#define SourceOrder_h

#include <JuceHeader.h>

#include <algorithm>
#include <functional>
#include <limits>
#include <map>
#include <optional>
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
 *  - Applications rank audible first, then by name. Audible is a yes or no, remembered per
 *    application (Hearing, one per owner pid) and held for a few seconds after the sound stops, not
 *    a level, so two playing applications do not trade places and a gap between notes moves
 *    nothing. It is the application's: a helper row that drops out for a refresh does not make the
 *    application silent, because the memory is not the row's. Holding an audio session ranks only
 *    among the silent ones: a session can drop for a refresh while its application is still audible.
 *  - An application is the process that owns the window, and its name is that process's name. Not
 *    the process holding the audio session: a browser's windows are reported under its audio child
 *    while a tab plays and under the browser itself when the child's session drops for a refresh,
 *    and ranking by the reporter would swap two applications with it.
 *  - Inside an application, a window keeps the place it had, found by its key and, when the key
 *    changed because the process recorded changed, by its owner and window alone. Only a window not
 *    seen before goes to the end of its application's rows.
 *  - While the pointer is over the list, the visible rows are frozen (shown()). The order above is
 *    computed on every refresh regardless; what the pointer sees is a list of slots, each naming
 *    the row that was in that position, so nothing the refresh does to the ranking, the filter or
 *    the keys can change which window a position selects. It is applied to the visible rows and
 *    not to the ordering because those are rebuilt after it (filter, merged sessions, a key
 *    changing when a windowless session gets its first window), and each of those used to shift
 *    indices under the pointer.
 *
 * What a row is. The rows are the ones the list always had: one per (audio session pid, window), one
 * per session with no window, and one per open window no session reported. A row is recorded from
 * the process Record is given, `processId`: the session's pid, or for a window with no session its
 * owner. Which process is recorded is not decided here.
 *
 * Rows are matched across refreshes by key(): (owner pid, window handle, mark, process recorded). The
 * owner is part of it because Windows reuses window handles, so a handle that comes back under
 * another application is another row and a held slot or a dropdown item cannot select it by
 * mistake. So is the mark the window was given when the list first saw it, because the handle can come
 * back within one application too. The recorded process is part of it so that what a slot or a pick names is exactly what
 * Record would capture. The cost: when a browser tab starts playing under a held pointer, that
 * window is now reported under the audio child, its key changes, and its held slot shows as closed
 * (dimmed) until the pointer leaves. That is the safe outcome, because the slot would otherwise
 * record a different process than the one it showed.
 */
namespace SourceOrder
{

/** What a row is matched on from one refresh to the next. */
struct Key
{
    juce::uint32 ownerPid = 0;
    juce::uint64 windowHandle = 0;

    /** The process the row records. */
    juce::uint32 processId = 0;

    /** The window's own number, for as long as it is open (ListedWindows). No two windows have the
        same one, whatever becomes of their handles. 0 for no window, and for one that cannot be
        marked, where the handle and its owner are all there is to go by. */
    juce::int64 mark = 0;

    /** The same window, whichever process is recorded from it. */
    bool sameWindow(const Key& other) const
    {
        return ownerPid == other.ownerPid && windowHandle == other.windowHandle && mark == other.mark;
    }

    bool operator==(const Key& other) const { return sameWindow(other) && processId == other.processId; }

    bool operator!=(const Key& other) const { return ! (*this == other); }

    bool operator<(const Key& other) const
    {
        return std::tie(ownerPid, windowHandle, processId, mark)
             < std::tie(other.ownerPid, other.windowHandle, other.processId, other.mark);
    }
};

inline Key key(juce::uint32 ownerPid, juce::uint64 windowHandle, juce::uint32 processId, juce::int64 mark = 0)
{
    return {ownerPid, windowHandle, processId, mark};
}

/** A session with no window: the pid is its owner and the process recorded. */
inline Key windowlessKey(juce::uint32 pid)
{
    return {pid, 0, pid};
}

/** One audio session as enumerated, with the window it reported (0 for none) and that window's
    owner (the session's own pid for none). */
struct SessionReport
{
    juce::uint32 pid = 0;
    juce::uint64 window = 0;
    juce::uint32 owner = 0;
    float peak = 0.0f;
    float volume = 1.0f;
    bool playing = false;
};

/** The sessions of one pid and one window (or none), as one row. Two rows with one key would break
    the held slots, so sessions that report the same thing are merged. */
struct SessionRow
{
    Key key;

    /** Index of the first report that made this row, so the caller can find its title and names. */
    size_t first = 0;

    /** The loudest of them. */
    float peak = 0.0f;

    /** The quietest, because that is what is baked into the take. */
    float volume = 1.0f;

    bool playing = false;
};

/** Sessions with one key become one row, in order of first appearance. */
inline std::vector<SessionRow> mergeSessions(const std::vector<SessionReport>& reports)
{
    std::vector<SessionRow> rows;

    for (size_t i = 0; i < reports.size(); ++i)
    {
        const auto& report = reports[i];
        const auto owner = report.window != 0 ? report.owner : report.pid;
        const auto rowKey = key(owner, report.window, report.pid);

        auto found = std::find_if(rows.begin(), rows.end(), [&](const SessionRow& r) { return r.key == rowKey; });

        if (found == rows.end())
        {
            rows.push_back({rowKey, i, 0.0f, report.volume, false});
            found = std::prev(rows.end());
        }

        found->peak = std::max(found->peak, report.peak);
        found->volume = std::min(found->volume, report.volume);
        found->playing = found->playing || report.playing;
    }

    return rows;
}

/** An application's sound history, carried from refresh to refresh. */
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

/** One more refresh for every application. `rows` is each row's owner and whether the row is loud;
    an application is loud when any of its rows is. Applications with no row left are forgotten, so
    the map cannot grow, and one that comes back starts unheard. */
inline void hearApplications(std::map<juce::uint32, Hearing>& hearings,
                             const std::vector<std::pair<juce::uint32, bool>>& rows, juce::uint32 nowMs)
{
    std::map<juce::uint32, bool> loud;

    for (const auto& row : rows)
        loud[row.first] = loud[row.first] || row.second;

    for (auto it = hearings.begin(); it != hearings.end();)
        it = loud.count(it->first) == 0 ? hearings.erase(it) : std::next(it);

    for (const auto& application : loud)
        hearings[application.first] = hear(hearings[application.first], application.second, nowMs);
}

struct Entry
{
    /** The process the row records. */
    juce::uint32 processId = 0;
    juce::uint64 windowHandle = 0;

    /** The application's, not the row's: heard recently, as the caller defines it. The same for
        every row of one owner. The order never looks at a level. */
    bool audible = false;

    bool hasAudioSession = false;

    /** The process that owns the window, or for a session with no window the session's own. This
        is what rows are grouped and ranked by, not `processId`. */
    juce::uint32 ownerPid = 0;
    juce::String ownerName;

    /** Key::mark. */
    juce::int64 mark = 0;
};

inline Key keyOf(const Entry& row)
{
    return key(row.ownerPid, row.windowHandle, row.processId, row.mark);
}

/**
 * The rows in list order, as indices into `rows`. `previous` is the last refresh's order as keys;
 * empty on the first one. Every index appears once and an application's rows are adjacent.
 *
 * A row keeps its place among its application's rows: by its full key, else by its owner and
 * window alone (the window's recorded process changed, as when a silent window's tab starts to
 * play), else it goes after the rest, in the order found. The owner-and-window match is only used
 * for a previous key that no current row has in full, so two rows of one window cannot both claim
 * one place.
 */
inline std::vector<size_t> order(const std::vector<Entry>& rows, const std::vector<Key>& previous)
{
    constexpr auto unseen = std::numeric_limits<size_t>::max();

    const auto previousIndexOf = [&](const Entry& row) {
        const auto rowKey = keyOf(row);
        const auto found = std::find(previous.begin(), previous.end(), rowKey);

        if (found != previous.end())
            return (size_t) std::distance(previous.begin(), found);

        for (size_t i = 0; i < previous.size(); ++i)
        {
            if (! previous[i].sameWindow(rowKey))
                continue;

            const auto claimed = std::any_of(rows.begin(), rows.end(), [&](const Entry& other) {
                return keyOf(other) == previous[i];
            });

            if (! claimed)
                return i;
        }

        return unseen;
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
        std::vector<size_t> places;
        places.reserve(application.rows.size());

        for (const auto index : application.rows)
            places.push_back(previousIndexOf(rows[index]));

        // Stable, so windows not seen before keep the order they were found in, after the rest.
        std::vector<size_t> positions(application.rows.size());

        for (size_t i = 0; i < positions.size(); ++i)
            positions[i] = i;

        std::stable_sort(positions.begin(), positions.end(),
                         [&](size_t a, size_t b) { return places[a] < places[b]; });

        for (const auto position : positions)
            ordered.push_back(application.rows[position]);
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
 * owner, window and process recorded, so a handle that comes back under another application, or a
 * different process on the same window, is another row. When the window closes the choice resolves
 * to nothing: a sibling of the same application is another window, not the one that was chosen.
 * `isGone` marks placeholders, which never resolve.
 */
/**
 * True when another row records a different process into the same window. A launcher and its
 * game can both report one window; the title is then the same on both rows and only the process
 * says which of them Record will capture, so the row has to name it.
 */
inline bool sharesWindow(const std::vector<Key>& rowKeys, size_t index)
{
    const auto& mine = rowKeys[index];

    if (mine.windowHandle == 0)
        return false;

    return std::any_of(rowKeys.begin(), rowKeys.end(), [&mine](const Key& other) {
        return other.sameWindow(mine) && other.processId != mine.processId;
    });
}

/** What a row is called by, wherever it is written. */
struct Name
{
    juce::String app;    // the process recorded, without ".exe"
    juce::String title;  // the window's, or empty
    juce::uint32 processId = 0;
    bool sharesWindow = false;
    bool titled = false; // the row shows its title and not only the application
};

/**
 * True when another row records a different process and would read the same: two helpers of one
 * executable in one window, or two copies of an application with one window each. Only the process
 * id says which of them Record will capture, so the row has to say it.
 */
inline bool needsProcessId(const std::vector<Name>& rows, size_t index)
{
    const auto& mine = rows[index];

    return std::any_of(rows.begin(), rows.end(), [&mine](const Name& other) {
        return other.processId != mine.processId && other.app == mine.app && other.titled == mine.titled
            && other.sharesWindow == mine.sharesWindow && (! mine.titled || other.title == mine.title);
    });
}

/** The name of a row that its title or its application alone does not settle. The process comes
    first, so that a long title cannot push it out of sight. */
inline juce::String fullName(const Name& row, bool withProcessId)
{
    auto text = row.app;

    if (withProcessId)
        text << " (pid " << juce::String((juce::int64) row.processId) << ")";

    if (row.title.isNotEmpty())
        text << ": " << row.title;
    else if (row.sharesWindow)
        text << ": window";

    return text;
}

inline size_t resolve(const std::vector<Key>& rowKeys, const std::vector<bool>& isGone, const Key& selected)
{
    for (size_t i = 0; i < rowKeys.size(); ++i)
        if (rowKeys[i] == selected && ! (i < isGone.size() && isGone[i]))
            return i;

    return none;
}

/**
 * What the person picked, as one value, made only by an explicit click on a list row or a
 * dropdown item and never re-derived from newer state.
 *
 *  - `row`: that row's key (owner, window, process recorded). A key with a window handle is a window
 *    pick, owned by `key.ownerPid`; the audio pid is not part of it, because a browser's windows
 *    are reported under whichever audio child plays, which changes while the window does not. The
 *    owner and the mark are part of it because Windows reuses window handles: what was offered is
 *    one window, and a later one with its handle is another. A key with no window handle is a
 *    session pick: an audio session that showed no window, named by its pid.
 *  - `everything` and `nothing`: no row.
 */
struct SourcePick
{
    enum class Kind { nothing, everything, row };

    Kind kind = Kind::nothing;
    Key key;

    static SourcePick everythingPick()
    {
        SourcePick pick;
        pick.kind = Kind::everything;
        return pick;
    }

    /** What clicking a row picks. */
    static SourcePick onRow(const Key& rowKey)
    {
        SourcePick pick;
        pick.kind = Kind::row;
        pick.key = rowKey;
        return pick;
    }

    bool isRow() const { return kind == Kind::row; }
    bool isWindow() const { return kind == Kind::row && key.windowHandle != 0; }
    bool isSession() const { return kind == Kind::row && key.windowHandle == 0; }

    bool operator==(const SourcePick& other) const
    {
        return kind == other.kind && (kind != Kind::row || key == other.key);
    }

    bool operator!=(const SourcePick& other) const { return ! (*this == other); }
};

/** The row a pick names, as an index into `rowKeys`, or `none`. */
inline size_t resolvePick(const SourcePick& pick, const std::vector<Key>& rowKeys, const std::vector<bool>& isGone)
{
    return pick.isRow() ? resolve(rowKeys, isGone, pick.key) : none;
}

/**
 * Whether a window pick has to be dropped. If the window was tagged when it was listed and the tag is
 * not there now (`tagLost`), it closed, whatever the list says: a row that matches is another window
 * of the same process with the same handle. Otherwise only a pick that no row matches is in
 * question, and then Windows decides: if the handle is no longer a window, or is now owned by
 * another process, the window the person picked is gone (and the handle is free for reuse), so the
 * pick clears. If it still exists under its owner (hidden, minimised to the tray, on another virtual
 * desktop) it is kept, and resolves again when the window comes back.
 */
inline bool shouldClearPick(const SourcePick& pick, bool rowFound, bool windowExists, juce::uint32 currentOwner,
                            bool tagLost)
{
    if (! pick.isWindow())
        return false;

    if (tagLost)
        return true;

    if (rowFound)
        return false;

    return ! windowExists || currentOwner != pick.key.ownerPid;
}

/** A level above this is a sound, and anything else is silence. */
constexpr float soundingAbove = 0.0001f;

/** A row as followSound sees it. */
struct SoundRow
{
    Key key;

    /** The application's, held as for the order: heard within the last few seconds. */
    bool audible = false;

    bool hasAudioSession = false;

    /** The row's level this refresh. */
    float peak = 0.0f;

    /** Its window's place on the desktop, front to back: 0 is the frontmost window. Larger for a
        row with no window. */
    int stacking = 0;

    bool gone = false;

    /** It makes a sound now, and Record can be given its process. Windows' own sounds are listed
        under process 0, which cannot be recorded. */
    bool canBeChosen() const { return ! gone && hasAudioSession && key.processId != 0 && peak > soundingAbove; }
};

/** Of the rows that make a sound now and are `wanted`: the process that is loudest, the earlier one on
    a tie, and of its windows the frontmost. A window comes before no window. Null when there is none. */
inline const SoundRow* loudestRow(const std::vector<SoundRow>& rows, const std::function<bool(const SoundRow&)>& wanted)
{
    const SoundRow* loudest = nullptr;

    for (const auto& row : rows)
        if (row.canBeChosen() && wanted(row) && (loudest == nullptr || row.peak > loudest->peak))
            loudest = &row;

    const auto* chosen = loudest;

    for (const auto& row : rows)
    {
        if (loudest == nullptr || ! row.canBeChosen() || ! wanted(row) || row.key.processId != loudest->key.processId
            || row.key.ownerPid != loudest->key.ownerPid)
            continue;

        const auto hasWindow = row.key.windowHandle != 0;
        const auto chosenHasWindow = chosen->key.windowHandle != 0;

        if (hasWindow != chosenHasWindow ? hasWindow : row.stacking < chosen->stacking)
            chosen = &row;
    }

    return chosen;
}

/**
 * The pick after one more refresh, while Quarry is choosing for the person.
 *
 * Quarry chooses until somebody has picked by hand (`following`). From then on nothing is changed
 * here, also when that pick's window has closed: whoever chose one window is asked for another, and
 * does not find something else in its place. The caller does not ask during a take: the source of a
 * take does not change.
 *
 * Two questions, kept apart:
 *
 *  - Whether to stay. A pick stays for as long as its application was heard within the hold, so a gap
 *    in the music, or a second application making a sound for a moment, does not move it. After that
 *    it still stays until something else makes a sound, so a paused video played again is recorded
 *    from the same window. What stays is the window. The process recorded from it is whichever makes
 *    its sound: a browser's goes away in a long pause and another one comes, and of two that share
 *    a window one can be silent.
 *  - What to go to. Only what makes a sound at this refresh, and not what was heard a moment ago: a
 *    notification that is over is nothing to record. See loudestRow. An application that plays in
 *    one of several windows (a browser) does not say which, and the frontmost is the likeliest. That
 *    is a guess for a first pick, and never a reason to leave a window that is still open.
 */
inline SourcePick followSound(const SourcePick& current, bool following, const std::vector<SoundRow>& rows)
{
    if (! following)
        return current;

    if (current.isRow())
    {
        const auto isOwn = [&](const SoundRow& row)
        {
            return ! row.gone && (current.isWindow() ? row.key.sameWindow(current.key) : row.key == current.key);
        };

        const SoundRow* own = nullptr;
        auto held = false;

        for (const auto& row : rows)
        {
            held = held || (! row.gone && row.audible && row.key.ownerPid == current.key.ownerPid);

            if (isOwn(row) && (own == nullptr || row.key == current.key))
                own = &row;
        }

        if (own != nullptr && own->key == current.key && own->canBeChosen())
            return current;

        if (const auto* sounding = loudestRow(rows, isOwn))
            return SourcePick::onRow(sounding->key);

        // Not listed, and its application plays on. Without a window it is still that application, and
        // it is again when its window is back. Another window of it is not the one that is hidden.
        if (own == nullptr)
            if (const auto* sounding = loudestRow(rows, [&](const SoundRow& row)
                {
                    return row.key.ownerPid == current.key.ownerPid && ! (current.isWindow() && row.key.windowHandle != 0);
                }))
                return SourcePick::onRow(sounding->key);

        const auto* other = held ? nullptr : loudestRow(rows, [](const SoundRow&) { return true; });

        if (other == nullptr)
        {
            if (own != nullptr)
                return SourcePick::onRow(own->key);

            // A window that is only hidden is still the pick. An application without one is gone.
            return current.isWindow() ? current : SourcePick {};
        }

        return SourcePick::onRow(other->key);
    }

    const auto* first = loudestRow(rows, [](const SoundRow&) { return true; });
    return first != nullptr ? SourcePick::onRow(first->key) : current;
}

/** What is said of a pick that Quarry made: `name` is what the row is called, or empty when no row has
    the pick, and then nothing is said. */
inline juce::String followedNotice(const juce::String& name, bool audible, const juce::String& soundOnlyNote)
{
    if (name.isEmpty())
        return {};

    return "Ready to record " + name + (audible ? ", because it is playing." : ".") + " Pick another to change it." + soundOnlyNote;
}

/** The status line after a refresh. Only the first prompt, an empty line and the last such notice are
    replaced. What became of a take, or anything else that was said, stays. */
inline juce::String followedLine(const juce::String& line, const juce::String& firstPrompt, const juce::String& lastNotice,
                                 const juce::String& notice, bool nothingPicked)
{
    if (line.isNotEmpty() && line != firstPrompt && line != lastNotice)
        return line;

    return notice.isNotEmpty() ? notice : nothingPicked ? firstPrompt : juce::String();
}

/**
 * Where a pick stands against the list.
 *
 *  - `none`: no row was picked.
 *  - `listed`: its row is there.
 *  - `soundMoved`: its window is there, but another process makes its sound now, as when a silent
 *    browser window starts to play. Record would take something else than the row that was picked
 *    said, so the window has to be picked again.
 *  - `notShowing`: its window is not listed. It is hidden or on another desktop, because one that
 *    closed clears the pick (shouldClearPick).
 *  - `stopped`: it was a session without a window, and has ended.
 */
enum class PickState { none, listed, soundMoved, notShowing, stopped };

inline PickState pickState(const SourcePick& pick, const std::vector<Key>& rowKeys, const std::vector<bool>& isGone)
{
    if (! pick.isRow())
        return PickState::none;

    if (resolvePick(pick, rowKeys, isGone) != none)
        return PickState::listed;

    if (! pick.isWindow())
        return PickState::stopped;

    for (size_t i = 0; i < rowKeys.size(); ++i)
        if (! isGone[i] && rowKeys[i].sameWindow(pick.key))
            return PickState::soundMoved;

    return PickState::notShowing;
}

/**
 * What the closed dropdown says when none of its items is selected. A pick that has no row for the
 * moment is still the pick, so the box says what became of it and does not read as if nothing had
 * been picked. Asked at every refresh, so it goes by itself when the window is back.
 */
inline juce::String chooserPrompt(PickState state, const juce::String& rowName = {})
{
    switch (state)
    {
        case PickState::listed:     return rowName;
        case PickState::soundMoved: return "Sound source changed, pick again";
        case PickState::notShowing: return "Your window is not showing";
        case PickState::stopped:    return "No longer playing";
        case PickState::none:       break;
    }

    return "Pick what to record";
}

/** The same in the status line and the detail block, where there is room for a sentence. Empty for
    a pick that is listed, and for none. */
inline juce::String lostPickText(PickState state)
{
    switch (state)
    {
        case PickState::soundMoved: return "The sound source of your window changed. Pick it again.";
        case PickState::notShowing: return "The window you picked is not showing. Record waits for it.";
        case PickState::stopped:    return "The application you picked is no longer playing. Pick another.";
        case PickState::none:
        case PickState::listed:     break;
    }

    return {};
}

/**
 * What a dropdown item stands for. The dropdown's items are a copy of the list at the moment its
 * menu was built, and the id it hands back refers to that copy: `items` is that copy, id N at
 * index N - 1. Mapped through the current list instead, a refresh that re-ranked or dropped rows
 * while the menu was open would point the id at a different window.
 */
inline std::optional<SourcePick> pickForItem(const std::vector<SourcePick>& items, int itemId)
{
    if (itemId < 1 || (size_t) itemId > items.size())
        return std::nullopt;

    return items[(size_t) itemId - 1];
}

/**
 * A pick still means what it meant when it was offered. A window the list shows must still be a
 * row with the whole key: the process recording into a window can change under it (a tab starts
 * playing), and the item then no longer says what Record would take. Windows is asked in every case
 * that is left, through `windowOpen`: the list is a little behind, so a row in it may be of a window
 * that has closed, and one it does not show may only be hidden or on another desktop. A
 * windowless session must still be a row.
 */
inline bool pickStillThere(const SourcePick& pick, const std::vector<Key>& rowKeys, const std::vector<bool>& isGone,
                           const std::function<bool(const Key&)>& windowOpen)
{
    if (! pick.isRow())
        return true;

    if (pick.isWindow())
    {
        bool listed = false, same = false;

        for (size_t i = 0; i < rowKeys.size(); ++i)
        {
            const auto& row = rowKeys[i];

            if (isGone[i] || ! row.sameWindow(pick.key))
                continue;

            listed = true;
            same = same || row == pick.key;
        }

        return (same || ! listed) && windowOpen && windowOpen(pick.key);
    }

    return resolvePick(pick, rowKeys, isGone) != none;
}

/**
 * What a dropdown menu's result came to.
 *
 *  - `dismissed`: nothing was chosen, or the id was not one of the items.
 *  - `picked`: the item's pick, to become the pick as it was when the menu was built.
 *  - `closed`: the item named a row that is no longer there; the current pick is unchanged.
 */
struct MenuChoice
{
    enum class Kind { dismissed, picked, closed };

    Kind kind = Kind::dismissed;
    SourcePick pick;
};

/**
 * The result of the dropdown's menu, resolved from the items the menu was built with (`snapshot`,
 * id N at index N - 1) and never from the combo's selected id or the current list: both can have
 * been rewritten by a refresh between the menu closing and this running. `stillThere` is the
 * caller's live check for a row pick (the window still exists under its owner, or the session is
 * still listed); a pick that fails it is `closed` and changes nothing.
 */
inline MenuChoice resolveMenuChoice(const std::vector<SourcePick>& snapshot, int resultId,
                                    const std::function<bool(const SourcePick&)>& stillThere)
{
    const auto picked = pickForItem(snapshot, resultId);

    if (! picked.has_value())
        return {};

    if (picked->isRow() && stillThere && ! stillThere(*picked))
        return {MenuChoice::Kind::closed, {}};

    return {MenuChoice::Kind::picked, *picked};
}

} // namespace SourceOrder

#endif // SourceOrder_h
