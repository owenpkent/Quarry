#pragma once

#include <juce_core/juce_core.h>

#include "SampleLibrary.h"
#include "SampleMath.h"
#include "TakeTags.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <vector>

//
// Every decision the library browser makes that is not drawing: which takes a navigation row
// holds, what a search box matches, how the list is ordered, and what the arrows step to.
//
// Header-only and juce_core only, for the same reason SampleMath.h is: a page of components
// cannot be linked into a test runner, but a set of pure functions can, and these are the
// parts that go wrong quietly (a week that loses a day over a month boundary, a count that
// disagrees with the list it labels).
//
// There is no clock in here. Anything that needs "now" is handed it, so a test can pin the
// date and a view can pass the same instant to every call in one repaint. All reckoning of
// days, months and years is in local time, because "yesterday" means the user's yesterday.
//

namespace quarry::sampler::browse
{

enum class ScopeKind { all, today, yesterday, lastWeek, year, month, day, title, site, withVideo, soundOnly, tag, untagged };

/** One row of the navigation panel. `value` is the year "2026", month "2026-12" or day
    "2026-12-21" for the date kinds, the title or site for those kinds, the tag's name for a tag,
    and empty otherwise. */
struct Scope
{
    ScopeKind kind = ScopeKind::all;
    juce::String value;

    bool operator== (const Scope& other) const noexcept { return kind == other.kind && value == other.value; }
    bool operator!= (const Scope& other) const noexcept { return ! (*this == other); }
};

enum class LengthBand { any, underHalfMinute, halfToFiveMinutes, overFiveMinutes };
enum class Sort { newest, oldest, longest, name };

struct Filters
{
    bool videoOnly = false;
    LengthBand length = LengthBand::any;

    /** A take passes only if it has every one of these, so ticking a second tag narrows. */
    juce::StringArray tags;

