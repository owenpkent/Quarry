# Changelog

All notable changes to Quarry are documented here.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this
project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- The Sample page picks what is playing. Open it while a video plays in Chrome and Chrome's
  window is already picked (the one in front, if Chrome has several), and the status line says
  why. The pick follows the sound: it moves to another application once its own has been quiet
  for three seconds, stays put when nothing plays, and never changes during a take. Picking a
  window or "everything" yourself turns it off until Quarry is opened again.
- One recording can become a take for each thing that played. With the new Split when title
  changes switch on the Sample page, a recording of one window is divided after Stop wherever the
  song changed, and each take gets its own sound and name. It goes by what the application tells
  Windows it is playing, so changing browser tabs does not divide it, and names takes by artist and
  song, both of which search finds. An application that says nothing is divided by its window's
  title. A divided take has no page address or screenshot, because nothing shows which tab they
  would be of. If the window has closed before Record is pressed, the page asks for another pick.
  Off by default. A recording with the picture on stays one take for now, and the status line says
  so.

### Changed

- The Sample page's picture option is an on/off switch, so it reads as a setting that is on or off.
- Saving a long capture needs far less memory. It used to take about five times the size of the
  recording, near 14 GB for two hours, and now takes little more than the recording itself.
- Sample takes can be tagged. Keeper, Loop, Vocal, Drums and Idea are ticked with pills under
  the picked take (or a TAGS button when the window is narrow) and show as coloured dots on each
  row. A TAGS tab lists them with counts, and a TAGS chip narrows the list to takes that have
  every ticked tag. Tags are kept in the take's own sidecar file. Two Quarrys tagging one
  take at the same moment (the app and a DAW, two DAWs, two machines on a shared folder) can no
  longer lose a tag: the second is refused at once and asked to click again.
- Sample captures get names a person can read. A take is now `18+ Demo 2026-11-21 130038`
  (title, date, time to the second) in one folder per month, `2026-11`, in place of
  `2026-11/2026-11-21/130038-chrome-18-demo-youtube`. The title loses the notification count
  and the browser and site names, keeps its case and spaces, falls back to the application
  name and then to "Take", and collisions become ` (2)`, ` (3)`. The library row shows the
  same tidied title. Existing files are not renamed and still list.
- The Sample page's library is one list of every take instead of a folder browser. A panel on
  the left finds takes by date (a fold-out year, month and day tree, with Today, Yesterday and
  Last 7 days), by name or by where they came from. The search box also matches dates, a WORDS
  menu offers recent searches and common words so you can search without typing, and VIDEO and
  LENGTH filters and a sort sit beside it. Each take shows its picture, and the one you pick
  shows a larger picture and a waveform. A take you just recorded or downloaded lands selected
  and tagged NEW.
- The Sample page opens in a wider window, about 1300 across, so the list has room for whole
  titles with the picked take beside it. The window goes back to its usual width on
  Transcribe. A display too small for the wider window gets as wide a one as it has room
  for, and never a narrower one than before.

### Fixed

- A take's window title, address, screenshot and picture now come from the window you picked,
  or the take has none of them. Quarry marks each window when it lists it, and Windows takes the
  mark away when the window closes, so no other window can be mistaken for it, not even one that
  opens while the menu is open. Before, closing the
  picked window and pressing Record within a quarter of a second could name the take after, and
  film, another window of the same application, and save that window's screenshot even with the
  picture off.
- A picked window that has closed is dropped with a message. One that is hidden (minimised to the
  tray, on another desktop) stays picked, cannot be recorded until it is showing again, and the
  compact dropdown says so instead of going blank. One whose title is blank for a moment, as while
  a player loads the next song, stays in the list and can be recorded.
- When another process starts making a picked window's sound, as when a silent browser window
  starts to play, the page says so and asks you to pick it again. It used to say that the window
  was not showing, which it was.
- A window that cannot be marked, usually because its application runs as administrator, is
  recorded as sound only, without a title, address, screenshot or picture. The status line says so
  when you pick it and while it records. An application with no window is sound only as well.
- The compact dropdown keeps your click even when the list refreshes as the menu closes, and does
  not change under an open menu. Picking a window that has just closed, or one whose recorded
  process changed while the menu was open, leaves the previous pick as it was. The arrow keys on
  the closed dropdown open its menu instead of changing what it shows without choosing it. Its
  items follow the windows' titles as they change.
- A capture that cannot be saved whole, because the disk filled up or the drive went away, no
  longer says "Kept". It says how much was saved and in which file, and that part still opens. If
  even that cannot be arranged, it says so and leaves the unfinished file where it is. This also
  holds when the recording ended by itself, where the reason for stopping used to cover it.
- A finished picture is never deleted because its sound could not be saved. It stays in the capture
  folder as `Recovered picture 2026-11-21 130038.mp4`, with its own soundtrack, and the status line
  names it. No picture is ever saved over another file, not even one that arrives at the same moment.
- Two takes with the same name, saved in the same second by the app and a plugin or by two
  plugins, no longer end up in one file. Each gets a name of its own, and one that fails cannot
  delete the other.
- The Sample page's status line puts what was not saved, where the picture went and why the
  recording stopped first, so a long title cannot push them off. Pointing at the line shows all of
  it, with the folders.
- `NOTICE` credits the libraries inside the prebuilt ONNX Runtime. That library is linked
  statically, so ONNX, Abseil, FlatBuffers, Protocol Buffers and RE2 are part of Quarry's binary,
  and `NOTICE` named only ONNX Runtime itself. It now lists them and the header-only libraries
  ONNX Runtime's build draws on, and reproduces the MIT and BSD-3-Clause texts, which those
  licences ask to travel with a binary. The installer already ships `NOTICE`, so nothing else
  changes.
