# Quarry Sampler — Design

*Capture what this computer is playing, know exactly where it came from, keep it.*

Status: built and in use as of 2026-08-16, bar the items still marked open under *Build
order*. This is the page Quarry opens on, with Transcribe reached from a capture rather than
from a tab beside it.

**It was designed as standalone-only and is in the VST3 too, now on purpose.** Nothing checks
the wrapper type; the only guard is `#if JUCE_WINDOWS`. That began as an omission. It was
settled in 2026-11 by keeping the page in the plugin and fixing the parts that were wrong in a
host:

- "Everything" recorded the default endpoint, which in a host carries the host's own output and
  Quarry's audition voice. In a plugin it now records the machine minus the host's process
  tree, through process loopback's `EXCLUDE` mode, and the row says "Everything except
  <host>". On a Windows without process loopback it is refused with a reason. The standalone
  still records the endpoint.
- Destroying the page discarded a running take. A host closes a plugin window whenever it
  likes, so the take is now stopped and written to the library. The standalone does the same
  on quit.
- The session and window enumeration ran four times a second whether or not the list could be
  seen. It runs only while the page is showing.
- The editor sets its default size before the view asks for its own, not after.

None of this has been tried in a host yet.

Quarry's existing capture exists to feed a transcriber: it holds a take, converts it to
MIDI, and the audio is a by-product. The Sampler inverts that. The audio is the point, the
source is the metadata, and transcription is something you may never run.

---

## Decisions

| Question | Decision |
|---|---|
| Where it lives | The page Quarry opens on. Transcribe is downstream, reached from a capture |
| Capture isolation | Per-process WASAPI loopback by default, whole-endpoint as fallback |
| Trigger | Explicit record / stop. No rolling buffer, nothing runs until you press record |
| Concurrency | One source at a time |
| Format | 32-bit float WAV, bit-exact, no conversion at any point |
| Metadata | BWF + RIFF INFO chunks in the WAV, full record in a `.json` sidecar. No database |
| Source ID | Process + window title, browser tab URL, media session (track/artist), window screenshot |
| Layout | One folder per month: `Samples/2026-08/` |
| Naming | `Never Gonna Give You Up 2026-08-16 143052.wav` |
| Post-capture | Trim edge silence, measure loudness. No fades, no loop detection |
| Quarry analysis | Nothing automatic. Key, tempo and MIDI are one click, never a default |
| Semantic tagging | Deferred, with a schema slot reserved. See *Open: classification* |
| Library | One list of every take, read from the sidecars, with a navigation panel (date, name, source), search and filters, no index file. Can be turned off. A take drags out of the list onto a DAW track |
| Picture | Optional "Record the picture" switch: the take also films its window (or the main screen) to an mp4 with the same sound. Computer sound only, no microphone |

---

## Capture

### Per-process loopback

`ActivateAudioInterfaceAsync` against `VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK`, with
`AUDIOCLIENT_ACTIVATION_PARAMS.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK`
and `PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE`. Windows 10 2004 and later, so it
is a hard Windows-only feature and the page hides itself elsewhere.

**Targeting is always tree-based, and the alternative is not what it sounds like.**
`PROCESS_LOOPBACK_MODE` has exactly two values: `INCLUDE_TARGET_PROCESS_TREE` and
`EXCLUDE_TARGET_PROCESS_TREE`. There is no mode that captures one process without its
children, so the earlier worry about browsers rendering from a child process is moot: the
tree is the only unit of inclusion there is.

`EXCLUDE` is not the opposite of `INCLUDE` on the same target. It captures everything the
machine plays *except* that tree, which is a separate feature (record the machine but not
Discord, or not Quarry itself). It is not a fallback. The plugin build uses it for its
"everything" row, with the host's process tree as the one left out.

In practice the pid to target is the one the session enumerator reports, which is the
process that owns the render session. Measured: that pid captures Chrome correctly with no
parent-process resolution needed.

This path sits outside JUCE's device layer entirely. It is raw WASAPI on its own thread,
writing into a lock-free FIFO that the page drains. It never touches the standalone's own
audio device, exactly as the existing SOURCE strip is careful not to.

The format is caller-specified rather than negotiated, and the OS converts to whatever we
ask for rather than refusing: measured, asking for 48 kHz on a 44.1 kHz endpoint opens and
delivers 48 kHz. So ask for the **default endpoint's mix format** and no conversion happens
at all. Do not assume what that format is. This machine's endpoint mixes at 44.1 kHz, not
the 48 kHz the first draft of this document guessed.

### Fallback

Whole-endpoint loopback, which Quarry already has through the System Audio driver. Used
when the target predates process loopback, when a source cannot be resolved to a PID, or
when you deliberately want everything the machine is mixing. Attribution in that mode is
inferred and the sidecar says so (`isolation: "endpoint"`). This is the standalone's
"everything" row. In a plugin that row is the `EXCLUDE` capture described above, because the
endpoint there carries the host.

### The volume trap

Both loopback modes capture **after** an app's own session volume. A YouTube tab at 50%
bakes in 6 dB of loss that no format choice can undo. So the source picker reads each
session's volume via `ISimpleAudioVolume` and shows a warning next to anything below 100%,
with a one-click fix. This is the single most likely cause of a disappointing capture.

**Measured, and it is post-volume.** Halving Chrome's session volume halfway through one
continuous 12 second capture dropped the second half by 4.2 dB rms. Not the 6 dB a linear
halving predicts, because the material differs between halves and the slider ramps, but far
outside any natural variation and unambiguous in direction. The warning is required.

### Why focus does not matter

