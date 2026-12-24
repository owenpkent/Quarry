# Split a recording when the window title changes

Status: the mp4 cut is proven in `tools/split_spike`, the sound and the switch are built and in
review, and the picture is not built (2026-12-23). Reviewed against the code the same day and revised
each time. Part of the Sample page redesign, after the four pull requests in
[library-browser.md](library-browser.md). The picture has to split too. Until it can, a take with
the picture on stays whole, and the status line says so.

## What it does

Leave one recording running while several things play. When the picked window's title changes,
the take is divided there. After Stop, each piece is an ordinary take: its own wav, sidecar,
name, and its own mp4 if the picture was on.

The control is a switch, "Split when title changes", on the recorder strip beside the picture
switch. It is off by default, because of the limits below.

## How a split is decided

The recording itself is never interrupted. Splits are marks on it, applied after Stop.

**What is watched: the song, or else the window's title.** A browser's title is the tab in front and
not the tab playing, and the first try with a real browser split wherever a tab was changed. So the
take goes by what the application tells Windows it is playing (the media session, which is what the
media keys show), where there is one:

- Until the application says something, the take goes by the window's title. From then on it goes by
  the song alone, and never falls back, or a tab changed between two songs would divide it.
- Only a session that is playing counts. Paused, or nothing said, is not a change.
- What is heard within two seconds of starting is what the take started with, not a change.
- A song is its artist and its title, always both. What it is called on screen can leave the artist
  out, and then two artists' songs can be called the same: they would share a file, or a credit.
- A session names its application and not a process or a window. The executable's name has to be a
  whole word of that name, and a near miss is no match.
- A take that goes by the song is named by artist and song, which are the application's, as the sound
  is. Nothing of the window is written down; see "Never describe a page nobody picked".

"A title" below means either one. Deciding where to split knows nothing of Windows, so on Linux the
same thing could be read from MPRIS.

1. While recording, read the picked window's title on the page's existing timer. This is
   `GetWindowTextW` on one known window, which is cheap.
2. Compare titles after `tidyWindowTitle`, so "(413)" becoming "(414)" is not a change. An
   empty title is not a change.
3. A new title counts once it has held for about two seconds. The mark goes where it first
   appeared, not where it was confirmed. A change not yet confirmed at Stop is dropped.
4. Nothing else is read, then or when the recording starts: no address and no screenshot. See the next
   section.
5. After Stop, move each mark to the quietest moment within a few seconds of it, because a
   title can change a little before or after the sound does.

Then the pieces are tidied, in this order:

- **A piece with no sound is not filed.** Some players change their title when paused, so a
  pause would otherwise leave a silent file behind. No sound means below what 16 bits can hold,
  and not merely quiet next to the rest of the recording: a quiet track beside a loud one is kept.
  This is the one definition of silence for the whole split; see "The sound".
- **The same title on both sides of a silent piece is one piece.** Pausing and resuming a song
  gives one file with the pause in it, as today. This only holds when the whole stretch is
  silent. A player that brings the title back some seconds after the sound leaves music under the
  paused title, and that is filed as a piece of its own. Joining every A, B, A would also swallow
  a real track between two others, and nothing in the recording tells the two apart. No sound is
  lost either way.
- **A piece under about five seconds joins the one before it**, or the one after if it is
  first. A title that flickers cannot fill the library.
- **If only one piece is left, or nothing had sound**, the whole recording is filed as one take. Its
  trim then holds any silence before the sound, which is what lines up its picture.

The times are starting points, to be tuned on real recordings.

### Never describe a page nobody picked

What was picked is one window. A divided recording may only write down the name of the song or the title
of that window, and never an address or a screenshot.

Four reviews each found a way past earlier versions of this, always the same one: a title that matched,
or a reading made early enough, was taken as proof of which page it was. Neither is. Another tab can
have the song's name in its title, or be titled exactly like the first, and it can come to the front
while the address is being looked up. A tag tells one window from another, and nothing tells one tab
from another. So the reading is gone:

- **While a take is being divided, the address and the screenshot are never read**, not for the first
  piece either, and not in any application. A take that stays whole although the switch is on, because
  its picture is on or its window takes no tag, is an ordinary take and is described like one.