- The Sample page's window list no longer reshuffles while you scroll it. It was re-sorted four
  times a second by live level and window stacking order, so rows moved under the pointer
  whenever two applications played, music paused between notes, or another window was clicked.
  Applications now rank by whether they have been quiet for less than three seconds, then,
  among the quiet ones, those holding an audio session ahead of those only showing a window,
  then by name, and the three seconds are kept per application, so a helper process that drops out for
  a moment does not move its application. Windows keep their rows inside an application, also
  when the process behind one of them changes. An application is the process that owns the
  window, so a browser does not change places when the audio process behind one of its tabs
  comes and goes. While the pointer is on the list the visible rows are frozen: a window that
  opens waits until the pointer leaves, and one that closes stays as a dimmed row that cannot
  be picked. The list re-ranks once, when the pointer leaves it. Closing the window you picked
  disables Record once the list has refreshed, instead of moving the recording to another
  window of the same application; pick again, or the window comes back. When two processes
  play into one window (a launcher and its game), each row names its process, so the two no
  longer look the same. Two processes of the same name say their process ids as well, in the
  list, the dropdown and the status line.
- The Sample page's volume fix says so when it could not raise everything. An application can
  play through several sounds; the fix raised one and said "back to full volume" while another
  stayed low. It now reads the volume back, and when one is still low it says so and points to
  the Windows Volume Mixer. When there is nothing left to read, it says it could not check.
- The Sample page's window list scrolls about one row per mouse wheel notch, as the library
  already does. JUCE's default step jumped more than three rows a notch, which made it hard to
  stop on the row you wanted.

### Changed

- Only one Quarry runs at a time. Starting it again brings the window that is already open to
  the front, restored if it was minimised, and does not open a second; if that Quarry has
  stopped responding, a message says to close it from Task Manager. On macOS and Linux the
  second launch says Quarry is already open and leaves switching to you. Two windows were two
  views of one captures folder and one settings file with no knowledge of each other, and the
  second to close wrote its settings over the first's. The plugin inside a DAW is not counted:
  it can be open alongside the app, and a host can load it more than once.
- build: the vendored okstudio kit headers are re-pinned from `8cd8616` to `1e8ac29`. Only the
  comment at the top of `MouseOnly.h` moves: it now carries the kit's 2026-12-07 rule that a menu
  opened by right-click may be the only path to what it holds, while a right-click that acts
  directly stays an optional accelerator. No code changes. `docs/ACCESSIBILITY.md` quotes the new
  contract and marks Quarry's stricter rule (right-click never the only route) as Quarry's own
  until it decides whether to adopt the kit's.
- build: `ThirdParty/okstudio/data/fonts/OFL.txt` is LF on every checkout, as it is in the kit.
  `tools/sync_okstudio.py` compares the font files byte for byte, so on a Windows clone the CRLF
  working copy read as drift on every `--check`.

## [1.2.1] - 2026-11-24

### Fixed

- The installer puts Quarry in the Start menu and on the desktop. 1.2.0 made no shortcuts, so the
  app could only be started from `Program Files\Quarry`. Both shortcuts are options on a new page,
  ticked by default and shown only when the standalone is selected; an update from 1.2.0 adds them.

## [1.2.0] - 2026-11-22

The first release published as Quarry. Versions 1.0.0 and 1.1.0 were releases of NeuralNote, the
project Quarry is derived from; their tags came with the fork.

### Security

