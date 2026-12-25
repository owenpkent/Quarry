//
// The Sample page's window list holds still while it is being scrolled.
//
// It is re-enumerated four times a second, and it used to be re-sorted from scratch each time:
// by live peak, and inside an application in z-order. So two applications playing swapped rows
// on every refresh, a pause between notes moved an application out of the audible block and back,
// and clicking another window reordered its application's rows, all under the pointer. These
// cases state the order SourceOrder.h promises instead.
//

#ifndef QUARRY_SOURCE_ORDER_TEST_H
#define QUARRY_SOURCE_ORDER_TEST_H

#include <algorithm>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "Components/Views/SourceOrder.h"
#include "Components/Views/PickChooser.h"
#include "Sampler/SourceIdentity.h"

namespace source_order_test_utils
{
static int failures = 0;

using SourceOrder::Entry;
using SourceOrder::Key;

/** A row as the list shows it: (process recorded, window). Rows here are their own owner unless
    `owned` says otherwise, so the pair is enough to tell them apart. */
using Shown = std::pair<juce::uint32, juce::uint64>;

static Entry row(juce::uint32 pid, juce::uint64 window, const char* name, bool audible = false, bool session = false)
{
    return {pid, window, audible, session, pid, name};
}

/** A row reported under `pid` whose window is owned by `ownerPid`. */
static Entry owned(juce::uint32 pid, juce::uint64 window, const char* name, juce::uint32 ownerPid,
                   const char* ownerName, bool audible = false, bool session = false)
{
    return {pid, window, audible, session, ownerPid, ownerName};
}

static std::vector<Shown> ordered(const std::vector<Entry>& rows, const std::vector<Key>& previous)
{
    std::vector<Shown> out;

    for (const auto index : SourceOrder::order(rows, previous))
        out.emplace_back(rows[index].processId, rows[index].windowHandle);

    return out;
}

/** What the page hands the next refresh as `previous`. */
static std::vector<Key> keys(const std::vector<Shown>& shown)
{
    std::vector<Key> out;

    for (const auto& s : shown)
        out.push_back(SourceOrder::key(s.first, s.second, s.first));

    return out;
}

/** A row that is its own owner and process. */
static Key K(juce::uint32 pid, juce::uint64 window)
{
    return SourceOrder::key(pid, window, pid);
}

/** One row as the page finds it on a refresh, before it is ranked. */
struct Found
{
    juce::uint32 pid;
    juce::uint64 window;
    const char* name;
    juce::uint32 ownerPid;
    const char* ownerName;
    bool loud;
    bool session;
};

/** What the page does on a refresh: the application's sound memory is updated from the loudest of
    its rows, the rows are ranked with it, and the result is returned as keys in list order. */
static std::vector<Key> refresh(std::map<juce::uint32, SourceOrder::Hearing>& hearing,
                                const std::vector<Found>& found, const std::vector<Key>& previous,
                                juce::uint32 nowMs)
{
    constexpr juce::uint32 hold = 3000;

    std::vector<std::pair<juce::uint32, bool>> loudness;

    for (const auto& f : found)
        loudness.emplace_back(f.ownerPid, f.loud);

    SourceOrder::hearApplications(hearing, loudness, nowMs);

    std::vector<Entry> rows;

    for (const auto& f : found)
        rows.push_back({f.pid, f.window, SourceOrder::audible(hearing[f.ownerPid], nowMs, hold), f.session,
                        f.ownerPid, f.ownerName});

    std::vector<Key> out;

    for (const auto index : SourceOrder::order(rows, previous))
        out.push_back(SourceOrder::keyOf(rows[index]));

    return out;
}

/** The owners of a list of keys, each once, in order. */
static std::vector<juce::uint32> owners(const std::vector<Key>& list)
{
    std::vector<juce::uint32> out;

    for (const auto& k : list)
        if (std::find(out.begin(), out.end(), k.ownerPid) == out.end())
            out.push_back(k.ownerPid);

    return out;
}

static void check(bool condition, const std::string& what)
{
    if (! condition)
    {
        std::cout << "  FAILED: " << what << std::endl;
        ++failures;
    }
}

static void expect(const std::vector<Shown>& got, const std::vector<Shown>& wanted, const std::string& what)
{
    if (got == wanted)
        return;

    std::cout << "  FAILED: " << what << " (got";

    for (const auto& id : got)
        std::cout << " " << id.first << "/" << id.second;

    std::cout << ")" << std::endl;
    ++failures;
}
} // namespace source_order_test_utils