- **A piece that goes by a song has nothing of the window**, the first one included. Windows says which
  application plays the song, and nobody says which of its pages does.
- **In an application that does not say what it plays**, later pieces have the window's title, because
  that is what divided them and what they are called.
- **If the picked window has closed before Record is pressed, nothing starts.** The page forgets the
  choice and asks for another, before a picture target is chosen or anything is read. It does not fall
  back to another window of the same application, as it does with the switch off.
- **If it closes during the recording, the rest stays in the last piece**, and the status line says so.

The cost is the link and the thumbnail of every piece, the first one's too. The song's own cover, which
some applications give Windows with its name, could take the thumbnail's place later.

What is read of the window, the title included, is held to these:

- `identifySource` and `captureWindowImage` go through `windowFor`, which guesses another of the
  application's windows when the chosen one has closed. A take that is divided never uses it. If the
  window is gone, the answer is nothing.
- Windows can give a closed window's handle to a new window of the same process, which owner and title
  cannot tell apart. So the window is tagged when its row is clicked, whether the switch is on or not: a
  property with a name of its own is put on it (`SetPropW`). Windows removes a window's properties with
  the window, and a new one starts with none.
- Every reading is followed by a look for the tag, and counts only if it is there. Then the handle
  meant the same window from start to finish, on whichever thread and however long it took.
- The tag is put on once and never again, since later the handle might be another window's. Right
  after tagging, the title is compared with the row that was clicked. Once the tag is found gone, the
  take is not split any further.
- What is left is the time between the row being drawn and the click. The list is meant to refresh four
  times a second, but not while the page is hidden, and an open dropdown keeps its labels, so there is
  no firm limit to it. If the window closes in that time, and another of the same process has its handle
  and its title, that one is tagged. Nothing can tell the two apart. It is showing the title that was
  clicked, and its title is all that is read of it.
- A window that will not take a tag is recorded without being split, and the switch says so. That is
  what Windows does for an application running as administrator. If Quarry crashes, the tag stays
  as a number nobody reads until that window closes.

## The sound

The take is already held in memory as blocks. Each piece is trimmed, measured, named and
written as `SampleRecorder::stop` does now, but straight from those blocks. The cut is exact to
the sample. Each piece's `capturedAt` is the take's start plus the piece's offset.

- **No sound is lost.** Every sample at or above half a 16-bit step is in exactly one wav. What is
  not filed and what is trimmed are judged by that one measure, at every edge. It applies whenever a
  title change was accepted, even if one file is all that comes of it, because the end of that file
  can be a quiet track too short for its own. Without a title change the trim is today's, 60 dB below
  the loudest. The cost is that a lead-in or tail that is faint noise and not silence stays in.
- **Memory.** Today `stop` holds the blocks, a flat copy, a trimmed copy, and a filtered copy
  in doubles inside `measureLoudness`: five times the take, about 13.8 GB for two hours of
  48 kHz stereo. Splitting makes long takes normal, and copying one piece at a time does not
  help when the title never changes. So nothing copies a whole piece: trimming and writing walk
  the blocks, and loudness is measured as a stream. The peak is then about the take itself,
  2.8 GB at the cap. This helps recordings that are not split too.
- **Every write is checked.** Today the result of writing the wav is ignored, so a full disk
  can report "Kept". A piece that fails does not stop the others, and the status line names it.

## What the sidecar records

Every piece carries a recording id shared by the pieces, its number, how many there are, and
its start and end in the original recording before trimming. When there is a picture, every
piece is first filed with the name of the whole mp4 and where that starts in the original
recording, before any cutting. Once a piece has its own mp4 it carries where that starts as well.
The whole's name and start stay for good, as a record of where the piece came from, even after the
whole itself is gone. So a sidecar can name an original that no longer exists. All the pieces go in one month's folder, even if the month
turned while recording, because a sidecar only names files beside it. These are additions to the schema, as
`video` was. They are there from the first version because they cannot be added to old takes
later, and they are what grouping pieces, joining a wrong split, or lining a wav up with its
mp4 would need.

## The picture

**Decision: no bundled ffmpeg. Cut the mp4 with Media Foundation, without re-encoding.**

