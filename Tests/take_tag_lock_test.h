//
// A take's tags, changed by two Quarrys at once (SampleLibrary::setTag's lock file).
//
// The other Quarry is played by a handle held open on the lock file, as another process or
// another machine would hold it: the file system refuses a second opener whoever it is, so a
// handle in this process stands in for one in any other. The alias case holds the lock through
// the folder's short (8.3) name and saves through its long one, which a lock named for the path
// did not see.
//
// Included after sidecar_client_test.h in Tests.cpp, because it needs <windows.h>.
//

#ifndef QUARRY_TAKE_TAG_LOCK_TEST_H
#define QUARRY_TAKE_TAG_LOCK_TEST_H

#include <chrono>
#include <iostream>
#include <string>

#include "Sampler/SampleLibrary.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace take_tag_lock_test_utils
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

#if JUCE_WINDOWS
/** Opens `path` the way another Quarry holding the lock has it open. */
static HANDLE holdLock(const juce::String& path)
{
    return CreateFileW(path.toWideCharPointer(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                       FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
}
#endif
} // namespace take_tag_lock_test_utils

inline bool take_tag_lock_test()
{
#if ! JUCE_WINDOWS
    std::cout << "  skipped (only the Windows build writes tags)" << std::endl;
    return true;
#else
    using namespace take_tag_lock_test_utils;
    using quarry::sampler::LibraryEntry;
    using quarry::sampler::SampleLibrary;

    const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("quarry_take_tag_lock_test");
    dir.deleteRecursively();
    dir.createDirectory();

    LibraryEntry entry;
    entry.audioFile = dir.getChildFile("take.wav");
    entry.sidecarFile = dir.getChildFile("take.json");

    const juce::String original = R"({"capturedAt":"2026-12-22T09:00:00Z","tags":["Keeper"]})";
    entry.sidecarFile.replaceWithText(original);

    const auto lockPath = entry.sidecarFile.getFullPathName() + ".lock";

    // Another Quarry is saving this take: refused at once, said to be busy, nothing changed.
    {
        const auto other = holdLock(lockPath);
        check(other != INVALID_HANDLE_VALUE, "the other Quarry holds the lock");

        juce::StringArray after;
        bool busy = false;
        const auto started = std::chrono::steady_clock::now();
        const auto saved = SampleLibrary::setTag(entry, "Loop", true, after, &busy);
        const auto tookMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();

        check(! saved, "a take another Quarry is saving is refused");
        check(busy, "and the refusal says another writer has it");
        check(tookMs < 100, "at once, not after waiting");
        check(entry.sidecarFile.loadFileAsString() == original, "and the sidecar is as it was");

        if (other != INVALID_HANDLE_VALUE)
            CloseHandle(other);
    }

    // Once the other lets go, the save goes through, and no lock file is left behind.
    {
        juce::StringArray after;
        bool busy = true;
        check(SampleLibrary::setTag(entry, "Loop", true, after, &busy), "with the lock free the save goes through");
        check(! busy, "and is not reported busy");
        check(after.contains("Keeper") && after.contains("Loop"), "keeping the tag that was there");
        check(! juce::File(lockPath).exists(), "and the lock file is gone once the save is done");
    }

    // The same folder by another name: the lock is the file, so it is seen whatever the path.
    {
        WCHAR shortPath[MAX_PATH] {};
        const auto length = GetShortPathNameW(dir.getFullPathName().toWideCharPointer(), shortPath, MAX_PATH);
        const auto alias = juce::String(shortPath, (size_t) length);

        if (length == 0 || alias.equalsIgnoreCase(dir.getFullPathName()))
        {
            std::cout << "  (this volume has no short names; the alias case was not run)" << std::endl;
        }
        else
        {
            const auto other = holdLock(juce::File(alias).getChildFile("take.json.lock").getFullPathName());
            check(other != INVALID_HANDLE_VALUE, "the other Quarry holds the lock through the short name");

            juce::StringArray after;
            bool busy = false;
            check(! SampleLibrary::setTag(entry, "Idea", true, after, &busy) && busy,
                  "a save through the long name is refused while the short name holds the lock");

            if (other != INVALID_HANDLE_VALUE)
                CloseHandle(other);
        }
    }

    // A file of that name that Quarry did not make is never touched: the save is refused as busy
    // and the file keeps its contents, whether the sidecar is good or not.
    {
        const juce::File foreign(lockPath);
        const juce::String sentinel = "not Quarry's, keep this.";

        foreign.replaceWithText(sentinel);

        juce::StringArray after;
        bool busy = false;
        check(! SampleLibrary::setTag(entry, "Vocal", true, after, &busy) && busy,
              "a lock file that was already there counts as busy");
        check(foreign.loadFileAsString() == sentinel, "and is left exactly as it was");
        check(! entry.sidecarFile.loadFileAsString().contains("Vocal"), "and the sidecar is unchanged");

        const auto good = entry.sidecarFile.loadFileAsString();
        entry.sidecarFile.replaceWithText("{ not json");
        check(! SampleLibrary::setTag(entry, "Vocal", true, after), "with a broken sidecar too");
        check(foreign.loadFileAsString() == sentinel, "the file is left as it was");

        entry.sidecarFile.replaceWithText(good);
        foreign.deleteFile();
    }

    // After the alias holder let go, saves go through again and every tag is kept.
    {
        juce::StringArray after;
        check(SampleLibrary::setTag(entry, "Idea", true, after), "after the holder is gone a save goes through");
        check(after.contains("Keeper") && after.contains("Loop") && after.contains("Idea"), "with every tag kept");
    }

    dir.deleteRecursively();

    if (failures == 0)
        std::cout << "  all take tag lock checks passed" << std::endl;

    return failures == 0;
#endif
}

#endif // QUARRY_TAKE_TAG_LOCK_TEST_H
