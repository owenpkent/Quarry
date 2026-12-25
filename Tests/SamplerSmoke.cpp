//
// Compile-and-link smoke test for the sampler's recording path, plus a manual harness.
//
// The unit test runner cannot touch SampleRecorder: it reaches juce_audio_formats and the
// Windows audio stack, and the pure arithmetic it rests on is already covered by
// sampler_test.h. Without this target nothing would compile the recorder except the plugin,
// and nothing at all would ever run it outside the UI.
//
// CI only builds it. Run it by hand against a machine that is making a sound:
//   SamplerSmoke                       list what is playing, and exit
//   SamplerSmoke <pid> <seconds> [dir] record that application and write the files
//   SamplerSmoke all  <seconds> [dir]  record the whole endpoint instead, the fallback path
//   SamplerSmoke library [query] [dir] read the library back, the way the browser does
//   SamplerSmoke split [dir]           record this tool itself while its title changes, and check
//                                      that the take is divided. Needs a playback device and
//                                      nothing else: its window is far off the screen and never
//                                      takes the focus, and its tone is at -60 dBFS. 18 seconds
//   SamplerSmoke playing [dir]         the same, but with Windows told which song is playing while
//                                      the title is of something else half the time. 18 seconds.
//                                      The media keys act on it meanwhile
//   SamplerSmoke reuse [dir]           close the window being recorded, open others until Windows
//                                      gives one of them the same handle, and check that nothing
//                                      of it is recorded. About half a minute
//   SamplerSmoke long <minutes> [dir]  file a made-up take that long, and say what it took
//
// There is deliberately no add_test(): a runner with no audio would record its own silence
// and prove nothing. Same reasoning as the kit's okstudio_audio_capture_smoke.
//

#include <juce_audio_formats/juce_audio_formats.h>

#include "Sampler/ScreenMath.h" // before Windows, whose min and max it cannot live with
#include "Components/Views/SourceOrder.h"
#include "Sampler/SampleLibrary.h"
#include "Sampler/SampleRecorder.h"
#include "smoke_player.h"

#include <mmsystem.h>
#include <psapi.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>

#if JUCE_WINDOWS

using okstudio::capture::WasapiProcessLoopback;
using quarry::sampler::SampleRecorder;
using quarry::sampler::WindowTag;

namespace
{
int listSources()
{
    if (! WasapiProcessLoopback::isSupported())
    {
        std::printf("This Windows is older than build 20348: no per-application recording.\n");
        return 1;
    }

    const auto sessions = WasapiProcessLoopback::sessions();

    if (sessions.empty())
    {
        std::printf("Nothing has an audio session on the default playback device.\n");
        return 0;
    }

    std::printf("%-8s %-28s %-8s %-8s %s\n", "PID", "APPLICATION", "VOLUME", "PEAK", "STATE");

    for (const auto& session : sessions)
        std::printf("%-8u %-28s %5.0f%%   %-8.4f %s%s\n",
                    (unsigned) session.processId,
                    session.processName.toRawUTF8(),
                    session.volume * 100.0f,
                    session.peak,
                    session.isPlaying ? "playing" : "idle",
                    session.volume < 0.999f ? "   <-- below 100%, baked into any capture" : "");

    std::printf("\nPick a pid with a moving peak and pass it in.\n");
    return 0;
}

/** Reads the library back off its own sidecars, which is what the browser does at startup. */
int showLibrary(const juce::File& root, const juce::String& query)
{
    const auto all = quarry::sampler::SampleLibrary::scan(root);
    const auto shown = quarry::sampler::SampleLibrary::filter(all, query);

    std::printf("root          : %s\n", root.getFullPathName().toRawUTF8());
    std::printf("captured      : %d\n", (int) all.size());

    if (query.isNotEmpty())
        std::printf("matching '%s' : %d\n", query.toRawUTF8(), (int) shown.size());

    std::printf("\n%-52s %-7s %-9s %s\n", "NAME", "LENGTH", "LOUDNESS", "SOURCE");

    for (const auto& entry : shown)
        std::printf("%-52s %5.1fs  %6.1f LUFS %s%s\n",
                    entry.displayName().toRawUTF8(),
                    entry.durationSec,
                    entry.lufs,
                    entry.appName.toRawUTF8(),
                    entry.isolatedToProcess ? "" : " (guessed)");

    if (! shown.empty())
    {
        const auto& first = shown.front();
        std::printf("\nnewest        : %s\n", first.displayName().toRawUTF8());
        std::printf("  title       : %s\n", first.windowTitle.toRawUTF8());
        std::printf("  url         : %s\n", first.url.isEmpty() ? "(none)" : first.url.toRawUTF8());
        std::printf("  screenshot  : %s\n", first.imageFile.existsAsFile() ? "present" : "(none)");
    }

    return all.empty() ? 1 : 0;
}

int record(juce::uint32 processId, double seconds, const juce::File& root, bool everything)
{
    okstudio::capture::AudioSession chosen;
    bool found = false;

    if (! everything)
    {
        for (const auto& session : WasapiProcessLoopback::sessions())
        {
            if (session.processId == processId)
            {
                chosen = session;
                found = true;
                break;
            }
        }

        if (! found)
        {
            std::printf("No audio session for pid %u. Run with no arguments to see what there is.\n",
                        (unsigned) processId);
            return 1;
        }
    }

    if (everything)
        std::printf("recording     : everything this computer plays (source will be a guess)\n");
    else
        std::printf("recording     : %s (pid %u)\n", chosen.processName.toRawUTF8(), (unsigned) processId);

    if (! everything)
        std::printf("session volume: %.0f%%%s\n", chosen.volume * 100.0f,
                    chosen.volume < 0.999f ? "  <-- this loss is permanent" : "");

    std::printf("writing to    : %s\n\n", root.getFullPathName().toRawUTF8());

    SampleRecorder recorder;
    const auto started = everything ? recorder.startEndpoint(root) : recorder.start(chosen, root);

    if (started.failed())
    {
        std::printf("FAILED to start: %s\n", started.getErrorMessage().toRawUTF8());
        return 1;
    }

    const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) (seconds * 1000.0);