You do not need to watch the source while recording. Arm Chrome, press record in Quarry,
switch to Chrome, play, switch back, stop. Because the capture follows Chrome's process
tree rather than the endpoint, nothing you do in between (a notification, a Discord ping,
Quarry's own UI) lands in the file. The only cost is a few seconds of silence on the tail,
which the trim pass removes.

### What the spike measured

`tools/loopback_spike/` is a standalone console tool, no JUCE, that answers the questions
this design opened. Run `--list` for everything with an audio session, `--pid <n>` to
capture it. Results on this machine, 2026-08-16:

| Check | Result |
|---|---|
| Isolated capture of one app | Works. 6 s of Chrome, 5.99 s written, peak -5.68 dBFS, nothing else present |
| Wall-clock accuracy | 11.98 s written for 12.00 s, across three runs. No drift |
| Silence handling | A silent target still clocks: 220059 zero frames over 5 s, none flagged silent, no gaps |
| Non-mix rate | 48 kHz requested on a 44.1 kHz endpoint opens and delivers 48 kHz. Windows converts |
| Session volume | Post-volume. Halving mid-capture cost 4.2 dB rms |
| Endpoint mix format | 44.1 kHz here, so read it rather than assuming |

The silence result is the one that differs from endpoint loopback, whose header notes that
"nothing arrives while the endpoint is idle". Process loopback does deliver packets while
its target is silent, so the position-gap padding that path needs never fired here. Keep a
gap guard as insurance, expect it never to trigger.

---

## Source identification

Four signals, each degrading independently. Any one failing leaves the others intact, and
every field is nullable in the schema.

1. **Process and window.** `QueryFullProcessImageNameW` for the exe path, version-info for
   the friendly product name, `EnumWindows` filtered by PID for the largest visible
   top-level window, `GetWindowTextW` for its title. Cheap, always works.
2. **Browser tab URL and title.** UI Automation: `ElementFromHandle` on the browser window,
   then the omnibox Edit control's `ValuePattern`. The omnibox is native UI, so this does
   not require renderer accessibility. It is the most fragile signal here and breaks
   silently across browser updates, so it falls back to the window title without comment.

   Three things learned building it. Search `TreeScope_Subtree`, not `Descendants`: the
   omnibox is chrome, a few levels down, while a descendant search can walk into the
   rendered page and take as long as the page is large. Chrome hides the scheme, so the
   omnibox reads `youtube.com/watch?v=...` and the `https://` has to be put back for the
   sidecar to hold something pasteable. And the omnibox holds search queries as readily as
   addresses, so anything with a space in it is discarded rather than recorded as a URL.

   The cost worth naming: Chrome switches on renderer accessibility when a UIA client
   appears. That is paid by the browser, and it is why this is a deliberate call once at the
   start of a take rather than anything polled.
3. **Media session.** WinRT `GlobalSystemMediaTransportControlsSessionManager` gives title,
   artist and album for Spotify, browsers and most media apps. Read by `Sampler/NowPlaying`, on a
   thread of its own, and only for a take that is to be divided. Sessions are keyed by AUMID, which
   does not map cleanly to a PID, so the executable's name has to be one whole word of it, and a
   near-miss is no answer rather than a wrong one. Firefox signs with a number and is not
   recognised.
4. **Window screenshot.** `PrintWindow` with `PW_RENDERFULLCONTENT` first, falling back to
   Windows.Graphics.Capture for hardware-composited windows that come back black. Written
   as a `.png` beside the audio, downscaled to about 480 px wide.

The source picker lists **every window on the desktop**, with the ones currently making sound
at the top: `IAudioSessionManager2::GetSessionEnumerator` for the audible half, with a live
meter per row from `IAudioMeterInformation::GetPeakValue`, merged with an `EnumWindows` walk
for everything else. A filter box narrows it, matching on the application and on the window
title.

**Rank on the meter, not on the session state.** `AudioSessionStateActive` sounds like the
right sort key and is not: run the listing on this machine and Premiere, Resolve and a
wallpaper engine all report as active at a peak of exactly zero, holding a stream open
against the moment they need it. Of fifteen sessions, one was making sound. Sorting by peak
is what puts the row that matters first.

**Updated 2026-08-18: audible is an ordering, not a filter.** It used to be both, and a row
had to be making a sound to be listed at all. That got the common case exactly backwards. You
do not find a video and then decide to record it; you decide to record it and then press play,
and a picker that cannot see a paused tab makes you start the audio, race to Quarry, find the
row, and arm it, having already lost the opening. Process loopback never needed the target to
be audible: its stream is a clock, and a silent process delivers zero-filled packets at the
requested rate, so arming something quiet and waiting is supported rather than a trick. The
list is now everything you could point at, ordered by what is playing.

That trades a short list for a long one, so three things keep it usable: the filter box, one
row per window rather than per process (a browser with four windows is four rows, and the
title is what tells them apart), and exclusions for the things nobody means by "that window" -
owned and untitled windows, `WS_EX_TOOLWINDOW` palettes, the shell's desktop and its wallpaper
hosts, DWM-cloaked suspended UWP shells, and Quarry itself.

---

## Files

Three files per sample, sharing one stem, and a fourth when the take was filmed:

```
Samples/2026-08/Never Gonna Give You Up 2026-08-16 143052.wav
               /Never Gonna Give You Up 2026-08-16 143052.json
               /Never Gonna Give You Up 2026-08-16 143052.png
               /Never Gonna Give You Up 2026-08-16 143052.mp4   (only with picture)
```

Stem is `<Title> <YYYY-MM-DD> <HHMMSS>`. The time is to the second so that a name is used once: to
the minute, a take deleted and recorded again inside that minute took the first one's name, and
anything that remembered the file by its path would then point at other audio. The one hole left
is the hour that repeats when the clocks go back: two takes of one title exactly an hour apart in
that hour, the first deleted before the second is made, share a name.

The title is the media title if the page reported one, else the window title, with the leading
notification count taken off, then the last segment if it names the application, then one
segment if it is the site (when the URL is known), so
`(273) 18+ / Demo - YouTube - Google Chrome` becomes `18+ Demo`. A segment goes only when the
whole of it, as written, is a name and nothing else, compared character for character in any
script: `Band - YouTube Star - YouTube - Google Chrome` keeps `Band - YouTube Star`, and a last
segment of the site's name followed by a word in Japanese is kept whole. The application's name
is its process name (`Spotify`) or, for Chrome, Firefox and Edge, what that browser signs with
(`Google Chrome`); another browser's name stays in the title. A download's title is the item's
own and is not tidied at all. One case cannot be told apart: a title that itself begins with a
number in brackets reads as a notification count and loses it. It keeps its case,
spaces and Unicode letters; only characters a file name cannot hold (`<>:"/\|?*` and control
characters) become spaces, a run of dots becomes one dot (`Wait... What` is `Wait. What`, because
the library refuses a companion file with `..` in its name), and it is capped at 60 characters on
a word boundary. A name Windows reserves for a device gets an underscore in front
(`_NUL.demo 2026-11-21 130038`). With no title the stem starts with the capitalised application
name (`Chrome 2026-12-20 201105`), and with nothing known at all, `Take`.
Collisions are resolved with ` (2)`, ` (3)`. Existing files are never renamed, and the library
library reads every sidecar under the captures folder, so older captures in `Samples/2026-08/2026-08-16/` with the
`143052-chrome-...` style names still list. The library row and the status line show the tidied
window title; with none, the application's name (`Chrome`, also for an older `201123-chrome`),
and the file name only when neither is known.

### Why float WAV and not FLAC

Loopback hands us 32-bit float, and JUCE's WAV writer takes it natively: `bitsPerSample`
of 32 sets `usesFloatingPointData` and writes format tag 3, `WAVE_FORMAT_IEEE_FLOAT`. So
the file is byte-for-byte what Windows gave us, with no conversion step anywhere.

That deletes a mechanism rather than swapping a format. FLAC is an integer codec, so it
would have needed a true-peak scan, a decision about captures legally exceeding 0 dBFS, and
a reversible gain factor stored in the tags. None of that exists now. Nothing ever touches
the audio.

Three more reasons, in order:

1. **Ableton decodes FLAC to a temp file.** Live does read FLAC, and has for many
   versions, so this is not a compatibility problem. But the manual is explicit that to
   play a compressed sample "Live decodes the sample and writes the result to a temporary,
   uncompressed sample file". Every drag costs a decode and a temp copy, and the
   uncompressed audio ends up on disk regardless. That erases most of what FLAC was saving.
2. **Universal everywhere else.** Float WAV is read directly by every DAW, hardware sampler
   and command-line tool. FLAC support is good but not total, particularly on hardware.
3. **Consistent with Quarry**, whose SAVE TO bar already writes WAV.

The costs, stated plainly: about 3x the disk (23 MB/min stereo at 48 kHz, so a 30 second
sample is 11.5 MB against roughly 4 MB for FLAC), and embedded tags become a fixed
vocabulary rather than FLAC's arbitrary key/value pairs. The second costs nothing here
because the sidecar is the complete record and the thing the browser reads.

One guard this adds: WAV tops out at 4 GB, about 2.9 hours of float32 stereo. Explicit
record/stop will not reach that by accident, but a forgotten capture must be stopped rather
than allowed to produce a corrupt file.

The memory a take is held in sets a tighter limit than the file format does. A take stops by
itself at two hours (`SampleRecorder::maxTakeSeconds`, about 2.8 GB at 48 kHz stereo float) with
the stop reason "time limit". Audio past the cap is dropped, and what was captured up to it is
kept like any other stopped take.

**Why not 32-bit FLAC**, since it was asked: the bundled libFLAC is 1.4.3 and does support
32-bit integer encoding, but JUCE caps it. `juce_FlacAudioFormat.cpp` returns `{16, 24}`
from `getPossibleBitDepths()`, rejects anything else in `createWriterFor`, and clamps with
`jmin(24, bitsPerSample)` at the encoder call. Reaching 32 means patching a JUCE module and
carrying that patch forever, and it would not buy bit-exactness anyway, because 32-bit FLAC
is integer and float32's moving exponent cannot be represented in fixed point at any word
length.

### Post-capture

Runs on the captured buffer before the FLAC is written, both in-process and fast:

- **Trim edge silence** to a threshold, storing `trim.startSec`, `trim.endSec` and
  `trim.originalDurationSec` so the crop is legible after the fact.
- **Measure loudness**: sample peak, 4x-oversampled true peak, and integrated LUFS
  (BS.1770-4, K-weighted and gated). Written to tags, applied to nothing.

Explicitly not doing: edge fades, loop-point detection, normalization.

---

## Metadata schema

Written into the WAV via JUCE's `WavAudioFormat` metadata map, and in full to the JSON
sidecar. The WAV carries a flattened human-readable subset so the file self-describes
anywhere: BWF `bext` for description, originator and origination date/time, and RIFF INFO
for title/artist/comment/software. The sidecar is the complete record and the thing the
browser reads.

**No DAW will read any of it.** Ableton in particular ignores ACID chunks outright (its own
docs say ACID loop tags "can not be used in Live"), reads no embedded tempo or key from any
format, and instead runs its own analysis into a `.asd` sidecar it writes next to the
sample. So embedded tags are for other tools and for the file being self-describing when it
travels, never a channel to Live. Expect `.asd` files to appear alongside our `.json` and
`.png` in every sample folder.

JUCE's WAV writer does expose the ACID chunk (`acidRootNote`, `acidTempo`, `acidBeats`,
`acidOneShot`), which FL Studio, Cubase, Studio One and Reaper do read. Worth filling in if
analysis ever becomes automatic, worth nothing for Ableton.