inline bool source_order_test()
{
    using namespace source_order_test_utils;

    // First refresh, nothing to remember: audible, then sessions, then by name, case ignored.
    {
        const std::vector<Entry> rows {
            row(1, 10, "zed"),
            row(2, 20, "Alpha"),
            row(3, 30, "player", false, true),
            row(4, 40, "radio", true, true),
        };

        expect(ordered(rows, {}), {{4, 40}, {3, 30}, {2, 20}, {1, 10}},
               "first refresh ranks audible, then session, then name");
    }

    // Two applications playing do not trade places with their levels: the order never sees one.
    {
        const std::vector<Entry> rows {
            row(5, 50, "beta", true, true),
            row(6, 60, "alpha", true, true),
        };

        const auto first = ordered(rows, {});
        expect(first, {{6, 60}, {5, 50}}, "two audible applications rank by name");
        expect(ordered(rows, keys(first)), first, "and stay put on the next refresh");
    }

    // An audible application whose session drops for a refresh does not fall below another
    // audible one: a session only ranks among the silent.
    {
        const std::vector<Entry> withSession    { row(1, 10, "browser", true, true), row(2, 20, "player", true, true) };
        const std::vector<Entry> sessionDropped { row(1, 10, "browser", true, false), row(2, 20, "player", true, true) };

        const auto before = ordered(withSession, {});
        expect(before, {{1, 10}, {2, 20}}, "two audible applications by name");
        expect(ordered(sessionDropped, keys(before)), before, "losing a session while audible moves nothing");
    }

    // Windows of one application keep their places when the z-order they arrive in changes, as it
    // does every time a different one of them is clicked.
    {
        const std::vector<Shown> before {{7, 71}, {7, 72}, {7, 73}};

        const std::vector<Entry> raisedLast {
            row(7, 73, "browser"),
            row(7, 71, "browser"),
            row(7, 72, "browser"),
        };

        expect(ordered(raisedLast, keys(before)), before, "a window raised to the top keeps its row");

        // A new window goes after its siblings, not wherever the z-order put it.
        auto withNew = raisedLast;
        withNew.insert(withNew.begin(), row(7, 74, "browser"));

        expect(ordered(withNew, keys(before)), {{7, 71}, {7, 72}, {7, 73}, {7, 74}},
               "a new window joins the end of its application");
    }

    // An application's rows stay adjacent even when they arrive split, as session rows and
    // desktop-window rows do.
    {
        const std::vector<Entry> rows {
            row(8, 81, "mixer", false, true),
            row(9, 91, "editor"),
            row(8, 82, "mixer"),
        };

        expect(ordered(rows, {}), {{8, 81}, {8, 82}, {9, 91}}, "an application's windows are adjacent");
    }

    // Two processes with the same name cannot swap on a refresh: the pid settles the tie.
    {
        const std::vector<Entry> oneWay   { row(11, 110, "notepad"), row(10, 100, "notepad") };
        const std::vector<Entry> otherWay { row(10, 100, "notepad"), row(11, 110, "notepad") };

        expect(ordered(oneWay, {}), ordered(otherWay, {}), "same-named processes order by pid");
    }

    // Sound is remembered per application. A browser (owner 100) has its window reported by a
    // helper (150) while a tab plays; a player (300) plays too. When the helper's session drops for
    // a refresh the window is still listed, as the browser's own silent row, and nothing the
    // browser's hearing held may be lost: the browser stays above the player, which is louder in
    // name only and ranks after it. Run with a helper of another name too: the owner's name ranks.
    for (const auto* helperName : { "audiohelper", "browser" })
    {
        std::map<juce::uint32, SourceOrder::Hearing> hearing;

        const auto withHelper = std::vector<Found> {
            {150, 1, helperName, 100, "Browser", true, true},
            {300, 4, "player", 300, "Player", true, true},
        };

        const auto helperDropped = std::vector<Found> {
            {100, 1, "browser", 100, "Browser", false, false},
            {300, 4, "player", 300, "Player", true, true},
        };

        const std::vector<juce::uint32> expected { 100, 300 };

        auto list = refresh(hearing, withHelper, {}, 1000);
        check(owners(list) == expected, "browser then player to begin with");

        list = refresh(hearing, helperDropped, list, 1256);
        check(owners(list) == expected, "the helper's row disappearing for a refresh keeps the owner order");

        list = refresh(hearing, helperDropped, list, 1512);
        check(owners(list) == expected, "and for the next one");

        list = refresh(hearing, withHelper, list, 1768);
        check(owners(list) == expected, "the helper's row returning keeps it");
    }

    // The hold is the application's and it runs out: three seconds after the first silent refresh
    // the quiet browser ranks after the player that is still playing.
    {
        std::map<juce::uint32, SourceOrder::Hearing> hearing;

        const auto playing = std::vector<Found> {
            {100, 1, "browser", 100, "Browser", true, true},
            {300, 4, "player", 300, "Player", true, true},
        };

        const auto browserQuiet = std::vector<Found> {
            {100, 1, "browser", 100, "Browser", false, true},
            {300, 4, "player", 300, "Player", true, true},
        };

        auto list = refresh(hearing, playing, {}, 1000);
        list = refresh(hearing, browserQuiet, list, 1256);
        check(owners(list) == std::vector<juce::uint32>({100, 300}), "held just after the sound stops");

        list = refresh(hearing, browserQuiet, list, 1256 + 2999);
        check(owners(list) == std::vector<juce::uint32>({100, 300}), "held just inside three seconds");

        list = refresh(hearing, browserQuiet, list, 1256 + 3000);
        check(owners(list) == std::vector<juce::uint32>({300, 100}), "ranked after the player once the hold has passed");
    }

    // An application with no row left is forgotten, and comes back unheard.
    {
        std::map<juce::uint32, SourceOrder::Hearing> hearing;
        const auto loud = std::vector<Found> { {100, 1, "browser", 100, "Browser", true, true} };
        const auto other = std::vector<Found> { {300, 4, "player", 300, "Player", false, false} };

        refresh(hearing, loud, {}, 1000);
        check(hearing.count(100) == 1, "an application with rows is remembered");

        refresh(hearing, other, {}, 1256);
        check(hearing.count(100) == 0 && hearing.count(300) == 1, "one with no row left is dropped");

        refresh(hearing, std::vector<Found> { {100, 1, "browser", 100, "Browser", false, false} }, {}, 1512);
        check(! SourceOrder::audible(hearing[100], 1512, 3000), "and comes back unheard");
    }

    // A window keeps its place in its application when the process recorded for it changes: a
    // silent window (owner, window, owner) whose tab starts to play is now (owner, window, helper).
    {
        const std::vector<Key> before { SourceOrder::key(100, 0xA, 100), SourceOrder::key(100, 0xB, 100),
                                        SourceOrder::key(100, 0xC, 100) };

        const std::vector<Entry> now {
            owned(100, 0xB, "browser", 100, "Browser"),
            owned(150, 0xA, "audiohelper", 100, "Browser", true, true),
            owned(100, 0xC, "browser", 100, "Browser"),
        };

        std::vector<Key> got;

        for (const auto index : SourceOrder::order(now, before))
            got.push_back(SourceOrder::keyOf(now[index]));

        check(got == std::vector<Key>({SourceOrder::key(100, 0xA, 150), SourceOrder::key(100, 0xB, 100),
                                       SourceOrder::key(100, 0xC, 100)}),
              "a window keeps its position when its recorded process changes");

        // A window with no previous position at all goes to the end, in the order found.
        const std::vector<Entry> withNew {
            owned(100, 0xD, "browser", 100, "Browser"),
            owned(150, 0xA, "audiohelper", 100, "Browser", true, true),
            owned(100, 0xB, "browser", 100, "Browser"),
            owned(100, 0xE, "browser", 100, "Browser"),
        };

        std::vector<juce::uint64> windows;

        for (const auto index : SourceOrder::order(withNew, before))
            windows.push_back(withNew[index].windowHandle);

        check(windows == std::vector<juce::uint64>({0xA, 0xB, 0xD, 0xE}),
              "windows never seen go after the rest, in the order found");

        // Two rows of one window, one of them unchanged: the changed one cannot take its place.
        const std::vector<Key> twoPlaces { SourceOrder::key(100, 0xA, 100), SourceOrder::key(100, 0xB, 100) };

        const std::vector<Entry> split {
            owned(100, 0xB, "browser", 100, "Browser"),
            owned(150, 0xB, "audiohelper", 100, "Browser", true, true),
            owned(100, 0xA, "browser", 100, "Browser"),
        };

        std::vector<Key> splitGot;

        for (const auto index : SourceOrder::order(split, twoPlaces))
            splitGot.push_back(SourceOrder::keyOf(split[index]));

        check(splitGot == std::vector<Key>({SourceOrder::key(100, 0xA, 100), SourceOrder::key(100, 0xB, 100),
                                            SourceOrder::key(100, 0xB, 150)}),
              "an exact match keeps its place and the changed row follows its window");
    }

    // The rank follows the owner's name, not the child's: a browser whose audio process is called
    // "audiohelper" still ranks as "browser", ahead of "player" and not after it.
    {
        const std::vector<Entry> rows {
            owned(300, 4, "player", 300, "player", true, true),
            owned(150, 1, "audiohelper", 100, "browser", true, true),
        };

        expect(ordered(rows, {}), {{150, 1}, {300, 4}}, "rank follows the owner's name, not the audio child's");
    }

    // Held, which is the pointer on the list: the visible rows are slots, and a position names one
    // window whatever the refresh finds. Each case checks the key at the position a click lands on.
    {
        const Key browserA = K(1, 10), editor = K(2, 20), player = K(3, 30);
        const std::vector<Key> slots { browserA, editor, player };

        // A new window of an application above the editor opens.
        const std::vector<Key> withSibling { browserA, K(1, 11), editor, player };
        const auto sib = SourceOrder::shown(withSibling, {true, true, true, true}, slots, true);

        check(sib.size() == 3, "held: the new sibling is absent");
        check(sib.size() == 3 && withSibling[sib[1]] == editor, "held: the editor keeps its index with a sibling opened");
        check(sib.size() == 3 && withSibling[sib[2]] == player, "held: the player keeps its index with a sibling opened");

        const auto released = SourceOrder::shown(withSibling, {true, true, true, true}, slots, false);
        check(released.size() == 4 && withSibling[released[1]] == K(1, 11),
              "released: the sibling appears, grouped with its application");

        // The same, through order(): after release the new window sits with its siblings.
        const std::vector<Entry> rows {
            row(2, 20, "editor"), row(1, 11, "browser"), row(3, 30, "player", false, true), row(1, 10, "browser"),
        };

        expect(ordered(rows, {browserA, editor, player}), {{3, 30}, {1, 10}, {1, 11}, {2, 20}},
               "released: the re-ranked list has the new window beside its siblings");
    }

    // A windowless session (keyed by pid) above the editor and player opens its first window, so
    // its key changes from pid to window. The old slot is gone; nothing else moves.
    {
        const Key session = SourceOrder::windowlessKey(9), editor = K(2, 20), player = K(3, 30);
        const std::vector<Key> slots { session, editor, player };
        const std::vector<Key> now { K(9, 90), editor, player };

        const auto s = SourceOrder::shown(now, {true, true, true}, slots, true);

        check(s.size() == 3 && s[0] == SourceOrder::gone, "held: a session's old key resolves to gone");
        check(s.size() == 3 && now[s[1]] == editor, "held: the editor keeps its index");
        check(s.size() == 3 && now[s[2]] == player, "held: the player keeps its index");
    }

    // A filter showing only the editor and player; a third row's title starts to match.
    {
        const Key editor = K(2, 20), player = K(3, 30), other = K(4, 40);
        const std::vector<Key> slots { editor, player };
        const std::vector<Key> now { other, editor, player };

        const auto s = SourceOrder::shown(now, {true, true, true}, slots, true);

        check(s.size() == 2 && now[s[0]] == editor && now[s[1]] == player,
              "held: a row that starts matching the filter does not appear");

        const auto filtered = SourceOrder::shown(now, {false, true, true}, slots, false);
        check(filtered.size() == 2 && now[filtered[0]] == editor, "not held, the filter decides");
    }

    // Two sessions for one window arrive as duplicate rows: each slot resolves once, to the first.
    {
        const Key a = K(1, 10), b = K(2, 20);
        const std::vector<Key> slots { a, b };
        const std::vector<Key> now { a, a, b };

        const auto s = SourceOrder::shown(now, {true, true, true}, slots, true);

        check(s.size() == 2 && s[0] == 0 && s[1] == 2, "held: duplicate rows resolve each slot once");
    }

    // A closed window leaves a gone slot and nothing else changes position.
    {
        const Key a = K(1, 10), b = K(2, 20), c = K(3, 30);
        const std::vector<Key> slots { a, b, c };
        const std::vector<Key> now { a, c };

        const auto s = SourceOrder::shown(now, {true, true}, slots, true);

        check(s.size() == 3 && s[0] == 0 && s[1] == SourceOrder::gone && s[2] == 1,
              "held: a closed window leaves a gone slot, the rest keep their places");
    }

    // The audible hold is timed from the first silent refresh, so a pause just under the hold
    // never drops the row, at any refresh phase.
    {
        constexpr juce::uint32 hold = 3000;
        constexpr juce::uint32 step = 256;

        // Loud at 0, silent from 200 to 3100, loud again: the reviewer's sequence. The refreshes
        // land wherever they land; each one is a sample.
        SourceOrder::Hearing hearing;
        auto dropped = false;

        for (juce::uint32 t = 1000; t <= 1000 + 4000; t += step)
        {
            const auto loud = t < 1200 || t >= 4100;
            hearing = SourceOrder::hear(hearing, loud, t);
            dropped |= ! SourceOrder::audible(hearing, t, hold);
        }

        check(! dropped, "a 2.9 s pause never stops counting as audible");

        // And a real stop does: three seconds after the first silent refresh, not sooner.
        SourceOrder::Hearing stopped;
        stopped = SourceOrder::hear(stopped, true, 5000);
        stopped = SourceOrder::hear(stopped, false, 5256);

        check(SourceOrder::audible(stopped, 5256 + hold - 1, hold), "still audible just inside the hold");
        check(! SourceOrder::audible(stopped, 5256 + hold, hold), "not audible once the hold has passed");
        check(! SourceOrder::audible({}, 5000, hold), "never heard is never audible");
    }

    // The chosen row is what Record uses: a pick resolves by key (owner, window, process).
    {
        using SourceOrder::SourcePick;

        const std::vector<Key> keysNow { SourceOrder::key(100, 0xA, 100), SourceOrder::key(100, 0xB, 100),
                                         SourceOrder::windowlessKey(77) };
        const std::vector<bool> none3(3, false);

        const auto windowA = SourcePick::onRow(SourceOrder::key(100, 0xA, 100));
        const auto windowB = SourcePick::onRow(SourceOrder::key(100, 0xB, 100));
        const auto session = SourcePick::onRow(SourceOrder::windowlessKey(77));

        check(SourceOrder::resolvePick(windowB, keysNow, none3) == 1, "a window pick resolves to its window");
        check(SourceOrder::resolvePick(windowA, keysNow, none3) == 0, "and A to A, not to the first of its application");

        // Window A closed; B of the same application is still there.
        const std::vector<Key> closed { SourceOrder::key(100, 0xB, 100), SourceOrder::windowlessKey(77) };
        check(SourceOrder::resolvePick(windowA, closed, {false, false}) == SourceOrder::none,
              "a closed window does not resolve to its sibling");

        check(SourceOrder::resolvePick(windowA, keysNow, {true, false, false}) == SourceOrder::none,
              "a gone placeholder never resolves");

        // The handle comes back owned by another application: Windows reuses handles.
        const std::vector<Key> reused { SourceOrder::key(400, 0xA, 400), SourceOrder::key(100, 0xB, 100) };
        check(SourceOrder::resolvePick(windowA, reused, {false, false}) == SourceOrder::none,
              "a reused window handle under another owner is not selected");

        check(SourceOrder::resolvePick(windowA, keysNow, none3) == 0, "the same window back under its owner resolves");

        // A tab starts to play under audio child 150: the key is unchanged (the recorded process is unchanged), so
        // the pick follows.
        check(SourceOrder::resolvePick(windowA, keysNow, none3) == 0, "a window pick survives a new audio pid");

        // A session pick is the windowless row with its pid, and not a window row of that pid.
        check(SourceOrder::resolvePick(session, keysNow, none3) == 2, "a windowless pick resolves");
        check(SourceOrder::windowlessKey(77) == SourceOrder::key(77, 0, 77), "a windowless session's key is (pid, 0, pid)");
        check(SourceOrder::resolvePick(SourcePick::onRow(SourceOrder::windowlessKey(100)), keysNow, none3)
                  == SourceOrder::none,
              "a session pick does not match a window row of the same pid");

        // The session row gains a window: it is a window row now and the session pick lets go.
        check(SourceOrder::resolvePick(session, {SourceOrder::key(77, 0x77, 77)}, {false}) == SourceOrder::none,
              "a session pick does not follow the session to a window");

        // A different program on the window is not the row that was picked.
        const std::vector<Key> otherProcess { SourceOrder::key(100, 0xA, 150) };
        check(SourceOrder::resolvePick(windowA, otherProcess, {false}) == SourceOrder::none,
              "another process on the same window is another row");

        check(SourceOrder::resolvePick(SourcePick{}, keysNow, none3) == SourceOrder::none,
              "nothing picked resolves to nothing");
        check(SourceOrder::resolvePick(SourcePick::everythingPick(), keysNow, none3) == SourceOrder::none,
              "everything is not a row");

        check(windowA.isWindow() && ! windowA.isSession(), "a row with a window is a window pick");
        check(session.isSession() && ! session.isWindow(), "a row without one is a session pick");
        check(windowA != windowB && windowA != SourcePick::onRow(SourceOrder::key(400, 0xA, 400)),
              "picks differ by window and by owner");
        check(windowA != SourcePick::onRow(SourceOrder::key(100, 0xA, 150)), "picks differ by recorded process");

        // What to do when a window pick resolves to no row, given what Windows says.
        check(SourceOrder::shouldClearPick(windowA, false, false, 0, false), "destroyed window: clear");
        check(SourceOrder::shouldClearPick(windowA, false, true, 400, false), "handle now owned by another process: clear");
        check(! SourceOrder::shouldClearPick(windowA, false, true, 100, false), "hidden but alive under its owner: keep");
        check(! SourceOrder::shouldClearPick(windowA, true, false, 0, false), "a row is present: keep");
        check(! SourceOrder::shouldClearPick(session, false, false, 0, false), "a session pick is not decided by a window");
        check(! SourceOrder::shouldClearPick(SourcePick::everythingPick(), false, false, 0, false), "everything is never cleared");

        // The identity lookup's rule, which is the one the recorder and the screenshot use.
        check(quarry::sampler::isSamePickedWindow(true, 100, 100), "owned by the expected process: the window");
        check(! quarry::sampler::isSamePickedWindow(false, 0, 100), "destroyed: not the window");
        check(! quarry::sampler::isSamePickedWindow(true, 400, 100), "another owner: not the window");
        check(! quarry::sampler::isSamePickedWindow(true, 0, 0), "no owner expected is never a match");
    }

    // The dropdown reads its id through the items it was built with, not the list as it is now.
    {
        using SourceOrder::SourcePick;

        // Built from this list: everything, browser A, browser B, editor.
        const std::vector<SourcePick> items {
            SourcePick::everythingPick(), SourcePick::onRow(SourceOrder::key(100, 0xA, 100)),
            SourcePick::onRow(SourceOrder::key(100, 0xB, 100)), SourcePick::onRow(SourceOrder::key(200, 0xE, 200)),
        };

        // While the menu is open the list re-ranks (the editor now first) and browser A closes. Id 4
        // is still the editor, and id 2 is still A, which the caller then finds has no row.
        const auto editor = SourceOrder::pickForItem(items, 4);
        check(editor.has_value() && *editor == SourcePick::onRow(SourceOrder::key(200, 0xE, 200)),
              "an id stays on its window after the list re-ranks");

        const std::vector<Key> afterRerank { SourceOrder::key(200, 0xE, 200), SourceOrder::key(100, 0xB, 100) };

        const auto a = SourceOrder::pickForItem(items, 2);
        check(a.has_value() && SourceOrder::resolvePick(*a, afterRerank, {false, false}) == SourceOrder::none,
              "an id for a row that was removed finds no row, not the one now in its place");

        const auto first = SourceOrder::pickForItem(items, 1);
        check(first.has_value() && first->kind == SourcePick::Kind::everything, "id 1 is everything");
        check(! SourceOrder::pickForItem(items, 0).has_value() && ! SourceOrder::pickForItem(items, 5).has_value(),
              "an id outside the items is nothing");
    }

    // The dropdown's result is resolved from the menu's own copy, after the live list has changed
    // in the gap between the menu closing and the result being read.
    {
        using SourceOrder::MenuChoice;
        using SourceOrder::SourcePick;

        const SourcePick browser = SourcePick::onRow(SourceOrder::key(100, 0xA, 100));
        const SourcePick player = SourcePick::onRow(SourceOrder::key(300, 0xC, 300));
        const SourcePick editor = SourcePick::onRow(SourceOrder::key(200, 0xE, 200));

        // Built from: everything, browser, player, editor. The current pick is the browser.
        const std::vector<SourcePick> snapshot { SourcePick::everythingPick(), browser, player, editor };

        // The live list is now re-ranked (player first, editor second) and the browser dropped out.
        const std::vector<Key> live { SourceOrder::key(300, 0xC, 300), SourceOrder::key(200, 0xE, 200) };
        const auto isLive = [&](const SourcePick& p) {
            return SourceOrder::resolvePick(p, live, {false, false}) != SourceOrder::none;
        };

        const auto chose = SourceOrder::resolveMenuChoice(snapshot, 4, isLive);
        check(chose.kind == MenuChoice::Kind::picked && chose.pick == editor,
              "item 4 is the editor it was when the menu was built, not the row now in its place");

        const auto closed = SourceOrder::resolveMenuChoice(snapshot, 2, isLive);
        check(closed.kind == MenuChoice::Kind::closed, "an item whose row is gone is closed, not another row");

        const auto everything = SourceOrder::resolveMenuChoice(snapshot, 1, isLive);
        check(everything.kind == MenuChoice::Kind::picked && everything.pick.kind == SourcePick::Kind::everything,
              "everything needs no row");

        check(SourceOrder::resolveMenuChoice(snapshot, 0, isLive).kind == MenuChoice::Kind::dismissed,
              "id 0 is a dismissed menu");
        check(SourceOrder::resolveMenuChoice(snapshot, 9, isLive).kind == MenuChoice::Kind::dismissed,
              "an id outside the snapshot is dismissed");
        check(SourceOrder::resolveMenuChoice({}, 1, isLive).kind == MenuChoice::Kind::dismissed,
              "the placeholder item of an empty menu chooses nothing");

        // The live check can also be Windows' answer about a window the list no longer shows.
        const auto hiddenButThere = SourceOrder::resolveMenuChoice(snapshot, 2, [](const SourcePick&) { return true; });
        check(hiddenButThere.kind == MenuChoice::Kind::picked && hiddenButThere.pick == browser,
              "a window that exists but is not listed is still picked");
    }

    // The page's own live check (pickStillThere). The browser item was offered as window A of
    // owner 100 recorded from 100; a tab then starts playing and the row becomes (100, A, 150).
    {
        using SourceOrder::MenuChoice;
        using SourceOrder::SourcePick;

        const SourcePick offered = SourcePick::onRow(SourceOrder::key(100, 0xA, 100));
        const auto windowsSaysThere = [](const Key&) { return true; };

        const std::vector<Key> handedOff { SourceOrder::key(100, 0xA, 150), SourceOrder::key(200, 0xE, 200) };
        check(! SourceOrder::pickStillThere(offered, handedOff, {false, false}, windowsSaysThere),
              "a listed window now recorded from another process is not the item that was offered");

        const auto choice = SourceOrder::resolveMenuChoice({SourcePick::everythingPick(), offered}, 2,
                                                           [&](const SourcePick& p) {
                                                               return SourceOrder::pickStillThere(p, handedOff, {false, false},
                                                                                                  windowsSaysThere);
                                                           });
        check(choice.kind == MenuChoice::Kind::closed, "so choosing it is refused and the pick is kept");

        const std::vector<Key> same { SourceOrder::key(100, 0xA, 100) };
        check(SourceOrder::pickStillThere(offered, same, {false}, windowsSaysThere), "the same row is still there");

        const std::vector<Key> unlisted { SourceOrder::key(200, 0xE, 200) };
        check(SourceOrder::pickStillThere(offered, unlisted, {false}, windowsSaysThere),
              "a window the list does not show is Windows' answer: hidden is still there");
        check(! SourceOrder::pickStillThere(offered, unlisted, {false}, [](const Key&) { return false; }),
              "and a window Windows does not have is not");

        check(! SourceOrder::pickStillThere(offered, handedOff, {true, false}, [](const Key&) { return false; }),
              "a gone row is not a listed one");

        const SourcePick session = SourcePick::onRow(SourceOrder::windowlessKey(77));
        check(! SourceOrder::pickStillThere(session, same, {false}, windowsSaysThere),
              "a windowless session must still be a row");

        // The list is a little behind: a row it still has can be of a window that just closed.
        const auto windowsSaysGone = [](const Key&) { return false; };
        check(! SourceOrder::pickStillThere(offered, same, {false}, windowsSaysGone),
              "a window still listed with the same key, and closed, is not still there");
        check(SourceOrder::resolveMenuChoice({SourcePick::everythingPick(), offered}, 2,
                                             [&](const SourcePick& p) {
                                                 return SourceOrder::pickStillThere(p, same, {false}, windowsSaysGone);
                                             })
                      .kind == MenuChoice::Kind::closed,
              "and choosing it is refused, which leaves the pick as it was");
        check(SourceOrder::pickStillThere(SourcePick::everythingPick(), {}, {}, nullptr), "everything is always there");
    }

    // The dropdown's arrow keys open the menu and never move the selection on their own.
    {
        struct Probe : PickChooser
        {
            using PickChooser::PickChooser;
            int opened = 0;
            void showPopup() override { ++opened; }
        };

        Probe box("probe");
        box.addItem("Everything", 1);
        box.addItem("Helper", 2);
        box.addItem("Editor", 3);
        box.setSelectedId(1, juce::dontSendNotification);

        int changes = 0;
        box.onChange = [&changes] { ++changes; };

        for (const int code : {juce::KeyPress::downKey, juce::KeyPress::upKey, juce::KeyPress::rightKey,
                               juce::KeyPress::leftKey, juce::KeyPress::downKey})
            check(box.keyPressed(juce::KeyPress(code)), "an arrow key is taken by the dropdown");

        check(box.getSelectedId() == 1 && changes == 0, "arrow keys leave the shown item as it was");
        check(box.opened == 5, "each arrow opens the menu, where the choice is checked");
    }

    // Hidden, cloaked, destroyed, taken over: what is kept, what clears, what may be captured.
    {
        using quarry::sampler::PickedWindow;
        using quarry::sampler::WindowState;
        using quarry::sampler::judgePickedWindow;

        const auto pick = SourceOrder::SourcePick::onRow(SourceOrder::key(100, 0xA, 100));

        const auto judge = [](bool exists, juce::uint32 owner, bool visible, bool cloaked) {
            WindowState state;
            state.exists = exists;
            state.ownerPid = owner;
            state.visible = visible;
            state.cloaked = cloaked;
            return judgePickedWindow(state, 100, false);
        };

        check(judge(true, 100, true, false) == PickedWindow::usable, "showing under its owner: capturable");
        check(judge(true, 100, false, false) == PickedWindow::notShowing, "hidden: kept, not capturable");
        check(judge(true, 100, true, true) == PickedWindow::notShowing, "cloaked though visible: kept, not capturable");
        check(judge(true, 100, false, true) == PickedWindow::notShowing, "hidden and cloaked: kept, not capturable");
        check(judge(false, 0, false, false) == PickedWindow::gone, "destroyed: over");
        check(judge(true, 400, true, false) == PickedWindow::gone, "a new owner: over, however visible");
        check(judge(true, 0, true, false) == PickedWindow::gone, "no owner: over");

        // The pick clears exactly when the window is gone, and a hidden or cloaked one never clears.
        for (const auto exists : {false, true})
            for (const auto owner : {0u, 100u, 400u})
                for (const auto visible : {false, true})
                    for (const auto cloaked : {false, true})
                    {
                        const auto gone = judge(exists, owner, visible, cloaked) == PickedWindow::gone;
                        check(SourceOrder::shouldClearPick(pick, false, exists, owner, false) == gone,
                              "the pick clears when, and only when, the window is gone");
                    }

        check(! SourceOrder::shouldClearPick(pick, false, true, 100, false), "hidden or cloaked under its owner: kept");
    }

    // The handle went to another window of the same process, title and all. Only the tag can tell.
    {
        using namespace quarry::sampler;
        const auto pick = SourceOrder::SourcePick::onRow(SourceOrder::key(100, 0xA, 100));

        WindowState state;
        state.exists = true;
        state.ownerPid = 100;
        state.visible = true;

        check(judgePickedWindow(state, 100, true) == PickedWindow::gone, "same handle and owner, no tag: not the window");
        check(SourceOrder::shouldClearPick(pick, true, true, 100, true), "and the pick clears, though a row matches it");
        check(! SourceOrder::shouldClearPick(pick, true, true, 100, false), "a pick whose tag is there is kept");
        check(! SourceOrder::shouldClearPick(SourceOrder::SourcePick::everythingPick(), false, false, 0, true),
              "everything has no window to lose");
    }

    // The window closes while the menu is open, and another of the same process gets its handle. Only
    // the mark is different, and it was given when the item was made.
    {
        using SourceOrder::MenuChoice;
        using SourceOrder::PickState;
        using SourceOrder::SourcePick;

        const auto was = SourceOrder::key(100, 0xA, 100, 7), is = SourceOrder::key(100, 0xA, 100, 8);
        const auto offered = SourcePick::onRow(was);
        const auto openNow = [&](const Key& asked) { return asked == is; };

        // Before the list has noticed, after it, and with the new one's sound coming from elsewhere.
        for (const auto& listed : { was, is, SourceOrder::key(100, 0xA, 150, 8) })
        {
            const auto choice = SourceOrder::resolveMenuChoice({ offered }, 1, [&](const SourcePick& p) {
                return SourceOrder::pickStillThere(p, { listed }, {false}, openNow);
            });
            check(choice.kind == MenuChoice::Kind::closed, "the item is not taken for the window that has the handle now");
        }

        check(was != is && ! was.sameWindow(is) && offered != SourcePick::onRow(is), "they are two windows");
        check(SourceOrder::pickState(offered, { is }, {false}) != PickState::listed
                  && SourceOrder::pickState(offered, { SourceOrder::key(100, 0xA, 150, 8) }, {false}) != PickState::soundMoved,
              "and the pick is not found in the other's row");
        check(SourceOrder::shown({ is }, {true}, { was }, true) == std::vector<size_t> { SourceOrder::gone },
              "a held slot shows the one that closed as closed");
        check(! SourceOrder::sharesWindow({ was, SourceOrder::key(100, 0xA, 150, 8) }, 0), "nor do they share a window");
    }

    // The closed dropdown, with a window that is hidden and comes back.
    {
        using SourceOrder::PickState;
        using SourceOrder::chooserPrompt;
        using SourceOrder::lostPickText;
        using SourceOrder::pickState;

        // Picked while silent, so the row is the window's own process. A tab that plays moves it to a child.
        const auto pick = SourceOrder::SourcePick::onRow(SourceOrder::key(100, 0xA, 100));
        const std::vector<Key> silent { SourceOrder::key(100, 0xB, 100), SourceOrder::key(100, 0xA, 100) };
        const std::vector<Key> playing { SourceOrder::key(100, 0xB, 100), SourceOrder::key(100, 0xA, 150) };
        const std::vector<Key> away { SourceOrder::key(100, 0xB, 100) };
        const std::vector<bool> here { false, false };

        check(pickState({}, silent, here) == PickState::none, "nothing picked");
        check(pickState(pick, silent, here) == PickState::listed, "picked and there");
        check(pickState(pick, playing, here) == PickState::soundMoved, "silent to playing: it is the sound that moved");
        check(pickState(pick, away, {false}) == PickState::notShowing, "hidden");
        check(pickState(pick, playing, here) == PickState::soundMoved, "and back while it plays");
        check(pickState(pick, silent, here) == PickState::listed, "and back when it is silent again");
        check(pickState(pick, playing, {false, true}) == PickState::notShowing, "a row held for a closed window is no window");
        check(pickState(pick, { SourceOrder::key(400, 0xA, 400) }, {false}) == PickState::notShowing,
              "nor is another owner's window with the handle");

        const auto session = SourceOrder::SourcePick::onRow(SourceOrder::windowlessKey(77));
        check(pickState(session, silent, here) == PickState::stopped, "a session has no window to hide");

        check(chooserPrompt(PickState::listed, "Player") == "Player", "a pick that is there is named");
        check(lostPickText(PickState::listed).isEmpty() && lostPickText(PickState::none).isEmpty(), "and has nothing to explain");

        juce::StringArray prompts { chooserPrompt(PickState::none) }, texts;

        for (const auto state : { PickState::soundMoved, PickState::notShowing, PickState::stopped })
        {
            prompts.addIfNotAlreadyThere(chooserPrompt(state));
            texts.addIfNotAlreadyThere(lostPickText(state));
        }

        check(prompts.size() == 4 && texts.size() == 3, "each way of losing a pick has its own words, in both places");
        check(chooserPrompt(PickState::soundMoved).contains("pick again") && lostPickText(PickState::soundMoved).contains("Pick it again"),
              "and the moved one says what to do");
    }

    // A held slot whose handle comes back under a new owner shows as gone.
    {
        const std::vector<Key> slots { SourceOrder::key(100, 0xA, 100), K(2, 20) };
        const std::vector<Key> now { SourceOrder::key(400, 0xA, 400), K(2, 20) };

        const auto s = SourceOrder::shown(now, {true, true}, slots, true);
        check(s.size() == 2 && s[0] == SourceOrder::gone && s[1] == 1,
              "held: the same handle under a new owner resolves to gone");
    }

    // A held slot whose recorded process changes shows as gone: it would otherwise record another
    // process than the one it showed.
    {
        const std::vector<Key> slots { SourceOrder::key(100, 0xA, 100), K(2, 20) };
        const std::vector<Key> now { SourceOrder::key(100, 0xA, 150), K(2, 20) };

        const auto s = SourceOrder::shown(now, {true, true}, slots, true);
        check(s.size() == 2 && s[0] == SourceOrder::gone && s[1] == 1,
              "held: a window whose recorded process changed resolves to gone");

        check(SourceOrder::resolve(now, {false, false}, SourceOrder::key(100, 0xA, 100)) == SourceOrder::none,
              "and a pick of it does not resolve to the changed row");
    }

    // Sessions to rows.
    {
        using R = SourceOrder::SessionReport;

        // Two sessions of one pid behind one window are one row.
        const auto same = SourceOrder::mergeSessions({R{150, 0xA, 100, 0.2f, 0.9f, true},
                                                       R{150, 0xA, 100, 0.7f, 0.5f, false}});
        check(same.size() == 1, "sessions of one pid behind one window are one row");

        if (same.size() == 1)
        {
            check(same[0].key == SourceOrder::key(100, 0xA, 150), "keyed (owner, window, session pid)");
            check(same[0].first == 0, "remembers the first report");
            check(same[0].peak == 0.7f, "peak is the maximum");
            check(same[0].volume == 0.5f, "volume is the minimum");
            check(same[0].playing, "playing if either is");
        }

        // Two pids behind one window are two rows, as on master.
        const auto two = SourceOrder::mergeSessions({R{150, 0xA, 100, 0.2f, 1.0f, true},
                                                      R{151, 0xA, 100, 0.4f, 0.6f, true}});
        check(two.size() == 2, "two session pids on one window are two rows");
        check(two.size() == 2 && two[1].key == SourceOrder::key(100, 0xA, 151) && two[1].first == 1,
              "each recorded from its own pid");

        // A windowless session: (pid, 0, pid), whatever owner was passed.
        const auto bare = SourceOrder::mergeSessions({R{77, 0, 12, 0.1f, 1.0f, false}});
        check(bare.size() == 1 && bare[0].key == SourceOrder::windowlessKey(77),
              "a windowless session keeps (pid, 0, pid)");

        // Two windowless sessions of one pid are one row.
        const auto twice = SourceOrder::mergeSessions({R{77, 0, 77, 0.1f, 1.0f, false},
                                                        R{77, 0, 77, 0.3f, 0.8f, true}});
        check(twice.size() == 1 && twice[0].peak == 0.3f && twice[0].volume == 0.8f,
              "two windowless sessions of one pid merge");
    }

    // Following the sound: what Quarry picks while the person has not.
    {
        using SourceOrder::SourcePick;
        using SourceOrder::SoundRow;

        const auto sound = [](Key k, bool audible, float peak, int stacking, bool session = true) {
            SoundRow r;
            r.key = k;
            r.audible = audible;
            r.hasAudioSession = session;
            r.peak = peak;
            r.stacking = stacking;
            return r;
        };

        // Chrome (owner 100) plays in one of three windows; a notepad window (200) is open.
        const auto chromeA = SourceOrder::key(100, 0xA, 101);
        const auto chromeB = SourceOrder::key(100, 0xB, 101);
        const auto chromeC = SourceOrder::key(100, 0xC, 101);
        const auto notepad = SourceOrder::key(200, 0xD, 200);
        const auto spotify = SourceOrder::key(300, 0xE, 300);

        const std::vector<SoundRow> chromePlaying { sound(notepad, false, 0.0f, 0, false),
                                                    sound(chromeA, true, 0.4f, 5), sound(chromeB, true, 0.4f, 2),
                                                    sound(chromeC, true, 0.4f, 9) };

        const auto first = SourceOrder::followSound({}, true, chromePlaying);
        check(first == SourcePick::onRow(chromeB), "nothing picked: the playing application, its frontmost window");

        const std::vector<SoundRow> silence { sound(notepad, false, 0.0f, 0, false), sound(chromeA, false, 0.0f, 5),
                                              sound(chromeB, false, 0.0f, 2) };
        check(SourceOrder::followSound({}, true, silence) == SourcePick {}, "nothing playing: nothing is picked");
        check(SourceOrder::followSound(first, true, silence) == first,
              "and an automatic pick stays when its application goes quiet");

        // Spotify starts while Chrome is still heard: the pick stays on Chrome.
        auto both = chromePlaying;
        both.push_back(sound(spotify, true, 0.9f, 1));
        check(SourceOrder::followSound(first, true, both) == first, "an automatic pick stays while it is heard");
        check(SourceOrder::followSound({}, true, both) == SourcePick::onRow(spotify),
              "with nothing picked the loudest application is chosen");

        // Chrome has been quiet for the hold and Spotify plays.
        const std::vector<SoundRow> moved { sound(chromeA, false, 0.0f, 5), sound(chromeB, false, 0.0f, 2),
                                            sound(spotify, true, 0.5f, 1) };
        check(SourceOrder::followSound(first, true, moved) == SourcePick::onRow(spotify),
              "an automatic pick moves to what plays once its own has been quiet for the hold");

        // A pick made by hand is never moved.
        const auto byHand = SourcePick::onRow(notepad);
        check(SourceOrder::followSound(byHand, false, moved) == byHand, "a row picked by hand is kept");
        check(SourceOrder::followSound(SourcePick::everythingPick(), false, moved) == SourcePick::everythingPick(),
              "and so is everything");

        // A row that closed is not chosen; a window comes before a windowless session.
        auto closing = chromePlaying;
        closing[2].gone = true;
        check(SourceOrder::followSound({}, true, closing) == SourcePick::onRow(chromeA),
              "a closed window is not chosen, the next frontmost is");

        const std::vector<SoundRow> windowless { sound(SourceOrder::windowlessKey(400), true, 0.3f, std::numeric_limits<int>::max()),
                                                 sound(SourceOrder::key(400, 0xF, 400), true, 0.3f, 7) };
        check(SourceOrder::followSound({}, true, windowless) == SourcePick::onRow(SourceOrder::key(400, 0xF, 400)),
              "an application's window is chosen before its windowless session");

        // An open window with no audio session is never chosen, however it is ranked.
        const std::vector<SoundRow> openOnly { sound(notepad, true, 0.0f, 0, false) };
        check(SourceOrder::followSound({}, true, openOnly) == SourcePick {}, "a window with no sound is not chosen");

        // The automatic pick's window closed (the view clears the pick): the next refresh picks again.
        check(SourceOrder::followSound({}, true, moved) == SourcePick::onRow(spotify),
              "after an automatic pick is cleared, the next refresh picks what is playing");

        // The window picked by hand closed (the view clears the pick): nothing takes its place.
        check(SourceOrder::followSound({}, false, moved) == SourcePick {}, "after a pick by hand is cleared, nothing else is picked");

        // Chrome paused for so long that the process of its sound is gone. Its window is listed with
        // its own process then, and with another one when it plays again.
        const auto marked = SourceOrder::key(100, 0xB, 101, 7), quiet = SourceOrder::key(100, 0xB, 100, 7);
        const auto again = SourceOrder::key(100, 0xB, 102, 7), reused = SourceOrder::key(100, 0xB, 100, 8);
        const auto paused = SourceOrder::followSound(SourcePick::onRow(marked), true, { sound(quiet, false, 0.0f, 0, false) });
        check(paused == SourcePick::onRow(quiet), "a paused window stays picked when the process of its sound goes");
        check(SourceOrder::followSound(paused, true, { sound(SourceOrder::key(100, 0xA, 102, 6), true, 0.4f, 0), sound(again, true, 0.4f, 2) }) == SourcePick::onRow(again),
              "and is recorded from the new one when it plays again, though another window of the browser is in front by then");
        check(SourceOrder::followSound(SourcePick::onRow(marked), true, { sound(spotify, true, 0.9f, 0), sound(quiet, true, 0.0f, 2) }) == SourcePick::onRow(quiet),
              "a session that is missing for a refresh does not let another application in within the hold");
        check(SourceOrder::followSound(SourcePick::onRow(marked), true, { sound(reused, false, 0.0f, 0, false) }) == SourcePick::onRow(marked),
              "but another window that has its handle is not it");
        check(SourceOrder::followSound(SourcePick::onRow(marked), true, {}) == SourcePick::onRow(marked), "a hidden window stays picked");
        check(SourceOrder::followSound(SourcePick::onRow(SourceOrder::windowlessKey(400)), true, silence) == SourcePick {},
              "an application without a window that has gone does not");

        // Hidden to the tray it plays on without a window, and with one again later.
        const auto tray = SourceOrder::windowlessKey(300);
        check(SourceOrder::followSound(SourcePick::onRow(spotify), true, { sound(tray, true, 0.3f, 99), sound(chromeA, true, 0.9f, 0) }) == SourcePick::onRow(tray),
              "a player whose window is hidden is still that player");
        check(SourceOrder::followSound(SourcePick::onRow(tray), true, { sound(chromeA, true, 0.9f, 0), sound(spotify, true, 0.3f, 1) }) == SourcePick::onRow(spotify),
              "and has its window again when it is back");
        check(SourceOrder::followSound(SourcePick::onRow(marked), true, { sound(chromeA, true, 0.4f, 0) }) == SourcePick::onRow(marked),
              "another window of a browser does not stand in for the hidden one");

        // Two processes of one owner in one window. The one that sounds is recorded, wherever it is listed.
        const auto helper = SourceOrder::key(500, 0x1, 501, 3), sibling = SourceOrder::key(500, 0x1, 502, 3);
        const std::vector<SoundRow> onlySibling { sound(helper, true, 0.0f, 0), sound(sibling, true, 0.9f, 0) };
        const std::vector<SoundRow> onlyHelper { sound(helper, true, 0.5f, 0), sound(sibling, true, 0.0f, 0) };
        const std::vector<SoundRow> bothSound { sound(helper, true, 0.2f, 0), sound(sibling, true, 0.9f, 0) };
        const std::vector<SoundRow> neither { sound(helper, true, 0.0f, 0), sound(sibling, true, 0.0f, 0) };
        check(SourceOrder::followSound({}, true, onlySibling) == SourcePick::onRow(sibling), "of two processes in one window the one that sounds is picked");
        check(SourceOrder::followSound(SourcePick::onRow(helper), true, onlySibling) == SourcePick::onRow(sibling), "also when the silent one was the pick");
        check(SourceOrder::followSound(SourcePick::onRow(sibling), true, onlyHelper) == SourcePick::onRow(helper), "and back");
        check(SourceOrder::followSound(SourcePick::onRow(helper), true, bothSound) == SourcePick::onRow(helper), "but not while its own still sounds");
        check(SourceOrder::followSound(SourcePick::onRow(sibling), true, neither) == SourcePick::onRow(sibling), "and not in a gap");

        // Process 0 is Windows' own sounds, which cannot be recorded.
        const auto system = SourceOrder::windowlessKey(0);
        check(SourceOrder::followSound({}, true, { sound(system, true, 0.9f, 99) }) == SourcePick {}, "Windows' own sounds are not picked");
        check(SourceOrder::followSound({}, true, { sound(system, true, 0.9f, 99), sound(spotify, true, 0.7f, 1) }) == SourcePick::onRow(spotify),
              "nor before a quieter player");

        // A video paused as a chat makes one sound, with the real history. The video's hold ends while
        // the chat is still remembered, and the chat is silent by then.
        {
            std::map<juce::uint32, SourceOrder::Hearing> hearing;
            auto pick = SourcePick::onRow(marked);
            const auto chat = SourceOrder::key(600, 0x2, 600, 4);
            const auto refresh = [&](juce::uint32 at, float video, float other)
            {
                SourceOrder::hearApplications(hearing, { { 100u, video > SourceOrder::soundingAbove }, { 600u, other > SourceOrder::soundingAbove } }, at);
                pick = SourceOrder::followSound(pick, true, { sound(marked, SourceOrder::audible(hearing[100], at, 3000), video, 1),
                                                              sound(chat, SourceOrder::audible(hearing[600], at, 3000), other, 0) });
                return pick;
            };

            refresh(1000, 0.5f, 0.0f);
            refresh(1250, 0.0f, 0.8f);
            auto stayed = true;

            for (juce::uint32 at = 1500; at <= 8000; at += 250)
                stayed = stayed && refresh(at, 0.0f, 0.0f) == SourcePick::onRow(marked);

            check(stayed, "a sound that is over does not take the pick when the hold ends");
            check(refresh(8250, 0.0f, 0.8f) == SourcePick::onRow(chat), "one that is there does");
        }

        // What the status line says of it.
        {
            const juce::String prompt("Pick an application, then record."), failed("Sound not saved");
            const auto a = SourceOrder::followedNotice("Video A", true, {}), c = SourceOrder::followedNotice("Video C", true, {});
            check(a == "Ready to record Video A, because it is playing. Pick another to change it.", "it says why");
            check(SourceOrder::followedNotice("Video A", false, " Sound only: x.") == "Ready to record Video A. Pick another to change it. Sound only: x.",
                  "and not that a paused one plays");
            check(SourceOrder::followedLine(prompt, prompt, {}, a, false) == a && SourceOrder::followedLine({}, prompt, {}, a, false) == a, "in place of the prompt");
            check(SourceOrder::followedLine(a, prompt, a, c, false) == c, "another title is a new line");
            check(SourceOrder::followedLine(a, prompt, a, SourceOrder::followedNotice({}, false, {}), true) == prompt, "a window that closed is not ready to record");
            check(SourceOrder::followedLine(failed, prompt, a, c, false) == failed && SourceOrder::followedLine(failed, prompt, a, {}, true) == failed,
                  "and what became of a take stays");
        }
    }

    // A launcher (100) and its game (150) both report window A of owner 100: the title alone
    // cannot tell the two rows apart, so both must name their process. A second window of the
    // same owner, and a windowless session, need not.
    {
        const std::vector<Key> rows {SourceOrder::key(100, 0xA, 100), SourceOrder::key(100, 0xA, 150),
                                     SourceOrder::key(100, 0xB, 100), SourceOrder::windowlessKey(150)};

        check(SourceOrder::sharesWindow(rows, 0) && SourceOrder::sharesWindow(rows, 1),
              "two processes in one window both name their process");
        check(! SourceOrder::sharesWindow(rows, 2), "another window of the same owner does not");
        check(! SourceOrder::sharesWindow(rows, 3), "a windowless session does not");
        check(! SourceOrder::sharesWindow({SourceOrder::key(100, 0xA, 100)}, 0), "a window on its own does not");
    }

    //==========================================================================
    // Two rows that record different processes never read the same.
    {
        using SourceOrder::Name;
        const auto written = [](const std::vector<Name>& rows, size_t i) {
            return SourceOrder::fullName(rows[i], SourceOrder::needsProcessId(rows, i));
        };

        const Name first {"helper", "Game", 101, true, true};
        const Name second {"helper", "Game", 102, true, true};
        check(written({first, second}, 0) == "helper (pid 101): Game" && written({first, second}, 1) == "helper (pid 102): Game",
              "two helpers of one executable in one window say their process ids");
        check(written({second, first}, 0) == "helper (pid 102): Game" && written({second, first}, 1) == "helper (pid 101): Game",
              "whichever is found first");

        const Name launcher {"launcher", "Game", 100, true, true};
        check(written({launcher, first}, 0) == "launcher: Game" && written({launcher, first}, 1) == "helper: Game",
              "different names are enough on their own");

        const Name untitled {"helper", "", 101, true, true};
        const Name untitledToo {"helper", "", 102, true, true};
        check(written({untitled, untitledToo}, 0) == "helper (pid 101): window", "a window without a title too");

        // One window each: the rows show only the application, whatever the titles are.
        const Name copy {"editor", "a.txt", 7, false, false};
        const Name otherCopy {"editor", "b.txt", 8, false, false};
        check(SourceOrder::needsProcessId({copy, otherCopy}, 0) && SourceOrder::needsProcessId({copy, otherCopy}, 1),
              "nor do two copies of an application with one window each");

        // Two windows of one process record the same thing. The id would say nothing.
        const Name one {"browser", "News", 9, false, true};
        check(! SourceOrder::needsProcessId({one, one}, 0), "two windows of one process do not say it");
        const Name mail {"browser", "Mail", 10, false, true};
        check(! SourceOrder::needsProcessId({one, mail}, 0), "nor do titles that differ");
    }

    if (failures == 0)
    {
        std::cout << "  PASSED" << std::endl;
        return true;
    }

    return false;
}

#endif // QUARRY_SOURCE_ORDER_TEST_H