- fix: the sidecar's torch pin moves from `2.11.0+cu128` to `2.13.0+cu130`, the version the
  advisory for CVE-2025-3000 (GHSA-rrmf-rvhw-rf47, memory corruption in `torch.jit.script`)
  lists as fixed, and torchaudio to 2.11.1. The cu128 wheel index stops at 2.11, so the CUDA
  runtime changes with it. setuptools is pinned to 84.2.1: torch 2.13 no longer caps it, and
  every release old enough to still ship `pkg_resources` has open advisories. That takes librosa
  from 0.9.2 to 1.0.1, which no longer imports `pkg_resources`; kong's audio is now loaded by
  `tools/sidecar/kong_audio.py`, because the library's own loader does not run on a current
  librosa (kong's output is unchanged). transkun 2.0.1 still imports `pkg_resources`, so it is
  started through `tools/sidecar/pkg_resources_compat.py`. `test_sidecar.py --env` checks a
  rebuilt venv: transkun starts, kong's loader works, every engine package imports and every
  engine is advertised. The sidecar venv has to be rebuilt; see `docs/SIDECAR.md`.
- feat: the updater checks who signed the installer before running it. After the hash and
  version checks, `UpdateInstaller` verifies the embedded Authenticode signature with
  `WinVerifyTrust` (revocation checked, failing closed when it cannot be) through the pinned
  file handle, and accepts it only if the signer's SHA-1 thumbprint is in a pinned list and its
  common name is `OK Studio Inc.`. A compromised release that swaps the installer and its
  `.sha256` no longer gets run. The list takes two releases to change on a certificate renewal;
  see `docs/AUTO_UPDATE.md`.
- feat: the Windows installer is now uninstallable and its uninstaller is signed. Quarry appears in
  Add/Remove Programs (the `AppId` is unchanged, so existing installs upgrade in place). Uninstall
  removes the app folder and the VST3 bundle and leaves settings, samples and models alone, and it
  stops with a message if Quarry or a DAW has a file open. `release.py` passes ISCC the
  `SignUninstaller` define and a `/S` sign command, because signing the finished installer does
  not sign the uninstaller Inno embeds in it. Contract tests pin the script. See `PACKAGING.md`.
- feat: the Windows release is code signed. `tools/release/release.py` signs `Quarry.exe`, the
  VST3 binary and the installer with the OK Studio Inc. EV certificate (hardware token, SHA-256,
  RFC 3161 timestamp) and writes the `.sha256` only after the installer is signed. `--no-sign`
  skips it for a local dry run, and `publish` refuses an installer that is not validly signed by
  the pinned certificate unless `--allow-unsigned` is passed. See `docs/AUTO_UPDATE.md`.
- ci: added OSV scanning of the Python requirements files (on pull requests, on pushes to
  master and nightly), Dependabot for GitHub Actions, pip and the submodules (JUCE is
  left out and bumped by hand), and a `socket.yml` that skips `ThirdParty/`. See `PACKAGING.md`.
- fix: a file named `.mp3` with nothing decodable in it crashed the host. minimp3 reports such a
  file, and one that switches between mono and stereo part way through, as zero channels, and
  the loader divided by that. Any file dropped on the plugin could do it, and so could a saved
  project pointing at one, every time it opened. The loader now turns away a decode with no
  channels, no samples or no rate, frees the decoder's buffer on every failure instead of leaking
  it, and the vendored minimp3 (now pinned in `ThirdParty/minimp3/UPSTREAM.txt`) no longer sizes
  its first allocation from a frame count the file itself supplies.
- fix: an audio file's header is its own claim about itself, and a 50 byte wav can claim four
  gigabytes. Every loader (`AudioUtils::loadAudioFile`, the capture wav writer, the resampler)
  now checks channels, sample rate and length against what fits, and for wav and aiff against
  the size of the file, before allocating, and a failed allocation is a failed load rather than
  a crash.
- fix: a project file is input from wherever the project came from. Restored tempo, meter, zoom
  and playhead values are clamped to their legal ranges (a zero tempo spun the piano roll
  forever), a source path is only reopened when it is absolute, local and present (a `\server`
  path would have made the plugin authenticate to it on load), and sample, capture and download
  folders fall back to the default unless they are absolute. A restored source that fails those
  checks clears the take that was loaded, rather than leaving it playing under a state that names
  no source.
- fix: the sidecar's engines no longer let their libraries fetch weights on their own. Each
  checkpoint is verified against a SHA-256 pinned in `engines.py` before it is handed over, the
  HuggingFace files are fetched at a pinned commit, and the unverified paths (Zenodo via `wget`,
  `torch.load` of a pickle) are unreachable unless `QUARRY_SIDECAR_UNPINNED=1`. The sidecar venv
  has a pinned `tools/sidecar/requirements.txt`. See `docs/SIDECAR.md`.
- fix: a playlist titled `..` downloaded into the parent of the folder the user chose; the folder
  name is now checked after yt-dlp's own sanitiser and must sit under the chosen folder.
- fix: `build.sh` and `build.bat` verify the onnxruntime tarball's SHA-256 like `run.py` already
  did, `run.py` re-hashes a cached archive and extracts with the `data` filter, and
  `--ssl-no-revoke` is gone. The Linux path, which fetched a release that does not exist, says so.
- fix: the update check could run on after its editor was closed and then write to it; it holds a
  SafePointer now and caps the response it will read. The sidecar client caps the line it will
  buffer from the child and drops note or pedal events with non-finite or out-of-range numbers
  rather than casting them. A re-exported MIDI file is truncated before it is rewritten. The
  sidecar command line is logged as its executable only. A take held in memory stops at two hours.
- build: JUCE moves from 8.0.6 to 8.0.16-security, the patch release JUCE published on
  2026-10-13 for malformed String input, which also carries the UTF-8 and base64 overflow fixes
  from the releases between; RTNeural moves from 2ca066e (2024-09) to 95c3c0f (2026-08). JUCE
  8.0.16 drops `Font::getStringWidthFloat`, so the look and feel, three tests and the vendored
  okstudio `Obsidian.h` measure text through `GlyphArrangement::getStringWidth` instead. The kit
  itself needs the same one-line change before the next `sync_okstudio.py` run.
- build: `/guard:cf` on MSVC release builds, `-fstack-protector-strong` elsewhere and
  `_FORTIFY_SOURCE` on Linux; CI actions pinned to commit SHAs with `persist-credentials` off;
  macOS signing gets `--timestamp` and refuses to guess between several identities; the Windows
  installer declares admin and uses the `{commonpf}`/`{commoncf}` constants instead of `C:`, and
  installs in 64-bit mode, without which `{commoncf}` is the (x86) folder 64-bit hosts do not scan.

### Changed

- change: the Windows installer says in plain words, at the top of its licence page, that Quarry
  comes as is: no warranty, no liability, and what you record is your responsibility. It also
  covers privacy and updates. The Apache-2.0 licence below it is unchanged, and the page still
  has to be accepted before anything is installed. The installer now puts `LICENSE.txt` and
  `NOTICE.txt` in `Program Files\Quarry`, so the licence and the third-party attributions travel
  with the binaries; before, they were only in the source repository. The README carries the
  same notice. The installer no longer shows a separate "Information" page first: it repeated
  what the licence page says.
- build: the vendored okstudio kit headers are re-pinned from `490f1d1` to `8cd8616`, now that
  the kit's main branch carries everything Quarry vendors. The kit has the `Obsidian.h`
  text-width change for JUCE 8.0.16 itself, so the hand edit to the vendored copy is no longer a
  difference. The typefaces the kit draws in are released when JUCE shuts down, not during
  plugin unload; `fonts::useEmbedded` reports a face that fails to load, does nothing when an
  editor calls it a second time, and makes the regular face the default sans as well. Quarry's
  own calls are unchanged.
- build: local builds take half the machine's logical cores, not all of them. JUCE compiles with
  `/MP`, so `run.py` used every core even without asking MSBuild for parallel projects, and
  `build.bat` and `tools/release/release.py` asked for that as well. All three now build one
  project at a time with the compiler bounded by `CL_MPCount`; `QUARRY_BUILD_JOBS` sets another
  count. CI is unchanged.
- build: `py run.py --tests` builds the unit tests and runs them, the same binary CI runs.
- fix: eight findings from the review of the link download. The "both" mode cleanup deleted any
  file in the folder that shared a title's stem (`One.final.wav` went with `One.f137.mp4`); it
  now removes only the intermediates yt-dlp reported downloading for that request. A playlist
  titled `..` wrote into the parent of the chosen folder; the name is checked and the folder
  must resolve under the one chosen. An entry whose wav conversion failed counted as saved;
  it counts as failed and its source is not listed. `multi_video` results are walked like
  playlists instead of failing. The Sample page took whichever download finished next as its
  own; every request now has an id and the page waits for that one, which also keeps a
  drawer download's stage text off the link box. DOWNLOAD reads CANCEL while this page's own
  request runs, since the strip that carries the usual CANCEL is hidden here. "Downloaded 1
  file(s), 1 failed." survives the automatic selection that used to overwrite it. The
  Sample-page branch of the link offer is guarded for non-Windows builds.
- fix: two more from the same review. In "both" mode a source offering only a muxed webm came
  down as a webm, the collector looked for an mp4 beside the wav, and the intermediate cleanup
  deleted the real video; the file each wav was extracted from is now recorded and kept. A
  download started from the activity drawer into the captures folder never appeared in the
  capture list; the Sample page now rescans once after any successful download that saved under
  its folder, not only its own.
- feat: the Transcribe page leads with which model listens. The choice that moves onset F1 from
  0.775 to 0.98 was an environment variable read once at startup and mentioned nowhere, while
  three rotaries belonging to the engine you could not choose held permanent space above it. The
  left column now opens with MODEL: a picker over every engine in the new `EngineCatalog.h`, a
  line saying what the selected one is for and whether it reports pedal and velocity, and a line
  saying whether this machine can actually reach it. The engine is a real parameter, so it is
  automatable, it saves with the session, and changing it re-transcribes -- a different engine is
  a different reading of the audio, not a different treatment of the same notes.
  `QUARRY_SIDECAR_ENGINE` still works and now seeds that parameter rather than deciding for the
  session; a restored session overrides it, which is the right way round.
- feat: the picker says what each model is for and when to use it. Seven rows reading Built-in,
  Kong, Transkun, Muscriptor and their separation twins are seven proper nouns; six of them are
  the names their authors chose and not one says what it is for, so the only way to find out was
  to select one and read the line underneath. The menu is grouped now -- `SOLO PIANO`,
  `ANY INSTRUMENT, AND MIXES`, `MIXES, SPLIT INTO PARTS FIRST (SLOWER)` -- with what each engine
  measures in a second column, which is what separates Kong from Transkun once the heading has
  said they are both for piano, and the line under the closed picker says when you would reach
  for the one that is selected. A greyed row now says why it is greyed in that same column:
  `needs the sidecar` when none is configured, `sidecar unreachable` when one is and it will not
  start, and `not installed` only when a working sidecar really lacks that engine. One word for
  all three sends two thirds of the readers after the wrong fix.
- feat: the summary says which engine actually read the take. A take that quietly came back from
  Basic Pitch because the sidecar would not start looked exactly like one from the engine you
  chose: same notes, same shape, same everything except the accuracy you were counting on. The
  readout now carries "Read by Kong", or "Read by Built-in, Kong is not installed", beside the
  key and the tempo. The picker says what was asked for; this says what answered.
- fix: the decoder rotaries belong to the decoder that owns them. Note Sens / Split Sens / Min Dur
  are Basic Pitch parameters that a sidecar take never reaches, and nothing said so: three live
  controls wired to nothing. They are behind ADVANCED now, and ADVANCED exists only while the
  built-in engine is selected. A control the current engine does not use is absent rather than
  dimmed, because dimming asks the reader to work out why and the answer is not something they
  did wrong.
- fix: a section that is switched off no longer holds the column open. Scale Quantize and Time
  Quantize both default to off and between them held 254 px of the most prominent column in the
  window to show controls that did nothing until someone turned them on. They collapse to their
  label row, which is also what makes room for MODEL. The column is stacked rather than placed at
  fixed coordinates now, the geometry is in `LeftColumnLayout.h`, and `Tests/left_column_test.h`
  checks all twelve combinations of section states still clear the footer, because the one that
  overflows is the one nobody assembles by hand.
- refactor: pitch bend moved to the footer, beside the MIDI it acts on. `docs/UI.md` already drew
  the line -- a control that acts on the result belongs in the footer -- and pitch bend had been
  sitting in the transcription panel next to three decoder knobs it has nothing to do with.
- fix: the app starts again. `SamplePageView::_updateEnablements` set the fix-volume button's
  title outside the `if` that guards it, on a `source` that is null until something is picked, so
  Quarry took an access violation building its own first window and never drew one. One pair of
  braces.
- fix: a bake-off sweep survives its cases. `run_bakeoff.py` aborted the whole engine run
  when one case threw, which is exactly how two engines each silently lost ~50 of 90 real
  takes in one day; a failing case is now recorded and skipped, the failures are listed at
  the end, and the run exits non-zero. Same record-don't-raise policy as the fetch scripts.
- feat: any window is recordable, playing or not. The source picker used to list only
  applications making a sound, which had the common case backwards: you do not find a video
  and then decide to record it, you decide to record it and then press play. It now lists
  every window on the desktop, with the audible ones and their meters sorted to the top, a
  filter box to get through them, and one row per window rather than per process. Process
  loopback never needed an audible target - its stream is a clock, and a silent process
  delivers zero-filled packets at the requested rate - so arming something quiet and then
  starting it is supported rather than a trick. `docs/SAMPLER.md` carries the reasoning and
  the list of what is excluded.
- feat: the Transcribe page says what it heard instead of drawing it. The piano roll gave up
  the lower half of the page to eighty-eight lanes of mostly nothing, and answered no question
  worth asking: the notes are not editable here and they are on their way to a host, so it was
  a picture of the export rather than a judgement of it. In its place is a readout - key with
  its runner-up, tempo, meter, note count, length - over a per-bar confidence strip built from
  the model confidence that was computed and thrown away on every take since the fork. Click a
  bar to seek to it, or press NEXT SHAKY BAR to walk the ones worth checking. The roll is one
  click away and the waveform, which is the transport, takes the height it used to spend.
- fix: the confidence strip ranks rather than judges. Absolute cutoffs were tried first and do
  not survive contact with the decoder's per-take derived thresholds: the first real capture
  run through them came back with all thirty-one bars red. The tiers are now fractions of the
  take's own median bar, so an even take reads as even and a real slump still stands out, and
  each bar's raw number is on its tooltip.
- refactor: the detected key is reported in one place. It was in the Scale Quantize panel and
  is now in the summary with the rest of what describes a take; the button that adopts it went
  with it. Two readouts of one number is one of them being out of date.

### Added

- feat: the Sample page can record the picture too. A new WITH PICTURE switch films the picked
  window (the main screen for "Everything") to an mp4 beside the wav, with the same computer
  sound as its soundtrack and no microphone. Video is 60 fps H.264 on the GPU encoder where there
  is one; the sound is the wav's own samples, counted and never edited, so the two stay in step
  on a long take. The sidecar gets an optional `video` block and library rows show a VIDEO tag.
  A window that is shrunk and then grown mid-take no longer reads past the edge of the captured
  surface on the first frame at the new size. Stop ends the sound before the picture is finished,
  so a slow encoder no longer lengthens the wav, and a stop during the first-frame wait no longer
  waits out its two seconds. Sound that returns after an endpoint sat idle across the start of
  the picture is placed by when it was captured, not by when the stream caught up, so it no
  longer lands hundreds of milliseconds late. The vendored loopback streams pass each block's
  capture time to the sink (`loopbackBlockAt`).
- feat: the Windows Standalone installs its own updates. The check offers only a release strictly
  newer than the running one (it used to offer any tag that differed, older ones included) and
  can be turned off with "Check for updates at startup". Install downloads the installer and its
  `.sha256` from GitHub's own hosts, checking every redirect and capping sizes, holds the file
  open read-only, checks the hash and the installer's version resource, refuses while a DAW has
  the plugin loaded or asks first while a take is recording, then quits; the installer updates
  silently and relaunches Quarry. Plugins and other platforms still only say a release exists.
  The hash catches corruption and a swapped download, not someone who controls the release; see
  `docs/AUTO_UPDATE.md`.
- build: `tools/release/release.py` builds a release from the version in `CMakeLists.txt`. It
  refuses a dirty tree, an existing tag or a CHANGELOG with no section for the version, runs the
  unit tests, checks that `Quarry.exe`, the VST3 and the installer all carry that version, and
  writes the installer's `.sha256`, a CycloneDX SBOM and the release notes. `publish --yes`
  creates the GitHub release. The installer script no longer carries a version of its own. See
  `PACKAGING.md`.
- feat: the space bar records on the Sample page. Space starts a take and stops the one running,
  the same as a click on RECORD, and so does `r`. Both used to reach the Transcribe page's hidden
  play and record buttons from there. A focused text box still gets its own space, and a key held
  down is one click, not one per key repeat.
- feat: a take drags out of the Sample page's library and onto a track in Ableton, or into any
  other app that takes an audio file. Press a row and drag it past the edge of Quarry's window.
  The file is offered as a copy and stays in the library.
- feat: a link can be handed to the downloader without typing it. Ctrl+V (Cmd+V on macOS) with an
  http(s) URL on the clipboard, or dragging a link from a browser onto the waveform, puts the link
  in the Sample page's link box, or in the activity drawer's prompt on Transcribe, and starts
  nothing. A download starts only on Enter or the Sample page's DOWNLOAD button. Anything that is
  not a link leaves paste untouched. Still a developer surface: it needs the sidecar and yt-dlp,
  and nothing about it ships in the plugin's UI.
- feat: downloads save files and stop there. They no longer load into Transcribe and transcribe
  themselves. The Sample page gains a second row under the link box: `download to <folder>` with
  `change`, a remembered `audio / video / both` choice, and a `whole playlist` box that is off at
  every launch. Video is an H.264 + AAC mp4 so Windows can decode it; `both` adds a wav. A playlist
  goes in a subfolder, files numbered, one failed entry not stopping the rest, with the strip
  reading `3/12 downloading`. Wavs saved under the capture folder get a capture sidecar, so they
  show in the captures list and the newest is selected; elsewhere the box says
  `saved N file(s) to <folder>`. The sidecar `download` request gains optional `media` and
  `playlist`, and its response a `paths` list and a `failed` count (`path` stays for old clients).
- feat: an activity drawer, so the app says what it is doing while it does it. A take on a
  slow engine showed nothing for minutes, and the sidecar's own logs went to NUL because
  nothing read them. Press ` on Transcribe (or the chevron in the footer) and a terminal-style
  drawer slides over the column: Quarry's own stage lines, the sidecar's stage events (protocol
  version 2 adds them; `tools/sidecar/PROTOCOL.md`), its raw stderr, and every error, in one
  monospace feed; `clear` empties it. The prompt under the feed takes a URL: the sidecar fetches
  it with yt-dlp and saves it where the Sample page's download settings say. That is a
  developer surface, not a shipped feature; `docs/SIDECAR.md` says what to
  install.
- feat: a progress strip above the transport, and Cancel. The same stage feed drives a thin bar
  and a caption at the top right of the header while a job runs, with a percentage when the
  sidecar knows one. CANCEL shows for sidecar takes and downloads, kills the child, and the next
  job starts a fresh one; the built-in model has no cancellation point, so it gets the bar and
  the caption but no button. The strip captions off the stage *slug*, not the sidecar's own
  sentence: it has 169 px between the bar and Cancel, and the sentence truncated to "received
  transcribe request: en..." -- the half that named no stage at all. The drawer still shows the
  sentence, which is where there is room for it.
- fix: the sidecar's own stage events reach the app instead of its stderr. `transcribe` and
  `download` run the engine under `redirect_stdout(sys.stderr)` so library chatter cannot
  corrupt the wire, but that redirect also caught the stage events the engine itself reports
  from inside the call -- `infer`, `separate`, `stem` -- which arrived as raw JSON on stderr and
  were never parsed. Those are the slow stages a progress readout exists for; only `received`,
  `load-model`, `post` and `done`, emitted outside the block, were getting through. Protocol
  writes now go to the stdout captured at import, past any redirect, and the sidecar test names
  the `infer` stage rather than counting stages, which is what let this through.
- feat: engines are comparable on material with no ground truth. `tools/bakeoff/agreement.py`
  scores every engine pair's outputs against each other with the bake-off's own matcher, so
  real takes — which have no reference MIDI and never will — get a trust signal from
  convergence between independently trained models instead. Run against all 90 takes in the
  recording folder it found the specialists corroborating at 0.94-0.98 on the clean takes,
  fourteen unpitched takes that only the specialists decline to invent notes for, and that
  on full mixes engines disagree by instrument scope rather than accuracy (`docs/ANALYSIS.md`
  §4.2, the 2026-08-19 block).
- feat: an out-of-process transcription sidecar, and the app can use it. Set
  `QUARRY_SIDECAR_CMD` and every take transcribes through a separate Python process running a
  real model (kong, transkun or muscriptor, chosen by `QUARRY_SIDECAR_ENGINE`), measured
  through Quarry's own pipeline at onset F1 0.98, velocity F1 0.96+, and pedal F1 0.83 to
  0.90 on real piano recordings, against the built-in engine's 0.775 / 0.275 / nothing. Basic
  Pitch stays in-process as the default and the automatic per-take fallback, so an unset
  variable means current behaviour byte for byte, and a sidecar failure costs one take, not
  the session. Out of process is also the licence boundary: non-commercial weights never
  enter Quarry's binary. `docs/SIDECAR.md` is the manual; `tools/sidecar/PROTOCOL.md` is the
  wire format; `Lib/Sidecar/SidecarClient` is the client, on native pipes because
  `juce::ChildProcess` cannot write a child's stdin.
- feat: sustain pedal exists. Sidecar takes carry CC64 into exported MIDI through
  `MidiFileWriter`, and the bench grew a `pedal` column: span-level F1 at the 200 ms
  tolerance the literature uses, against ground truth that now includes each window's CC64
  stream, mid-window pedal state included. No Quarry export has ever contained a pedal event
  before this.
- feat: the bench measures real material, and answers to mir_eval. Five new corpora beside
  the synthetic one: rendered MAESTRO performances, the same 22 windows as real recordings,
  SMD's Disklavier recordings, BabySlakh mixes, and a stratified render of the local GM MIDI
  collection, all deterministic, all gitignored, all rebuilt by pinned-and-hashed fetch
  scripts (`docs/BENCH.md`). `--dump-notes` exports what the engine heard;
  `tools/bakeoff/crosscheck_mir_eval.py` matched the bench's onset arithmetic against
  `mir_eval` exactly, so the numbers are literature-comparable; `--sidecar`/`--engine` run
  any external model through identical scoring. What it found is recorded in `ANALYSIS.md`
  §4.0 and §4.2, starting with: the synthetic corpus flattered the engine by 15 points, and
  pedal density predicts almost all of the damage.
- feat: a key bench, and its verdict. `tools/keybench/` fetches the GiantSteps Key
  dataset (604 labelled EDM excerpts, labels committed so the harness survives upstream),
  rebuilds `KeyEstimate`'s exact histogram from bench dumps, and scores four key-profile sets
  by accuracy and the MIREX weighted score. Its self-test proves the relative major/minor
  blind spot `STATS.md` predicted. Measured 2026-08-19, all 604 tracks: the shipping
  Krumhansl-Kessler profile wins outright (0.513 accuracy / 0.605 MIREX) and
  Temperley-Kostka-Payne, the profile the design specified as its replacement, measures worst
  of the three classical sets, so the planned swap is off and the leverage moves to the bass
  histogram and the ribbon (`STATS.md` §4.3, tables and readings; `docs/BENCH.md` §4, the
  commands that reproduce it).

- feat: exported velocity is measured from the audio instead of taken from the model. The number
  written into every `.mid` Quarry has produced was `Notes::Event::amplitude`, the mean note
  posteriorgram over the note, which is the model's confidence and says nothing about how hard a
  key was struck. On piano that is close to fatal, because voicing, accents and the melody sitting
  above the accompaniment are carried by dynamics and nothing else. `Lib/Model/NoteVelocity` reads
  the harmonic-stacked CQT the feature extractor already produced, sums each pitch's fundamental
  and first two harmonics, peaks over the attack, and maps the take's own spread onto velocity.
  Not the span's RMS, which contains every other note sounding at the same time and reads a quiet
  note held under a loud chord as loud. Note-level velocity F1 on the bench goes 0.372 to 0.780.
- feat: a transcription bench, in `tools/bench`. Note-level precision, recall and F1 against
  reference MIDI at the standard 50 ms onset tolerance, three ways, plus mean onset error, over a
  corpus of paired files, in one command against a committed baseline. `--legacy` runs the engine
  as it stood before these changes, so a difference is attributable to the fixes rather than to
  the corpus, and `--baseline` exits non-zero when aggregate F1 falls. `make_corpus.py` writes a
  synthetic piano corpus with exact ground truth, so it is runnable before anyone has downloaded
  MAESTRO. Configure with `-DQUARRY_BUILD_BENCH=ON`. It found that the first cut of these fixes
  was a net regression, which is the entire argument for having it.

- feat: pick the window, not just the application. Two browser windows are one process, and
  nothing about a process id says which of them made the sound, so the old guess took whichever
  window happened to be a few pixels wider and named the capture after the wrong tab. Each
  window is its own row now, told apart by what it is showing. This gets the name right; the two
  still share one audio stream, and no per-window capture exists to be had.
- feat: the captures can be turned off. The window shrinks to the source picker, which becomes a
  dropdown, and Quarry folds down to a small capture tool. It reopens the way you left it.
- feat: a stereo record meter that moves. It runs on its own 60 Hz tick instead of the 250 ms
  the source list is enumerated on, and falls on a time constant rather than a step per frame,
  so a busy moment no longer makes it stall and lurch. Two lanes, because one bar cannot tell a
  centred signal from one that has quietly lost a channel.

- feat: sample one application, not the whole computer. The standalone gains a second page,
  **SAMPLE**, switched from the toolbar. It lists what is making a sound right now with a
  meter each, and records the one you pick in isolation: a browser tab and nothing else, no
  notification, no Discord ping. Because it follows that application rather than the speakers,
  you can start the take, switch to the source, play it, and switch back without any of that
  landing in the file. Windows 10 build 20348 and later; **Everything this computer plays** is
  there as a fallback, and says outright that its source is a guess.
- feat: a captured sample says where it came from. The application, the window title, the
  browser tab's URL and a picture of the window, written into the wav where the format allows
  and in full to a `.json` beside it. The sidecar is the record: there is no database, so
  deleting a sample in Explorer leaves nothing behind pointing at it.
- feat: the captures you have made, in one list. Search matches the name, the application, the
  window title, the URL and the tags at once, because knowing which field a memory lives in is
  not something anyone should have to do. **TRANSCRIBE** hands a capture to the other page,
  which is also how you listen to one.
- feat: an application at half volume is called out before you record it, in orange, with a
  button that sets it back. Loopback captures after an app's own volume slider, so 50% is 6 dB
  of loss baked into the file that no format can undo. It is the one thing about a capture that
  cannot be fixed afterwards.
- feat: captures are 32-bit float wav, exactly as the audio arrived, with no conversion, no
  dither and no decision about peaks above 0 dBFS. Silence is trimmed from both ends and the
  crop recorded, and peak, true peak and integrated loudness are measured and written down
  without anything being applied to the audio.
- feat: keep a take without opening a dialog. A **SAVE TO** bar along the bottom writes the
  recorded audio and the transcription to a folder picked once, with a toggle for each format.
  The name of the next take is shown before you commit to it, and nothing is ever overwritten.
  Both files of a take always share one name. A dropped file that is not already a wav is
  decoded and written as one, rather than copied under a name nothing could open. The folder
  and the toggles are saved with the project, so a session reopened another day writes where
  it wrote before.
- feat: Quarry now says what key a take is in. **DETECTED**, under the scale quantize controls,
  reads the transcribed notes and names the key, with a number beside it saying how strongly
  they fit. It judges the transcription as it came out of the model, so turning scale quantize
  on cannot make the reading agree with the key you typed in. Material with too little in it to
  call, a drum loop above all, reports no clear key rather than naming one. **Use it** copies
  the detected key into the snap controls. Scale quantize was only ever an instruction; this is
  the reading it looked like it was giving.
- feat: record what the computer is playing. The audio input panel has a new **System Audio**
  driver at the top of the driver list, whose inputs are the machine's playback outputs
  (speakers, headphones, an interface). Pick one and Quarry records everything coming
  out of it: a YouTube video, a browser tab, another app. Windows only, through WASAPI loopback;
  on other systems the driver list is unchanged.
- feat: the standalone app opens ready to record the computer. On its first run it points itself
  at the default playback output, so there is nothing to set up before hitting record. Running
  inside a DAW is unaffected: there the plugin still defaults to the audio the host sends it,
  because recording the host's own output while the plugin is monitored would feed back.

### Changed

- change: the sensitivity knobs offset a threshold read off the take rather than setting one
  outright. They used to map straight onto the decoder as `1 - value`, with no reference to the
  material, which asked you to find the right number by ear with no feedback; published work on
  Basic Pitch finds the difference between 0.5 and 0.6 worth close to 50% relative F1. Quarry now
  measures each posteriorgram's noise floor and fits an Otsu split above it, and the knobs move
  from there. Both default to centred, meaning "use what the audio says".
- change: notes shorter than 125 ms are no longer discarded. That floor was inherited and it is a
  musical filter wearing a noise gate's clothes: it silently deleted every semiquaver at 120 BPM
  along with every trill, grace note and ornament. 75 ms is swept on the bench rather than
  guessed, being the highest note-level F1 that still recovers every reference note.
- change: a note's reported end follows its decay instead of stopping at a global threshold. The
  old rule had no decay model, no release and no pedal, so anything that decays was truncated
  early. Detection is untouched: whether a note exists is still settled against the threshold, and
  only the offset moves.

- ui: Quarry opens on **SAMPLE**. Capturing is the first thing the app does; transcribing is
  something you then do to a capture, reached by handing one over, with **< SAMPLES** as the way
  back. The two page tabs are gone.
- ui: the captures are browsed the way they are stored, walking the dated folders rather than
  flattening every take into one list. Searching still looks everywhere, because not knowing
  which folder a thing is in is the reason anyone searches.
- ui: a capture's row says when it was taken, what the window was showing, and how long it runs.
  The application column said the same thing on every row, and loudness is something you want
  when using a sample rather than when finding one. Both are still in the sidecar.
- ui: the button that sets an application back to full volume appears only when there is an
  application below full volume. A permanent button for a rare problem teaches you to stop
  looking at that corner of the window.
- ui: the whole window moves to Obsidian, the look and feel shared across the OK Studio line,
  so Quarry matches Keys rather than the plugin it was forked from. New wordmark drawn as text
  instead of baked into the background image, new app icon, and a toolbar icon set drawn for
  this window rather than inherited from a light one.
- ui: the audio input panel is now the **SOURCE** strip, docked under the toolbar instead of
  hidden behind a microphone button. What Quarry is about to record is always on screen.
- ui: the piano keyboard down the side of the roll is gone. It was the brightest thing in the
  window, competing with the notes it labelled, and it spent 50 px of width on a pitch ruler.
- ui: transcribed notes are drawn in the app's accent, from deep to bright with amplitude,
  rather than a green to blue to red ramp that read as three categories instead of a scale.
- The plugin is now **Quarry**, part of the OK Studio line. The manufacturer code, plugin code
  and bundle id changed with it (`OKSt`/`Quar`/`com.okstudio.quarry`), so a DAW sees it as a new
  plugin and will need a rescan. Projects saved with the old NeuralNoteVideo build will **not**
  pick Quarry up in its place: those codes are how a host finds a plugin again, so it reports the
  old one as missing and drops the instance, saved state and all. There is no migration, and none
  is possible from inside the plugin. Installing Quarry does not remove an older build, it goes to
  its own folder, so if you still need those projects, keep the old one installed, or open them
  with it once and export the MIDI you want. Otherwise, add Quarry to the track and transcribe
  again.
- Settings and recordings moved with the name, and are **not** migrated. The audio input
  selection now lives under `Quarry/QuarryAudioInput.settings` instead of
  `NeuralNote/NeuralNoteVideoAudioInput.settings`, and recorded audio is written to the `Quarry`
  application-data folder instead of `NeuralNote`. The old folder and its contents are left where
  they are; pick an input again once, and delete the old folder by hand if you want the disk back.

### Removed

- remove: ASIO. Quarry no longer builds with `JUCE_ASIO`, and Steinberg's SDK is out of the tree.
  Windows Audio and DirectSound remain, and neither source anyone actually records from went
  through ASIO: the loopback path is WASAPI, and a transcription tool never spends the round-trip
  latency ASIO exists to cut. Shipping the SDK needs a signed agreement from Steinberg, which is
  a price worth paying for a live instrument and not for this.
- remove: the online description. Quarry opens no socket. A written summary was to have had a
  second rendering through a hosted model, off by default, sending extracted facts and never
  audio. It is cut rather than deferred: nothing could pay for it without either shipping an
  extractable key or standing up a proxy service, the design already treated it as an upgrade
  that every failure path fell back from, and the local paragraph was always the real feature.
  `DESCRIBE_ONLINE` is struck before the parameter ids freeze.

### Fixed

- fix: `run.py` automatically configures the installed sidecar in `tools/bakeoff/.venv` for
  both normal launches and `--no-build`. Previously a launch without `QUARRY_SIDECAR_CMD` left
  every sidecar engine unavailable even when the environment was installed. Explicit commands
  still take precedence, and an explicitly empty value keeps the sidecar disabled.

- fix: a dropped stereo file was transcribed from its left channel alone. `resampleBuffer`
  preserves the channel count and the engine is handed one pointer, so the right channel was
  discarded without a word. On a piano recorded with a spaced pair that is not half the level, it
  is the near mic's end of the keyboard. The capture path has always downmixed; only the file path
  did not.
- fix: quiet input could produce notes out of silence. The onset inference divides by the largest
  minimum note-posteriorgram difference in the take, which is zero on anything near-silent or
  heavily gated, and the resulting NaN fails every comparison at the gate that exists to reject
  the frame, so the frame passed. Upstream has the same hole.
- fix: a minor second could not survive decoding. Both decoding passes zeroed the neighbouring
  pitch bins across a note's whole duration to suppress leakage, so clusters, close voicings and
  any two-part writing touching a semitone lost a voice, structurally, every time. A neighbour is
  now zeroed only when it is weak relative to the centre bin: two strong adjacent bins are two
  notes. On the bench's minor-second case, F1 goes 0.667 to 1.000.
- fix: turning a sensitivity knob no longer re-sorts the whole file. The melodia pass sorted one
  record per (frame, pitch) on every parameter change, which on five minutes of audio is 2.27
  million records and about 36 MB, and is why the knobs stalled on long takes. The order cannot
  change between tweaks, so it is established once per take. Same output.
- fix: onsets are no longer pinned to the 11.6 ms frame grid. A parabola through the onset peak
  and its neighbours gives the vertex for three multiplies. Invisible in F1 at a 50 ms tolerance,
  as it must be; mean onset error goes 5.4 ms to 3.7 ms.

- fix: `Notes::convert` honours the note range it is given. `minFrequency` and `maxFrequency`
  were applied as the bounds of one loop, while the melodia pass that follows walks every band
  there is, so asking for 330-1567 Hz still came back with notes an octave and more below the
  floor. basic-pitch clears the posteriorgrams outside the range instead, and now so does Quarry.
  Latent in the app as shipped, which sets neither bound, but it is why the notes test had been
  red: ten of ten cases pass now, where the run used to stop at case five with sixteen events
  against a golden nine. Nothing inside a range moves, so no existing transcription changes.
- fix: the onnxruntime tarball is fetched once per machine rather than once per checkout.
  `OKSTUDIO_ONNXRUNTIME_CACHE` names a directory to keep it in, `OKSTUDIO_ONNXRUNTIME_URL` points
  the fetch at a mirror, and either way the 600 MB download is checked against a pinned SHA-256
  before it is unpacked, and dropped rather than cached if it does not unpack.
- fix: `run.py` recovers from a build tree generated for a different directory. Renaming or
  moving the repo left CMake pointing at a path that no longer existed, and the build failed
  inside MSBuild's regenerate step, nowhere near anything that suggested the cause.
- fix: the Sample page no longer opens with a source selected that nobody picked. The "nothing
  chosen" sentinel was zero, which is also a real process id, so an untouched page showed a row
  as chosen and lit the record button.
- fix: the captures list no longer slices its last row through the middle of the text. Its
  height was whatever the layout had left over rather than a whole number of rows.
- fix: the standalone no longer shows a yellow "audio input is muted to avoid feedback loop"
  banner above the window. It declared a stereo input bus it never read, since recording goes
  through the device picked in the source strip, and JUCE inferred a feedback loop from it.
- fix: text and icons meet WCAG 2.2 contrast on the dark window. The toolbar icons were drawn
  near-black for the old light theme and measured 1.09:1 against the background; several
  components still painted their labels in black, so values like the note range read at
  1.58:1. Icons now clear the 3:1 SC 1.4.11 asks of graphical objects, and text clears the
  4.5:1 SC 1.4.3 asks of text, which is the stricter rule the faintest label tier answers to.
- fix: a disabled row now looks disabled all the way through. The note range names and the
  tempo and time signature boxes paint themselves, so nothing faded them when their row was
  switched off and they read as live controls in a dead panel.
- fix: the export tempo no longer sits on top of the waveform. It kept the position it had
  when the piano keyboard reserved a gutter down the left, so once that went it covered the
  waveform, swallowed clicks meant for the playhead, and lost its own caption.

- Picking an audio input is standalone-only. In a DAW the panel now hides the driver, input and
  channel pickers and records the audio the host sends the plugin, as it always did. An ASIO driver
  serves one client at a time, so a plugin that opened one for itself could take the driver out
  from under the host it is running in.
- **System Audio** inputs are remembered by their Windows endpoint id instead of by their name. Two
  outputs can be called the same thing, and any of them can be renamed, either of which was enough
  to come back to the wrong one.
- A fresh clone builds with just `git`, `cmake` and a compiler. The okstudio kit headers Quarry
  records system audio through are checked in under `ThirdParty/okstudio`, so no checkout of that
  (private) repository is needed alongside this one. See `ThirdParty/okstudio/README.md` for how
  they are kept in sync.

### Notes

- Stopping a recording already starts transcription on its own; no extra click is needed.