```jsonc
{
  "schema": 1,
  "capturedAt": "2026-08-16T14:30:52+01:00",
  "source": {
    "isolation": "process",          // "process" | "endpoint"
    "processName": "chrome.exe",
    "processPath": "C:/Program Files/Google/Chrome/Application/chrome.exe",
    "productName": "Google Chrome",
    "pid": 18244,
    "windowTitle": "Rick Astley - Never Gonna Give You Up - YouTube",
    "url": "https://www.youtube.com/watch?v=dQw4w9WgXcQ",
    "sessionVolume": 1.0,            // warn on capture if < 1.0
    "screenshot": "Never Gonna Give You Up 2026-08-16 143052.png"
  },
  "media": {                          // null when no SMTC session matched
    "title": "Never Gonna Give You Up",
    "artist": "Rick Astley",
    "album": "Whenever You Need Somebody"
  },
  "audio": {
    "sampleRate": 48000,
    "channels": 2,
    "format": "wav-float32",
    "bitDepth": 32,
    "durationSec": 12.44,
    "peakDb": -1.2,
    "truePeakDb": -0.9,
    "lufs": -14.3
  },
  "trim": { "startSec": 0.31, "endSec": 12.75, "originalDurationSec": 13.02 },
  "video": {                          // only when the take was filmed, see "The picture"
    "file": "Never Gonna Give You Up 2026-08-16 143052.mp4",
    "width": 1920, "height": 1080, "fps": 60, "durationSec": 13.05
  },
  "analysis": null,                   // key / tempo / MIDI, filled only on request
  "classification": null,             // reserved, see below
  "tags": []                          // Keeper, Loop, Vocal, Drums, Idea; any other name is kept
}
```

