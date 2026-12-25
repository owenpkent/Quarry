//
// Checking the tags a take can carry: the fixed set, how a list is tidied and toggled, and above
// all that rewriting a sidecar's tags leaves every other thing in it alone.
//

#ifndef QUARRY_TAKE_TAGS_TEST_H
#define QUARRY_TAKE_TAGS_TEST_H

#include <atomic>
#include <iostream>
#include <string>
#include <thread>

#include "Sampler/SampleLibrary.h"
#include "Sampler/TakeTags.h"

namespace take_tags_test_utils
{
static int failures = 0;

static void check(bool condition, const std::string& what)
{
    if (! condition)
    {
        std::cout << "  FAILED: " << what << std::endl;
        ++failures;
    }
}

static juce::String joined(const juce::StringArray& list)
{
    return list.joinIntoString("|");
}

static void checkList(const juce::StringArray& actual, const juce::String& expected, const std::string& what)
{
    if (joined(actual) != expected)
    {
        std::cout << "  FAILED: " << what << " (got \"" << joined(actual) << "\", wanted \"" << expected << "\")"
                  << std::endl;
        ++failures;
    }
}
} // namespace take_tags_test_utils

inline bool take_tags_test()
{
    using namespace take_tags_test_utils;
    using namespace quarry::sampler;
    failures = 0;

    //==========================================================================
    // The fixed set.
    {
        const auto& known = taketags::knownTags();

        check(known.size() == 5, "five known tags");
        check(juce::String(known[0].name) == "Keeper" && juce::String(known[4].name) == "Idea",
              "known tags run Keeper to Idea");
        check(taketags::knownIndex("drums") == 3 && taketags::knownIndex(" LOOP ") == 1,
              "known tags are found without regard to case or edge spaces");
        check(taketags::knownIndex("Lo-fi") == -1, "an unknown tag has no place");

        // Text on a filled pill must reach 4.5:1 whichever of the page's two colours it uses.
        for (const auto& tag : known)
        {
            const auto text = taketags::darkTextOn(tag.rgb) ? taketags::darkTextRgb : taketags::lightTextRgb;
            check(taketags::contrastRatio(tag.rgb, text) >= 4.5, std::string(tag.name) + " pill text reads at 4.5:1");
        }
    }

    //==========================================================================
    // Tidying and toggling.
    checkList(taketags::normalise({ "idea", "Keeper", "KEEPER", "  ", "", "Zed", "alpha", "ALPHA" }),
              "Keeper|Idea|alpha|Zed", "known tags first in fixed order, others A to Z, once each, blanks gone");
    checkList(taketags::normalise({}), "", "nothing stays nothing");

    checkList(taketags::toggled({}, "vocal"), "Vocal", "toggling on writes the canonical name");
    checkList(taketags::toggled({ "Vocal", "Loop" }, "VOCAL"), "Loop", "toggling off ignores case");
    checkList(taketags::toggled({ "Idea" }, "Keeper"), "Keeper|Idea", "a new tag lands in the fixed order");
    checkList(taketags::toggled({ "Lo-fi" }, "Loop"), "Loop|Lo-fi", "an unknown tag is kept through a toggle");
    check(taketags::has({ "drums" }, "Drums"), "has ignores case");
    check(taketags::isUntagged({}) && taketags::isUntagged({ " " }) && ! taketags::isUntagged({ "Idea" }),
          "untagged means no tag worth showing");

    //==========================================================================
    // Rewriting the text. Only `tags` moves; unknown properties and their order survive.
    {
        const juce::String original =
            R"({"capturedAt":"2026-12-21T09:00:00Z","futureThing":{"keep":[1,2,3],"me":true},)"
            R"("tags":["Vocal"],"audio":{"durationSec":12.5},"zzz":null})";

        const auto rewritten = taketags::replaceTags(original, { "idea", "Keeper" });
        const auto parsed = juce::JSON::parse(rewritten);

        check(parsed.isObject(), "the result is still an object");

        const auto tags = parsed.getProperty("tags", juce::var());
        check(tags.isArray() && tags.size() == 2 && tags[0].toString() == "Keeper" && tags[1].toString() == "Idea",
              "tags are replaced, normalised");
        check(parsed.getProperty("capturedAt", juce::var()).toString() == "2026-12-21T09:00:00Z", "a known property survives");
        check((double) parsed.getProperty("audio", juce::var()).getProperty("durationSec", juce::var()) == 12.5,
              "a nested known property survives");

        const auto future = parsed.getProperty("futureThing", juce::var());
        check(future.getProperty("me", juce::var()) == juce::var(true) && future.getProperty("keep", juce::var()).size() == 3,
              "a property this version does not know survives whole");
        check(parsed.getDynamicObject()->hasProperty("zzz") && parsed.getProperty("zzz", juce::var(5)).isVoid(),
              "a null survives as a null");

        const auto names = parsed.getDynamicObject()->getProperties();
        check(names.getName(2).toString() == "tags", "tags keep their place among the properties");

        check(juce::JSON::parse(taketags::replaceTags(original, {})).getProperty("tags", juce::var(1)).size() == 0,
              "clearing writes an empty array, not nothing");

        // A document with no tags at all gains the property.
        const auto added = juce::JSON::parse(taketags::replaceTags(R"({"a":1})", { "Loop" }));
        check(added.getProperty("tags", juce::var()).size() == 1 && (int) added.getProperty("a", juce::var()) == 1,
              "a sidecar with no tags gets them");
    }

    check(taketags::replaceTags("", { "Loop" }).isEmpty(), "empty text is refused");
    check(taketags::replaceTags("{ not json", { "Loop" }).isEmpty(), "text that does not parse is refused");
    check(taketags::replaceTags("[1,2]", { "Loop" }).isEmpty(), "an array is not a sidecar");
    check(taketags::replaceTags("\"text\"", { "Loop" }).isEmpty(), "a bare string is not a sidecar");

    //==========================================================================
    // Writing to disk.
    {
        const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("quarry_take_tags_test");
        dir.deleteRecursively();
        dir.createDirectory();

        LibraryEntry entry;
        entry.audioFile = dir.getChildFile("take.wav");
        entry.sidecarFile = dir.getChildFile("take.json");

        // No sidecar: nothing is created.
        juce::StringArray after;
        check(! SampleLibrary::setTag(entry, "Loop", true, after), "no sidecar, no write");
        check(! entry.sidecarFile.existsAsFile(), "a failed write does not create a sidecar");

        // A sidecar that is not JSON is left exactly as it was.
        entry.sidecarFile.replaceWithText("this is not json");
        check(! SampleLibrary::setTag(entry, "Loop", true, after), "a sidecar that does not parse is refused");
        check(entry.sidecarFile.loadFileAsString() == "this is not json", "and is left untouched");

        // A real one: written, read back, no temporary file left beside it.
        entry.sidecarFile.replaceWithText(R"({"capturedAt":"2026-12-21T09:00:00Z","extra":{"x":1},"tags":[]})");
        check(SampleLibrary::setTag(entry, "drums", true, after), "a good sidecar is written");
        check(after == juce::StringArray({ "Drums" }), "and what it now holds is reported");

        // The entry here still says the take has no tags, as a view that has not rescanned would.
        // The second change is made to the file, so the first one survives it.
        check(SampleLibrary::setTag(entry, "Loop", true, after), "a second tag is written");
        check(after == juce::StringArray({ "Loop", "Drums" }), "and the first is still there");

        check(SampleLibrary::setTag(entry, "Loop", true, after) && after == juce::StringArray({ "Loop", "Drums" }),
              "putting on a tag that is on changes nothing");
        check(SampleLibrary::setTag(entry, "Idea", false, after) && after == juce::StringArray({ "Loop", "Drums" }),
              "taking off a tag that is not on changes nothing");

        const auto back = juce::JSON::parse(entry.sidecarFile.loadFileAsString());
        const auto tags = back.getProperty("tags", juce::var());
        check(tags.size() == 2 && tags[0].toString() == "Loop" && tags[1].toString() == "Drums", "the tags are on disk");
        check(back.getProperty("extra", juce::var()).getProperty("x", juce::var()) == juce::var(1),
              "the rest of the sidecar is on disk too");
        check(dir.findChildFiles(juce::File::findFiles, false).size() == 1, "no temporary file is left behind");

        //----------------------------------------------------------------------
        // A write that came up short. The sidecar is the only record of the take, so a staged
        // file that does not hold exactly what was meant must never be swapped in. JUCE's own
        // replaceWithText ignores a failed write and swaps in whatever is there, which is how a
        // full disk turned a sidecar into an empty file with "success" reported.
        {
            const auto good = entry.sidecarFile.loadFileAsString();
            const auto wanted = juce::String(R"({"tags":["Idea"]})");

            const auto empty = dir.getChildFile("staged-empty.tmp");
            empty.create();
            check(! SampleLibrary::publishIfIntact(empty, entry.sidecarFile, wanted), "an empty staged file is refused");
            check(entry.sidecarFile.loadFileAsString() == good, "and the sidecar is exactly as it was");

            const auto cut = dir.getChildFile("staged-cut.tmp");
            cut.replaceWithText(wanted.substring(0, 9));
            check(! SampleLibrary::publishIfIntact(cut, entry.sidecarFile, wanted), "a staged file cut short is refused");
            check(entry.sidecarFile.loadFileAsString() == good, "and the sidecar is still as it was");

            check(! SampleLibrary::publishIfIntact(dir.getChildFile("never-written.tmp"), entry.sidecarFile, wanted),
                  "a staged file that is not there is refused");
            check(entry.sidecarFile.loadFileAsString() == good, "and nothing was lost");

            empty.deleteFile();
            cut.deleteFile();

            // A sidecar that cannot be written: refused, quickly, and left alone. Windows only:
            // elsewhere a rename replaces a read-only file, and a test run as root can write it.
           #if JUCE_WINDOWS
            entry.sidecarFile.setReadOnly(true);
            const auto started = juce::Time::getMillisecondCounterHiRes();
            check(! SampleLibrary::setTag(entry, "Idea", true, after), "a read-only sidecar is refused");
            check(juce::Time::getMillisecondCounterHiRes() - started < 250.0, "without the page waiting on it");
            check(entry.sidecarFile.loadFileAsString() == good, "and is left as it was");
            entry.sidecarFile.setReadOnly(false);
           #endif

            check(SampleLibrary::replaceText(entry.sidecarFile, good) && entry.sidecarFile.loadFileAsString() == good,
                  "a whole write goes through and reads back the same");
            check(dir.findChildFiles(juce::File::findFiles, false).size() == 1, "and leaves nothing beside it");
        }

        //----------------------------------------------------------------------
        // Two changes at the same moment, from two threads of this process. Each reads the
        // sidecar, changes one tag and swaps the file; if they were not taken one at a time both
        // would read the same old text and the second swap would take the first one's tag away,
        // with both reporting success. (Another process holding the take is in
        // take_tag_lock_test.h.)
        {
            auto lost = 0, failed = 0;

            for (int round = 0; round < 16; ++round)
            {
                entry.sidecarFile.replaceWithText(R"({"capturedAt":"2026-12-21T09:00:00Z","tags":[]})");

                juce::WaitableEvent go(true);
                std::atomic<int> refused { 0 };

                const auto writer = [&](const char* tag) {
                    go.wait(-1);
                    juce::StringArray seen;

                    if (! SampleLibrary::setTag(entry, tag, true, seen))
                        ++refused;
                };

                std::thread first(writer, "Keeper");
                std::thread second(writer, "Loop");
                go.signal();
                first.join();
                second.join();

                const auto tags = juce::JSON::parse(entry.sidecarFile.loadFileAsString()).getProperty("tags", juce::var());

                failed += refused.load();

                if (refused.load() == 0 && tags.size() != 2)
                    ++lost;
            }

            check(lost == 0, "two tags put on at the same moment are both on disk, sixteen times out of sixteen");
            check(failed == 0, "and neither writer was turned away");
            check(dir.findChildFiles(juce::File::findFiles, false).size() == 1, "with nothing left beside the sidecar");
        }

        dir.deleteRecursively();
    }

    //==========================================================================
    // The controls a take gets: bounded, whatever the sidecar holds.
    {
        juce::StringArray many { "Loop" };

        for (int i = 0; i < 2000; ++i)
            many.add("imported " + juce::String(i));

        const auto names = taketags::controlNames(many, 12);
        check(names.size() == 12, "a take with two thousand tags gets twelve controls");
        check(names[0] == "Keeper" && names[4] == "Idea", "the known five come first");
        check(names[5] == "imported 0", "then the take's own, in order");
        check(taketags::controlNames({}, 12).size() == 5, "a take with none gets the five");
        check(taketags::controlNames({ "Loop", "mine", "MINE" }, 12).size() == 6, "an unknown tag is offered once");
        check(taketags::normalise(many).size() == many.size(), "and the take keeps every tag it has");
    }

    if (failures == 0)
        std::cout << "  all take tag checks passed" << std::endl;

    return failures == 0;
}

#endif // QUARRY_TAKE_TAGS_TEST_H
