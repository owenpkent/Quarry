# The Sample page library: one list, a navigation panel, and search by pointer

Status: being built on `feat/sample-library-browser`, on top of `fix/sample-take-names`.
The picture of the design is [library-redesign-6.html](library-redesign-6.html) (open it in a
browser; everything in it is clickable). Rounds 1 to 5 beside it are the options that were
turned down, kept as the record of why.

This document is the brief for the first pull request. It says what that pull request builds,
what it leaves for later, and the rules the code has to keep.

## Why

The library was a folder browser: a row per day folder, click in, click back out. With a few
months of takes it was hard to find anything, and nothing could be found by date, by what was
playing, or by where it came from without typing. The owner works with a pointer only, so
typing is the expensive route and has to be the optional one.

## What the whole design is (four pull requests)

1. **This one: the library.** Every take in one list. A navigation panel on its left, the
   picked take on its right, search and filters above. It replaces the folder browser inside
   the library's present rectangle. The sources rail does not change.
2. **The recorder strip.** The sources rail becomes a strip across the top of the page (window
   dropdown, picture switch, meter, RECORD) so the library takes the full width. It sits on the
   window-list pull requests (#45, #46, #47) because it rewrites the rail they change.
3. **Tags** (built on `feat/sample-tags`). Coloured tags kept in each sidecar's `tags`, a TAGS
   tab, a Tags filter. Decisions: the set is five fixed tags (Keeper, Loop, Vocal, Drums, Idea)
   with no editor, so the list cannot drift into "drum" and "drums"; they are stored as plain
   strings in the sidecar, with no index file and no setting, and a name this version does not
   know is kept and shown neutral rather than dropped; a filter means "has every tag ticked",
   so a second tick narrows.
4. **Tempo and key.** Shown per analysed take, Tempo and Key filters, sort by either.

Round 6 shows all four together. Where this document and the mockup disagree, this document
is right for pull request 1.

## Pull request 1 in detail

### Layout, inside the library's rectangle

```
+----------------------------------------------------------------------------+
| [ search box                                  ] [WORDS v] [VIDEO] [LENGTH v] |
+-----------+--------------------------------------------+-------------------+
| DATE NAME | [<] [>]  Today . 5 takes   show all  SORT v | picture           |
| FROM      +--------------------------------------------+ title (3 lines)   |
|           | TODAY   [pic] Title                   0:12 | length, when, site|
| All takes | 21:15         YouTube . video              | waveform          |
| Today     |         [pic] Title                   0:15 |                   |
| ...       | SUN 20  [pic] Chrome                  0:12 | [TRANSCRIBE]      |
| 2026    v |                                            | [SHOW IN FOLDER]  |
|  December | ...                                        | [DELETE]          |
+-----------+--------------------------------------------+-------------------+
```

- Navigation panel: 190 wide. Detail pane: 250 wide. The list takes the rest. Below a library
  width of 700 the detail pane is hidden and its three buttons move to a row under the list,
  where they are today, with one line above them naming the picked take (title, length and
  when). That line is what says which take DELETE will remove: the row in the list can be
  scrolled out of sight, the line cannot.
- **The window is about 1300 wide on this page** (chosen 2026-12-22 from
  [library-redesign-7.html](library-redesign-7.html), which draws the whole window at the
  app's true size). At Transcribe's width, about 1000, the library is under 700 wide while the
  sources rail is still beside it, so the detail pane never showed and a title was cut to a few
  characters. The window goes back to Transcribe's width when you leave the page. A display
  too small for 1300 gets as much as it has (a 1200 px work area gives about 1176), and never
  less than Transcribe's width. Rounds 1 to 6 were drawn about one and a
  half times too wide, with type too small: read their layout, not their sizes.
- **Nothing a pointer has to hit is shorter than 34 px.** That is this page's existing rule
  (`rowHeight` in `SamplePageView.cpp`). Navigation rows, tabs, the search box, the arrows and
  the chips are all 34. List rows are 44 (two lines of text).

### The navigation panel

Three tabs: **DATE**, **NAME**, **FROM**. Each lists places to go, with a count on the right.

- DATE: All takes, Today, Yesterday, Last 7 days, then a tree: year, month, day. Only years,
  months and days that hold takes are listed. A year or month row has a fold arrow in its left
  34 px: clicking the arrow folds or opens it and does nothing else; clicking the rest of the
  row shows that year or month and opens it. The current year starts open, every month folded.
- NAME: All takes, then every distinct take title, A to Z (leading punctuation ignored, case
  ignored), with how many takes share it.
- FROM: All takes, then every site or application takes came from, most takes first, then
  With video and Sound only.

Counts honour the filters that are on (VIDEO, LENGTH), so the panel never promises takes the
list will not show.

### Above the list

- The arrows step to the older (`<`) or newer (`>`) day when a day is showing (Today and
  Yesterday count as days) and to the older or newer month when a month is showing. They are
  hidden otherwise. An arrow with nowhere to go is disabled, not hidden.
- Then where you are and how many takes: "Today . 5 takes". With a search in the box:
  `Search: "piano" . 5 takes`. In a narrow column the name comes first and the count is left
  out when it does not fit whole; the panel still shows it. In a library of 700 to about 750
  wide with the arrows showing, even the name is cut short.
- "show all" returns to All takes. "clear filters" appears while VIDEO or LENGTH is on. When
  the column is too narrow for the text and these two side by side (it is, at the default window
  width, when both show), they take a line of their own under the heading and the
  list gives up one row. They are never the part that is squeezed out.
- SORT is a menu: Newest, Oldest, Longest, Name. A new order scrolls to the selected take.

### Search and filters

- The search box searches **every take**, whatever the navigation panel is showing, as today.
  Each word must be found in the take's `searchText` (name, application, window title, URL,
  tags) or in its date words (weekday, day of month, month name, year, ISO date, "today",
  "yesterday"), or be "video" or "sound".
- WORDS opens a menu: up to five recent searches (kept for the session), then up to twelve
  words that occur in more than one distinct title, each with its count. Picking a recent
  search replaces the box; picking a word adds it. This is search without typing.
- VIDEO is a toggle: only takes with a picture. LENGTH is a menu: Any, Under 30 s, 30 s to
  5 min, Over 5 min.
- Filters, the navigation panel and the search box combine.

### The list

- One row per take, newest first by default. A row: picture (50 x 28), the take's title, a
  second line "21:15 . YouTube . video", and the length as `m:ss` (`h:mm:ss` from an hour).
- Sorted by date, takes of one day form a band, drawn with the kit's banded-list idiom the
  sources list already uses (`listRowBackground` with band edges, a rule between bands). The
  day's name ("TODAY", "YESTERDAY", "FRI 4 DEC", with the year when it is not this year) is
  written in a 76 px gutter on the band's first row, and on whichever row is at the top of the
  view, so the day in view is always named. Clicking a day's name shows only that day.
- Sorted by length or name there are no bands, and the gutter holds each row's short date.
- The picture is the take's screenshot (`imageFile`), read and scaled off the message thread
  and cached. A take with no screenshot shows a small waveform tile.
- A take recorded in this session is tagged NEW until the page is closed.
- Selection is kept by file, not by row, so a rescan or a new filter does not lose it. If the
  selected take is filtered out, the first row is selected.
- **The take DELETE will remove is always named on screen.** The detail pane names it, and
  without the pane the line above the buttons does. That holds whatever the list does, so it
  does not depend on each way the list can change remembering to scroll.
- The list also keeps the selected row in sight where it can. A search, a filter or a place in
  the panel shows the list from its top: a selection on the first screen stays, and one
  further down gives way to the first row. A list rebuilt in place (a rescan, a take leaving)
  keeps the selected row at the same height on screen, however many rows arrived or left above
  it; a selected take the person had scrolled away from is left where it was.
- Rows can still be dragged out to another application as a copy (`TakeDrag.h`).
- Each row has an accessible name: title, when, length.

### The picked take

- Picture (aspect kept, up to 230 x 96), full title on up to three lines, then
  "0:12 . Today 21:15" and "YouTube . with video", then a waveform of the whole take
  (peaks read from the WAV off the message thread, cached for the last few takes).
- "ALL 3 TAKES OF THIS" appears when other takes share the title, and shows them: all three,
  so pressing it turns VIDEO and LENGTH off.
- TRANSCRIBE, SHOW IN FOLDER, DELETE: the three buttons the footer has today, with the same
  behaviour and roles. DELETE still moves the take to the recycle bin.
- **No PLAY button.** The mockup draws one. The page has no player today, by a recorded
  decision (`docs/SAMPLER.md`, "Auditioning came for free": a take is heard by opening it in
  Transcribe). Adding a player is a separate decision and a separate pull request.

### A new take

When a take is written the page rescans, and when the take appears it is selected, tagged NEW,
the search box, filters and sort are reset, and the list shows Today. It cannot land hidden.

### Empty states

- No takes at all: "No takes yet. Record something and it lands here."
- Nothing matches: "No takes match." with what is narrowing it and a CLEAR button.

## Code

- `Quarry/Source/Sampler/LibraryBrowse.h`: every decision above that is not drawing. Header
  only, `juce_core` only, namespace `quarry::sampler::browse`, unit tested in
  `Tests/library_browse_test.h`. No clock inside: "now" is always passed in.
- `Quarry/Source/Components/Views/SampleLibraryView.h/.cpp`: the component. It owns the
  search box, filters, navigation panel, list and detail pane. It is given the scanned entries
  and tells the page what was asked for (transcribe, reveal, delete). It includes no Windows
  header.
- `SamplePageView` keeps the scan (`_rescanLibrary`), the capture folder and the download
  controls, and loses the folder browser.

## Rules the code keeps

- A file name read from a sidecar is untrusted. Any path built from one goes through
  `SampleLibrary::siblingNamed` (the screenshot already does, in `parse`).
- Disk work happens off the message thread; results come back through
  `MessageManager::callAsync` holding a `Component::SafePointer`.
- Selection is by colour and a bar (WCAG 1.4.1), as elsewhere on the page.
- The library reads sidecars and nothing else. No index file, no database: Tributary's
  catalog builder should be able to read the captures folder and lose nothing.

## Left for later, on purpose

- Remembering the tab, the folded years, the sort and the filters between runs.
- Deleting several takes at once. Renaming a take.
- A player on this page.
- Splitting a recording when the window title changes, sound and picture both: planned in
  [title-split.md](title-split.md).