    while (juce::Time::getMillisecondCounter() < until)
    {
        juce::Thread::sleep(200);
        std::printf("\r  %.1f s, peak %.4f   ", recorder.recordedSeconds(), recorder.readPeak());
        std::fflush(stdout);
    }

    std::printf("\n\n");

    const auto written = recorder.stop();

    if (! written.ok)
    {
        std::printf("FAILED: %s\n", written.message.toRawUTF8());
        return 1;
    }

    const auto& meta = written.metadata;

    std::printf("--- kept ---\n");
    std::printf("isolation     : %s\n", meta.source.isolatedToProcess ? "process" : "endpoint (source guessed)");
    std::printf("audio         : %s (%lld bytes)\n",
                written.audioFile.getFullPathName().toRawUTF8(),
                (long long) written.audioFile.getSize());
    std::printf("sidecar       : %s\n", written.sidecarFile.getFileName().toRawUTF8());
    std::printf("window title  : %s\n",
                meta.source.windowTitle.isEmpty() ? "(none found)" : meta.source.windowTitle.toRawUTF8());
    std::printf("url           : %s\n",
                meta.source.url.isEmpty() ? "(none, or not a browser)" : meta.source.url.toRawUTF8());
    std::printf("screenshot    : %s\n",
                meta.source.screenshotFile.isEmpty() ? "(none)" : meta.source.screenshotFile.toRawUTF8());
    std::printf("format        : %d ch @ %.0f Hz float32\n", meta.audio.channels, meta.audio.sampleRate);
    std::printf("duration      : %.2f s kept of %.2f s captured\n",
                meta.audio.durationSec, meta.trim.originalDurationSec);
    std::printf("trimmed       : %s (%.3f s to %.3f s)\n",
                meta.trim.foundSound ? "yes" : "no sound found",
                meta.trim.startSec, meta.trim.endSec);
    std::printf("peak          : %.2f dBFS\n", meta.audio.loudness.peakDb);
    std::printf("true peak     : %.2f dBFS\n", meta.audio.loudness.truePeakDb);
    std::printf("loudness      : %.2f LUFS\n", meta.audio.loudness.lufs);

    // Read the file back rather than trusting that writing it worked. A wav that does not
    // open is exactly the failure this whole design was arranged to avoid.
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(written.audioFile));

    if (reader == nullptr)
    {
        std::printf("\nFAILED: the wav we just wrote does not open.\n");
        return 1;
    }

    std::printf("\nreads back    : %d ch @ %.0f Hz, %d bit%s, %lld frames\n",
                (int) reader->numChannels, reader->sampleRate, reader->bitsPerSample,
                reader->usesFloatingPointData ? " float" : " int",
                (long long) reader->lengthInSamples);

    const auto roundTripped = reader->usesFloatingPointData && reader->bitsPerSample == 32;
    std::printf("float32       : %s\n", roundTripped ? "yes" : "NO, something converted it");

    return roundTripped ? 0 : 1;
}

/** 7 s of tone, half a second of nothing, 6.5 s of another tone, then nothing. */
juce::MemoryBlock quietSong()
{
    constexpr int rate = 48000, seconds = 20;
    juce::MemoryOutputStream wav;
    wav.write("RIFF", 4); wav.writeInt(36 + rate * seconds * 2); wav.write("WAVEfmt ", 8);
    wav.writeInt(16); wav.writeShort(1); wav.writeShort(1); wav.writeInt(rate); wav.writeInt(rate * 2);
    wav.writeShort(2); wav.writeShort(16);
    wav.write("data", 4); wav.writeInt(rate * seconds * 2);

    for (int i = 0; i < rate * seconds; ++i)
    {
        const auto t = (double) i / rate;
        const auto hz = t < 7.0 ? 330.0 : t >= 7.5 && t < 14.0 ? 440.0 : 0.0;
        wav.writeShort((short) std::lround(33.0 * std::sin(2.0 * juce::MathConstants<double>::pi * hz * t)));
    }

    return wav.getMemoryBlock();
}

