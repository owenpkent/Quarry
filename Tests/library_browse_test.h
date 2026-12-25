//
// Checking the decisions behind the library browser: what a navigation row holds, what the
// search box matches, how the list is ordered and what the arrows step to. All against a
// pinned "now", so nothing here depends on the day it is run.
//

#ifndef QUARRY_LIBRARY_BROWSE_TEST_H
#define QUARRY_LIBRARY_BROWSE_TEST_H

#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "Sampler/LibraryBrowse.h"

namespace library_browse_test_utils
{
using namespace quarry::sampler;
using namespace quarry::sampler::browse;

static int failures = 0;

static void check(bool condition, const std::string& what)
{
    if (! condition)
    {
        std::cout << "  FAILED: " << what << std::endl;
        ++failures;
    }
}

static void checkText(const juce::String& actual, const juce::String& expected, const std::string& what)
{
    if (actual != expected)
    {
        std::cout << "  FAILED: " << what << " (got \"" << actual << "\", wanted \"" << expected << "\")"
                  << std::endl;
        ++failures;
    }
}

static std::string show(const std::vector<int>& values)
{
    std::string out;

    for (const auto value : values)
        out += std::to_string(value) + " ";

    return out;
}

static void checkOrder(const std::vector<int>& actual, const std::vector<int>& expected, const std::string& what)
{
    if (actual != expected)
    {
        std::cout << "  FAILED: " << what << " (got " << show(actual) << ", wanted " << show(expected) << ")"
                  << std::endl;
        ++failures;
    }
}

static LibraryEntry take(juce::Time when, const juce::String& title, const juce::String& app,
                         const juce::String& url, double seconds, bool video,
                         const juce::String& fileName = "x.wav")
{
    LibraryEntry entry;
    entry.audioFile = juce::File("C:/library/" + fileName);
    entry.capturedAt = when;
    entry.windowTitle = title;
    entry.appName = app;
    entry.url = url;
    entry.durationSec = seconds;

    if (video)
        entry.videoFile = juce::File("C:/library/x.mp4");

    entry.searchText = (title + " " + app + " " + url).toLowerCase();
    return entry;
}

static Scope scopeOf(ScopeKind kind, const juce::String& value = {})
{
    return Scope { kind, value };
}

static std::vector<juce::String> labels(const std::vector<Group>& groups)
{
    std::vector<juce::String> out;

    for (const auto& group : groups)
        out.push_back(group.label);

    return out;
}

static bool sameLabels(const std::vector<Group>& groups, const std::vector<juce::String>& expected)
{
    return labels(groups) == expected;
}
} // namespace library_browse_test_utils

