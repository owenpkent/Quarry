//
// Giving each piece of a divided recording its part of the picture: what order it happens in, and
// what is left on disk when it does not go to plan. The cutting itself is a stand-in here;
// tools/split_spike and SamplerSmoke do it for real.
//

#ifndef QUARRY_VIDEO_SPLIT_TEST_H
#define QUARRY_VIDEO_SPLIT_TEST_H

#include <iostream>

#include "Sampler/SampleLibrary.h"
#include "Sampler/SampleMetadata.h"
#include "Sampler/VideoSplit.h"

inline bool video_split_test()
{
    using namespace quarry::sampler;
    int failures = 0;

    const auto check = [&](bool condition, const std::string& what)
    {
        if (! condition)
        {
            std::cout << "  FAILED: " << what << std::endl;
            ++failures;
        }
    };

    const auto dir = juce::File::createTempFile("quarry-video-split");
    dir.deleteFile();

    /** Three filed takes and the whole picture, as stopPieces() leaves them. */
    const auto fresh = [&]
    {
        dir.deleteRecursively();
        dir.createDirectory();
        VideoSplitPlan plan;
        plan.whole = dir.getChildFile("a-whole.mp4");
        plan.whole.replaceWithText("whole");
        plan.wholeStartSec = 1.5;
        plan.width = 640;

        for (const auto* name : { "a 1.2", "b", "c" })
        {
            SampleMetadata about;
            about.split.recording = "r";
            about.split.wholeVideo = plan.whole.getFileName();
            about.split.wholeVideoStartSec = plan.wholeStartSec;
            const auto audio = dir.getChildFile(juce::String(name) + ".wav");
            const auto sidecar = dir.getChildFile(juce::String(name) + ".json");
            audio.replaceWithText("sound");
            sidecar.replaceWithText(about.toJson());
            plan.pieces.push_back({ audio, sidecar, (double) plan.pieces.size() * 10.0, (double) plan.pieces.size() * 10.0 + 10.0 });
        }

        return plan;
    };

    /** A take as the library lists it. */
    const auto listed = [&](const juce::File& sidecar)
    {
        for (const auto& entry : SampleLibrary::scan(dir))
            if (entry.sidecarFile == sidecar)
                return entry;

        check(false, "the library lists " + sidecar.getFileName().toStdString());
        return LibraryEntry();
    };

    const auto never = [] { return false; };
    const auto works = [](const juce::File&, const juce::File& target, double from, double to, const std::function<bool()>&)
    {
        target.replaceWithText("part");
        return CutVideo { true, {}, from - 0.25, to - from + 0.25 };
    };
    const auto partsLeft = [&] { return dir.getNumberOfChildFiles(juce::File::findFiles, "*.part"); };
    const auto videos = [&] { return dir.getNumberOfChildFiles(juce::File::findFiles, "*.mp4"); };
    const auto wavs = [&] { return dir.getNumberOfChildFiles(juce::File::findFiles, "*.wav"); };

    {
        const auto plan = fresh();
        check(listed(plan.pieces[1].sidecarFile).wholeVideo == plan.whole, "a filed piece knows whose picture it is owed");
        check((double) juce::JSON::parse(plan.pieces[2].sidecarFile)["split"]["wholeVideoStartSec"] == 1.5, "and where that starts, before anything is cut");
        check(listed(plan.pieces[1].sidecarFile).videoFile == juce::File(), "and does not claim it");

        // Somebody tags a take while the picture is being cut.
        const auto tagging = [&](const juce::File& s, const juce::File& t, double from, double to, const std::function<bool()>& stop)
        {
            auto json = juce::JSON::parse(plan.pieces[1].sidecarFile);
            json.getDynamicObject()->setProperty("tags", juce::Array<juce::var> { "Keeper" });
            plan.pieces[1].sidecarFile.replaceWithText(juce::JSON::toString(json));
            return works(s, t, from, to, stop);
        };

        const auto result = splitVideo(plan, tagging, never);
        check(result.ok && result.message.contains("3 takes"), "every piece gets its part");
        check(! plan.whole.exists() && videos() == 3 && partsLeft() == 0, "and the whole goes once they have it");

        const auto entry = listed(plan.pieces[1].sidecarFile);
        const auto json = juce::JSON::parse(plan.pieces[1].sidecarFile);
        check(entry.videoFile == dir.getChildFile("b.mp4") && entry.wholeVideo == juce::File(), "the sidecar names the new file");
        check((double) json["video"]["startSec"] == 11.25 && (int) json["video"]["width"] == 640, "and says where in the recording it starts");
        check(entry.tags.contains("Keeper"), "what was added to the sidecar meanwhile is still there");
        check(dir.getChildFile("a 1.2.mp4").existsAsFile(), "a dot in the name is part of the name");
    }
    {
        auto plan = fresh();
        int calls = 0;
        const auto result = splitVideo(plan, [&](const juce::File& s, const juce::File& t, double from, double to, const std::function<bool()>& stop)
        {
            if (++calls == 3)
                return CutVideo { false, "disk full", 0.0, 0.0 };
            return works(s, t, from, to, stop);
        }, never);

        check(! result.ok && result.message.contains("a-whole.mp4") && result.message.contains("disk full"), "a failed cut says why and where the picture is");
        check(plan.whole.existsAsFile() && videos() == 1 && partsLeft() == 0 && wavs() == 3, "and leaves the wavs and the whole, and nothing half made");
    }
    {
        auto plan = fresh();
        int asked = 0;
        const auto result = splitVideo(plan, works, [&] { return ++asked > 1; });
        check(! result.ok && plan.whole.existsAsFile() && partsLeft() == 0, "closing the window leaves the same");
    }
    {
        // Deleted before its turn, and deleted between its cut and being put in place.
        auto plan = fresh();
        plan.pieces[0].audioFile.deleteFile();
        plan.pieces[0].sidecarFile.deleteFile();
        const auto result = splitVideo(plan, [&](const juce::File& s, const juce::File& t, double from, double to, const std::function<bool()>& stop)
        {
            if (from == 20.0)
            {
                plan.pieces[1].audioFile.deleteFile();
                plan.pieces[1].sidecarFile.deleteFile();
            }

            return works(s, t, from, to, stop);
        }, never);
        check(result.ok && videos() == 1 && dir.getChildFile("c.mp4").existsAsFile() && partsLeft() == 0, "a take deleted meanwhile is passed over");
        check(! plan.whole.exists(), "and the whole goes too");
    }
    {
        // Half a take is not a deleted take.
        for (const auto wavGone : { true, false })
        {
            auto plan = fresh();
            (wavGone ? plan.pieces[1].audioFile : plan.pieces[1].sidecarFile).deleteFile();
            const auto result = splitVideo(plan, works, never);
            check(! result.ok && plan.whole.existsAsFile() && partsLeft() == 0 && videos() == 3,
                  wavGone ? "a sidecar without its wav keeps the whole" : "a wav without its sidecar keeps the whole");
        }
    }
    {
        // The second of three could not be written, so it is not in the plan at all.
        auto plan = fresh();
        const auto lost = plan.pieces[1];
        plan.pieces.erase(plan.pieces.begin() + 1);
        lost.audioFile.deleteFile();
        lost.sidecarFile.deleteFile();
        plan.keepWhole = true;
        const auto result = splitVideo(plan, works, never);
        check(! result.ok && plan.whole.existsAsFile() && videos() == 3, "a take that could not be saved keeps the whole, though the rest are cut");
        check(listed(plan.pieces[0].sidecarFile).wholeVideo == plan.whole, "and the others still know of it");
        SampleLibrary::remove(listed(plan.pieces[0].sidecarFile));
        check(plan.whole.existsAsFile(), "until the last of them");
        SampleLibrary::remove(listed(plan.pieces[1].sidecarFile));
        check(! plan.whole.exists(), "is deleted");
    }

    //==========================================================================
    // Who gets which part of the picture. Together they must have all of it.
    {
        const auto shared = [&](const std::vector<double>& starts, double duration, const std::string& expected, const std::string& what)
        {
            std::string got;
            auto reached = 0.0;

            for (const auto& range : dividePicture(starts, duration))
            {
                if (range.isEmpty())
                {
                    got += "- ";
                    continue;
                }

                got += juce::String(range.fromSec, 2).toStdString() + ":" + juce::String(range.toSec, 2).toStdString() + " ";
                check(range.fromSec == reached, what + " (no hole)");
                reached = range.toSec;
            }

            check(got == expected, what + ", got " + got);
            check(reached > duration, what + " (to the end)");
        };

        shared({ 0.0, 50.0 }, 90.0, "0.00:50.00 50.00:91.00 ", "a silent stretch between goes with the piece before it");
        shared({ 20.0, 50.0 }, 90.0, "0.00:50.00 50.00:91.00 ", "one at the start goes with the first");
        shared({ -1.5, 8.5 }, 20.0, "0.00:8.50 8.50:21.00 ", "a picture that began late");
        shared({ -9.0, -1.0, 5.0 }, 20.0, "- 0.00:5.00 5.00:21.00 ", "a piece over before the picture began has none");
        shared({ -9.0, 0.05, 5.0 }, 20.0, "- 0.00:5.00 5.00:21.00 ", "a sliver goes to the next");
        shared({ 0.0, 5.0, 19.95 }, 20.0, "0.00:5.00 5.00:21.00 - ", "or to the last");
        shared({ 0.0, 5.0, 30.0 }, 20.0, "0.00:5.00 5.00:21.00 - ", "a piece after the picture stopped has none");
    }
    {
        auto plan = fresh();
        dir.getChildFile("b.mp4").replaceWithText("somebody else's");
        const auto result = splitVideo(plan, works, never);
        check(! result.ok && plan.whole.existsAsFile(), "a name that is taken keeps the whole");
        check(dir.getChildFile("b.mp4").loadFileAsString() == "somebody else's", "and what has it is not written over");
    }

    {
        auto plan = fresh();
        plan.pieces[1].sidecarFile.replaceWithText("not json");
        const auto result = splitVideo(plan, works, never);
        check(! result.ok && plan.whole.existsAsFile() && ! dir.getChildFile("b.mp4").exists(), "a video its sidecar cannot name is not left behind");
        check(plan.pieces[1].sidecarFile.loadFileAsString() == "not json", "nor is the sidecar written over");
    }

    //==========================================================================
    // Deleting takes that are still owed a part.
    {
        const auto plan = fresh();
        SampleLibrary::remove(listed(plan.pieces[0].sidecarFile));
        check(plan.whole.existsAsFile(), "deleting the first take leaves the others their picture");
        SampleLibrary::remove(listed(plan.pieces[1].sidecarFile));
        check(plan.whole.existsAsFile(), "and so does the second");
        SampleLibrary::remove(listed(plan.pieces[2].sidecarFile));
        check(! plan.whole.exists(), "the last takes it along");
    }
    {
        const auto plan = fresh();
        dir.getChildFile("precious.mp4").replaceWithText("x");
        auto json = juce::JSON::parse(plan.pieces[0].sidecarFile);

        for (const auto* name : { "precious.mp4", "../a-whole.mp4", "sub\\x-whole.mp4" })
        {
            json["split"].getDynamicObject()->setProperty("wholeVideo", name);
            plan.pieces[0].sidecarFile.replaceWithText(juce::JSON::toString(json));
            check(listed(plan.pieces[0].sidecarFile).wholeVideo == juce::File(), std::string("a sidecar cannot name ") + name);
        }
    }

    //==========================================================================
    // What a crash left.
    {
        fresh();
        const auto old = newPartFile(dir), recent = newPartFile(dir);
        old.replaceWithText("x");
        recent.replaceWithText("x");
        const auto download = dir.getChildFile("holiday.mp4.part");
        download.replaceWithText("x");
        download.setLastModificationTime(juce::Time::getCurrentTime() - juce::RelativeTime::days(2.0));
        old.setLastModificationTime(juce::Time::getCurrentTime() - juce::RelativeTime::days(2.0));
        removeStaleParts(dir);
        check(! old.exists() && recent.exists() && wavs() == 3, "only old part files are cleared away");
        check(download.existsAsFile(), "and only Quarry's own");
    }

    //==========================================================================
    // On its thread: in turn, and stopped by closing.
    {
        const auto plan = fresh();
        juce::WaitableEvent finished;
        std::atomic<bool> ok { false };
        VideoSplitter splitter(works);
        splitter.onDone = [&](const VideoSplitResult& result) { ok = result.ok; finished.signal(); };
        splitter.add(plan);
        check(finished.wait(5000) && ok, "the worker divides what it is given");
    }
    {
        const auto plan = fresh();
        juce::WaitableEvent begun;
        {
            VideoSplitter splitter([&](const juce::File&, const juce::File& target, double, double, const std::function<bool()>& stop)
            {
                target.replaceWithText("half");
                begun.signal();
                while (! stop())
                    juce::Thread::sleep(1);
                target.deleteFile();
                return CutVideo { false, "stopped", 0.0, 0.0 };
            });
            splitter.add(plan);
            check(begun.wait(5000), "it starts");
        }
        check(plan.whole.existsAsFile() && partsLeft() == 0 && wavs() == 3, "closing in the middle loses nothing");
    }

    dir.deleteRecursively();

    if (failures == 0)
        std::cout << "All video split tests passed" << std::endl;

    return failures == 0;
}

#endif // QUARRY_VIDEO_SPLIT_TEST_H
