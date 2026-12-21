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
    return {pid, window, audible, session, name};
}

static std::vector<Shown> ordered(const std::vector<Entry>& rows, const std::vector<Key>& previous, bool hold)
{
    std::vector<Shown> out;

    for (const auto index : SourceOrder::order(rows, previous, hold))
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

        expect(ordered(rows, {}, false), {{4, 40}, {3, 30}, {2, 20}, {1, 10}},
               "first refresh ranks audible, then session, then name");
    }

    // Two applications playing do not trade places with their levels: the order never sees one.
    {
        const std::vector<Entry> rows {
            row(5, 50, "beta", true, true),
            row(6, 60, "alpha", true, true),
        };

        const auto first = ordered(rows, {}, false);
        expect(first, {{6, 60}, {5, 50}}, "two audible applications rank by name");
        expect(ordered(rows, keys(first), false), first, "and stay put on the next refresh");
    }

    // An audible application whose session drops for a refresh does not fall below another
    // audible one: a session only ranks among the silent.
    {
        const std::vector<Entry> withSession    { row(1, 10, "browser", true, true), row(2, 20, "player", true, true) };
        const std::vector<Entry> sessionDropped { row(1, 10, "browser", true, false), row(2, 20, "player", true, true) };

        const auto before = ordered(withSession, {}, false);
        expect(before, {{1, 10}, {2, 20}}, "two audible applications by name");
        expect(ordered(sessionDropped, keys(before), false), before, "losing a session while audible moves nothing");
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

        expect(ordered(raisedLast, keys(before), false), before, "a window raised to the top keeps its row");

        // A new window goes after its siblings, not wherever the z-order put it.
        auto withNew = raisedLast;
        withNew.insert(withNew.begin(), row(7, 74, "browser"));

        expect(ordered(withNew, keys(before), false), {{7, 71}, {7, 72}, {7, 73}, {7, 74}},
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

        expect(ordered(rows, {}, false), {{8, 81}, {8, 82}, {9, 91}}, "an application's windows are adjacent");
    }

    // Two processes with the same name cannot swap on a refresh: the pid settles the tie.
    {
        const std::vector<Entry> oneWay   { row(11, 110, "notepad"), row(10, 100, "notepad") };
        const std::vector<Entry> otherWay { row(10, 100, "notepad"), row(11, 110, "notepad") };

        expect(ordered(oneWay, {}, false), ordered(otherWay, {}, false), "same-named processes order by pid");
    }

    // A browser's windows are listed under the browser's pid until a tab plays, when the session
    // pass reports the same windows under the audio child's pid. Held, they stay where they were,
    // in their order, even with the z-order reversed in the same refresh.
    {
        const std::vector<Shown> before {{100, 1}, {100, 2}, {200, 3}, {300, 4}}; // browser x2, editor, player

        const std::vector<Entry> childPlays {
            row(150, 2, "browser", true, true),
            row(150, 1, "browser", true, true),
            row(200, 3, "editor"),
            row(300, 4, "player", false, true),
        };

        expect(ordered(childPlays, keys(before), true), {{150, 1}, {150, 2}, {200, 3}, {300, 4}},
               "held: a browser's windows keep their rows when its audio child takes them over");

        // And back again once the tab stops and the session goes.
        const std::vector<Shown> during {{150, 1}, {150, 2}, {200, 3}, {300, 4}};
        const std::vector<Entry> childGone {
            row(200, 3, "editor"),
            row(100, 1, "browser"),
            row(300, 4, "player", false, true),
            row(100, 2, "browser"),
        };

        expect(ordered(childGone, keys(during), true), before,
               "held: and keep them when the windows go back to the browser's pid");
    }

    // Held, which is the pointer on the list: nothing already listed moves, and nothing new is
    // shown, because adding a row anywhere but the end pushes down the one under the pointer.
    {
        const std::vector<Shown> before {{1, 10}, {2, 20}, {3, 30}}; // browser, editor, player

        const std::vector<Entry> rows {
            row(1, 10, "browser"),
            row(1, 11, "browser"), // a second browser window opens
            row(2, 20, "editor"),
            row(3, 30, "player", true, true), // and the player starts
            row(4, 40, "aardvark", true, true), // and a new application appears
        };

        const auto held = ordered(rows, keys(before), true);
        expect(held, before, "held: nothing moves and nothing new appears");
        check(held.size() > 1 && held[1] == Shown(2, 20), "held: the editor is still the second row");

        expect(ordered(rows, keys(held), false), {{4, 40}, {3, 30}, {1, 10}, {1, 11}, {2, 20}},
               "released: the new rows arrive and the list re-ranks");
    }

    // A closed window leaves, and nothing else changes order.
    {
        const std::vector<Shown> before {{1, 10}, {2, 20}, {3, 30}};
        const std::vector<Entry> rows { row(3, 30, "c"), row(1, 10, "a") };

        expect(ordered(rows, keys(before), true), {{1, 10}, {3, 30}}, "a window closing leaves the rest in order");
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

    if (failures == 0)
    {
        std::cout << "  PASSED" << std::endl;
        return true;
    }

    return false;
}

#endif // QUARRY_SOURCE_ORDER_TEST_H
