# Split a recording when the window title changes

Status: planned, not built (2026-12-23), except that the mp4 cut has been proven in
`tools/split_spike`. Reviewed twice against the code the same day and revised each time. Part of the Sample page redesign, after the four pull requests in
[library-browser.md](library-browser.md). The picture has to split too, so sound and picture
ship together.

## What it does

Leave one recording running while several things play. When the picked window's title changes,
the take is divided there. After Stop, each piece is an ordinary take: its own wav, sidecar,
screenshot, title and URL, and its own mp4 if the picture was on.

The control is a switch, "Split when title changes", on the recorder strip beside the picture
switch. It is off by default, because of the browser tab limit below.

## How a split is decided

The recording itself is never interrupted. Splits are marks on it, applied after Stop.

1. While recording, read the picked window's title on the page's existing timer. This is
   `GetWindowTextW` on one known window, which is cheap.
2. Compare titles after `tidyWindowTitle`, so "(413)" becoming "(414)" is not a change. An
   empty title is not a change.
3. A new title counts once it has held for about two seconds. The mark goes where it first
   appeared, not where it was confirmed. A change not yet confirmed at Stop is dropped.
4. When a change is accepted, read the URL and take the screenshot, once, on a worker thread,
   by the rules in the next section. Reading the URL searches the window's UI Automation tree,
   which grows after the first read because Chrome switches on renderer accessibility. It is
   still never polled.
5. After Stop, move each mark to the quietest moment within a few seconds of it, because a
   title can change a little before or after the sound does.

Then the pieces are tidied, in this order:

- **A piece with no sound is not filed.** Some players change their title when paused, so a
  pause would otherwise leave a silent file behind.
- **The same title on both sides of a silent piece is one piece.** Pausing and resuming a song
  gives one file with the pause in it, as today.
- **A piece under about five seconds joins the one before it**, or the one after if it is
  first. A title that flickers cannot fill the library.
- **If nothing had sound**, the whole take is filed as one, as today.

The times are starting points, to be tuned on real recordings.

### Never describe the wrong window

`identifySource` and `captureWindowImage` go through `windowFor`, which guesses another of the
application's windows when the chosen one has closed. Run late, on a worker, that could put a
picture or address of an unrelated window into the recording. So a split uses its own strict
path:

- It is given the picked window and the process that owned it when recording began. If the
  window is gone, or the handle now belongs to another process, it returns nothing. It never
  guesses.
- The title is checked just before and just after the read. If it is not the title that was
  accepted, the URL and the screenshot are thrown away.
- One job runs at a time, and at most one waits, the newest. A window that is not responding is
  skipped, so a stalled read cannot pile up work.
- Stop does not wait long for it. A piece can be filed without a URL or a screenshot. Its title
  is already known, so its name does not depend on this.
- Once the picked window has closed, no more splits are made.

## The sound

The take is already held in memory as blocks. Each piece is trimmed, measured, named and
written as `SampleRecorder::stop` does now, but straight from those blocks. The cut is exact to
the sample. Each piece's `capturedAt` is the take's start plus the piece's offset.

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
its start and end in the original recording before trimming. A piece with a picture also
carries where its mp4 starts in the original recording. These are additions to the schema, as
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
count 0, passed as encoding parameters with the video stream's input type. Video can only be cut
without re-encoding at a keyframe, so this sets how close a cut can land.

This is set only when the split switch is on. It costs some quality at the same file size (the
encoders' own default is one second), and a recording that will not be split should not pay it.

### Lining the picture up with the sound

The wav and the mp4 do not start together. The wav starts with the stream; the mp4 starts once
the encoder is open and the first frame has arrived, which can take up to two seconds. Today
nothing records the difference, so a cut at the wav's time would land late in the mp4.

`ScreenRecorder` therefore has to report how much of the take's sound came before the picture
began, and every cut subtracts it. If the picture recorder dropped any sound
(`droppedAudioFrames`), the two no longer line up and the picture is not cut.

A piece can only **start** on a keyframe, but with no B-frames it can **end** on any frame. So:

- a piece starts at the last keyframe at or before the sound's cut;
- the piece before it runs right up to the sound's cut.

The two overlap by up to half a second, and no picture is lost from either. A piece can open
with a moment of the one before it. The wav stays exact.

The mp4's sound is stored in packets of 1024 samples and is copied whole, starting with the first
packet that begins with the picture or after it. So a piece's mp4 can open with up to 23 ms of
silence, and is exactly in step from there.

The wav and mp4 of a piece therefore still do not start together, as today. For an event at
time `t` in the original recording:

    in the wav:  t - piece start - trim start
    in the mp4:  t - mp4 start

### After Stop

While it is being cut, the whole mp4 belongs to the recording and not to any one take. Deleting
a take recycles the video its sidecar names, so if the first piece owned the whole mp4,
deleting that piece would take away every other piece's picture.

1. File every wav and sidecar. No sidecar names a video yet. Rename the whole mp4 to
   `<first piece>-whole.mp4`, a visible file that no take names as its own.
2. On a worker, cut the mp4. A source reader hands over the compressed samples and a sink
   writer puts each range in a hidden `.part` file, with times starting at zero.
3. For each piece in turn: rename its `.part` into place, then rewrite its sidecar to name it.
4. Delete the whole mp4 only when every piece that still exists names its own video.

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
would need. Leftover `.part` files more than a day old are deleted when the page opens.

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
- every frame from the starting keyframe to the cut is there once, in order;
- flash and click are together to the sample, and where the formulas above put them;
- the wavs are exact to the sample, including one trimmed at its start;
- a piece takes 20 to 60 ms to cut from a 14 second recording;
- half-second keyframes cost about 1.5 dB on a moving picture. On a still, grainy one they cost
  3 dB on the NVIDIA encoder and 12 dB on the software one, which is the fallback.

Two rules for the code came out of it, both explained in `cut()` in the spike: seek twice, because
after one seek the sound can start 100 ms after the picture; and never move a sound packet to
zero, because every later one is then late by the same amount.

Still to test before release: playing the pieces in Chrome and in Windows' own player, encoders
other than NVIDIA's, a long recording, and a real captured window.

## Limits

- **Browser tabs.** A browser window's title is the tab in front, not the tab playing. Changing
  tabs while recording makes a wrong split. Music in its own window avoids it. The likely
  remedy is the Windows media session, which reports the track being played.
  `docs/SAMPLER.md` calls that blocked for want of C++/WinRT, but `ScreenRecorder.cpp` has used
  C++/WinRT since, so it is worth looking at again. It is not part of this work.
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
4. The switch on the recorder strip.

Steps 2 to 4 are released together.