inline bool library_browse_test()
{
    using namespace library_browse_test_utils;
    failures = 0;

    // Tuesday 22 December 2026, mid afternoon. Months are 0 based in juce::Time.
    const juce::Time now(2026, 11, 22, 15, 0);

    const auto youtube = juce::String("https://www.youtube.com/watch?v=1");

    // Newest first, as the library returns them is not assumed: the fixture is shuffled
    // enough that every sort has work to do.
    std::vector<LibraryEntry> lib;
    lib.push_back(take(juce::Time(2026, 11, 22, 10, 0), "Alpha - YouTube - Google Chrome", "chrome.exe", youtube, 10.0, false)); // 0
    lib.push_back(take(juce::Time(2026, 11, 21, 21, 15), "[Live] Beta", "chrome.exe", youtube, 100.0, true));                     // 1
    lib.push_back(take(juce::Time(2026, 11, 21, 9, 0), "\"Quoted\" gamma", "spotify.exe", "", 400.0, false));                    // 2
    lib.push_back(take(juce::Time(2026, 11, 4, 12, 0), "Alpha", "chrome.exe", youtube, 30.0, true));                              // 3
    lib.push_back(take(juce::Time(2025, 11, 31, 23, 0), "", "notepad.exe", "", 300.0, false));                                    // 4
    lib.push_back(take(juce::Time(2026, 11, 22, 8, 0), "", "", "", 0.0, false, "Take one.wav"));                                  // 5

    //==========================================================================
    // Keys.
    checkText(yearKey(juce::Time(2026, 11, 21, 9, 0)), "2026", "year key");
    checkText(monthKey(juce::Time(2026, 11, 21, 9, 0)), "2026-12", "month key");
    checkText(dayKey(juce::Time(2026, 11, 21, 9, 0)), "2026-12-21", "day key");
    checkText(monthKey(juce::Time(2026, 2, 5, 9, 0)), "2026-03", "month key is zero padded");
    checkText(dayKey(juce::Time(2026, 2, 5, 9, 0)), "2026-03-05", "day key is zero padded");

    //==========================================================================
    // Titles and sites, with their fallbacks.
    checkText(takeTitle(lib[0]), "Alpha", "title drops the browser noise");
    {
        auto song = lib[0];
        song.mediaTitle = "Some Band - First Song";
        checkText(takeTitle(song), "Some Band - First Song", "a song that is known goes before the window's title");
    }
    checkText(takeTitle(lib[4]), "Notepad", "no title falls back to the application");
    checkText(takeTitle(lib[5]), "Take one", "no title and no application fall back to the file name");
    checkText(siteOf(lib[0]), "YouTube", "site from the url");
    checkText(siteOf(lib[2]), "Spotify", "site falls back to the application");
    checkText(siteDisplayName("soundcloud"), "SoundCloud", "a site with a capital in the middle is named");
    checkText(siteDisplayName("bandcamp"), "Bandcamp", "any other site gets a leading capital");
    checkText(siteDisplayName(""), "", "no site stays no site");
    checkText(siteOf(lib[5]), "Unknown", "site with nothing known");
    check(hasVideo(lib[1]) && ! hasVideo(lib[0]), "hasVideo follows the video file");

    //==========================================================================
    // Length bands: closed at the top of the middle one.
    check(lengthBandOf(29.9) == LengthBand::underHalfMinute, "29.9 s is under half a minute");
    check(lengthBandOf(30.0) == LengthBand::halfToFiveMinutes, "30 s is in the middle band");
    check(lengthBandOf(300.0) == LengthBand::halfToFiveMinutes, "300 s is in the middle band");
    check(lengthBandOf(300.1) == LengthBand::overFiveMinutes, "300.1 s is over five minutes");

    {
        Filters f;
        check(! f.any(), "no filters set");
        f.videoOnly = true;
        check(f.any(), "video filter counts as a filter");
        check(passesFilters(lib[1], f) && ! passesFilters(lib[0], f), "video filter keeps takes with video");
        f = {};
        f.length = LengthBand::overFiveMinutes;
        check(f.any(), "length filter counts as a filter");
        check(passesFilters(lib[2], f) && ! passesFilters(lib[1], f), "length filter keeps its band");
    }

    //==========================================================================
    // Scopes.
    check(inScope(lib[3], scopeOf(ScopeKind::all), now), "all holds everything");
    check(inScope(lib[0], scopeOf(ScopeKind::today), now) && ! inScope(lib[1], scopeOf(ScopeKind::today), now),
          "today is the calendar day");
    check(inScope(lib[1], scopeOf(ScopeKind::yesterday), now) && ! inScope(lib[0], scopeOf(ScopeKind::yesterday), now),
          "yesterday is the day before");
    check(inScope(lib[2], scopeOf(ScopeKind::lastWeek), now) && ! inScope(lib[3], scopeOf(ScopeKind::lastWeek), now),
          "last week holds the last seven days");
    check(inScope(lib[4], scopeOf(ScopeKind::year, "2025"), now) && ! inScope(lib[0], scopeOf(ScopeKind::year, "2025"), now),
          "year scope");
    check(inScope(lib[3], scopeOf(ScopeKind::month, "2026-12"), now) && ! inScope(lib[4], scopeOf(ScopeKind::month, "2026-12"), now),
          "month scope");
    check(inScope(lib[3], scopeOf(ScopeKind::day, "2026-12-04"), now) && ! inScope(lib[2], scopeOf(ScopeKind::day, "2026-12-04"), now),
          "day scope");
    check(inScope(lib[3], scopeOf(ScopeKind::title, "Alpha"), now) && ! inScope(lib[1], scopeOf(ScopeKind::title, "Alpha"), now),
          "title scope compares exactly");
    check(! inScope(lib[3], scopeOf(ScopeKind::title, "alpha"), now), "title scope is case exact");
    check(inScope(lib[2], scopeOf(ScopeKind::site, "Spotify"), now) && ! inScope(lib[0], scopeOf(ScopeKind::site, "Spotify"), now),
          "site scope");
    check(inScope(lib[1], scopeOf(ScopeKind::withVideo), now) && ! inScope(lib[0], scopeOf(ScopeKind::withVideo), now),
          "with video scope");
    check(inScope(lib[0], scopeOf(ScopeKind::soundOnly), now) && ! inScope(lib[1], scopeOf(ScopeKind::soundOnly), now),
          "sound only scope");

    {
        // The week runs from the end of a month into the next without losing a day: today is
        // 3 December, so the seventh day back is 27 November.
        const juce::Time early(2026, 11, 3, 12, 0);
        const auto week = scopeOf(ScopeKind::lastWeek);
        const auto nov27 = take(juce::Time(2026, 10, 27, 0, 5), "a", "", "", 1, false);
        const auto nov26 = take(juce::Time(2026, 10, 26, 23, 55), "a", "", "", 1, false);
        check(inScope(nov27, week, early), "last week reaches back across a month end");
        check(! inScope(nov26, week, early), "last week stops after seven days across a month end");

        // And across New Year: 3 January 2027, seventh day back is 28 December.
        const juce::Time january(2027, 0, 3, 12, 0);
        const auto dec28 = take(juce::Time(2026, 11, 28, 23, 0), "a", "", "", 1, false);
        const auto dec27 = take(juce::Time(2026, 11, 27, 23, 0), "a", "", "", 1, false);
        check(inScope(dec28, week, january), "last week reaches back across a year end");
        check(! inScope(dec27, week, january), "last week stops after seven days across a year end");

        // Yesterday over a year end too.
        check(inScope(take(juce::Time(2026, 11, 31, 8, 0), "a", "", "", 1, false),
                      scopeOf(ScopeKind::yesterday), juce::Time(2027, 0, 1, 9, 0)),
              "yesterday on New Year's Day is 31 December");
    }

    //==========================================================================
    // Searching.
    check(matchesText(lib[0], "", now) && matchesText(lib[0], "   ", now), "empty text matches everything");
    check(matchesText(lib[0], "alpha chrome", now), "every word must match, in any order");
    check(! matchesText(lib[0], "alpha spotify", now), "a missing word rules a take out");
    check(matchesText(lib[0], "ALPHA", now), "case is ignored");
    check(matchesText(lib[1], "monday", now) && matchesText(lib[1], "mon", now), "weekday words");
    check(matchesText(lib[1], "december", now) && matchesText(lib[1], "dec", now), "month words");
    check(matchesText(lib[1], "21", now) && matchesText(lib[1], "2026-12-21", now), "day and day key words");
    check(matchesText(lib[0], "today", now) && ! matchesText(lib[1], "today", now), "today word");
    check(matchesText(lib[1], "yesterday", now) && ! matchesText(lib[0], "yesterday", now), "yesterday word");
    check(matchesText(lib[1], "video", now) && ! matchesText(lib[0], "video", now), "video word");
    check(matchesText(lib[0], "sound", now) && ! matchesText(lib[1], "sound", now), "sound word");
    check(matchesText(lib[1], "beta yesterday video", now), "title, date and media words combine");
    check(matchesText(lib[1], "vid", now) && ! matchesText(lib[1], "deo", now), "a media word matches from its start only");

    //==========================================================================
    // The list.
    {
        Query q;
        checkOrder(apply(lib, q, now), { 0, 5, 1, 2, 3, 4 }, "newest first");

        q.sort = Sort::oldest;
        checkOrder(apply(lib, q, now), { 4, 3, 2, 1, 5, 0 }, "oldest first");

        q.sort = Sort::longest;
        checkOrder(apply(lib, q, now), { 2, 4, 1, 3, 0, 5 }, "longest first");

        // Alpha appears twice and the tie goes to the newer one; "[Live]" and the quoted
        // title file under L and Q, not under their punctuation.
        q.sort = Sort::name;
        checkOrder(apply(lib, q, now), { 0, 3, 1, 4, 2, 5 }, "name order ignores leading punctuation");

        q = {};
        q.scope = scopeOf(ScopeKind::day, "2026-12-21");
        checkOrder(apply(lib, q, now), { 1, 2 }, "a day scope");

        q.text = "alpha";
        checkOrder(apply(lib, q, now), { 0, 3 }, "text searches everything and ignores the scope");

        q.filters.videoOnly = true;
        checkOrder(apply(lib, q, now), { 3 }, "filters still apply to a text search");

        q = {};
        q.scope = scopeOf(ScopeKind::month, "2026-12");
        q.filters.length = LengthBand::halfToFiveMinutes;
        checkOrder(apply(lib, q, now), { 1, 3 }, "filters apply within a scope");

        // Equal times and equal lengths keep the order they came in.
        std::vector<LibraryEntry> ties;
        ties.push_back(take(juce::Time(2026, 11, 20, 9, 0), "Same", "", "", 5.0, false));
        ties.push_back(take(juce::Time(2026, 11, 20, 9, 0), "Same", "", "", 5.0, false));
        ties.push_back(take(juce::Time(2026, 11, 21, 9, 0), "Same", "", "", 5.0, false));

        Query t;
        checkOrder(apply(ties, t, now), { 2, 0, 1 }, "equal times keep their order");
        t.sort = Sort::longest;
        checkOrder(apply(ties, t, now), { 2, 0, 1 }, "equal lengths fall back to newest");
        t.sort = Sort::name;
        checkOrder(apply(ties, t, now), { 2, 0, 1 }, "equal names fall back to newest");
    }

    //==========================================================================
    // Counts.
    {
        Filters none;
        Filters video;
        video.videoOnly = true;

        check(countIn(lib, scopeOf(ScopeKind::all), none, now) == 6, "all count");
        check(countIn(lib, scopeOf(ScopeKind::today), none, now) == 2, "today count");
        check(countIn(lib, scopeOf(ScopeKind::yesterday), none, now) == 2, "yesterday count");
        check(countIn(lib, scopeOf(ScopeKind::lastWeek), none, now) == 4, "last week count");
        check(countIn(lib, scopeOf(ScopeKind::lastWeek), video, now) == 1, "last week count under a filter");
        check(countIn(lib, scopeOf(ScopeKind::month, "2026-12"), none, now) == 5, "month count");
        check(countIn(lib, scopeOf(ScopeKind::year, "2025"), none, now) == 1, "year count");
        check(countIn(lib, scopeOf(ScopeKind::title, "Alpha"), none, now) == 2, "title count");

        // "ALL 2 TAKES OF THIS" counts without filters, so the view drops them when it is
        // pressed: with VIDEO left on, the same title would list fewer than the button said.
        {
            Query all;
            all.scope = scopeOf(ScopeKind::title, "Alpha");
            check((int) apply(lib, all, now).size() == countIn(lib, all.scope, none, now),
                  "every take of a title is listed once the filters are off");

            auto filtered = all;
            filtered.filters = video;
            check((int) apply(lib, filtered, now).size() < countIn(lib, all.scope, none, now),
                  "and a filter left on would list fewer than the count");
        }
        check(countIn(lib, scopeOf(ScopeKind::site, "YouTube"), none, now) == 3, "site count");
        check(countIn(lib, scopeOf(ScopeKind::withVideo), none, now) == 2, "with video count");
        check(countIn(lib, scopeOf(ScopeKind::soundOnly), none, now) == 4, "sound only count");
    }

    //==========================================================================
    // The date outline.
    {
        const auto tree = dateTree(lib, {});
        check(tree.size() == 2, "two years");

        if (tree.size() == 2)
        {
            checkText(tree[0].key, "2026", "newest year first");
            check(tree[0].count == 5, "year count");
            checkText(tree[1].key, "2025", "older year second");
            check(tree[1].count == 1, "older year count");

            check(tree[0].months.size() == 1, "one month in 2026");

            if (tree[0].months.size() == 1)
            {
                const auto& month = tree[0].months[0];
                checkText(month.key, "2026-12", "month key in the tree");
                check(month.count == 5, "month count in the tree");
                check(month.days.size() == 3, "three days in December");

                if (month.days.size() == 3)
                {
                    checkText(month.days[0].key, "2026-12-22", "newest day first");
                    check(month.days[0].count == 2, "newest day count");
                    checkText(month.days[1].key, "2026-12-21", "next day");
                    check(month.days[1].count == 2, "next day count");
                    checkText(month.days[2].key, "2026-12-04", "oldest day last");
                    check(month.days[2].count == 1, "oldest day count");
                }
            }
        }

        Filters video;
        video.videoOnly = true;
        const auto filtered = dateTree(lib, video);
        check(filtered.size() == 1, "a filter removes a year with nothing left");

        if (filtered.size() == 1 && filtered[0].months.size() == 1)
        {
            check(filtered[0].count == 2, "filtered year count");
            check(filtered[0].months[0].days.size() == 2, "filtered days");
        }
        else
            check(false, "filtered tree shape");
    }

    //==========================================================================
    // Titles and sites.
    {
        const auto titles = titleGroups(lib, {});
        check(sameLabels(titles, { "Alpha", "[Live] Beta", "Notepad", "\"Quoted\" gamma", "Take one" }),
              "titles run A to Z by the name key");

        if (! titles.empty())
            check(titles[0].count == 2, "a title counts its takes");

        const auto sites = siteGroups(lib, {});
        check(sameLabels(sites, { "YouTube", "Notepad", "Spotify", "Unknown" }),
              "sites run busiest first, then A to Z");

        if (! sites.empty())
            check(sites[0].count == 3, "a site counts its takes");

        Filters video;
        video.videoOnly = true;
        check(sameLabels(siteGroups(lib, video), { "YouTube" }), "filters apply to sites");
        check(sameLabels(titleGroups(lib, video), { "Alpha", "[Live] Beta" }), "filters apply to titles");
    }

    //==========================================================================
    // Which scopes the arrows apply to.
    check(canStep(scopeOf(ScopeKind::day, "2026-12-21")) && canStep(scopeOf(ScopeKind::today))
              && canStep(scopeOf(ScopeKind::yesterday)) && canStep(scopeOf(ScopeKind::month, "2026-12")),
          "the arrows step days and months");
    check(! canStep(scopeOf(ScopeKind::all)) && ! canStep(scopeOf(ScopeKind::lastWeek))
              && ! canStep(scopeOf(ScopeKind::year, "2026")) && ! canStep(scopeOf(ScopeKind::title, "Alpha"))
              && ! canStep(scopeOf(ScopeKind::site, "YouTube")) && ! canStep(scopeOf(ScopeKind::withVideo))
              && ! canStep(scopeOf(ScopeKind::soundOnly)),
          "the arrows leave everything else alone");

    //==========================================================================
    // Stepping.
    {
        const auto tree = dateTree(lib, {});
        const auto day = [](const char* key) { return scopeOf(ScopeKind::day, key); };
        const auto month = [](const char* key) { return scopeOf(ScopeKind::month, key); };

        check(stepped(day("2026-12-21"), tree, +1, now) == day("2026-12-04"), "a day steps to the older one");
        check(stepped(day("2026-12-21"), tree, -1, now) == day("2026-12-22"), "a day steps to the newer one");
        check(stepped(day("2026-12-22"), tree, -1, now) == day("2026-12-22"), "no newer day: unchanged");
        check(stepped(day("2025-12-31"), tree, +1, now) == day("2025-12-31"), "no older day: unchanged");
        check(stepped(day("2026-12-04"), tree, +1, now) == day("2025-12-31"), "stepping crosses a year");

        check(stepped(scopeOf(ScopeKind::today), tree, +1, now) == day("2026-12-21"), "today steps to a plain day");
        check(stepped(scopeOf(ScopeKind::today), tree, -1, now) == scopeOf(ScopeKind::today), "nothing newer than today");
        check(stepped(scopeOf(ScopeKind::yesterday), tree, +1, now) == day("2026-12-04"), "yesterday steps older");
        check(stepped(scopeOf(ScopeKind::yesterday), tree, -1, now) == day("2026-12-22"), "yesterday steps newer");

        check(stepped(day("2026-12-10"), tree, +1, now) == day("2026-12-04"), "a day not in the tree steps to the nearest older");
        check(stepped(day("2026-12-10"), tree, -1, now) == day("2026-12-21"), "a day not in the tree steps to the nearest newer");

        check(stepped(month("2026-12"), tree, +1, now) == month("2025-12"), "a month steps older");
        check(stepped(month("2025-12"), tree, -1, now) == month("2026-12"), "a month steps newer");
        check(stepped(month("2026-12"), tree, -1, now) == month("2026-12"), "no newer month: unchanged");
        check(stepped(month("2025-12"), tree, +1, now) == month("2025-12"), "no older month: unchanged");

        check(stepped(scopeOf(ScopeKind::all), tree, +1, now) == scopeOf(ScopeKind::all), "other scopes do not step");
        check(stepped(day("2026-12-21"), {}, +1, now) == day("2026-12-21"), "an empty tree does not move");
    }

    //==========================================================================
    // Common words.
    {
        std::vector<LibraryEntry> words;
        const auto add = [&](const char* title) { words.push_back(take(now, title, "", "", 1.0, false)); };

        add("Lofi Beats Chill");
        add("Lofi Beats Chill"); // The same title again must not count twice.
        add("Lofi Beats Chill");
        add("Chill Vibes Official Video");
        add("Lofi Study Beats");
        add("Study Vibes");
        add("Lofi Radio");
        add("18+ Demo");
        add("18+ Show");
        add("Solo Track");

        const auto all = commonWords(words, 20);
        check(sameLabels(all, { "lofi", "18+", "beats", "chill", "study", "vibes" }),
              "common words: most titles first, then A to Z, stop words and singletons gone");

        if (all.size() == 6)
        {
            check(all[0].count == 3, "lofi is in three distinct titles");
            check(all[1].count == 2, "18+ is in two titles");
            check(all[2].count == 2, "repeats of one title count once");
        }

        check(sameLabels(commonWords(words, 3), { "lofi", "18+", "beats" }), "the cap is honoured");
        check(commonWords(words, 0).empty(), "a cap of zero gives nothing");
        check(commonWords({}, 5).empty(), "no entries, no words");
    }

    //==========================================================================
    // Text.
    checkText(lengthText(0.0), "0:00", "zero length");
    checkText(lengthText(12.4), "0:12", "twelve seconds");
    checkText(lengthText(59.6), "1:00", "rounds up to the minute");
    checkText(lengthText(202.4), "3:22", "minutes and seconds");
    checkText(lengthText(2427.8), "40:28", "forty minutes");
    checkText(lengthText(3723.0), "1:02:03", "hours");
    checkText(lengthText(-5.0), "0:00", "negative length");
    checkText(lengthText(std::numeric_limits<double>::quiet_NaN()), "0:00", "NaN length");

    checkText(dayHeading("2026-12-22", now), "Today", "heading for today");
    checkText(dayHeading("2026-12-21", now), "Yesterday", "heading for yesterday");
    checkText(dayHeading("2026-12-04", now), "Fri 4 Dec", "heading in this year");
    checkText(dayHeading("2025-12-31", now), "Wed 31 Dec 2025", "heading in another year");

    checkText(monthName("2026-12"), "December", "month name");
    checkText(monthName("2026-01"), "January", "first month name");

    checkText(timeText(juce::Time(2026, 11, 4, 9, 5)), "09:05", "time is 24 hour and padded");
    checkText(whenText(juce::Time(2026, 11, 21, 21, 15), now), "Yesterday 21:15", "when, yesterday");
    checkText(whenText(juce::Time(2026, 11, 4, 9, 5), now), "Fri 4 Dec 09:05", "when, earlier");
    checkText(whenText(juce::Time(2026, 11, 22, 0, 0), now), "Today 00:00", "when, midnight");

    checkText(scopeName(scopeOf(ScopeKind::all), now), "All takes", "name of all");
    checkText(scopeName(scopeOf(ScopeKind::today), now), "Today", "name of today");
    checkText(scopeName(scopeOf(ScopeKind::yesterday), now), "Yesterday", "name of yesterday");
    checkText(scopeName(scopeOf(ScopeKind::lastWeek), now), "Last 7 days", "name of last week");
    checkText(scopeName(scopeOf(ScopeKind::year, "2026"), now), "2026", "name of a year");
    checkText(scopeName(scopeOf(ScopeKind::month, "2026-12"), now), "December 2026", "name of a month");
    checkText(scopeName(scopeOf(ScopeKind::day, "2026-12-04"), now), "Fri 4 Dec", "name of a day");
    checkText(scopeName(scopeOf(ScopeKind::title, "Alpha"), now), "Alpha", "name of a title");
    checkText(scopeName(scopeOf(ScopeKind::site, "YouTube"), now), "YouTube", "name of a site");
    checkText(scopeName(scopeOf(ScopeKind::withVideo), now), "With video", "name of with video");
    checkText(scopeName(scopeOf(ScopeKind::soundOnly), now), "Sound only", "name of sound only");
    checkText(scopeName(scopeOf(ScopeKind::tag, "Keeper"), now), "Keeper", "name of a tag");
    checkText(scopeName(scopeOf(ScopeKind::untagged), now), "Untagged", "name of untagged");

    //==========================================================================
    // Tags: the scopes, the filter, the TAGS tab and the search.
    {
        std::vector<LibraryEntry> tagged = lib;
        tagged[0].tags = { "Keeper", "Loop" };
        tagged[1].tags = { "Keeper" };
        tagged[2].tags = { "Lo-fi" };
        tagged[3].tags = { "Loop", "Lo-fi" };
        // 4 and 5 have none. The scan builds the search text with the tags in it; the fixture does it here.
        for (auto& entry : tagged)
            entry.searchText += " " + entry.tags.joinIntoString(" ").toLowerCase();

        check(inScope(tagged[0], scopeOf(ScopeKind::tag, "keeper"), now), "a tag scope matches without regard to case");
        check(! inScope(tagged[2], scopeOf(ScopeKind::tag, "Keeper"), now), "a tag scope leaves out a take without it");
        check(inScope(tagged[4], scopeOf(ScopeKind::untagged), now) && ! inScope(tagged[1], scopeOf(ScopeKind::untagged), now),
              "the untagged scope holds exactly the takes with no tag");

        Query query;
        query.scope = scopeOf(ScopeKind::tag, "Keeper");
        checkOrder(apply(tagged, query, now), { 0, 1 }, "the Keeper scope lists its takes, newest first");

        query.scope = scopeOf(ScopeKind::untagged);
        checkOrder(apply(tagged, query, now), { 5, 4 }, "the untagged scope lists the rest");

        query.scope = scopeOf(ScopeKind::all);
        query.filters.tags = { "Keeper" };
        checkOrder(apply(tagged, query, now), { 0, 1 }, "the filter keeps takes with the tag");

        query.filters.tags = { "Keeper", "Loop" };
        checkOrder(apply(tagged, query, now), { 0 }, "two ticked tags need both");

        query.filters.tags = { "Keeper", "Idea" };
        check(apply(tagged, query, now).empty(), "a tag no take shares with the other leaves nothing");

        check(Filters().any() == false, "no filter by default");

        Filters withTag;
        withTag.tags = { "Loop" };
        check(withTag.any(), "a ticked tag counts as a filter");

        // The search box finds a tag by name, through the text built from the sidecar.
        Query search;
        search.text = "keeper";
        checkOrder(apply(tagged, search, now), { 0, 1 }, "the search matches a tag name");

        // The TAGS tab: five known always, then others A to Z, then Untagged.
        const auto groups = tagGroups(tagged, {});
        std::vector<juce::String> names;
        std::vector<int> counts;

        for (const auto& group : groups)
        {
            names.push_back(group.label);
            counts.push_back(group.count);
        }

        check(names == std::vector<juce::String> { "Keeper", "Loop", "Vocal", "Drums", "Idea", "Lo-fi", "Untagged" },
              "tag groups: known in order, then other tags, then Untagged");
        check(counts == std::vector<int> { 2, 2, 0, 0, 0, 2, 2 }, "tag group counts, with zeros kept");
        check(groups.back().untagged && ! groups.front().untagged, "only the last row is the untagged one");

        // Counted under the filters, as the other tabs are.
        Filters videoOnly;
        videoOnly.videoOnly = true;
        const auto narrowed = tagGroups(tagged, videoOnly); // takes 1 and 3 have video
        check(narrowed[0].count == 1 && narrowed[1].count == 1 && narrowed.back().count == 0,
              "tag counts follow the filters");

        // Other tags merge across case and sort A to Z, ignoring case.
        std::vector<LibraryEntry> odd = { tagged[0], tagged[1], tagged[2] };
        odd[0].tags = { "zebra" };
        odd[1].tags = { "Zebra", "Apple" };
        odd[2].tags = { "banana" };

        const auto oddGroups = tagGroups(odd, {});
        check(oddGroups.size() == 9 && oddGroups[5].label == "Apple" && oddGroups[6].label == "banana"
                  && oddGroups[7].label == "zebra" && oddGroups[7].count == 2,
              "other tags: one row per name whatever the case, A to Z");
    }

    // The selection when the list is shown from the top: on the first screen it stays, further
    // down the first row takes over, so the selected take is always one that can be seen.
    check(selectionFromTop(0, 8) == 0 && selectionFromTop(7, 8) == 7, "a selection on the first screen stays");
    check(selectionFromTop(8, 8) == 0 && selectionFromTop(31, 8) == 0, "one below it gives way to the first row");
    check(selectionFromTop(-1, 8) == -1, "no selection stays none");
    check(selectionFromTop(31, 0) == 31, "with no height yet the row is left alone");

    // The heading at the three widths the centre column has in a 700, 760 and 884 px library
    // (244, 304 and 428), less the arrows (80) and the sort button (136). SHOW ALL is 90 wide,
    // CLEAR FILTERS 130, 4 between them.
    for (const auto column : { 244, 304, 428 })
    {
        const auto room = column - 80 - 136;
        const auto both = planHeading(room, 110, 90 + 4 + 130);

        check(both.actionsBelow, "the two actions drop to their own line when the text and they do not fit");
        check(90 + 4 + 130 <= column, "where the column holds both at full width");
        check(both.textWidth == juce::jmin(110, room), "and the text has the whole first line");

        const auto none = planHeading(room, 110, 0);
        check(! none.actionsBelow, "with no action showing there is no second line");
    }

    check(! planHeading(428 - 136, 110, 130).actionsBelow && planHeading(428 - 136, 110, 130).textWidth == 110,
          "an action that fits beside the text stays beside it");
    check(planHeading(-5, 110, 0).textWidth == 0, "no room is no room, not a negative width");

    // A list rebuilt in place, at the sizes the narrow layout really has: rows 44 high in a
    // 390 px list. Row 7 is picked and on screen; a rescan finds two newer takes above it.
    check(rowInView(0, 390, 44, 7) && ! rowInView(0, 390, 44, 9), "row 9 would be out of sight at the old offset");
    check(viewAfterRebuild(0, 390, 44, 7, 9) == 88, "so the list moves down by the two rows that arrived");
    check(rowInView(viewAfterRebuild(0, 390, 44, 7, 9), 390, 44, 9), "and the picked take is still on screen");
    check(9 * 44 - viewAfterRebuild(0, 390, 44, 7, 9) == 7 * 44, "at the height it was");

    // The last of 32 rows is picked with the list at its end, and the row above it leaves.
    {
        const auto end = 32 * 44 - 390;
        const auto after = viewAfterRebuild(end, 390, 44, 31, 30);

        check(after == end - 44, "a row leaving above moves the list up by one row, once");
        check(after <= 31 * 44 - 390, "which the shorter list can still scroll to");
        check(rowInView(after, 390, 44, 30) && 30 * 44 - after + 44 <= 390, "and the picked take is whole on screen");
    }

    check(viewAfterRebuild(880, 390, 44, 2, 4) == 880, "a picked take already scrolled away is left there");
    check(viewAfterRebuild(0, 390, 44, 7, -1) == 0, "a picked take that has gone moves nothing");
    check(viewAfterRebuild(0, 390, 44, -1, 3) == 0, "nor does there having been none");
    check(viewAfterRebuild(0, 390, 44, 3, 1) == 0, "the offset is never negative");
    check(! rowInView(0, 390, 0, 3), "a list with no row height has nothing in view");

    // The heading's name and count in the room the text really gets: 28 px in a 700 px library
    // with the arrows showing, 88 in a 760 one, 212 at the default window.
    {
        const auto tight = splitHeadingText(28, 45, 66);
        check(tight.nameWidth == 28 && tight.countWidth == 0, "the name takes what there is before the count takes any");

        const auto middling = splitHeadingText(88, 45, 66);
        check(middling.nameWidth == 45 && middling.countWidth == 0, "the name is whole, and the count is not drawn in part");

        const auto roomy = splitHeadingText(212, 45, 66);
        check(roomy.nameWidth == 45 && roomy.countWidth == 66, "with room for both, both are whole");

        check(splitHeadingText(-4, 45, 66).nameWidth == 0, "no room is no room");
    }

    if (failures == 0)
        std::cout << "  all library browse checks passed" << std::endl;

    return failures == 0;
}

#endif // QUARRY_LIBRARY_BROWSE_TEST_H
