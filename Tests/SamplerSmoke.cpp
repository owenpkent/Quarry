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
//   SamplerSmoke long <minutes> [dir]  file a made-up take that long, and say what it took
//
// There is deliberately no add_test(): a runner with no audio would record its own silence
// and prove nothing. Same reasoning as the kit's okstudio_audio_capture_smoke.
//

#include <juce_audio_formats/juce_audio_formats.h>

#include "Sampler/SampleLibrary.h"
#include "Sampler/SampleRecorder.h"
#include "Sampler/ScreenRecorder.h"
#include "Sampler/VideoCut.h"

#include <mmsystem.h>
#include <psapi.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

#if JUCE_WINDOWS

using okstudio::capture::WasapiProcessLoopback;
using quarry::sampler::SampleRecorder;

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

/** 7 s of rising tone, half a second of nothing, 6.5 s of another, then nothing. Rising, so that
    any stretch of it can be found in only one place. */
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
        const auto turns = t < 7.0 ? 330.0 * t + 30.0 * t * t : t >= 7.5 && t < 14.0 ? 440.0 * t + 30.0 * t * t : 0.0;
        wav.writeShort((short) std::lround(33.0 * std::sin(2.0 * juce::MathConstants<double>::pi * turns)));
    }

    return wav.getMemoryBlock();
}

/** Makes a layered window all black or all white. Its contents are handed over whole, because what
    is drawn on a window that is off the screen in the usual way is clipped to nothing. */
void showPlain(HWND window, bool white)
{
    SIZE size { 320, 200 };
    POINT origin { 0, 0 };
    const auto screenDc = GetDC(nullptr);
    const auto dc = CreateCompatibleDC(screenDc);
    const auto bitmap = CreateCompatibleBitmap(screenDc, size.cx, size.cy);
    const auto previous = SelectObject(dc, bitmap);
    const RECT all { 0, 0, size.cx, size.cy };
    FillRect(dc, &all, (HBRUSH) GetStockObject(white ? WHITE_BRUSH : BLACK_BRUSH));
    UpdateLayeredWindow(window, screenDc, nullptr, &size, dc, &origin, 0, nullptr, ULW_OPAQUE);
    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screenDc);
}