ffmpeg could do the same cut. The reason to prefer Media Foundation is that Quarry already
writes the mp4 with it, so splitting works on every machine with nothing to install.

On the licence: `docs/DESIGN.md` and `docs/PLAN.md` refuse bundled ffmpeg partly because an
EULA could not then forbid reverse engineering. Quarry ships under plain Apache-2.0 with no
such clause, so for this repository what remains is mainly hosting ffmpeg's matching source.
An ffmpeg the person installed themselves is not distributed by Quarry at all.

### While recording

One mp4, as now, with a keyframe every half second and no B-frames: GOP size 30 and B-picture
count 0, passed as encoding parameters with the video stream's input type. Video can
only be cut without re-encoding at a keyframe, so this sets how close a cut can land.

This is set only when the split switch is on. It costs some quality at the same target bitrate (the
encoders' own default is one second), and a recording that will not be split should not pay it.

### Lining the picture up with the sound

The wav and the mp4 do not start together. The wav starts with the stream; the mp4 starts once
the encoder is open and the first frame has arrived, which can take up to two seconds. Today
nothing records the difference, so a cut at the wav's time would land late in the mp4.

`ScreenRecorder` therefore has to report how much of the take's sound came before the picture
began, and every cut subtracts it. If the picture recorder dropped any sound
(`droppedAudioFrames`), the two no longer line up and the picture is not cut.

A piece can only **start** on a keyframe, but with no B-frames it can **end** on any frame. So:

- a piece starts at the last keyframe that is at least two AAC packets (about 45 ms) before the
  sound's cut;
- the piece before it runs right up to the sound's cut, and keeps the sound packet that crosses it.

The two packets are there because a file's sound can only open on a whole packet, up to 21 ms
after its picture, and the first packet does not decode to full sound with none before it. Both
then fall before the cut, so everything after it has its sound. Between them, consecutive pieces
hold every packet of the recording.

The two overlap by up to about 550 ms, and no picture is lost from either. A piece can open
with a moment of the one before it. The wav stays exact.

The wav and mp4 of a piece therefore still do not start together, as today. For an event at
time `t` in the original recording:

    in the wav:  t - piece start - trim start
    in the mp4:  t - mp4 start

A silent stretch that is not filed still has a picture. It goes to the piece before it, or to the
first piece if it comes before all of them, so that piece's mp4 is longer than its wav. A pause
left running for an hour is then an hour of mp4; losing it without a word would be worse.

### After Stop

**Not settled: do not build from this section as it stands.** Two reviews each found another way to
lose the finished mp4, because several steps decide for themselves whether it is still needed. The
sound is finished first, and this is designed again before the picture goes further. What the new
design has to guarantee is that the finished recording stays recoverable from the moment the encoder
is done until every intended range has a checked replacement or was deleted by the user. The
direction is:

- give the mp4 a safe, permanent name before trying anything else, in the capture root if the
  month's folder cannot be made, and tell the user where it is;
- keep every sidecar's reference to it for good, and never replace a sidecar before the new one has
  been written and checked;
- let one step alone delete it, after reading everything again from disk;
- do the work somewhere that outlives the page.

What follows is the design as reviewed. Where it disagrees with the list above, the list wins.


While it is being cut, the whole mp4 belongs to the recording and not to any one take. Deleting
a take recycles the video its sidecar names, so if the first piece owned the whole mp4,
deleting that piece would take away every other piece's picture.

1. Rename the whole mp4 to `<first piece>-whole.mp4`, a visible file that no take names as its
   own. File every wav and sidecar, each naming that file as the whole it came from. The name is
   for a person to read; it is found by what the sidecars say, never by working it out.
2. On a worker, cut the mp4. A source reader hands over the compressed samples and a sink
   writer puts each range in a hidden `.quarry-picture-….mp4.part` file, with times starting at
   zero.
3. For each piece in turn: rename its `.part` into place, then rewrite its sidecar to name it.
4. Delete the whole mp4 only when every planned piece is accounted for: it names its own video, or
   it was deleted.

Counting the takes that are left cannot settle step 4, because one that failed to save is missing
from that count too. So the plan of pieces decides:

- If any wav or sidecar could not be saved, the whole mp4 stays for good, even when every cut
  works. It may be the only copy of that stretch.
- A piece with both its wav and its sidecar gone was deleted. The whole mp4 then goes to the
  recycle bin instead of being deleted outright.
- A piece with only one of the two gone is a doubt, and the whole mp4 stays.

What is left if it stops early, by a crash, a full disk, a failed cut or a closed window:

| Stopped | Left on disk |
| --- | --- |
| During step 2 | Every wav, and the whole mp4 |
| During step 3 | Every wav, the finished pieces' videos, and the whole mp4 |
| Between a rename and its sidecar | The same, plus one good mp4 the library does not show |
| During step 4 | Everything finished; the whole mp4 is a spare copy |

The whole picture is always there until every piece has its own, so nothing needs repairing.
Quarry does not resume a cut by itself in the first version. The status line says the picture
was not split and names the whole mp4. The sidecars hold the offsets a later "finish splitting"
would need, and any one of them is enough to find the whole mp4.

Leftover part files more than a day old are deleted when the page opens, by the whole of the name
above and never by `.part` alone: the capture folder can be one that other programs use.

A take deleted during the cut is skipped. Deleting the last remaining take of a recording
recycles its whole mp4 too, if there still is one. Recording again while a cut runs is allowed.

Rejected: closing one mp4 and opening another as the title changes. The cut is only known a few
seconds after the fact, so it would land late or need two encoders running at once.

### Proven first

Microsoft documents this use: compressed input with identical output is the combination "to
remux a file without transcoding"
([Using the Sink Writer](https://learn.microsoft.com/en-us/windows/win32/medfound/using-the-sink-writer)).
That page does not cover timestamps, or whether the pieces stay in step, so
`tools/split_spike` tests it. It records its own mp4, with the frame number drawn on every frame
and a flash and a click together at known times, cuts it in three between keyframes, and reads
the pieces back. `check_with_ffmpeg.py` reads the same files with unrelated decoders.

Results on 2026-12-23, on the NVIDIA encoder and Windows' software encoder:

- every piece holds the recording's own bytes, so nothing was re-encoded;
- every frame and every sound packet of the recording is in a piece. Within a piece no frame is
  missing or repeated; neighbours share the overlap;
- flash and click are together to within one sample, measured against when each frame is really
  shown, and where the formulas above put them. The checks allow two;
- the wavs are exact to the sample, including one trimmed at its start;
- a piece takes 20 to 60 ms to cut from a 14 second recording;
- half-second keyframes cost about 1.5 dB on a moving picture. On a still, grainy one they cost
  3 dB on the NVIDIA encoder and 12 dB on the software one, which is the fallback.

Four rules for the code came out of it, explained in the spike: seek twice, because after one seek
the sound can start 100 ms after the picture; never move a sound packet to zero, because every
later one is then late by the same amount; start two packets early; and keep the packet that
crosses the end. The last two each lost a click or a packet before they were there.

Still to test before release: playing the pieces in Chrome and in Windows' own player, encoders
other than NVIDIA's, a long recording, and a real captured window.

## Limits

- **Applications that do not say what they play.** They are split by the window's title, and in a
  browser that is the tab in front. Firefox is one for now: it signs its session with a number.
- **Two players in one application.** With two tabs playing, the session can be either one's. Both
  are in the sound already. A long advertisement can be a take of its own.
- **"Everything" does not split.** That mode deliberately reads no window titles; see "Endpoint
  mode gathers no visual identity" in `docs/SAMPLER.md`.
- **Titles that never change** give one file, as today.
- **Disk.** While pieces are being cut, the picture needs about twice its size free.

## Left for later

- Joining a wrong split from the library, and grouping the pieces of one recording. The sidecar
  fields above are what both need.

## Build order

1. ~~The mp4 program above.~~ Done, and the picture design stands.
2. Marks and the sound: title watching, tidying and quiet-point search as plain functions with
   unit tests, then filing several pieces from one take.
3. The picture: keyframe spacing, the start offset and the cut, with progress shown.
4. The switch, for the sound first. It gains the picture when step 3 is done.

The sound (step 2) is finished and reviewed first. The picture waits for the redesign under "After
Stop".