int splitItself(const juce::File& root)
{
    // Where nobody will see it, and never active. It is a shown window all the same, so that there
    // is a picture to take of it, and it can be seen that none was. The recorder is handed it as the
    // page hands over the one picked. Its title is blank as the recording starts, as it can be while
    // something loads.
    auto* window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP,
                                   -30000, -30000, 320, 200, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    const auto song = quietSong();

    okstudio::capture::AudioSession self;
    self.processId = GetCurrentProcessId();
    self.processName = "SamplerSmoke.exe";

    using namespace quarry::sampler;
    const auto anything = [](const juce::String&) { return true; };
    const auto handle = (juce::uint64) (juce::pointer_sized_uint) window;
    auto list = std::make_unique<ListedWindows>();
    auto picked = *list->choose(handle, self.processId, list->see(handle).mark);

    // The title goes blank after it was picked, as while something loads. The next refresh has to find
    // it all the same, and no other window without a title.
    const auto pickedKey = [&](juce::uint32 recorded)
    {
        return SourceOrder::SourcePick::onRow(SourceOrder::key(self.processId, handle, recorded, picked.tag->window().tagValue));
    };
    const auto refreshed = [&](juce::uint64 keep)
    {
        std::vector<SourceOrder::Key> keys;

        for (const auto& found : windowsOfSource(self.processId, keep))
        {
            const auto seen = list->see(found.handle);
            keys.push_back(SourceOrder::key(seen.ownerPid, found.handle, self.processId, seen.mark));
        }

        return keys;
    };
    const auto stateIn = [](const std::vector<SourceOrder::Key>& keys, const SourceOrder::SourcePick& pick)
    {
        return SourceOrder::pickState(pick, keys, std::vector<bool>(keys.size(), false));
    };
    SetWindowTextW(window, L"");
    auto* nameless = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, -30000, -30000, 320, 200,
                                     nullptr, nullptr, nullptr, nullptr);
    ShowWindow(nameless, SW_SHOWNOACTIVATE);
    const auto blank = refreshed(handle).size() == 1
                    && stateIn(refreshed(handle), pickedKey(self.processId)) == SourceOrder::PickState::listed
                    && stateIn(refreshed(handle), pickedKey(self.processId + 1)) == SourceOrder::PickState::soundMoved
                    && stateIn(refreshed(0), pickedKey(self.processId)) == SourceOrder::PickState::notShowing;
    DestroyWindow(nameless);
    SetWindowTextW(window, L"(3) First Song");
    std::printf("the picked window is found while its title is blank, and no other is: %s\n", blank ? "yes" : "NO");

    SampleRecorder recorder;
    recorder.setSplitting(true);

    if (const auto started = recorder.start(self, root, picked); started.failed())
    {
        std::printf("FAILED to start: %s\n", started.getErrorMessage().toRawUTF8());
        return 1;
    }

    PlaySoundW((LPCWSTR) song.getData(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);

    // The title is a little late for the first change, and flickers, as real ones do.
    const std::vector<std::pair<double, const wchar_t*>> script {
        { 0.6, L"(3) First Song" }, { 3.0, L"(4) First Song" }, { 5.0, L"Loading" }, { 5.8, L"(4) First Song" }, { 7.9, L"Second Song" }, { 14.2, L"Paused" }
    };
    size_t next = 0;

    while (recorder.recordedSeconds() < 17.5 && recorder.streamFailure().isEmpty())
    {
        if (next < script.size() && recorder.recordedSeconds() >= script[next].first)
            SetWindowTextW(window, script[next++].second);

        // The window has to answer when it is asked what it is showing.
        for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);)
            DispatchMessageW(&message);

        recorder.watchTitle();
        juce::Thread::sleep(16);
    }

    const auto changes = recorder.titleChanges();
    const auto before = juce::Time::getMillisecondCounterHiRes();
    const auto pieces = recorder.stopPieces();
    std::printf("%d changes, %d pieces, filed in %.0f ms\n", changes, (int) pieces.size(),
                juce::Time::getMillisecondCounterHiRes() - before);
    PlaySoundW(nullptr, nullptr, 0);

    // A window that has closed is described as nothing, even with another of the same
    // application's still open. So is one whose title has moved on, and one whose tag has been taken
    // off.
    auto tag = std::make_unique<WindowTag>(handle);
    const auto pinned = tag->window();
    auto* other = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"Private", WS_POPUP, -30000, -30000,
                                  320, 200, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(other, SW_SHOWNOACTIVATE);

    const auto readable = readPinned(pinned, anything).image.isValid();
    const auto movedOn = readPinned(pinned, [](const juce::String& title) { return title == "Second Song"; }).image.isValid();
    const auto nothingFrom = [&](const PinnedWindow& p)
    {
        return ! isStillOpen(p) && titleOfPinned(p).isEmpty() && ! readPinned(p, anything).image.isValid();
    };

    // One tag however often the list sees the window. It stays with the pick when the list has gone,
    // and goes with the pick. Two at once do not disturb each other.
    const auto once = list->see(handle).mark != 0 && list->see(handle).mark == picked.tag->window().tagValue;
    list.reset();
    const auto outlives = once && isStillOpen(picked.tag->window());
    picked = {};
    const auto properties = [](HWND w)
    {
        int count = 0;
        EnumPropsExW(w, [](HWND, LPWSTR name, HANDLE, ULONG_PTR to) -> BOOL
        {
            // The name can be a number and not text at all.
            if (((ULONG_PTR) name >> 16) != 0 && juce::String(name).startsWith("Quarry."))
                ++*(int*) to;
            return TRUE;
        }, (LPARAM) &count);
        return count;
    };
    auto tidy = outlives && properties(window) == 1;
    {
        const WindowTag second(handle);
        tidy = tidy && properties(window) == 2 && isStillOpen(second.window()) && isStillOpen(pinned);
    }
    tidy = tidy && properties(window) == 1 && isStillOpen(pinned);
    tag.reset();
    tidy = tidy && properties(window) == 0 && nothingFrom(pinned);

    // Names are a thing Windows has sixteen thousand of, for everybody. None may be left behind.
    for (int i = 0; i < 40000 && tidy; ++i)
        tidy = WindowTag(handle).window().isSet();

    std::printf("tags come off, and leave no names behind: %s\n", tidy ? "yes" : "NO");

    // Picked from a list. One that could not be tagged, which has no mark, gives its sound and nothing
    // else, and once it has closed neither can be recorded, though "Private" is there to be found.
    ListedWindows again;
    const auto seen = again.see(handle);
    const auto last = *again.choose(handle, self.processId, seen.mark);
    const auto untagged = *again.choose(handle, self.processId, 0);
    recorder.setSplitting(false);

    const auto soundOnly = [&]
    {
        if (untagged.tag != nullptr || untagged.soundOnly.isEmpty() || canBeShown(untagged)
            || recorder.start(self, root, untagged).failed())
            return false;

        juce::Thread::sleep(700);
        const auto about = recorder.stop().metadata.source;
        return about.windowTitle.isEmpty() && about.url.isEmpty() && about.screenshotFile.isEmpty();
    }();

    const auto heldOn = seen.title == "Paused" && last.tag != nullptr && titleOfPinned(last.tag->window()) == "Paused" && canBeShown(last);
    DestroyWindow(window);

    const auto closed = heldOn && nothingFrom(last.tag->window()) && ! WindowTag(handle).window().isSet()
                     && checkPickedWindow(last) == PickedWindow::gone && recorder.start(self, root, last).failed()
                     && checkPickedWindow(untagged) == PickedWindow::gone && recorder.start(self, root, untagged).failed()
                     && ! again.choose(handle, self.processId, seen.mark) && again.see(handle).ownerPid == 0;
    DestroyWindow(other);

    const auto strict = blank && readable && ! movedOn && heldOn && closed && tidy && soundOnly;
    std::printf("closed and untagged windows are left alone: %s (sound only: %s, closed: %s)\n",
                strict ? "yes" : "NO", soundOnly ? "yes" : "NO", closed ? "yes" : "NO");

    for (const auto& piece : pieces)
        std::printf("  %s  %-40s %.2f s, from %.2f to %.2f of the recording, picture %s\n", piece.ok ? "ok" : "FAILED",
                    piece.audioFile.getFileName().toRawUTF8(), piece.metadata.audio.durationSec,
                    piece.metadata.split.startSec, piece.metadata.split.endSec,
                    piece.metadata.source.screenshotFile.isEmpty() ? "no" : "yes");

    auto pages = false;

    for (const auto& piece : pieces)
        pages = pages || piece.metadata.source.url.isNotEmpty() || piece.metadata.source.screenshotFile.isNotEmpty()
             || piece.audioFile.withFileExtension("png").existsAsFile();

    const auto good = strict && ! pages && changes == 2 && pieces.size() == 2 && pieces[0].ok && pieces[1].ok
                   && pieces[0].metadata.source.windowTitle.contains("First Song")
                   && pieces[1].metadata.source.windowTitle == "Second Song"
                   && std::abs(pieces[0].metadata.audio.durationSec - 7.0) < 0.1
                   && std::abs(pieces[1].metadata.audio.durationSec - 6.5) < 0.1;

    std::printf("%s\n", good ? "PASSED" : "FAILED: wanted First Song at 7.0 s and Second Song at 6.5 s, and no picture");
    return good ? 0 : 1;
}