int splitItself(const juce::File& root)
{
    using namespace quarry::sampler;

    // Where nobody will see it, and never active. It has to be a shown window all the same, or
    // there is no picture of it to take. The recorder is handed its handle, as the page hands
    // over the one picked.
    auto* window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"(3) First Song", WS_POPUP,
                                   -30000, -30000, 320, 200, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(window, SW_SHOWNOACTIVATE);

    // Filmed in its place, because no still can be taken of a window whose colour can be changed
    // out here, and no colour changed on one that stills can be taken of.
    auto* filmed = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED, L"STATIC", L"Filmed", WS_POPUP,
                                   -30000, -30000, 320, 200, nullptr, nullptr, nullptr, nullptr);
    showPlain(filmed, false);
    ShowWindow(filmed, SW_SHOWNOACTIVATE);
    root.createDirectory();
    const auto song = quietSong();

    okstudio::capture::AudioSession self;
    self.processId = GetCurrentProcessId();
    self.processName = "SamplerSmoke.exe";

    SampleRecorder recorder;
    recorder.setSplitOnTitle(true);
    ScreenRecorder screen;
    recorder.setTap(&screen);

    if (const auto started = recorder.start(self, root, (juce::uint64) (juce::pointer_sized_uint) window); started.failed())
    {
        std::printf("FAILED to start: %s\n", started.getErrorMessage().toRawUTF8());
        return 1;
    }

    ScreenRecorder::Target target;
    target.windowHandle = (juce::uint64) (juce::pointer_sized_uint) filmed;
    ScreenRecorder::Options options;
    options.divisible = true;
    options.takeFrames = &recorder.frameCounter();

    if (const auto filming = screen.start(target, newPartFile(root), recorder.sampleRate(), options); filming.failed())
        std::printf("no picture: %s\n", filming.getErrorMessage().toRawUTF8());

    PlaySoundW((LPCWSTR) song.getData(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);

    // The title is a little late for the first change, and flickers, as real ones do.
    const std::vector<std::pair<double, const wchar_t*>> script {
        { 3.0, L"(4) First Song" }, { 5.0, L"Loading" }, { 5.8, L"(4) First Song" }, { 7.9, L"Second Song" }, { 14.2, L"Paused" }
    };
    size_t next = 0;

    // Black, then white from a moment that is written down, to find again in the mp4s.
    const double whiteAt[] = { 4.0, 10.0 };
    double wentWhite[] = { 0.0, 0.0 };

    while (recorder.recordedSeconds() < 17.5 && recorder.streamFailure().isEmpty())
    {
        if (next < script.size() && recorder.recordedSeconds() >= script[next].first)
            SetWindowTextW(window, script[next++].second);

        const auto now = recorder.recordedSeconds();
        const auto half = now < 7.5 ? 0 : 1;
        const auto white = now >= whiteAt[half];

        if (white && wentWhite[half] == 0.0)
            wentWhite[half] = now;

        // The window has to answer when it is asked what it is showing.
        for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);)
            DispatchMessageW(&message);

        showPlain(filmed, white);

        recorder.watchTitle();
        juce::Thread::sleep(16);
    }

    const auto changes = recorder.titleChanges();
    const auto before = juce::Time::getMillisecondCounterHiRes();
    screen.requestStop();
    recorder.endCapture();
    const auto picture = screen.finish();
    DestroyWindow(filmed);
    const CompanionVideo video { picture.file, picture.width, picture.height, picture.fps, picture.durationSec, picture.startsAtSec };
    const auto filed = recorder.stopPieces(picture.ok ? &video : nullptr);
    recorder.setTap(nullptr);
    const auto& pieces = filed.takes;
    std::printf("%d changes, %d pieces, filed in %.0f ms\n", changes, (int) pieces.size(),
                juce::Time::getMillisecondCounterHiRes() - before);
    PlaySoundW(nullptr, nullptr, 0);

    // A window that has closed is described as nothing, even with another of the same
    // application's still open for a guess to land on, which is what the rest of the recorder
    // would do. So is one whose title has moved on.
    const auto anything = [](const juce::String&) { return true; };
    const auto pinned = pinWindow((juce::uint64) (juce::pointer_sized_uint) window);
    auto* other = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"Private", WS_POPUP, -30000, -30000,
                                  320, 200, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(other, SW_SHOWNOACTIVATE);

    const auto readable = readPinned(pinned, anything).image.isValid();
    const auto movedOn = readPinned(pinned, [](const juce::String& title) { return title == "Second Song"; }).image.isValid();

    // Windows can give a closed window's handle to another window of the same process. Pretended
    // here by pointing what was pinned at one: the answer has to be nothing, though it is open.
    const WindowLifetime life((juce::uint64) (juce::pointer_sized_uint) window);
    auto reused = life.window();
    reused.handle = (juce::uint64) (juce::pointer_sized_uint) other;
    const auto heldOn = titleOfPinned(life.window()) == "Paused" && titleOfPinned(reused) == "Private";
    DestroyWindow(window);

    for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);)
        DispatchMessageW(&message);

    const auto letGo = titleOfPinned(reused).isEmpty() && ! readPinned(reused, anything).image.isValid();
    std::printf("a handle given to another window is not read: %s\n", heldOn && letGo ? "yes" : "NO");
    const auto guessed = identifySource(GetCurrentProcessId(), pinned.handle).windowTitle;
    const auto closed = titleOfPinned(pinned).isNotEmpty() || readPinned(pinned, anything).image.isValid();
    DestroyWindow(other);

    const auto strict = readable && ! movedOn && ! closed && heldOn && letGo;
    std::printf("closed or changed windows are left alone: %s (a guess would have said \"%s\")\n",
                strict ? "yes" : "NO", guessed.toRawUTF8());

    // The whole is there until the pieces are, then gone.
    const auto wholeWaited = filed.wholeVideo.existsAsFile();
    std::printf("picture %s, %.2f s, starts %.3f s into the take, whole in %s\n", picture.ok ? "ok" : picture.message.toRawUTF8(),
                picture.durationSec, picture.startsAtSec, filed.wholeVideo.getFileName().toRawUTF8());
    std::printf("white at %.3f and %.3f s of the recording\n", wentWhite[0], wentWhite[1]);

    // Stopped part way, or asked for what is not there, it leaves nothing behind.
    const auto spare = newPartFile(root);
    int asked = 0;
    const auto stopped = cutVideo(filed.picture.whole, spare, 1.0, 9.0, [&asked] { return ++asked > 200; });
    const auto stoppedClean = ! stopped.ok && asked > 200 && ! spare.exists();
    const auto beyond = cutVideo(filed.picture.whole, spare, 500.0, 510.0, [] { return false; });
    const auto cleanly = stoppedClean && ! beyond.ok && ! spare.exists();
    std::printf("a cut that stops or fails leaves nothing: %s (%s; %s)\n", cleanly ? "yes" : "NO", stopped.message.toRawUTF8(),
                beyond.message.toRawUTF8());

    const auto cutting = juce::Time::getMillisecondCounterHiRes();
    const auto divided = splitVideo(filed.picture, cutVideo, [] { return false; });
    std::printf("%s, in %.0f ms\n", divided.message.toRawUTF8(), juce::Time::getMillisecondCounterHiRes() - cutting);
    const auto listed = SampleLibrary::scan(root);
    const auto hasVideo = [&listed](const FiledTake& take)
    {
        return std::any_of(listed.begin(), listed.end(), [&take](const LibraryEntry& entry)
                           { return entry.audioFile == take.audioFile && entry.videoFile.existsAsFile(); });
    };

    // Every moment of the picture is in one of them, the silent end that was not filed included.
    const auto reach = [](const FiledTake& take)
    {
        const auto about = juce::JSON::parse(take.sidecarFile)["video"];
        return std::pair<double, double> { (double) about["startSec"], (double) about["startSec"] + (double) about["durationSec"] };
    };
    const auto one = reach(pieces.front()), two = reach(pieces.back());
    const auto covered = std::abs(one.first - picture.startsAtSec) < 0.001 && two.first <= one.second
                      && std::abs(two.second - picture.startsAtSec - picture.durationSec) < 0.03;
    std::printf("all of the picture was given out: %s (%.2f to %.2f, %.2f to %.2f)\n", covered ? "yes" : "NO", one.first, one.second,
                two.first, two.second);
    const auto pictureGood = covered && wholeWaited && divided.ok && ! filed.wholeVideo.existsAsFile() && pieces.size() == 2
                          && hasVideo(pieces[0]) && hasVideo(pieces[1]);

    for (const auto& piece : pieces)
        std::printf("  %s  %-40s %.2f s, from %.2f to %.2f of the recording, picture %s\n", piece.ok ? "ok" : "FAILED",
                    piece.audioFile.getFileName().toRawUTF8(), piece.metadata.audio.durationSec,
                    piece.metadata.split.startSec, piece.metadata.split.endSec,
                    piece.metadata.source.screenshotFile.isEmpty() ? "no" : "yes");

    const auto good = strict && cleanly && pictureGood && changes == 2 && pieces.size() == 2 && pieces[0].ok && pieces[1].ok
                   && pieces[0].metadata.source.windowTitle.contains("First Song")
                   && pieces[1].metadata.source.windowTitle == "Second Song"
                   && pieces[0].metadata.source.screenshotFile.isNotEmpty()
                   && pieces[1].metadata.source.screenshotFile.isNotEmpty()
                   && std::abs(pieces[0].metadata.audio.durationSec - 7.0) < 0.1
                   && std::abs(pieces[1].metadata.audio.durationSec - 6.5) < 0.1;

    std::printf("%s\n", good ? "PASSED" : "FAILED: wanted First Song at 7.0 s and Second Song at 6.5 s, each with its picture and video");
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
