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

#include <iostream>
#include <string>
#include <vector>

#include "Components/Views/SourceOrder.h"

namespace source_order_test_utils
{
static int failures = 0;

using SourceOrder::Entry;
using SourceOrder::Key;

/** A row as the list shows it: (pid, window). */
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
        out.push_back(SourceOrder::key(s.first, s.second));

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

    // A browser's windows are reported under the audio child's pid while a tab plays and under
    // the browser's own when the child's session drops for a refresh. The rank follows the owner,
    // so two audible apps both named "Browser" do not trade places when that happens.
    {
        // HWND 1 is owned by 100 and reported by the audio child 150; HWND 8 is owned by 120.
        const auto childOn  = std::vector<Entry> { owned(150, 1, "browser", 100, "Browser", true, true),
                                                   owned(120, 8, "browser", 120, "Browser", true, true) };
        const auto childOff = std::vector<Entry> { owned(100, 1, "browser", 100, "Browser", true, false),
                                                   owned(120, 8, "browser", 120, "Browser", true, true) };

        const auto windows = [](const std::vector<Shown>& s) {
            std::vector<juce::uint64> out;

            for (const auto& x : s)
                out.push_back(x.second);

            return out;
        };

        // Starting from either side, toggling the session off and on moves nothing.
        for (const auto startOn : { true, false })
        {
            const auto& start = startOn ? childOn : childOff;
            const auto& other = startOn ? childOff : childOn;

            const auto first = ordered(start, {});
            const auto base = windows(first);

            const auto second = ordered(other, keys(first));
            const auto third = ordered(start, keys(second));

            check(windows(second) == base, "a child session toggling off or on keeps the window order");
            check(windows(third) == base, "and toggling back keeps it too");
        }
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
        const Key browserA = SourceOrder::key(1, 10), editor = SourceOrder::key(2, 20), player = SourceOrder::key(3, 30);
        const std::vector<Key> slots { browserA, editor, player };

        // A new window of an application above the editor opens.
        const std::vector<Key> withSibling { browserA, SourceOrder::key(1, 11), editor, player };
        const auto sib = SourceOrder::shown(withSibling, {true, true, true, true}, slots, true);

        check(sib.size() == 3, "held: the new sibling is absent");
        check(sib.size() == 3 && withSibling[sib[1]] == editor, "held: the editor keeps its index with a sibling opened");
        check(sib.size() == 3 && withSibling[sib[2]] == player, "held: the player keeps its index with a sibling opened");

        const auto released = SourceOrder::shown(withSibling, {true, true, true, true}, slots, false);
        check(released.size() == 4 && withSibling[released[1]] == SourceOrder::key(1, 11),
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
        const Key session = SourceOrder::key(9, 0), editor = SourceOrder::key(2, 20), player = SourceOrder::key(3, 30);
        const std::vector<Key> slots { session, editor, player };
        const std::vector<Key> now { SourceOrder::key(9, 90), editor, player };

        const auto s = SourceOrder::shown(now, {true, true, true}, slots, true);

        check(s.size() == 3 && s[0] == SourceOrder::gone, "held: a session's old key resolves to gone");
        check(s.size() == 3 && now[s[1]] == editor, "held: the editor keeps its index");
        check(s.size() == 3 && now[s[2]] == player, "held: the player keeps its index");
    }

    // A filter showing only the editor and player; a third row's title starts to match.
    {
        const Key editor = SourceOrder::key(2, 20), player = SourceOrder::key(3, 30), other = SourceOrder::key(4, 40);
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
        const Key a = SourceOrder::key(1, 10), b = SourceOrder::key(2, 20);
        const std::vector<Key> slots { a, b };
        const std::vector<Key> now { a, a, b };

        const auto s = SourceOrder::shown(now, {true, true, true}, slots, true);

        check(s.size() == 2 && s[0] == 0 && s[1] == 2, "held: duplicate rows resolve each slot once");
    }

    // A closed window leaves a gone slot and nothing else changes position.
    {
        const Key a = SourceOrder::key(1, 10), b = SourceOrder::key(2, 20), c = SourceOrder::key(3, 30);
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

    // The chosen window is what Record uses: a selection resolves by display identity.
    {
        const std::vector<Key> keysNow { SourceOrder::key(100, 0xA), SourceOrder::key(100, 0xB),
                                         SourceOrder::key(77, 0) };
        const std::vector<bool> none3(3, false);
        const std::vector<juce::uint32> owners { 100, 100, 77 };

        check(SourceOrder::resolve(keysNow, owners, none3, SourceOrder::key(100, 0xB), 100) == 1,
              "windowed selection resolves");

        // Window A chosen, its pid then changes under the same HWND (a tab starts to play). The
        // owner is still the browser.
        check(SourceOrder::resolve(keysNow, owners, none3, SourceOrder::key(150, 0xA), 100) == 0,
              "windowed selection survives a pid change under the same window");

        // Window A closed; B of the same application is still there under the same pid.
        const std::vector<Key> closed { SourceOrder::key(100, 0xB), SourceOrder::key(77, 0) };
        check(SourceOrder::resolve(closed, { 100, 77 }, { false, false }, SourceOrder::key(100, 0xA), 100)
                  == SourceOrder::none,
              "a closed window does not resolve to its sibling");

        // A held placeholder for the window is not a window.
        check(SourceOrder::resolve(keysNow, owners, { true, false, false }, SourceOrder::key(100, 0xA), 100)
                  == SourceOrder::none,
              "a gone placeholder never resolves");

        // The handle of the chosen window comes back owned by another application: Windows reuses
        // handles, so it is another window and must not re-arm Record.
        const std::vector<Key> reused { SourceOrder::key(400, 0xA), SourceOrder::key(100, 0xB) };
        check(SourceOrder::resolve(reused, { 400, 100 }, { false, false }, SourceOrder::key(100, 0xA), 100)
                  == SourceOrder::none,
              "a reused window handle under another owner does not resolve");

        // The same window back under its own owner (hidden, then shown again) does.
        check(SourceOrder::resolve(keysNow, owners, none3, SourceOrder::key(100, 0xA), 100) == 0,
              "the same window back under its owner resolves");

        check(SourceOrder::resolve(keysNow, owners, none3, SourceOrder::key(77, 0), 77) == 2,
              "windowless selection resolves by pid");
        check(SourceOrder::resolve(keysNow, owners, none3, SourceOrder::key(0xfffffffeu, 0), 0) == SourceOrder::none,
              "nothing picked resolves to nothing");
    }

    // Two processes behind one window: the row keeps the pid it had while that pid still reports.
    {
        check(SourceOrder::bindPid({150, 151}, std::nullopt) == 150, "first resolution takes the first reporter");
        check(SourceOrder::bindPid({151, 150}, 150u) == 150, "levels reversing do not swap the pid");
        check(SourceOrder::bindPid({150, 151}, 151u) == 151, "and the other way round");
        check(SourceOrder::bindPid({151}, 150u) == 151, "a pid that stopped reporting is replaced by the first reporter");
        check(SourceOrder::bindPid({151, 152}, 150u) == 151, "the loudest of those still reporting");
    }

    if (failures == 0)
    {
        std::cout << "  PASSED" << std::endl;
        return true;
    }

    return false;
}

#endif // QUARRY_SOURCE_ORDER_TEST_H