/**
 * A browser, as far as the recorder can tell: it plays one song and then another, while the tab in
 * front, and so the window's title, is of something else. Only the songs may divide the take, and
 * nothing of any tab may be written down, not even of one whose title has the song's in it. The two
 * songs are by different artists and are called the same on screen. Near the end the window closes.
 */
int playSongs(const juce::File& root)
{
    auto* window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"Private page", WS_POPUP,
                                   -30000, -30000, 320, 200, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    const auto song = quietSong();
    const auto handle = (juce::uint64) (juce::pointer_sized_uint) window;

    okstudio::capture::AudioSession self;
    self.processId = GetCurrentProcessId();
    self.processName = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getFileName();

    SmokePlayer player(window);

    SampleRecorder recorder;
    recorder.setSplitting(true);

    quarry::sampler::ListedWindows list;

    if (const auto started = recorder.start(self, root, *list.choose(handle, self.processId, list.see(handle).mark));
        started.failed())
    {
        std::printf("FAILED to start: %s\n", started.getErrorMessage().toRawUTF8());
        return 1;
    }

    PlaySoundW((LPCWSTR) song.getData(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);

    // The recorder has had time to read the window when it hears of the first song. Then another tab
    // for long enough to count, and more, one of them with the song's title in its own. The second
    // song starts behind them. At the end the player is paused.
    const std::vector<std::pair<double, std::function<void()>>> script {
        { 0.8, [&] { player.play(L"North", L"Intro - Live"); } },
        { 2.5, [&] { SetWindowTextW(window, L"Intro - Live and other private things"); } },
        { 5.5, [&] { SetWindowTextW(window, L"Private page"); } },
        { 6.5, [&] { SetWindowTextW(window, L"South and other private things"); } },
        { 7.6, [&] { player.play(L"South", L"Intro - Live"); } },
        { 14.2, [&] { player.pause(); } },
        { 14.4, [&] { SetWindowTextW(window, L"Another private page"); } }
    };
    size_t next = 0;

    while (recorder.recordedSeconds() < 17.5 && recorder.streamFailure().isEmpty())
    {
        if (next < script.size() && recorder.recordedSeconds() >= script[next].first)
            script[next++].second();

        for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);)
            DispatchMessageW(&message);

        recorder.watchTitle();
        juce::Thread::sleep(16);
    }

    const auto followed = recorder.followsNowPlaying();
    const auto changes = recorder.titleChanges();

    // Closed while the take runs: it stops being divided, says so, and keeps what it found.
    const auto watchedUntil = recorder.isWatching();
    DestroyWindow(window);
    juce::Thread::sleep(300);
    recorder.watchTitle();
    const auto saysSo = watchedUntil && ! recorder.isWatching() && recorder.titleChanges() == changes;
    std::printf("says that the window has closed: %s\n", saysSo ? "yes" : "NO");

    const auto pieces = recorder.stopPieces();
    PlaySoundW(nullptr, nullptr, 0);

    std::printf("goes by what is playing: %s, %d changes, %d pieces\n", followed ? "yes" : "NO", changes, (int) pieces.size());
    auto secret = true;

    for (const auto& piece : pieces)
    {
        const auto& about = piece.metadata;
        secret = secret && ! about.toJson().containsIgnoreCase("private") && about.source.windowTitle.isEmpty()
              && about.source.url.isEmpty() && about.source.screenshotFile.isEmpty()
              && ! piece.audioFile.withFileExtension("png").existsAsFile();
        std::printf("  %s  %-44s %.2f s, window title \"%s\", picture %s\n", piece.ok ? "ok" : "FAILED",
                    piece.audioFile.getFileName().toRawUTF8(), about.audio.durationSec, about.source.windowTitle.toRawUTF8(),
                    about.source.screenshotFile.isEmpty() ? "no" : "yes");
    }

    const auto good = followed && saysSo && changes == 1 && pieces.size() == 2 && pieces[0].ok && pieces[1].ok && secret
                   && pieces[0].metadata.media.title == "Intro - Live" && pieces[0].metadata.media.artist == "North"
                   && pieces[1].metadata.media.title == "Intro - Live" && pieces[1].metadata.media.artist == "South"
                   && pieces[0].audioFile.getFileName().startsWith("North - Intro - Live")
                   && pieces[1].audioFile.getFileName().startsWith("South - Intro - Live")
                   && std::abs(pieces[0].metadata.audio.durationSec - 7.0) < 0.1
                   && std::abs(pieces[1].metadata.audio.durationSec - 6.5) < 0.1;

    std::printf("%s\n", good ? "PASSED" : "FAILED: wanted the two songs, 7.0 s and 6.5 s, and nothing of the other pages");
    return good ? 0 : 1;
}

