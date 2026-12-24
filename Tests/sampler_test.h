//
// Checking the arithmetic a captured sample rests on: where it gets cropped, how loud it is
// and what it ends up called.
//

#ifndef QUARRY_SAMPLER_TEST_H
#define QUARRY_SAMPLER_TEST_H

#include <cmath>
#include <iostream>
#include <vector>

#include "Sampler/SampleLibrary.h"
#include "Sampler/SampleMath.h"
#include "Sampler/SampleMetadata.h"

namespace sampler_test_utils
{
using namespace quarry::sampler;

static int failures = 0;

static void check(bool condition, const std::string& what)
{
    if (! condition)
    {
        std::cout << "  FAILED: " << what << std::endl;
        ++failures;
    }
}

static void checkNear(double actual, double expected, double tolerance, const std::string& what)
{
    if (std::fabs(actual - expected) > tolerance)
    {
        std::cout << "  FAILED: " << what << " (got " << actual << ", wanted " << expected << " +/- "
                  << tolerance << ")" << std::endl;
        ++failures;
    }
}

/** A sine of the given amplitude on every channel, with optional silence either side. */
static std::vector<std::vector<float>> makeTone(int numChannels, int numSamples, double sampleRate,
                                                double frequency, double amplitude,
                                                int leadingSilence = 0, int trailingSilence = 0)
{
    std::vector<std::vector<float>> channels((size_t) numChannels,
                                             std::vector<float>((size_t) numSamples, 0.0f));

    for (int ch = 0; ch < numChannels; ++ch)
        for (int i = leadingSilence; i < numSamples - trailingSilence; ++i)
            channels[(size_t) ch][(size_t) i] =
                (float) (amplitude * std::sin(2.0 * juce::MathConstants<double>::pi * frequency
                                              * (double) i / sampleRate));

    return channels;
}

static std::vector<const float*> pointersTo(const std::vector<std::vector<float>>& channels)
{
    std::vector<const float*> pointers;

    for (const auto& channel : channels)
        pointers.push_back(channel.data());

    return pointers;
}
} // namespace sampler_test_utils