`schema` is versioned from day one because the two null blocks are going to be filled. The
`video` block is additive, absent rather than null when there is no picture, and does not bump
it: a reader that has never heard of it ignores it, and `SampleLibrary` reads it tolerantly.

---

## The page

The page the window opens on. Transcribe is what existed before, untouched, and is now
somewhere a capture takes you rather than a peer: loading one hands it to the transcriber and
follows it there, and `< SAMPLES` in the toolbar is the way back. Sample is:

- **Source picker**: apps currently making sound, each with a live meter and a volume
  warning. An "everything" row selects the endpoint fallback in the standalone. In a plugin it
  reads "Everything except <host>" and records the machine minus the host's process tree.

  **One row per window, not per application.** Two browser windows are one process, and
  nothing about a pid says which of them made the sound. Asking the process and guessing
  backwards to a window picked whichever happened to be a few pixels wider, so the capture
  got named after the wrong tab. The rows are windows now and the choice travels into
  `SampleRecorder::start`, which is the same shape OBS uses and for the same reason. Note this
  fixes the *label*, not the audio: two windows of one process share one stream, and no
  per-window capture exists to be had.

  **Only the window that was picked is ever described or filmed.** The page's
  `ListedWindows` tags every window (`WindowTag`, below) the first time the list shows it, and keeps
  that tag for as long as the window is open. The tag's number, its mark, is part of the key of the
  row and of the dropdown's item, so an item in a menu that has been open for a while still means the
  window it was made from. Picking asks for that mark (`ListedWindows::choose`): a window that has
  taken over the handle has another one, and the pick is refused and the last one stays. Nothing is
  tagged at the click. The cost is one small property on every window that is listed, taken off
  when Quarry closes. The `ChosenWindow` that comes back is what the page, `SampleRecorder` and
  `ScreenRecorder` all use for the title, the address, the screenshot, both sides of
  `CreateForWindow`, and the titles a take is divided by. Nothing else is a source of any of them,
  and there is no code left that looks for a likely window. A window that cannot be tagged is
  recorded as sound only, and the status line says why. It has no mark, so its handle and its process
  are all that can be checked of it.

  Windows without a title are not listed, because nothing could be said of them. The picked one is the
  exception: its title can go blank while something loads, and it stays picked and can be recorded.

  The application's name is printed once against the first of its windows rather than down
  every row, where it was a column of identical cells.
- **Record / stop**, plus a stereo level and elapsed time. Space and `r` are the same click
  as the button, caught in `QuarryMainView::keyPressed` while this page is showing; a held key
  is one click and not one per key repeat (`KeyRepeatLatch`), and a focused text box keeps its
  own space. The meter runs on its own 60 Hz
  tick rather than the source enumeration's 250 ms, because a level that updates four times a
  second reads as a run of jumps; it rises at once and falls on a 320 ms time constant, in
  real elapsed time so a late frame does not make it lurch. Two lanes, because one bar cannot
  tell a centred signal from one that has quietly lost a channel.
- **What is picked when you have not picked anything.** Quarry picks what is playing, once: the
  loudest process that makes a sound at that moment, and of its windows the one in front, because a
  browser playing in one of several windows does not say which. The status line says so ("Ready to
  record ... because it is playing"). The pick then stays, whatever else plays, until that window
  closes. A window that is hidden is still the pick, and Record waits for it. A paused video played
  again is recorded from the same window, also when the browser plays it from another process and has
  another window in front by then. When the window closes, Quarry picks what is playing again.
  Only a window is picked. A player that has none, as in the system tray, is picked by a click in the
  list, and Windows' own sounds cannot be recorded on their own at all. Picking anything yourself, a
  window or everything, ends this until Quarry's window (or the plugin's) is opened again, and not
  when you come back from Transcribe: when a window you picked closes, the page asks for another and
  nothing takes its place. A take in progress never changes source, and what the status line says of
  the last take is not replaced. The rule is `SourceOrder::autoPick`, tested in
  `Tests/source_order_test.h`.