/** Paints a window one colour, so that a picture of it says which it was. */
LRESULT CALLBACK plainWindow(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_PAINT || message == WM_PRINTCLIENT || message == WM_ERASEBKGND)
    {
        RECT area {};
        GetClientRect(window, &area);
        PAINTSTRUCT paint {};
        auto* dc = message == WM_PAINT ? BeginPaint(window, &paint) : (HDC) w;
        auto* brush = CreateSolidBrush((COLORREF) GetWindowLongPtrW(window, GWLP_USERDATA));
        FillRect(dc, &area, brush);
        DeleteObject(brush);

        if (message == WM_PAINT)
            EndPaint(window, &paint);

        return 1;
    }

    return DefWindowProcW(window, message, w, l);
}

/**
 * The one thing that could put a stranger's window into a recording: the picked window closes, and
 * Windows gives its handle to another of the same process with the same title. Done for real.
 */
int reuseHandle(const juce::File& root)
{
    using namespace quarry::sampler;

    WNDCLASSW kind {};
    kind.lpfnWndProc = plainWindow;
    kind.lpszClassName = L"QuarrySmoke";
    kind.hInstance = GetModuleHandleW(nullptr);
    RegisterClassW(&kind);

    const auto make = [&](COLORREF colour)
    {
        auto* made = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kind.lpszClassName, L"Song", WS_POPUP, -30000, -30000,
                                     320, 200, nullptr, nullptr, kind.hInstance, nullptr);
        SetWindowLongPtrW(made, GWLP_USERDATA, (LONG_PTR) colour);
        return made;
    };
    // Painted there and then, without a message being dispatched.
    const auto show = [](HWND shown)
    {
        ShowWindow(shown, SW_SHOWNOACTIVATE);
        UpdateWindow(shown);
    };
    const auto colourOf = [](const juce::Image& image)
    {
        return image.isValid() ? image.getPixelAt(image.getWidth() / 2, image.getHeight() / 2) : juce::Colour();
    };

    auto* window = make(RGB(255, 0, 0));
    show(window);
    const auto handle = (juce::uint64) (juce::pointer_sized_uint) window;
    const auto anything = [](const juce::String&) { return true; };

    // As the page has it: seen by the list, put in the menu with the mark it got, and picked.
    ListedWindows list;
    const auto offered = SourceOrder::SourcePick::onRow(
        SourceOrder::key(GetCurrentProcessId(), handle, GetCurrentProcessId(), list.see(handle).mark));
    const auto chosen = list.choose(handle, GetCurrentProcessId(), offered.key.mark).value_or(ChosenWindow());
    const auto& picked = chosen.tag;

    if (picked == nullptr)
    {
        std::printf("FAILED: could not tag a window of its own\n");
        return 1;
    }

    okstudio::capture::AudioSession self;
    self.processId = GetCurrentProcessId();
    self.processName = "SamplerSmoke.exe";
    SampleRecorder recorder;
    recorder.setSplitting(true);

    if (const auto started = recorder.start(self, root, chosen); started.failed())
    {
        std::printf("FAILED to start: %s\n", started.getErrorMessage().toRawUTF8());
        return 1;
    }

    // How long a new window takes to reach the screen is up to Windows.
    const auto colourOnceDrawn = [&](const PinnedWindow& drawn, juce::Colour expected)
    {
        auto seen = juce::Colour();

        for (int tries = 0; tries < 50 && seen != expected; ++tries)
        {
            juce::Thread::sleep(100);
            seen = colourOf(readPinned(drawn, anything).image);
        }

        return seen;
    };
    const auto before = colourOnceDrawn(picked->window(), juce::Colours::red);

    // Everything happens inside one reading: it has found the window there, and then the window
    // closes and another takes its handle before the address and the picture are read. No message
    // is dispatched from here on, so nothing that is told of a window closing could have heard.
    long windows = 0, inPlace = 0;
    auto reused = false;
    HWND other = nullptr;
    const auto began = juce::Time::getMillisecondCounter();
    PinnedReading during;

    // And all of that inside what the video does to take hold of the window, which has to notice.
    const auto filmed = screenmath::bindWhilePicked([&] { return canBeShown(chosen); }, [&] {
    during = readPinned(picked->window(), [&](const juce::String& title)
    {
        if (windows == 0)
        {
            DestroyWindow(window);

            // A closed window's place in Windows' list is used again at once, with a number that
            // goes up by one, until it comes round. Windows that are never shown are quicker to go
            // through, and a real one takes over just before. One that lands in another place is
            // kept for a while, so that the next has to go somewhere else.
            const auto numberOf = [](HWND w) { return (juce::uint32) (juce::pointer_sized_uint) w; };
            const auto wanted = numberOf(window);
            std::vector<HWND> inTheWay;
            auto close = false;
            const auto elapsed = [&] { return juce::Time::getMillisecondCounter() - began; };

            while (! reused && elapsed() < 240000 && (elapsed() < 15000 || inPlace > 1000))
            {
                ++windows;
                other = close ? make(RGB(0, 0, 255))
                              : CreateWindowExW(0, kind.lpszClassName, L"Song", 0, 0, 0, 10, 10, HWND_MESSAGE, nullptr, kind.hInstance, nullptr);
                reused = close && other == window;

                if (reused)
                    break;

                // With a tag of its own that nobody takes off: Windows has to do that.
                SetPropW(other, (L"Quarry.Smoke." + std::to_wstring(windows)).c_str(), (HANDLE) 1);

                if ((numberOf(other) & 0xffff) != (wanted & 0xffff))
                {
                    inTheWay.push_back(other);

                    if (inTheWay.size() > 200)
                    {
                        for (auto* w : inTheWay)
                            DestroyWindow(w);
                        inTheWay.clear();
                    }

                    continue;
                }

                ++inPlace;
                close = (((wanted >> 16) - (numberOf(other) >> 16)) & 0xffff) < 20;
                DestroyWindow(other);
            }

            for (auto* w : inTheWay)
                DestroyWindow(w);

            if (! reused)
                return false;

            show(other);
        }

        return title == "Song";
    });
    });

    std::printf("the handle came round again: %s, after %ld windows, %ld of them in its place, %.0f s\n", reused ? "yes" : "NO",
                windows, inPlace, (juce::Time::getMillisecondCounter() - began) / 1000.0);

    if (! reused)
    {
        recorder.discard();
        std::printf("FAILED: Windows did not give the handle out again, so nothing was tested\n");
        return 1;
    }

    // The menu was open all that time, and now its item is clicked: before the list has seen the new
    // window, and after. The new one is offered as itself and has no part in the old item.
    const auto clicked = [&]
    {
        return SourceOrder::resolveMenuChoice({ offered }, 1, [&](const SourceOrder::SourcePick& pick)
        {
            return SourceOrder::pickStillThere(pick, { offered.key }, { false }, [&](const SourceOrder::Key& key)
            {
                return list.isOpen(key.windowHandle, key.ownerPid, key.mark);
            });
        }).kind == SourceOrder::MenuChoice::Kind::closed && ! list.choose(handle, offered.key.ownerPid, offered.key.mark);
    };
    auto menu = clicked();
    menu = menu && GetPropW(other, picked->window().tag.c_str()) == nullptr;
    const auto next = list.see(handle);
    menu = menu && next.mark != 0 && next.mark != offered.key.mark && clicked()
        && list.choose(handle, offered.key.ownerPid, next.mark).has_value();
    std::printf("an item made for the first window does not pick the second: %s\n", menu ? "yes" : "NO");

    // A tag put on now says what a look at the handle alone would have let through.
    auto stranger = juce::Colour();
    {
        const WindowTag fresh(handle);
        stranger = colourOnceDrawn(fresh.window(), juce::Colours::blue);
    }

    // Everything but the tag says it is the window that was picked.
    SampleRecorder late;
    const auto alike = isWindowOwnedBy(handle, chosen.ownerPid) && windowState(handle).visible;
    const auto refused = ! filmed && checkPickedWindow(chosen) == PickedWindow::gone && late.start(self, root, chosen).failed();
    std::printf("same process, handle and showing: %s, refused by the recorder and the video: %s\n",
                alike ? "yes" : "NO", refused ? "yes" : "NO");

    // A new title on it is not a change either.
    SetWindowTextW(other, L"Private");
    const auto until = juce::Time::getMillisecondCounter() + 3500;

    while (juce::Time::getMillisecondCounter() < until)
    {
        recorder.watchTitle();
        juce::Thread::sleep(16);
    }

    const auto changes = recorder.titleChanges();
    const auto stopped = ! recorder.isWatching();
    const auto pieces = recorder.stopPieces();
    const auto left = ! isStillOpen(picked->window()) && titleOfPinned(picked->window()).isEmpty();
    DestroyWindow(other);

    // A recording that is being divided reads no picture, of either.
    auto described = false;

    for (const auto& piece : pieces)
        if (const auto file = piece.audioFile.withFileExtension("png"); file.existsAsFile())
            described = described || colourOf(juce::ImageFileFormat::loadFrom(file)) == juce::Colours::blue;

    std::printf("before: %s, the new window's own: %s, read across the change: %s\n", before.toString().toRawUTF8(),
                stranger.toString().toRawUTF8(), during.image.isValid() ? "SOMETHING" : "nothing");
    std::printf("%d changes, %d pieces, first \"%s\"\n", changes, (int) pieces.size(),
                pieces.front().metadata.source.windowTitle.toRawUTF8());

    const auto good = reused && menu && stopped && alike && refused && before == juce::Colours::red && stranger == juce::Colours::blue && ! during.image.isValid()
                   && during.url.isEmpty() && changes == 0 && pieces.size() == 1 && pieces[0].ok && left && ! described
                   && pieces[0].metadata.source.windowTitle == "Song" && ! pieces[0].metadata.toJson().contains("Private");
    std::printf("%s\n", good ? "PASSED" : "FAILED: something of the new window was taken for the one that was picked");
    return good ? 0 : 1;
}