inline bool sampler_test()
{
    using namespace sampler_test_utils;
    failures = 0;

    constexpr double sampleRate = 48000.0;

    //==========================================================================
    // Trimming.
    {
        const auto tone = makeTone(2, 48000, sampleRate, 440.0, 0.5, 12000, 12000);
        const auto pointers = pointersTo(tone);
        const auto bounds = findTrimBounds(pointers.data(), 2, 48000);

        check(bounds.foundSound, "trim finds the sound");
        checkNear(bounds.startSample, 12000, 50, "trim starts where the tone does");
        checkNear(bounds.endSample, 36000, 50, "trim ends where the tone does");
    }
    {
        // Silence throughout must report the full range, not a zero-length sample: an empty
        // crop downstream looks like a bug, and this is the one case that is not one.
        std::vector<std::vector<float>> silence(2, std::vector<float>(1000, 0.0f));
        const auto pointers = pointersTo(silence);
        const auto bounds = findTrimBounds(pointers.data(), 2, 1000);

        check(! bounds.foundSound, "silence reports no sound found");
        check(bounds.startSample == 0 && bounds.endSample == 1000, "silence keeps the whole range");
    }
    {
        // Padding gives back a little of what was cut, and never runs off either end.
        const auto tone = makeTone(1, 10000, sampleRate, 440.0, 0.5, 5000, 0);
        const auto pointers = pointersTo(tone);
        const auto bounds = findTrimBounds(pointers.data(), 1, 10000, -60.0f, 1000);

        checkNear(bounds.startSample, 4000, 50, "padding pulls the start back");
        check(bounds.endSample == 10000, "padding cannot run past the end");
    }
    {
        // More samples than an int counts, as two hours at 384 kHz is. Shown the same silence over
        // and over, with one sound in it past where an int would have wrapped.
        std::vector<float> run(1 << 24, 0.0f);
        const float* pointers[1] = { run.data() };
        TrimFinder finder(1.0f, -60.0f);

        for (int i = 0; i < 129; ++i)
        {
            run[5] = i == 128 ? 1.0f : 0.0f;
            finder.add(pointers, 1, (int) run.size());
        }

        const auto bounds = finder.finish(0);
        const auto at = (std::int64_t) 128 * (1 << 24) + 5;
        check(bounds.foundSound && bounds.startSample == at && bounds.endSample == at + 1, "a very long take is counted right");
        check(TrimFinder(0.0f, -60.0f).finish(0).endSample == 0, "and nothing at all is nothing");
    }

    //==========================================================================
    // Loudness. A 1 kHz sine at -20 dBFS on both channels is the calibration case the
    // -0.691 offset in BS.1770 exists for: it should read about -20 LUFS. If the
    // K-weighting were wrong, or read from a 48 kHz table at another rate, this is what
    // would catch it.
    {
        const auto tone = makeTone(2, (int) (sampleRate * 3), sampleRate, 1000.0, 0.1);
        const auto pointers = pointersTo(tone);
        const auto loudness = measureLoudness(pointers.data(), 2, (int) (sampleRate * 3), sampleRate);

        checkNear(loudness.peakDb, -20.0, 0.2, "peak of a -20 dBFS sine");
        checkNear(loudness.lufs, -20.0, 1.0, "integrated loudness of a -20 dBFS 1 kHz sine");
        check(loudness.truePeakDb >= loudness.peakDb, "true peak is never below sample peak");
    }
    {
        // The same tone at 44.1 kHz must read the same. This is the whole reason the filter
        // is computed from the sample rate.
        const auto tone = makeTone(2, (int) (44100.0 * 3), 44100.0, 1000.0, 0.1);
        const auto pointers = pointersTo(tone);
        const auto loudness = measureLoudness(pointers.data(), 2, (int) (44100.0 * 3), 44100.0);

        checkNear(loudness.lufs, -20.0, 1.0, "integrated loudness is the same at 44.1 kHz");
    }
    {
        std::vector<std::vector<float>> silence(2, std::vector<float>(48000, 0.0f));
        const auto pointers = pointersTo(silence);
        const auto loudness = measureLoudness(pointers.data(), 2, 48000, sampleRate);

        check(loudness.peakDb <= -143.0f, "silence reports the floor, not negative infinity");
        check(loudness.lufs <= -143.0f, "silent loudness reports the floor");
    }
    {
        // Shorter than one 400 ms gating block: there is no integrated value to give, and
        // inventing one would be worse than declining.
        const auto tone = makeTone(1, 4800, sampleRate, 1000.0, 0.5);
        const auto pointers = pointersTo(tone);
        const auto loudness = measureLoudness(pointers.data(), 1, 4800, sampleRate);

        check(loudness.peakDb > -10.0f, "a short capture still reports its peak");
        check(loudness.lufs <= -143.0f, "a capture shorter than a gating block reports no loudness");
    }

    //==========================================================================
    // Names.
    check(slugify("Never Gonna Give You Up") == "never-gonna-give-you-up", "slug of a plain title");
    check(slugify("  Hello,   World!  ") == "hello-world", "punctuation and runs collapse to one hyphen");
    check(slugify("AC/DC - Back In Black") == "ac-dc-back-in-black", "slashes separate rather than vanish");
    check(slugify("").isEmpty(), "an empty title slugs to nothing");
    check(slugify("!!!").isEmpty(), "a title of only punctuation slugs to nothing");
    check(! slugify("a").isEmpty(), "a one character title survives");

    {
        // Capping happens on a word boundary, so a name reads as shortened rather than
        // corrupted, and never ends on a stray hyphen.
        const auto capped = slugify("the quick brown fox jumps over the lazy dog", 20);
        check(capped.length() <= 20, "a long title is capped");
        check(! capped.endsWithChar('-'), "a capped title never ends on a hyphen");
        check(capped.startsWith("the-quick-brown"), "capping keeps the front of the title");
    }

    {
        // Straight off a real capture: the count is Chrome's unread notifications and the
        // last segment names the browser we already recorded the name of.
        check(tidyWindowTitle("(413) silence - YouTube - Google Chrome", "chrome.exe") == "silence - YouTube",
              "a browser title loses its notification count and its own name");
        check(tidyWindowTitle("silence - YouTube", "chrome.exe") == "silence - YouTube",
              "a title that names no browser is left alone");
        check(tidyWindowTitle("(4) Inbox", "chrome.exe") == "Inbox", "a bare count still goes");
        check(tidyWindowTitle("Half-Life 2", "hl2.exe") == "Half-Life 2",
              "a hyphen inside a name is not a separator to peel at");
        check(tidyWindowTitle("Some Track - Spotify", "Spotify.exe") == "Some Track",
              "the rule is general, not a list of browsers");
        check(tidyWindowTitle("(x) Not A Count", "chrome.exe") == "(x) Not A Count",
              "only digits count as a count");
    }

    {
        // The site is peeled only when the URL says it is the site.
        const auto yt = juce::String("https://www.youtube.com/watch?v=abc");
        check(tidyWindowTitle("(273) 18+ / Demo - YouTube - Google Chrome", "chrome.exe", yt) == "18+ / Demo",
              "a browser title loses its count, its browser and its site");
        check(tidyWindowTitle("(273) 18+ / Demo - YouTube - Google Chrome", "chrome.exe") == "18+ / Demo - YouTube",
              "without a URL the site name stays");
        check(tidyWindowTitle("Mix - YouTube Music", "chrome.exe", "https://music.youtube.com/watch?v=1") == "Mix",
              "a subdomain still names its site");
        check(tidyWindowTitle("Song - Spotify", "chrome.exe", "https://open.spotify.com/track/1") == "Song",
              "open.spotify.com is spotify");
        check(tidyWindowTitle("Album | Artist - Bandcamp", "chrome.exe", "https://x.bandcamp.com/album/a") == "Album | Artist",
              "x.bandcamp.com is bandcamp");
        check(tidyWindowTitle("Show - BBC", "chrome.exe", "https://www.bbc.co.uk/iplayer") == "Show",
              "a two part suffix is handled");
        check(tidyWindowTitle("A - Other Site", "chrome.exe", yt) == "A - Other Site",
              "a segment that names neither is kept");

        // The words that name a site or an application also turn up in titles.
        check(tidyWindowTitle("Band - YouTube Star - YouTube - Google Chrome", "chrome.exe", yt) == "Band - YouTube Star",
              "a title segment that only starts with the site's name is kept");
        check(tidyWindowTitle("Band - YouTube Star - Google Chrome", "chrome.exe", yt) == "Band - YouTube Star",
              "and it is kept when the site did not sign the title");
        check(tidyWindowTitle("Song - YouTube - YouTube - Google Chrome", "chrome.exe", yt) == "Song - YouTube",
              "the site is taken off once");
        check(tidyWindowTitle("Song - Chrome Hearts - Google Chrome", "chrome.exe") == "Song - Chrome Hearts",
              "the application is only the last segment");
        check(tidyWindowTitle("Song - Chromeo", "chrome.exe") == "Song - Chromeo",
              "the application's name has to be a whole word");
        check(tidyWindowTitle("Page - Mozilla Firefox Private Browsing", "firefox.exe") == "Page",
              "a browser that says more than its name is still the browser");

        // A segment goes only when the whole of it is a name. The comparison is on the text as
        // written, so a word in a script the old slug threw away is still a word.
        const auto nyumon = juce::String::fromUTF8("Band - YouTube \xe5\x85\xa5\xe9\x96\x80");

        check(tidyWindowTitle(nyumon + " - Google Chrome", "chrome.exe", yt) == nyumon,
              "the site's name beside a word in another script is part of the title");
        check(tidyWindowTitle(nyumon, "chrome.exe", yt) == nyumon,
              "and with no browser after it");
        check(tidyWindowTitle(juce::String::fromUTF8("\xe5\x85\xa5\xe9\x96\x80 - YouTube - Google Chrome"), "chrome.exe", yt)
                  == juce::String::fromUTF8("\xe5\x85\xa5\xe9\x96\x80"),
              "a title in another script still loses the site and the browser");
        check(tidyWindowTitle("Band - Chrome Hearts", "chrome.exe") == "Band - Chrome Hearts",
              "a last segment that only holds the application's name as one of its words is kept");
        check(tidyWindowTitle("Artist - Spotify Sessions", "Spotify.exe") == "Artist - Spotify Sessions",
              "for any application");
        check(tidyWindowTitle("Song - Google  Chrome", "chrome.exe") == "Song",
              "spacing inside the name does not matter");
        check(tidyWindowTitle(juce::String::fromUTF8("Page - Microsoft\xe2\x80\x8b Edge"), "msedge.exe") == "Page",
              "nor does the zero width space Edge puts in its own name");
        check(tidyWindowTitle("Song - YouTube!", "chrome.exe", yt) == "Song - YouTube!",
              "anything beside the site's name keeps the segment");

        // A download's title is the item's own, not a window's: nothing in it is branding.
        check(tidyWindowTitle(nyumon, "download", yt) == nyumon, "a download keeps its title");
        check(tidyWindowTitle("(1) Song - YouTube", "download", yt) == "(1) Song - YouTube",
              "all of it, count and site included");
        check(tidyWindowTitle("Free Song - Download", "download") == "Free Song - Download",
              "and the word download is not an application");
    }

    {
        check(fileSafeTitle("18+ / Demo") == "18+ Demo", "slashes become one space");
        check(fileSafeTitle("a<b>c:d\"e|f?g*h") == "a b c d e f g h", "every illegal character becomes a space");
        check(fileSafeTitle(juce::String::fromUTF8("  Caf\xc3\xa9   au   lait. . ")) == juce::String::fromUTF8("Caf\xc3\xa9 au lait"),
              "Unicode letters stay, runs collapse, trailing dots and spaces go");
        check(fileSafeTitle("Keeps Its CASE") == "Keeps Its CASE", "case is kept");
        check(fileSafeTitle("???").isEmpty(), "only illegal characters leaves nothing");
        check(fileSafeTitle("Wait... What") == "Wait. What", "a run of dots is one dot");
        check(fileSafeTitle("a..b....c") == "a.b.c", "wherever the run is");
        check(fileSafeTitle("Vol. 2 .5") == "Vol. 2 .5", "single dots are left alone");
        check(! fileSafeTitle(". .. ... ....").contains(".."), "no name holds two dots together");

        const auto capped = fileSafeTitle("the quick brown fox jumps over the lazy dog", 20);
        check(capped.length() <= 20, "a long title is capped");
        check(capped == "the quick brown fox", "capping keeps whole words");
        check(! capped.endsWithChar(' '), "a capped title never ends on a space");
    }

    {
        const auto when = juce::Time(2026, 10, 21, 13, 0, 38); // month is zero based: November
        check(dateFolder(when) == "2026-11", "one folder per month");

        check(sampleStem(when, "chrome.exe", "(273) 18+ / Demo - YouTube - Google Chrome", "https://youtube.com/watch?v=1")
                  == "18+ Demo 2026-11-21 130038",
              "the stem is title, date and time to the second");
        check(sampleStem(when, "chrome.exe", juce::String::fromUTF8("Band - YouTube \xe5\x85\xa5\xe9\x96\x80 - Google Chrome"),
                         "https://youtube.com/watch?v=1")
                  == juce::String::fromUTF8("Band - YouTube \xe5\x85\xa5\xe9\x96\x80 2026-11-21 130038"),
              "the file name keeps the whole title too");
        check(sampleStem(when, "chrome.exe", "Never Gonna Give You Up - YouTube")
                  == "Never Gonna Give You Up - YouTube 2026-11-21 130038",
              "a hyphen is a legal character and is kept as typed");

        const auto later = juce::Time(2026, 11, 20, 20, 11, 5);
        check(sampleStem(later, "chrome.exe", "") == "Chrome 2026-12-20 201105",
              "no title falls back to the capitalised application name");
        check(sampleStem(later, "", "") == "Take 2026-12-20 201105", "nothing known is still named");

        // Two takes of one thing inside one minute are two names without a "(2)", and in order.
        const auto again = juce::Time(2026, 11, 20, 20, 11, 41);
        check(sampleStem(again, "", "") == "Take 2026-12-20 201141", "a second take in the same minute has its own name");
        check(sampleStem(later, "", "") < sampleStem(again, "", ""), "and the two sort in the order they were made");
        check(appDisplayName("chrome.exe") == "Chrome", "an application name loses .exe and is capitalised");
        check(appDisplayName("").isEmpty(), "no application name stays empty");

        // Windows opens a device, not a file, for these, whatever follows the first dot. Checked
        // as strings: nothing here opens one.
        check(sampleStem(when, "", "NUL.demo") == "_NUL.demo 2026-11-21 130038", "a device name is stepped around");
        check(sampleStem(when, "", "aux.live") == "_aux.live 2026-11-21 130038", "in any case");
        check(sampleStem(when, "", "com1 .mix") == "_com1 .mix 2026-11-21 130038", "and with a space before the dot");
        check(sampleStem(when, "", "NUL") == "NUL 2026-11-21 130038", "a name that only starts with one is not a device");
        check(sampleStem(when, "", "Console.log") == "Console.log 2026-11-21 130038", "nor is a longer word");
        check(isWindowsDeviceName("LPT9.wav") && isWindowsDeviceName("conout$") && ! isWindowsDeviceName("COM10.wav")
                  && ! isWindowsDeviceName("Take 2026-12-20 201105.wav"),
              "the reserved names are the documented ones");
    }

    //==========================================================================
    // From the name to the list and to Delete: whatever sampleStem makes, the library has to
    // find the picture and the video beside it, or Delete leaves them on disk.
    {
        using quarry::sampler::SampleLibrary;

        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("quarry-sampler-naming-test");
        dir.deleteRecursively();
        dir.createDirectory();

        const auto when = juce::Time(2026, 10, 21, 13, 0, 38);

        for (const auto* title : { "Normal", "Wait... What", "End of the line...", "NUL.demo", "a..b" })
        {
            const auto stem = sampleStem(when, "chrome.exe", title);

            dir.getChildFile(stem + ".wav").replaceWithText("x");
            dir.getChildFile(stem + ".png").replaceWithText("x");
            dir.getChildFile(stem + ".mp4").replaceWithText("x");

            auto* source = new juce::DynamicObject();
            source->setProperty("windowTitle", juce::String(title));
            source->setProperty("screenshot", stem + ".png");
            auto* video = new juce::DynamicObject();
            video->setProperty("file", stem + ".mp4");
            auto* record = new juce::DynamicObject();
            record->setProperty("schema", 1);
            record->setProperty("capturedAt", "2026-11-21T13:00:38.000Z");
            record->setProperty("source", juce::var(source));
            record->setProperty("video", juce::var(video));

            dir.getChildFile(stem + ".json").replaceWithText(juce::JSON::toString(juce::var(record)));
        }

        const auto entries = SampleLibrary::scan(dir);
        check(entries.size() == 5, "every named take is listed");

        for (const auto& entry : entries)
        {
            const auto stem = entry.sidecarFile.getFileNameWithoutExtension();

            check(entry.imageFile == dir.getChildFile(stem + ".png"), "the take's picture is found beside it");
            check(entry.videoFile == dir.getChildFile(stem + ".mp4"), "and so is its video");
            check(entry.windowTitle.isNotEmpty(), "the title as it was is still in the sidecar");
        }

        dir.deleteRecursively();
    }

    {
        // Nothing a capture writes ever replaces something already on disk.
        const juce::StringArray taken { "Take 2026-12-20 201105", "Take 2026-12-20 201105 (2)" };
        const auto isTaken = [&taken](const juce::String& s) { return taken.contains(s); };

        check(uniqueStem("Take 2026-12-20 201105", isTaken) == "Take 2026-12-20 201105 (3)", "collisions count past what is taken");
        check(uniqueStem("Other 2026-12-20 201105", isTaken) == "Other 2026-12-20 201105", "a free name is left alone");
        check(uniqueStem("Take 2026-12-20 201105", [](const juce::String&) { return true; })
                  .startsWith("Take 2026-12-20 201105 "),
              "when everything is taken it still returns a distinct name");
    }

    //==========================================================================
    // The sidecar path guard. A security boundary, not a convenience: the name comes from a
    // file that may have arrived from another machine, and what it names is later passed to
    // moveToTrash. These are the shapes a crafted sidecar in a downloaded sample pack would
    // use to reach outside its own folder.
    {
        using quarry::sampler::SampleLibrary;

        const auto sidecar = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                 .getChildFile("captures")
                                 .getChildFile("take.json");

        check(SampleLibrary::siblingNamed(sidecar, "take.png")
                  == sidecar.getSiblingFile("take.png"),
              "a plain name beside the sidecar resolves");

        check(SampleLibrary::siblingNamed(sidecar, "../escape.png") == juce::File(),
              "a relative escape is refused");
        check(SampleLibrary::siblingNamed(sidecar, "../../../../windows/system32/x.dll") == juce::File(),
              "a deep relative escape is refused");
        check(SampleLibrary::siblingNamed(sidecar, "sub/take.png") == juce::File(),
              "a forward slash is refused");
        check(SampleLibrary::siblingNamed(sidecar, "sub\\take.png") == juce::File(),
              "a backslash is refused");
        check(SampleLibrary::siblingNamed(sidecar, "C:\\windows\\x.dll") == juce::File(),
              "an absolute path is refused");
        check(SampleLibrary::siblingNamed(sidecar, "") == juce::File(), "an empty name is refused");

        check(SampleLibrary::siblingNamed(sidecar, "take.mp4") == sidecar.getSiblingFile("take.mp4"),
              "a video beside the sidecar resolves");
        check(SampleLibrary::siblingNamed(sidecar, "..\\x.mp4") == juce::File(),
              "a video name that climbs out is refused");
    }

    //==========================================================================
    // The picture, read back through scan() the way the page does.
    {
        using quarry::sampler::SampleLibrary;

        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("quarry-sampler-video-test");
        dir.deleteRecursively();
        dir.createDirectory();

        dir.getChildFile("a.wav").replaceWithText("x");
        dir.getChildFile("a.mp4").replaceWithText("x");
        dir.getChildFile("a.json").replaceWithText(
            "{\"schema\":1,\"capturedAt\":\"2026-08-16T14:30:52.000Z\",\"video\":{\"file\":\"a.mp4\","
            "\"width\":1280,\"height\":720,\"fps\":60,\"durationSec\":2.5}}");
        dir.getChildFile("b.wav").replaceWithText("x");
        dir.getChildFile("b.json").replaceWithText(
            "{\"schema\":1,\"capturedAt\":\"2026-08-16T14:30:53.000Z\",\"video\":{\"file\":\"..\\\\x.mp4\"}}");
        dir.getChildFile("c.wav").replaceWithText("x");
        dir.getChildFile("c.json").replaceWithText("{\"schema\":1,\"capturedAt\":\"2026-08-16T14:30:54.000Z\"}");

        auto entries = SampleLibrary::scan(dir);
        check(entries.size() == 3, "all three sidecars are read");

        // A sidecar that names a video that is not there reads as having none.
        dir.getChildFile("a.mp4").deleteFile();
        {
            const auto gone = SampleLibrary::scan(dir);
            auto sawA = false;

            for (const auto& entry : gone)
                if (entry.sidecarFile.getFileNameWithoutExtension() == "a")
                {
                    sawA = true;
                    check(entry.videoFile == juce::File(), "a named video that is missing is not kept");
                }

            check(sawA, "the take with the missing video is still listed");
        }

        dir.getChildFile("a.mp4").replaceWithText("x");
        entries = SampleLibrary::scan(dir);

        for (const auto& entry : entries)
        {
            const auto name = entry.sidecarFile.getFileNameWithoutExtension();

            if (name == "a")
                check(entry.videoFile == dir.getChildFile("a.mp4"), "a sidecar naming a video resolves it");
            else
                check(entry.videoFile == juce::File(), "a traversal name or no video leaves it unset");
        }

        dir.deleteRecursively();
    }

    //==========================================================================
    // The sidecar's video block: there only when there is a picture, and additive.
    {
        quarry::sampler::SampleMetadata meta;
        check(! meta.toJson().contains("\"video\""), "a take without a picture writes no video block");

        meta.video.file = "take.mp4";
        meta.video.width = 1280;
        meta.video.height = 720;
        meta.video.fps = 60.0;
        meta.video.durationSec = 2.5;

        const auto parsed = juce::JSON::parse(meta.toJson());
        const auto video = parsed.getProperty("video", juce::var());
        check(video.isObject(), "a take with a picture writes a video block");
        check(video.getProperty("file", juce::var()).toString() == "take.mp4", "the video block names the file");
        check((int) video.getProperty("width", juce::var()) == 1280, "the video block carries the width");
        check((int) parsed.getProperty("schema", juce::var()) == 1, "the schema number is unchanged");
    }

    if (failures == 0)
        std::cout << "  all sampler checks passed" << std::endl;

    return failures == 0;
}

#endif // QUARRY_SAMPLER_TEST_H
