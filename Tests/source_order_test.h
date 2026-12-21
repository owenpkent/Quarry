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
using SourceOrder::Identity;

static Entry row(juce::uint32 pid, juce::uint64 window, const char* name, bool audible = false, bool session = false)
{
    return {pid, window, audible, session, name};
}

/** The order as identities, which is what a person sees: which window is on which line. */
static std::vector<Identity> ordered(const std::vector<Entry>& rows, const std::vector<Identity>& previous, bool hold)
{
    std::vector<Identity> out;

    for (const auto index : SourceOrder::order(rows, previous, hold))
        out.emplace_back(rows[index].processId, rows[index].windowHandle);

    return out;
}

static void expect(const std::vector<Identity>& got, const std::vector<Identity>& wanted, const std::string& what)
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
        expect(ordered(rows, first, false), first, "and stay put on the next refresh");
    }

    // Windows of one application keep their places when the z-order they arrive in changes, as it
    // does every time a different one of them is clicked.
    {
        const std::vector<Identity> previous {{7, 71}, {7, 72}, {7, 73}};

        const std::vector<Entry> raisedLast {
            row(7, 73, "browser"),
            row(7, 71, "browser"),
            row(7, 72, "browser"),
        };

        expect(ordered(raisedLast, previous, false), previous, "a window raised to the top keeps its row");

        // A new window goes after its siblings, not wherever the z-order put it.
        auto withNew = raisedLast;
        withNew.insert(withNew.begin(), row(7, 74, "browser"));

        expect(ordered(withNew, previous, false), {{7, 71}, {7, 72}, {7, 73}, {7, 74}},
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

    // Held, which is the pointer on the list: an application that starts playing does not jump to
    // the top, and a new one goes after everything already there.
    {
        const std::vector<Identity> previous {{1, 10}, {2, 20}, {3, 30}};

        const std::vector<Entry> rows {
            row(1, 10, "alpha"),
            row(2, 20, "beta"),
            row(3, 30, "gamma", true, true),
            row(4, 40, "aardvark", true, true),
        };

        expect(ordered(rows, previous, true), {{1, 10}, {2, 20}, {3, 30}, {4, 40}},
               "held: nothing already listed moves, the newcomer goes last");

        expect(ordered(rows, previous, false), {{4, 40}, {3, 30}, {1, 10}, {2, 20}},
               "released: the list re-ranks");
    }

    // A closed window leaves, and nothing else changes order.
    {
        const std::vector<Identity> previous {{1, 10}, {2, 20}, {3, 30}};
        const std::vector<Entry> rows { row(3, 30, "c"), row(1, 10, "a") };

        expect(ordered(rows, previous, true), {{1, 10}, {3, 30}}, "a window closing leaves the rest in order");
    }

    if (failures == 0)
    {
        std::cout << "  PASSED" << std::endl;
        return true;
    }

    return false;
}

#endif // QUARRY_SOURCE_ORDER_TEST_H