/** Stop, with a finished picture in hand and nowhere to write the sound. The picture has to be left. */
int keepThePicture(const juce::File& root)
{
    const auto song = quietSong();
    okstudio::capture::AudioSession self;
    self.processId = GetCurrentProcessId();
    self.processName = "SamplerSmoke.exe";

    // A file is where the month's folder goes.
    root.createDirectory();
    const auto month = root.getChildFile(quarry::sampler::dateFolder(juce::Time::getCurrentTime()));

    if (month.exists())
    {
        std::printf("FAILED: give this an empty folder\n");
        return 1;
    }

    month.replaceWithText("not a folder");

    SampleRecorder::CompanionVideo picture;
    picture.tempFile = root.getChildFile(".quarry-picture-smoke.mp4.part");
    picture.tempFile.replaceWithText("a finished picture");

    SampleRecorder recorder;

    if (const auto started = recorder.start(self, root); started.failed())
    {
        // Or the next run in this folder would find them and stop.
        month.deleteFile();
        picture.tempFile.deleteFile();
        std::printf("FAILED to start: %s\n", started.getErrorMessage().toRawUTF8());
        return 1;
    }

    PlaySoundW((LPCWSTR) song.getData(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    juce::Thread::sleep(1500);
    const auto heard = recorder.recordedSeconds();
    const auto take = recorder.stop(&picture);
    PlaySoundW(nullptr, nullptr, 0);
    month.deleteFile();

    // A second Stop, and a discard, have nothing to throw away.
    const auto twice = recorder.stop(&picture);
    recorder.discard();

    std::printf("%.1f s recorded. %s\n", heard, (quarry::sampler::filedStatus(take) + "\n" + quarry::sampler::filedDetails(take)).toRawUTF8());
    const auto good = heard > 0.5 && ! take.ok && ! twice.ok && twice.looseVideo == juce::File()
                   && take.looseVideo.loadFileAsString() == "a finished picture";
    std::printf("%s\n", good ? "PASSED" : "FAILED: the picture is gone");
    return good ? 0 : 1;
}

/** Files one long take, to see that doing so needs little more memory than holding it does. */
int fileLongTake(double minutes, const juce::File& root)
{
    const auto peakMb = []
    {
        PROCESS_MEMORY_COUNTERS counters { sizeof(counters) };
        GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
        return (double) counters.PeakPagefileUsage / 1.0e6;
    };

    quarry::sampler::TakeAudio audio;
    audio.setChannels(2);
    std::vector<float> second(48000);

    for (size_t i = 0; i < second.size(); ++i)
        second[i] = 0.3f * std::sin(0.03f * (float) i);

    const float* both[2] = { second.data(), second.data() };

    for (int i = 0; i < (int) (minutes * 60.0); ++i)
        audio.append(both, 2, (int) second.size());

    const auto held = peakMb();
    const auto before = juce::Time::getMillisecondCounterHiRes();

    quarry::sampler::SampleMetadata about;
    about.capturedAt = juce::Time::getCurrentTime();
    about.source.windowTitle = "Long take";
    const auto filed = quarry::sampler::fileTake(audio, 0, audio.frames(), 48000.0, about, {}, root);

    std::printf("%s. Took %.1f s. Memory: %.0f MB holding it, %.0f MB at most while filing it\n",
                filed.message.toRawUTF8(), (juce::Time::getMillisecondCounterHiRes() - before) / 1000.0, held, peakMb());
    return filed.ok ? 0 : 1;
}
} // namespace

int main(int argc, char** argv)
{
    // No JUCE initialiser: nothing here touches the message thread. The recorder's capture
    // thread is its own, and the file writing is plain juce_core.
    if (argc < 2)
        return listSources();

    const auto everything = juce::String(argv[1]) == "all";
    const auto processId = everything ? 0u : (juce::uint32) std::strtoul(argv[1], nullptr, 10);
    const auto seconds = argc > 2 ? std::atof(argv[2]) : 8.0;

    const auto root = argc > 3
                        ? juce::File(juce::String(juce::CharPointer_UTF8(argv[3])))
                        : juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                              .getChildFile("Quarry Captures");

    if (juce::String(argv[1]) == "library")
        return showLibrary(argc > 3 ? juce::File(juce::String(juce::CharPointer_UTF8(argv[3]))) : root,
                           argc > 2 ? juce::String(juce::CharPointer_UTF8(argv[2])) : juce::String());

    if (juce::String(argv[1]) == "long")
        return fileLongTake(argc > 2 ? std::atof(argv[2]) : 10.0, root);

    if (juce::String(argv[1]) == "playing")
        return playSongs(argc > 2 ? juce::File(juce::String(juce::CharPointer_UTF8(argv[2]))) : root);

    if (juce::String(argv[1]) == "reuse")
        return reuseHandle(argc > 2 ? juce::File(juce::String(juce::CharPointer_UTF8(argv[2]))) : root);

    if (juce::String(argv[1]) == "picture")
        return keepThePicture(argc > 2 ? juce::File(juce::String(juce::CharPointer_UTF8(argv[2]))) : root);

    if (juce::String(argv[1]) == "split")
        return splitItself(argc > 2 ? juce::File(juce::String(juce::CharPointer_UTF8(argv[2]))) : root);

    return record(processId, seconds, root, everything);
}

#else

int main()
{
    std::printf("Per-application capture is a Windows feature. Nothing to smoke here.\n");
    return 0;
}

#endif