    bool any() const noexcept { return videoOnly || length != LengthBand::any || tags.size() > 0; }
};

struct Query
{
    Scope scope;
    juce::String text;
    Filters filters;
    Sort sort = Sort::newest;
};

namespace detail
{
inline juce::String two(int value) { return juce::String(value).paddedLeft('0', 2); }

inline const char* const* shortMonths() noexcept
{
    static const char* const names[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    return names;
}

inline const char* const* longMonths() noexcept
{
    static const char* const names[] = { "January", "February", "March", "April", "May", "June", "July",
                                         "August", "September", "October", "November", "December" };
    return names;
}

// juce's getDayOfWeek counts from Sunday.
inline const char* const* shortDays() noexcept
{
    static const char* const names[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    return names;
}

inline const char* const* longDays() noexcept
{
    static const char* const names[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",
                                         "Saturday" };
    return names;
}

/** A day key taken apart. Valid only for "yyyy-mm-dd" with a real month. */
struct DayParts
{
    int year = 0, month0 = 0, day = 0;
    bool valid = false;
};

inline DayParts parseDayKey(const juce::String& key)
{
    DayParts parts;
    const auto tokens = juce::StringArray::fromTokens(key, "-", "");

    if (tokens.size() != 3)
        return parts;

    parts.year   = tokens[0].getIntValue();
    parts.month0 = tokens[1].getIntValue() - 1;
    parts.day    = tokens[2].getIntValue();
    parts.valid  = parts.year > 0 && parts.month0 >= 0 && parts.month0 < 12 && parts.day >= 1 && parts.day <= 31;
    return parts;
}

/** Noon, not midnight: a day's own instant that stays on that day whichever way daylight
    saving moves the clock around it. juce hands out-of-range days to mktime, which carries
    them across month and year ends, so "day - 3" needs no calendar of its own. */
inline juce::Time noonOn(int year, int month0, int day)
{
    return juce::Time(year, month0, day, 12, 0);
}

inline juce::Time noonOn(const DayParts& parts, int dayOffset = 0)
{
    return noonOn(parts.year, parts.month0, parts.day + dayOffset);
}

/** The key of `now` shifted by whole calendar days, never by 24 hour chunks. */
inline juce::String dayKeyOffset(juce::Time now, int dayOffset)
{
    const auto shifted = noonOn(now.getYear(), now.getMonth(), now.getDayOfMonth() + dayOffset);

    return juce::String(shifted.getYear()) + "-" + two(shifted.getMonth() + 1) + "-" + two(shifted.getDayOfMonth());
}

/** What a list is sorted by when it is sorted by name: lower case, with any leading
    punctuation ignored, so "[Live] set" and "\"Quoted\"" file among the letters. */
inline juce::String nameKey(const juce::String& title)
{
    auto text = title.toLowerCase();
    int start = 0;

    while (start < text.length() && ! juce::CharacterFunctions::isLetterOrDigit(text[start]))
        ++start;

    return text.substring(start);
}
} // namespace detail

//==============================================================================
inline juce::String yearKey(juce::Time when)
{
    return juce::String(when.getYear());
}

inline juce::String monthKey(juce::Time when)
{
    return yearKey(when) + "-" + detail::two(when.getMonth() + 1);
}

inline juce::String dayKey(juce::Time when)
{
    return monthKey(when) + "-" + detail::two(when.getDayOfMonth());
}

/** What a take is called. The song if the application said, or the tidied window title, then the application's
    name, then the file's own name, so a row is never blank. */
inline juce::String takeTitle(const LibraryEntry& entry)
{
    auto title = entry.mediaTitle.isNotEmpty() ? entry.mediaTitle.trim() : tidyWindowTitle(entry.windowTitle, entry.appName, entry.url);

    if (title.isEmpty())
        title = appDisplayName(entry.appName);

    if (title.isEmpty())
        title = entry.displayName();

    return title;
}

/** A site as a person writes it. siteLabelFromUrl gives the bare host label in lower case
    ("youtube"), which is right for comparing with a window title and wrong for reading. The few
    with a capital in the middle are named here; anything else gets a leading capital, which is
    right more often than not and never worse than none. */
inline juce::String siteDisplayName(const juce::String& label)
{
    static const std::map<juce::String, juce::String> known {
        { "youtube", "YouTube" }, { "soundcloud", "SoundCloud" }, { "tiktok", "TikTok" },
        { "bbc", "BBC" },         { "npr", "NPR" },               { "github", "GitHub" },
    };

    if (const auto found = known.find(label.toLowerCase()); found != known.end())
        return found->second;

    return label.substring(0, 1).toUpperCase() + label.substring(1);
}

/** Where it came from: the site when there was a URL, else the application, else "Unknown". */
inline juce::String siteOf(const LibraryEntry& entry)
{
    auto site = siteDisplayName(siteLabelFromUrl(entry.url));

    if (site.isEmpty())
        site = appDisplayName(entry.appName);

    return site.isEmpty() ? juce::String("Unknown") : site;
}

inline bool hasVideo(const LibraryEntry& entry)
{
    return entry.videoFile != juce::File();
}

/** The bands are closed at the top of the middle one: exactly 30 s and exactly five minutes
    are both "half a minute to five", so a take never sits on a boundary in two chips. */
inline LengthBand lengthBandOf(double seconds)
{
    if (seconds < 30.0)
        return LengthBand::underHalfMinute;

    if (seconds <= 300.0)
        return LengthBand::halfToFiveMinutes;

    return LengthBand::overFiveMinutes;
}

inline bool passesFilters(const LibraryEntry& entry, const Filters& filters)
{
    if (filters.videoOnly && ! hasVideo(entry))
        return false;

    for (const auto& tag : filters.tags)
        if (! taketags::has(entry.tags, tag))
            return false;

    return filters.length == LengthBand::any || lengthBandOf(entry.durationSec) == filters.length;
}

/** The last-week row is the seven calendar days ending today (today and the six before).
    Compared as day keys, built by calendar arithmetic, so it is right across a month or year
    end and unmoved by the clocks changing. */
inline bool inScope(const LibraryEntry& entry, const Scope& scope, juce::Time now)
{
    switch (scope.kind)
    {
        case ScopeKind::all:       return true;
        case ScopeKind::today:     return dayKey(entry.capturedAt) == dayKey(now);
        case ScopeKind::yesterday: return dayKey(entry.capturedAt) == detail::dayKeyOffset(now, -1);
        case ScopeKind::lastWeek:
        {
            const auto key = dayKey(entry.capturedAt);

            for (int back = 0; back < 7; ++back)
                if (key == detail::dayKeyOffset(now, -back))
                    return true;

            return false;
        }
        case ScopeKind::year:      return yearKey(entry.capturedAt) == scope.value;
        case ScopeKind::month:     return monthKey(entry.capturedAt) == scope.value;
        case ScopeKind::day:       return dayKey(entry.capturedAt) == scope.value;
        case ScopeKind::title:     return takeTitle(entry) == scope.value;
        case ScopeKind::site:      return siteOf(entry) == scope.value;
        case ScopeKind::withVideo: return hasVideo(entry);
        case ScopeKind::soundOnly: return ! hasVideo(entry);
        case ScopeKind::tag:       return taketags::has(entry.tags, scope.value);
        case ScopeKind::untagged:  return taketags::isUntagged(entry.tags);
    }

    return false;
}

/** The words a person might use for when a take was made, so "december", "fri", "21" or
    "yesterday" in the search box find it. Lower case, space separated. */
inline juce::String dateWords(juce::Time when, juce::Time now)
{
    const auto weekday = when.getDayOfWeek();
    const auto month = when.getMonth();

    juce::String words;
    words << detail::shortDays()[weekday] << " " << detail::longDays()[weekday] << " "
          << when.getDayOfMonth() << " "
          << detail::shortMonths()[month] << " " << detail::longMonths()[month] << " "
          << when.getYear() << " " << dayKey(when);

    const auto key = dayKey(when);

    if (key == dayKey(now))
        words << " today";
    else if (key == detail::dayKeyOffset(now, -1))
        words << " yesterday";

    return words.toLowerCase();
}

/** Every word typed must be found somewhere in the take: its text, its date words, or the
    words "video" and "sound". Words, not the phrase, so "chrome dec" finds a take from a
    different part of the sentence than the one the person remembers first. The media words
    match from their start only ("vid", not "o"): they are two words every take has one of,
    and a stray letter found inside them would match the whole library. */
inline bool matchesText(const LibraryEntry& entry, const juce::String& text, juce::Time now)
{
    auto words = juce::StringArray::fromTokens(text.toLowerCase(), " \t\r\n", "");
    words.removeEmptyStrings();

    if (words.isEmpty())
        return true;

    const auto searchable = entry.searchText.toLowerCase();
    const auto dates = dateWords(entry.capturedAt, now);
    const juce::String media = hasVideo(entry) ? "video" : "sound";

    for (const auto& word : words)
        if (! searchable.contains(word) && ! dates.contains(word) && ! media.startsWith(word))
            return false;

    return true;
}

/** Indices into `entries` of what to show. Typing searches the whole library and ignores the
    navigation, because someone searching does not know, or has forgotten, where it lives;
    the filters are different, since they are a stated condition and not a place. */
inline std::vector<int> apply(const std::vector<LibraryEntry>& entries, const Query& query, juce::Time now)
{
    const auto searching = query.text.trim().isNotEmpty();

    std::vector<int> shown;

    for (int i = 0; i < (int) entries.size(); ++i)
    {
        const auto& entry = entries[(size_t) i];

        if (! passesFilters(entry, query.filters))
            continue;

        if (searching ? ! matchesText(entry, query.text, now) : ! inScope(entry, query.scope, now))
            continue;

        shown.push_back(i);
    }

    // Newest first is the tie-break for every order, so equal takes never shuffle between
    // repaints and the oldest-first view is not just the newest one read backwards.
    const auto newerFirst = [&](int a, int b)
    {
        return entries[(size_t) a].capturedAt.toMilliseconds() > entries[(size_t) b].capturedAt.toMilliseconds();
    };

    const auto sameTime = [&](int a, int b)
    {
        return entries[(size_t) a].capturedAt.toMilliseconds() == entries[(size_t) b].capturedAt.toMilliseconds();
    };

    switch (query.sort)
    {
        case Sort::newest:
            std::stable_sort(shown.begin(), shown.end(), newerFirst);
            break;

        case Sort::oldest:
            std::stable_sort(shown.begin(), shown.end(),
                             [&](int a, int b)
                             {
                                 if (sameTime(a, b))
                                     return false;

                                 return ! newerFirst(a, b);
                             });
            break;

        case Sort::longest:
            std::stable_sort(shown.begin(), shown.end(),
                             [&](int a, int b)
                             {
                                 const auto da = entries[(size_t) a].durationSec;
                                 const auto db = entries[(size_t) b].durationSec;
                                 return da != db ? da > db : newerFirst(a, b);
                             });
            break;

        case Sort::name:
        {
            std::vector<juce::String> keys(entries.size());

            for (const auto index : shown)
                keys[(size_t) index] = detail::nameKey(takeTitle(entries[(size_t) index]));

            std::stable_sort(shown.begin(), shown.end(),
                             [&](int a, int b)
                             {
                                 const auto c = keys[(size_t) a].compare(keys[(size_t) b]);
                                 return c != 0 ? c < 0 : newerFirst(a, b);
                             });
            break;
        }
    }

    return shown;
}

/** How many takes a scope holds under the filters. The text is left out: the number beside a
    navigation row says what is in it, not what is left after a search. */
inline int countIn(const std::vector<LibraryEntry>& entries, const Scope& scope, const Filters& filters,
                   juce::Time now)
{
    int count = 0;

    for (const auto& entry : entries)
        if (passesFilters(entry, filters) && inScope(entry, scope, now))
            ++count;

    return count;
}

//==============================================================================
struct DayNode   { juce::String key; int count = 0; };
struct MonthNode { juce::String key; int count = 0; std::vector<DayNode> days; };
struct YearNode  { juce::String key; int count = 0; std::vector<MonthNode> months; };

/** The date outline: years, then months, then days, each newest first, only where a take
    survives the filters (an empty day is not worth a row). */
inline std::vector<YearNode> dateTree(const std::vector<LibraryEntry>& entries, const Filters& filters)
{
    // Keys are zero padded, so a map ordered descending by string is ordered by date.
    std::map<juce::String, int, std::greater<juce::String>> days;

    for (const auto& entry : entries)
        if (passesFilters(entry, filters))
            ++days[dayKey(entry.capturedAt)];

    std::vector<YearNode> tree;

    for (const auto& [day, count] : days)
    {
        const auto year  = day.substring(0, 4);
        const auto month = day.substring(0, 7);

        if (tree.empty() || tree.back().key != year)
            tree.push_back({ year, 0, {} });

        auto& y = tree.back();

        if (y.months.empty() || y.months.back().key != month)
            y.months.push_back({ month, 0, {} });

        auto& m = y.months.back();

        m.days.push_back({ day, count });
        m.count += count;
        y.count += count;
    }

    return tree;
}

struct Group { juce::String label; int count = 0; };

/** Distinct titles with how many takes each has, A to Z by the same key the name sort uses. */
inline std::vector<Group> titleGroups(const std::vector<LibraryEntry>& entries, const Filters& filters)
{
    std::map<juce::String, int> counts;

    for (const auto& entry : entries)
        if (passesFilters(entry, filters))
            ++counts[takeTitle(entry)];

    std::vector<Group> groups;

    for (const auto& [label, count] : counts)
        groups.push_back({ label, count });

    std::stable_sort(groups.begin(), groups.end(),
                     [](const Group& a, const Group& b)
                     {
                         const auto c = detail::nameKey(a.label).compare(detail::nameKey(b.label));
                         return c != 0 ? c < 0 : a.label.compare(b.label) < 0;
                     });

    return groups;
}

/** Distinct sites with their counts: the busiest first, since that is where most of a
    library's takes are, and A to Z among equals. */
inline std::vector<Group> siteGroups(const std::vector<LibraryEntry>& entries, const Filters& filters)
{
    std::map<juce::String, int> counts;

    for (const auto& entry : entries)
        if (passesFilters(entry, filters))
            ++counts[siteOf(entry)];

    std::vector<Group> groups;

    for (const auto& [label, count] : counts)
        groups.push_back({ label, count });

    std::stable_sort(groups.begin(), groups.end(),
                     [](const Group& a, const Group& b)
                     {
                         if (a.count != b.count)
                             return a.count > b.count;

                         const auto c = detail::nameKey(a.label).compare(detail::nameKey(b.label));
                         return c != 0 ? c < 0 : a.label.compare(b.label) < 0;
                     });

    return groups;
}

/** One row of the TAGS tab. An untagged row has no tag name of its own, so the view cannot take
    it for a tag someone happened to call "Untagged". */
struct TagGroup
{
    juce::String label;
    int count = 0;
    bool untagged = false;
};

/** The TAGS tab: the five known tags always, even with nothing under them, so the set is the
    same every time it is opened; then any other tag in use, A to Z; then Untagged. Counted under
    the filters and not the search text, exactly as the other tabs count. */
inline std::vector<TagGroup> tagGroups(const std::vector<LibraryEntry>& entries, const Filters& filters)
{
    // Keyed by lower case, so "Foo" on one take and "foo" on another are one row; the spelling
    // shown is the first one met.
    std::map<juce::String, TagGroup> counts;
    int untagged = 0;

    for (const auto& entry : entries)
    {
        if (! passesFilters(entry, filters))
            continue;

        if (taketags::isUntagged(entry.tags))
            ++untagged;

        for (const auto& tag : taketags::normalise(entry.tags))
        {
            auto& group = counts[tag.toLowerCase()];

            if (group.label.isEmpty())
                group.label = tag;

            ++group.count;
        }
    }

    std::vector<TagGroup> groups;

    for (const auto& known : taketags::knownTags())
    {
        const auto found = counts.find(juce::String(known.name).toLowerCase());
        groups.push_back({ known.name, found != counts.end() ? found->second.count : 0, false });
    }

    std::vector<TagGroup> others;

    for (const auto& [key, group] : counts)
        if (taketags::knownIndex(group.label) < 0)
            others.push_back(group);

    std::stable_sort(others.begin(), others.end(),
                     [](const TagGroup& a, const TagGroup& b)
                     {
                         const auto c = a.label.compareIgnoreCase(b.label);
                         return c != 0 ? c < 0 : a.label.compare(b.label) < 0;
                     });

    groups.insert(groups.end(), others.begin(), others.end());
    groups.push_back({ "Untagged", untagged, true });

    return groups;
}

//==============================================================================
/** The arrows step through time, so they mean something only on a scope that is a day or a
    month. */
inline bool canStep(const Scope& scope) noexcept
{
    return scope.kind == ScopeKind::day || scope.kind == ScopeKind::today
        || scope.kind == ScopeKind::yesterday || scope.kind == ScopeKind::month;
}

/** The neighbouring day or month that has takes in it. +1 is older, -1 is newer. Today and
    yesterday step as the days they are, and the result is then a plain day, so the arrows
    leave the shortcut rows behind rather than lighting two rows at once. A scope that is not
    itself in the tree (an empty today) steps to the nearest day in that direction. With
    nowhere to go the scope comes back unchanged. */
inline Scope stepped(const Scope& scope, const std::vector<YearNode>& tree, int direction, juce::Time now)
{
    if (! canStep(scope) || direction == 0)
        return scope;

    const auto byMonth = scope.kind == ScopeKind::month;

    juce::String current = scope.value;

    if (scope.kind == ScopeKind::today)
        current = dayKey(now);
    else if (scope.kind == ScopeKind::yesterday)
        current = detail::dayKeyOffset(now, -1);

    // Newest first, as the tree is.
    std::vector<juce::String> keys;

    for (const auto& year : tree)
        for (const auto& month : year.months)
        {
            if (byMonth)
                keys.push_back(month.key);
            else
                for (const auto& day : month.days)
                    keys.push_back(day.key);
        }

    const auto make = [byMonth](const juce::String& key)
    {
        return Scope { byMonth ? ScopeKind::month : ScopeKind::day, key };
    };

    if (direction > 0)
    {
        for (const auto& key : keys)
            if (key < current)
                return make(key);
    }
    else
    {
        for (auto it = keys.rbegin(); it != keys.rend(); ++it)
            if (*it > current)
                return make(*it);
    }

    return scope;
}

/** Words worth offering as a way into the library: ones that turn up in the names of more
    than one distinct take title. Counting distinct titles, not takes, so a song captured
    forty times does not make every word of its name look common. */
inline std::vector<Group> commonWords(const std::vector<LibraryEntry>& entries, int maxWords)
{
    static const std::set<juce::String> stop { "the", "and", "for", "you", "are", "with", "down", "going", "get",
                                               "things", "version", "prod", "feat", "official", "video", "audio" };

    std::set<juce::String> titles;

    for (const auto& entry : entries)
        titles.insert(takeTitle(entry));

    std::map<juce::String, int> titlesWithWord;

    for (const auto& title : titles)
    {
        std::set<juce::String> words;
        juce::String word;

        const auto flush = [&]
        {
            if (word.length() >= 3 && stop.count(word) == 0)
                words.insert(word);

            word = {};
        };

        for (auto character : title.toLowerCase())
        {
            if (juce::CharacterFunctions::isLetterOrDigit(character) || character == '+')
                word += character;
            else
                flush();
        }

        flush();

        for (const auto& w : words)
            ++titlesWithWord[w];
    }

    std::vector<Group> groups;

    for (const auto& [w, count] : titlesWithWord)
        if (count > 1)
            groups.push_back({ w, count });

    std::stable_sort(groups.begin(), groups.end(),
                     [](const Group& a, const Group& b)
                     {
                         return a.count != b.count ? a.count > b.count : a.label.compare(b.label) < 0;
                     });

    if (maxWords >= 0 && (int) groups.size() > maxWords)
        groups.resize((size_t) maxWords);

    return groups;
}

//==============================================================================
/** "0:12", "3:22", "40:28", "1:02:03". Rounded to the nearest second, because a row that
    says 0:00 for a 0.4 s take reads as empty. */
inline juce::String lengthText(double seconds)
{
    if (! std::isfinite(seconds) || seconds < 0.0)
        return "0:00";

    const auto total = (juce::int64) std::llround(seconds);
    const auto hours = total / 3600;
    const auto minutes = (total / 60) % 60;
    const auto secs = total % 60;

    if (hours > 0)
        return juce::String(hours) + ":" + detail::two((int) minutes) + ":" + detail::two((int) secs);

    return juce::String(minutes) + ":" + detail::two((int) secs);
}

/** "Today", "Yesterday", "Fri 4 Dec", or "Fri 4 Dec 2025" when it is not this year. */
inline juce::String dayHeading(const juce::String& key, juce::Time now)
{
    if (key == dayKey(now))
        return "Today";

    if (key == detail::dayKeyOffset(now, -1))
        return "Yesterday";

    const auto parts = detail::parseDayKey(key);

    if (! parts.valid)
        return key;

    const auto noon = detail::noonOn(parts);

    auto text = juce::String(detail::shortDays()[noon.getDayOfWeek()]) + " " + juce::String(parts.day) + " "
              + detail::shortMonths()[parts.month0];

    if (parts.year != now.getYear())
        text << " " << parts.year;

    return text;
}

/** "December" for "2026-12". */
inline juce::String monthName(const juce::String& key)
{
    const auto month0 = key.fromFirstOccurrenceOf("-", false, false).getIntValue() - 1;

    return (month0 >= 0 && month0 < 12) ? juce::String(detail::longMonths()[month0]) : key;
}

inline juce::String timeText(juce::Time captured)
{
    return detail::two(captured.getHours()) + ":" + detail::two(captured.getMinutes());
}

inline juce::String whenText(juce::Time captured, juce::Time now)
{
    return dayHeading(dayKey(captured), now) + " " + timeText(captured);
}

/** What the heading above the list says about the current scope. */
inline juce::String scopeName(const Scope& scope, juce::Time now)
{
    switch (scope.kind)
    {
        case ScopeKind::all:       return "All takes";
        case ScopeKind::today:     return "Today";
        case ScopeKind::yesterday: return "Yesterday";
        case ScopeKind::lastWeek:  return "Last 7 days";
        case ScopeKind::year:      return scope.value;
        case ScopeKind::month:     return monthName(scope.value) + " " + scope.value.upToFirstOccurrenceOf("-", false, false);
        case ScopeKind::day:       return dayHeading(scope.value, now);
        case ScopeKind::title:
        case ScopeKind::site:      return scope.value;
        case ScopeKind::withVideo: return "With video";
        case ScopeKind::soundOnly: return "Sound only";
        case ScopeKind::tag:       return scope.value;
        case ScopeKind::untagged:  return "Untagged";
    }

    return {};
}

//==============================================================================
// Two rules of the view that are arithmetic, kept here so they can be tested without a window.

/**
 * The row to select when the list is shown from its top. `keptRow` is where the take that was
 * selected has ended up (or the row chosen in its place), `pageRows` how many whole rows are on
 * screen. A selection on the first screen stays; one further down gives way to the first row,
 * because the list is at the top and a selected row nobody can see is what DELETE would remove.
 * With no height yet (`pageRows` of 0) nothing is on screen and the row is left alone.
 */
inline int selectionFromTop(int keptRow, int pageRows) noexcept
{
    return pageRows > 0 && keptRow >= pageRows ? 0 : keptRow;
}

/** True when any part of `row` is on screen in a list scrolled to `viewY`. */
inline bool rowInView(int viewY, int viewHeight, int rowHeight, int row) noexcept
{
    if (row < 0 || rowHeight <= 0)
        return false;

    const auto top = row * rowHeight - viewY;
    return top + rowHeight > 0 && top < viewHeight;
}

/**
 * Where a list rebuilt in place should be scrolled to. `rowBefore` is the picked take's row
 * before the rebuild and `rowAfter` its row now (-1 when it has gone). A picked take that was
 * on screen stays at the same height on screen, however many rows arrived or left above it,
 * so it cannot be carried out of sight by a change the person did not make. One that was
 * already out of sight was left there on purpose, and the list keeps its offset.
 */
inline int viewAfterRebuild(int viewY, int viewHeight, int rowHeight, int rowBefore, int rowAfter) noexcept
{
    if (rowAfter < 0 || ! rowInView(viewY, viewHeight, rowHeight, rowBefore))
        return viewY;

    return juce::jmax(0, rowAfter * rowHeight - (rowBefore * rowHeight - viewY));
}

/** How the heading's name ("Today") and count ("16 takes") share the text's width. */
struct HeadingText
{
    int nameWidth = 0;
    int countWidth = 0; // 0 when the count is not drawn
};

/**
 * The name comes first, because it says where you are and the navigation panel already shows
 * the count. The count is drawn whole or not at all: half a number is worse than none.
 */
inline HeadingText splitHeadingText(int room, int nameWanted, int countWanted) noexcept
{
    room = juce::jmax(0, room);

    const auto name = juce::jmin(nameWanted, room);
    return { name, room - name >= countWanted ? countWanted : 0 };
}

/** How the heading's text and its two actions (SHOW ALL, CLEAR FILTERS) share the line. */
struct HeadingPlan
{
    int textWidth = 0;         // what the name and the count get
    bool actionsBelow = false; // the actions take a line of their own under the heading
};

/**
 * `room` is the width the text and the actions have between them, `textWanted` the width of
 * the name and count, `actionsWidth` the width of whichever actions are showing (0 for none).
 * The actions are never squeezed out by the text: if both do not fit, the actions drop to
 * their own line and the text has the whole of this one.
 */
inline HeadingPlan planHeading(int room, int textWanted, int actionsWidth) noexcept
{
    room = juce::jmax(0, room);

    if (actionsWidth <= 0 || textWanted + 4 + actionsWidth <= room)
        return { juce::jmin(textWanted, room), false };

    return { juce::jmin(textWanted, room), true };
}

} // namespace quarry::sampler::browse