- **The captures**, which can be turned off. Hidden, the window shrinks to the source picker,
  the picker becomes a dropdown, and Quarry is a small capture tool; the choice is remembered.
  Shown, the window is wider than Transcribe's (about 1300, or the old width on a display
  too small for that) and goes back when you leave the page. It is one list of every take,
  read from the sidecars under the captures root on a
  background thread and published back to the message thread. The design and the reasons are
  in [design/library-browser.md](design/library-browser.md); in short:

  - **A navigation panel** on the left with four tabs. DATE lists All takes, Today,
    Yesterday and Last 7 days, then a tree of year, month and day that folds (only places that
    hold takes are listed). NAME lists every distinct title, A to Z. FROM lists every site or
    application, busiest first, then With video and Sound only. Each row has its count.
  - **Search** is one box over titles, sites, URLs, tags and dates ("december", "fri", "21",
    "yesterday"), across every take whatever the panel shows. Multiple words narrow. WORDS
    opens a menu of recent searches and of words common to several titles, so a search can be
    made without typing. VIDEO (only takes with a picture) and LENGTH (under 30 s, 30 s to 5
    min, over 5 min) are filters that combine with the panel and the search; SORT is newest,
    oldest, longest or name.
  - **The list**: a picture (the take's screenshot, or a small waveform tile), the title, a
    second line with the time, the site and whether there is video, and the length. Sorted by
    date, a day is a band with its name in a gutter, and the name follows the scroll; clicking
    it shows that day. Arrows above the list step to the older or newer day or month.
  - **The picked take** on the right: a larger picture, the full title, when and where, a
    waveform of the whole take (peaks read off the message thread), ALL N TAKES OF THIS when
    several share a title, and TRANSCRIBE, SHOW IN FOLDER and DELETE (to the recycle bin).
    TRANSCRIBE hands the file to the other page and is the entire reason for living inside
    Quarry. Below 700 px the pane goes and the buttons sit under the list.
  - **Tags.** Five coloured tags, Keeper, Loop, Vocal, Drums and Idea, ticked with pills under
    the picked take's waveform (or the TAGS button under the list when the pane is gone), shown
    as a dot per tag in each row. They are written straight into the sidecar's `tags` array,
    replacing only that property through a temporary file in the same folder, so everything
    else in the sidecar survives and a scan never reads half a file. A tick is applied to the
    tags the file holds at that moment, not to the list on screen, so a view that is out of
    date cannot write away a tag it has not seen. Saves to one take happen one at a time,
    across every Quarry that can see it (the app, the plugin in any number of hosts, other
    machines on a shared folder): each holds a hidden file beside the sidecar,
    `take.json.lock`, which the file system lets one writer open at a time and deletes when it
    is closed, also when the process holding it ends. The file is only ever created, never
    opened, so a file of that name that something else left there is never deleted (that take
    cannot be tagged until it goes). A second writer is never made to wait: its pill goes back
    and the status line says another Quarry is saving that take's tags, so the person clicks
    again; when that click saves, the message is replaced with "Saved the tags for ...", so it
    cannot be followed a second time. A named lock was tried first and taken out, because a name is
    made from a path and one folder has several (a short name, a mapped drive), and because
    waiting for it held the page for two seconds; the file is the same file whatever it is
    called. Only the Windows build has the Sample page, so only it writes tags. The new file
    is read back before it replaces the old one,
    and anything but an exact copy is refused, so a full disk cannot leave an empty sidecar
    where the record was. A save that fails puts the pill back and says so in the status line,
    which holds the message for six seconds while a take is being recorded. The write is on
    the message thread: a read-only sidecar is refused at once and a failed swap gives up
    within 60 ms, but a captures folder on a stalled network share holds the page up, as it
    does for delete. A name in a sidecar that is not one of the five is kept and shown in a
    neutral colour; a take can carry any number of them, and controls are built for the first
    few only (12 pills, 40 menu items). A take whose tag was just unticked stays in the list
    it no longer matches while it is selected, so the tick can be put back, and leaves when
    another take is picked. A fourth tab, TAGS, lists them with counts, and the TAGS chip
    filters to takes that have every tag ticked.
  - **A new take** lands selected and tagged NEW, with the search, filters and sort reset and
    the list showing Today, so it cannot arrive hidden.

  **A take drags out of the list.** Press a take row and drag it past the edge of the window,
  and it becomes a file drag of the take's audio, to drop on a track in Ableton or into any
  app that takes a file. It is offered as a copy, never a move, so the take and its sidecar
  stay where they are. The list starts an
  ordinary JUCE drag carrying the path and the page, a `DragAndDropContainer`, turns it into a
  file drag once the pointer is outside every Quarry window; the decisions are in
  `Sampler/TakeDrag.h`. Not tried in Ableton by hand yet, from the standalone or the VST3.

  **One list with a panel, rather than a folder browser.** The first version walked the dated
  folders (a month, then a day, then the takes) and a search flattened them. With a few months
  of takes that made it hard to find anything without typing, so the folders are no longer the
  interface: a take is found by date, by name or by where it came from, by pointing. The
  folders on disk are unchanged and still hold the files.

  **There is no database, and that is a decision.** The sidecars are the record; the index
  is built from them and can be thrown away and rebuilt. Delete a capture in Explorer and it
  is gone from the browser too, with nothing left pointing at a file that is not there,
  which is the failure a database would have had.

  **Auditioning came for free.** The Transcribe page already owns a player, so handing a
  capture to it plays the capture. A browser with its own audio device would have been a
  second device open in a standalone that already has one.

Mouse-only, to the line's standard. Text search is there but never the only route to
anything: the date, name and source panel, the WORDS menu, the filters and the sort are all
click targets, so a full session can happen without the keyboard.

**The reverse is not true, and an audit on 2026-08-16 said so.** A full session cannot yet
happen without the mouse, and the page is largely closed to a screen reader:

- The source list does not implement `ListBoxModel::getNameForRow`, so its rows announce as
  "Row 1", "Row 2", which is JUCE's default; the window titles that are the entire point of the
  per-window rows are invisible to assistive technology. The library's two lists do have names
  (a take's title, when and length; a navigation row's label and count).
- ~~`< SAMPLES` is `setWantsKeyboardFocus(false)` and has no shortcut, while the TRANSCRIBE
  button that sends you there is focusable. That is a one-way door for a keyboard user.~~
  Fixed since: `Esc` on Transcribe goes back while the button is showing.
- `m`, `c`, `Shift+Space` and `Shift+Backspace` in `QuarryMainView::keyPressed` trigger
  Transcribe's buttons unguarded, and `triggerClick()` works on a hidden one. From the Sample
  page they reach into Transcribe. Space and `r` used to as well; on this page they are now
  RECORD.
- The selection block, the status line, the column headings and the meter are `drawText`
  calls rather than components, so none of the state they carry reaches a screen reader.

The dropdown in the narrow window is the exception and is the most accessible control on the
page, because JUCE's `ComboBox` carries its own name, value and expanded state. Its arrow keys
open the menu rather than stepping the shown item, so the keyboard chooses through the same
checked menu as the mouse (`PickChooser.h`): a box that named one source while Record took
another was the alternative.

---

## The picture

The page has a **Record the picture** on/off switch (remembered, changeable between takes only). With it
on, a take also records the picked window's picture to `<stem>.mp4` beside the wav, with the
same computer sound as its soundtrack. For "Everything" it records the main screen. No
microphone is involved. A source with no window (the tooltip says so) records sound only, and
the status line says so too.

How it works (the method was proven in `tools/screen_spike`; the code is
`Sampler/ScreenRecorder.cpp`, Windows APIs only):

- Windows.Graphics.Capture delivers frames only when the window changes. A pacing thread on
  `QueryPerformanceCounter` ticks at exactly 60 fps and submits the newest frame each tick,
  repeating it when nothing changed, so the file is constant frame rate.
- H.264 and AAC through a Media Foundation sink writer, hardware encoder first, then software,
  then a CPU read-back path if the GPU sample path cannot start. Size is fixed from the first
  frame (even sides, at least 16 px); a window resized mid-take is clipped or padded black. The
  copy into the encoder is bounded by the size of the captured surface as well as the content
  size, because a surface keeps the size of the capture pool until the pool is recreated, which
  happens only after the first frame at a new size; that frame copies what fits.
  Bitrate is about 0.05 bit per pixel per frame, held between 4 and 30 Mbps.
- The mp4 is written to a hidden `.quarry-picture-*.mp4.part` file in the capture folder and
  renamed beside the wav when the take is filed, so the library scan never sees a half file.
- Once it is finished it is never deleted, whatever happens to the wav: a full disk, a folder that
  cannot be made, no sound at all. It has one owner at a time. `ScreenRecorder` has it until
  `finish()`, and `SampleRecorder::stop()` from then on, which files it or renames it to
  `Recovered picture <date> <time>.mp4` in the capture folder (`keepPicture`), and the status line
  names it. What was not saved, that name and why the recording stopped come before anything of any
  length, because the line has room for two rows. Pointing at it shows all of it, with the paths
  (`filedDetails`, `StatusTip`). Such a file has no sidecar, so it is not in the library. The page
  deletes nothing after Stop. Both moves go through `moveWithoutReplacing`, which the file system
  refuses when the name is taken, so two pictures finished at one moment cannot replace each other.
  It does not copy: if a month's folder is really on another drive, the picture stays in the
  capture folder under its recovered name.

**The sound is the wav's own samples, and it is never edited.** `SampleRecorder` forwards each
block to the picture recorder, which counts samples and nothing else:

- Timestamps come from the running sample count. Samples are never dropped or reordered once
  the stream has started.
- The first block after the picture's start is aligned once: leading silence if it began after
  the start, or its head dropped if it began before. "Began" is when it was captured, which the
  loopback streams report with each block (`LoopbackBlockTime`, from GetBuffer's counter
  position), and not when it was handed over. The distinction matters for the silence a stream
  makes up after an idle gap: it arrives in a burst, dated by counting back from the sound that
  follows it. The part before the picture's start is trimmed off on the capture thread, as the
  block arrives and before anything else is decided about it, so it is gone whether or not the
  worker has already begun filling a stall; the sound resumes where it did on the clock.
- After that silence is inserted only when the source has delivered nothing for half a second,
  which means it stalled (endpoint loopback does whenever nothing is playing). A sound card
  whose clock merely runs slow keeps delivering, so it is never filled. Sound that runs ahead
  is never trimmed. At the end the sound is padded with silence to where the picture ends.
- A stalled source closes its own gap when it wakes, by handing over the missed silence before
  the sound. That silence is already in the track, so the same amount is left out of what
  arrives. Only blocks of pure zeros are ever shortened, and the first block with sound in it
  ends the accounting.
- The encoder takes 44.1 or 48 kHz. Any other mix rate is resampled to 48 kHz on the worker
  thread with a windowed-sinc interpolator.

**Stopping.** The sound stops first. Pressing Stop (or closing the editor) tells the picture to
stop accepting audio and ends the audio take (`ScreenRecorder::requestStop`,
`SampleRecorder::endCapture`), and only then is the picture finished and the take filed
(`ScreenRecorder::finish`, `SampleRecorder::stop`). Finishing can be slow, because the encoder
drains and the worker may still be waiting for a first frame, and the wav must not keep sound
that arrived while it did. The wait for the first frame ends at once on a stop request, not
after its two seconds. The wav and the mp4 are still filed together.

The picture runs on its own worker thread and never touches the audio take: if it cannot start
or dies (the window closed, the encoder failed), the status line says "picture stopped" and the
wav carries on.

Known limits:

- The mp4 is lost if the app dies mid-take. The wav rules are unchanged: still held in memory
  and written on stop.
- The wav is trimmed to where the sound is, the mp4 is not, so the two do not start together.
- HDR screens are untested. Protected video (DRM) records black.
- "Everything" records the main screen. The monitor is not yet choosable.
- A minimized window cannot be recorded; the take is refused for the picture and records sound
  only.

---

## Dividing a recording by window title

The page has a **Split when title changes** on/off switch under Record the picture (remembered, changeable
between takes only, off by default). With it on, a take of one picked window becomes one take for
each song. Everything, a source with no window, a window that will not
take a tag and a take with the picture on all stay one take, and the status line says why while it
records. The design is `docs/design/title-split.md`.

**What counts as a change.** A browser's title is the tab in front and not the tab playing, so where
it can the take goes by what the application tells Windows it is playing (`Sampler/NowPlaying`):

- Until the application says something, the take goes by the window's title. From then on it goes by
  the song alone, and never falls back, so changing tabs does nothing. Paused, or between two songs,
  is not a change.
- What is heard in the first two seconds is what the take started with, not a change. So is the first
  title or song of a window whose title was blank when Record was pressed, however late it comes.
- A take that goes by the song is named by artist and song, and has nothing of the window: no title,
  no address, no screenshot. Windows says which application plays it, and nobody says which of its
  pages does. A page whose title has the song's in it can still be another page. A song's name is
  kept whole: only a window's title has the application's or the site's name taken off its end.
- A take that goes by the window's title is named by it, and has no address or screenshot either, not
  even the first. Two tabs can have the same title, so nothing shows that the page read is the page
  that was picked. While a take is being divided neither is read at all. A take that stays whole
  although the switch is on is described like any other.
- Songs are told apart by artist and title together, and called by both. The artist is left out only
  when the title already says who it is (`titleNamesArtist`): a dash in it is not enough. Search
  also finds a take by the artist as the application gave it.
- The status line says which it goes by: "(now playing)" or "(window title)". Once the window has
  closed it says that the rest stays in this take.
- If the picked window has closed before Record is pressed, nothing is recorded and the page asks for
  another pick. It does not go on with another window of the same application. Of a window that
  could not be tagged only its handle and its process can be checked, so if that process has opened
  another window with the same handle, the recording does start, as sound only.
- The record is the application's, not the window's. With two tabs playing at once it can be either,
  and both are in the sound. A long advertisement can be a take of its own.

The window is the `ChosenWindow` the page made when its row was clicked, whether the switch is on or
not: see the source picker, above.

After `SampleRecorder::setSplitting(true)`, and with a window that could be tagged, the page's timer
calls `watchTitle()` while that window is recorded, and `stopPieces()` files one take for each thing it showed.

- `Sampler/TitleSplit.h` decides: `TitleWatch` turns titles into marks, `planPieces` turns marks
  into pieces. No clock and no Windows, tested in `Tests/title_split_test.h`.
- `Sampler/TakeAudio.h` holds the sound in blocks and reads any stretch of it in place.
  `Sampler/TakeFiler.cpp` turns a stretch into files. An ordinary take goes the same way.
  The wav's name is claimed by making the file (`claimName`), in one step that fails when the name is
  taken, and the take's other files go by it. So whatever a take writes, repairs or deletes is its
  own, also when the app and a plugin save the same title in the same second.
- One definition of silence (`silenceFloor`, half a 16-bit step) decides both what is not filed and
  what is trimmed off a recording whose title changed, so every sample that reaches it is in exactly
  one wav. A recording without a title change keeps the ordinary trim, 60 dB below its own peak.
  The cost is that faint noise at the edge of a piece stays in it.
- `PinnedWindow` in `Sampler/SourceIdentity` is how the title is watched, and how an undivided take is
  described. It never falls back to another window.
- Windows gives a closed window's handle to another, even of the same process with the same title.
  So `WindowTag` puts a property on the window (`SetPropW`), which Windows takes away with the window
  and gives no new one. Every reading is followed by a look for the tag, and counts only if it is
  there. The tag is put on once, when the list first shows the window, and never again. A window that refuses
  it, as one running as administrator does, is recorded as sound only and not divided.
- `NewestJob` asks what is playing on a thread nobody waits for. One still running when its take ends
  is left behind to end by itself, after half a second's grace. Each take has its own.
- Each piece's sidecar has a `split` object: `recording` (shared by the pieces), `index`, `count`,
  `startSec` and `endSec` in the original recording, before trimming. Additive, so the schema
  number stays at 1.

`SamplerSmoke split` checks the whole path against a real playback device, by recording itself.
`SamplerSmoke playing` does the same with Windows told what is playing, while the window's title is
of something else.
`SamplerSmoke reuse` closes the window being recorded, makes Windows really give its handle to
another, and checks that nothing of that one is read, that the video would not take it, that a
new recording of it is refused, and that a menu item made for the first does not pick the second. It takes about half a minute.
`SamplerSmoke picture <empty folder>` stops a recording whose sound cannot be written, and checks that its
finished picture is still there.
`SamplerSmoke long 10` reports the memory it takes to file ten minutes.

---

## Two things a security pass changed

Both were found reviewing this work before it was proposed, and both are recorded here
because they are decisions about what the product may do, not bugs that happened to be fixed.

**A sidecar's filenames are not trusted.** The `screenshot` field names a file, and that name
arrives inside a file which the whole sidecar design expects to travel between machines. JUCE
resolves `../` inside `getSiblingFile`, and the resolved path was later handed to
`moveToTrash`, so a crafted sidecar in a downloaded sample pack could have deleted something
else entirely on a single click of DELETE. `SampleLibrary::siblingNamed` now refuses
separators, `..` and drive prefixes, and then checks the resolved parent is the sidecar's own
folder. It is public rather than tucked away in the .cpp so it can be tested, because it is a
boundary rather than a convenience, and `Tests/sampler_test.h` covers the shapes an attack
would use.

**Endpoint mode gathers no visual identity.** Recording one application means describing the
one thing the person picked off a list. Recording everything means the program picks the
target, out of windows nobody saw, on the strength of being loudest for one instant. Reading
that window's address bar and photographing it is not covered by "record everything this
computer plays", and a banking tab that beeped at the wrong moment would have become a URL and
an image on disk that then travelled with any sample pack built from the folder. Endpoint mode
records the inferred application's name, which is all a guess needs, and leaves `url` and
`screenshot` null exactly as every other ungathered field already is.

A third, smaller thing came out of the same pass. `addressBarOf` used to take the first Edit
control in the window's subtree. The omnibox is reliably first today, but asking UI Automation
anything is what makes Chrome switch on renderer accessibility, and from the next call onward
the page's own fields are in that tree. It now walks the matches, skips anything marked as a
password, and accepts only a value that parses as an address.

---

## Open: classification

Auto semantic classification is wanted and deliberately unresolved. It costs nothing to
defer because nothing in the capture path depends on it: the sidecar reserves a
`classification` block, and any model reads finished WAVs later.

The decision gets made against real data, not benchmarks. Once there are 50 to 100 real
captures, run CLAP and a YAMNet-class tagger over that exact set offline on the 5090 and
compare the two tag lists side by side. Criteria, in order:

1. Do the tags describe *these* samples usefully, or is the vocabulary the wrong shape?
2. Licence. Quarry is Apache-2.0 and `DESIGN.md` already cut a feature over licensing.
3. Whether open-vocabulary text search ("dark analog bass") and sample-to-sample similarity
   are worth a model roughly 40x larger than a fixed-class tagger.

If CLAP wins, its embedding goes in the sidecar (about 512 floats) and the browser loads
them into RAM at startup, which is how search works without ever adding a database.

---

## Build order

1. ~~**Spike**: process loopback into a WAV, one hardcoded PID.~~ **Done 2026-08-16**, see
   `tools/loopback_spike/`. Findings are folded into the sections above; the one that
   changes code is that process loopback clocks continuously, so the endpoint path's
   silence-padding machinery is not needed here.
2. ~~Source picker over audio sessions, with meters and the volume warning.~~ **Done.**
   `okstudio/WasapiProcessLoopback.h` in the kit carries the capture stream and `sessions()`;
   `Views/SamplePageView` is the picker. `QuarryMainView` first gained a two-page toggle and
   then lost it again: Sample is the page the window opens on, and the toggle became one
   `< SAMPLES` button that only exists on the page it returns from. The picker lists windows
   rather than processes, via `windowsOfSource()`.
3. Record / stop, buffer to RAM, trim and loudness, write float32 WAV plus sidecar.
   **Engine done**: `Quarry/Source/Sampler/`. `SampleMath.h` is the pure arithmetic, tested
   in `Tests/sampler_test.h`; `SampleMetadata.h` is the sidecar schema; `SampleRecorder`
   ties capture, trim, loudness and writing together. Captured audio is held in fixed
   blocks rather than one growing buffer, so a long take costs an occasional small
   allocation instead of copying everything so far, which at a hundred megabytes would drop
   audio on the floor.
4. Source identification, one signal at a time, each independently skippable.
   **Done** in `Sampler/SourceIdentity`: process and window title, browser
   URL, and the window screenshot, all measured working against a live browser. The media
   session is read for takes that are divided (`Sampler/NowPlaying`); an ordinary take does not
   use it yet. It needed no newer C++ after all: `ScreenRecorder.cpp` already used C++/WinRT.
5. ~~Endpoint fallback path.~~ **Done.** The loudest session at the start of a take is
   written down as the guess, and the sidecar says `isolation: endpoint` so nothing reads a
   guess as a fact.
6. ~~Library browser: load, filter, reveal, delete.~~ **Done**, in `Sampler/SampleLibrary`
   and the right-hand half of the Sample page. Scanned off the message thread, filtered on one
   box against every field at once, and deletes go to the recycle bin. It was a folder browser and
   is now one list with a navigation panel (see *The page*), and can be turned off, which shrinks the window to the
   source picker. A take drags out of the list as a file, onto a DAW track
   (`Sampler/TakeDrag.h`). Tagging and renaming are the parts not built.
7. ~~Hand-off to the Transcribe page.~~ **Done**, through `SourceAudioManager::onFileDrop`,
   which is also how a capture gets auditioned: the Transcribe page already owns a player,
   so the browser never needed an audio device of its own.
8. Classification, decided as above.
9. **Accessibility**, listed under *The page*. The way back from Transcribe is done (`Esc`).
   The source list's row names are small and worth doing first; making painted state reachable is a design
   question.
10. ~~Decide whether this page belongs in the plugin.~~ **Decided: it stays**, with the fixes
    listed in the note at the top. What is left is trying it in a host.
