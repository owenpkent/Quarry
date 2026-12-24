//
// One Quarry at a time: the claim a starting Quarry takes (Quarry/Source/InstanceClaim.h).
//
// Each case uses a name of its own, so the Quarry on this machine, if one is open, is not
// disturbed and does not disturb the test. The other copy is played by a second thread with a
// claim of its own. That is a faithful stand-in for a second process on every platform: on
// Windows the mutex belongs to the thread that took it, and elsewhere the claim is an flock on
// its own open file, which a second open file is refused whichever process it is in. (An fcntl
// lock would not be: it belongs to the process.) The access case builds the claim the way a copy
// with other permissions would leave it.
//
// Included last in Tests.cpp, after sidecar_client_test.h, because it needs <windows.h>.
//

#ifndef QUARRY_INSTANCE_CLAIM_TEST_H
#define QUARRY_INSTANCE_CLAIM_TEST_H

#include <atomic>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

#include "InstanceClaim.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace instance_claim_test_utils
{
static int failures = 0;

static void expect(bool condition, const std::string& what)
{
    if (! condition)
    {
        std::cout << "  FAILED: " << what << std::endl;
        ++failures;
    }
}

static juce::String uniqueName(const char* what)
{
    return juce::String("com.okstudio.quarry.test.") + what + "." + juce::String::toHexString(juce::Random::getSystemRandom().nextInt64());
}
} // namespace instance_claim_test_utils

inline bool instance_claim_test()
{
    using namespace instance_claim_test_utils;
    using Outcome = InstanceClaim::Outcome;

    // The first copy has it; the second is refused at once, and again after waiting.
    {
        const auto name = uniqueName("held");
        InstanceClaim first(name);
        expect(first.take(0) == Outcome::ours, "the first copy takes the claim");

        std::atomic<int> refusedAtOnce { -1 }, refusedAfterWait { -1 };
        std::atomic<long long> waitedMs { 0 };

        std::thread second([&] {
            InstanceClaim claim(name);
            refusedAtOnce = claim.take(0) == Outcome::held ? 1 : 0;

            const auto started = std::chrono::steady_clock::now();
            refusedAfterWait = claim.take(300) == Outcome::held ? 1 : 0;
            waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
        });

        second.join();

        expect(refusedAtOnce == 1, "a second copy is refused while the first holds it");
        expect(refusedAfterWait == 1, "and still refused after waiting");
        expect(waitedMs >= 250 && waitedMs < 2000, "the wait is the time asked for, not forever");

        // Let go, and the next copy has it.
        first.release();

        std::atomic<int> tookAfterRelease { -1 };
        std::thread third([&] {
            InstanceClaim claim(name);
            tookAfterRelease = claim.take(0) == Outcome::ours ? 1 : 0;
        });
        third.join();

        expect(tookAfterRelease == 1, "once the first copy lets go the next one takes it");
    }

    // A copy that is closing lets go while the next one waits: the next one takes its place.
    {
        const auto name = uniqueName("closing");
        std::atomic<bool> holding { false };

        std::thread closing([&] {
            InstanceClaim claim(name);
            claim.take(0);
            holding = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            claim.release();
        });

        while (! holding)
            std::this_thread::yield();

        InstanceClaim next(name);
        expect(next.take(0) == Outcome::held, "a copy that is closing still holds it");
        expect(next.take(3000) == Outcome::ours, "and the one waiting takes it when it goes");
        closing.join();
    }

    // Releasing what was never taken, or twice, is nothing.
    {
        InstanceClaim claim(uniqueName("release"));
        claim.release();
        expect(claim.take(0) == Outcome::ours, "a claim released before it was taken can still be taken");
        claim.release();
        claim.release();
        expect(claim.take(0) == Outcome::ours, "and released twice, taken again");
    }

#if JUCE_WINDOWS
    // A copy that ended without letting go (it crashed): the claim is free.
    {
        const auto name = uniqueName("crashed");

        std::thread crashed([&] {
            // Owned by this thread, which ends without releasing: Windows abandons the mutex.
            const auto handle = CreateMutexExW(nullptr, (juce::String("Local\\") + name).toWideCharPointer(),
                                               CREATE_MUTEX_INITIAL_OWNER, SYNCHRONIZE | MUTEX_MODIFY_STATE);
            juce::ignoreUnused(handle);
        });
        crashed.join();

        InstanceClaim next(name);
        expect(next.take(0) == Outcome::ours, "a claim left by a copy that crashed is taken");
    }

    // The claim exists with permissions that refuse opening it: that is another copy holding it,
    // never a way in.
    {
        const auto name = uniqueName("denied");

        SECURITY_DESCRIPTOR descriptor;
        InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION);
        ACL emptyAcl;
        InitializeAcl(&emptyAcl, sizeof(emptyAcl), ACL_REVISION);
        SetSecurityDescriptorDacl(&descriptor, TRUE, &emptyAcl, FALSE); // grants nothing to anyone

        SECURITY_ATTRIBUTES attributes { sizeof(attributes), &descriptor, FALSE };
        const auto locked = CreateMutexExW(&attributes, (juce::String("Local\\") + name).toWideCharPointer(),
                                           CREATE_MUTEX_INITIAL_OWNER, MUTEX_ALL_ACCESS);
        expect(locked != nullptr, "the locked-down claim was made");

        InstanceClaim second(name);
        expect(second.take(0) == Outcome::held, "a claim that cannot be opened counts as held");
        expect(second.take(100) == Outcome::held, "after waiting too");

        if (locked != nullptr)
        {
            ReleaseMutex(locked);
            CloseHandle(locked);
        }
    }
#else
    // A lock file that cannot be opened (another user's, or made read-only): a failure, never ours.
    {
        const auto name = uniqueName("unwritable");
        const auto file = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                              .getChildFile("Quarry")
                              .getChildFile(name + ".lock");
        file.getParentDirectory().createDirectory();
        file.create();
        file.setReadOnly(true);

        InstanceClaim claim(name);
        expect(claim.take(0) == Outcome::failed, "a lock file that cannot be opened is a failure, not ours");
        expect(claim.take(100) == Outcome::failed, "after waiting too");

        file.setReadOnly(false);
        file.deleteFile();
    }
#endif

    // Closing with a settings save that failed: the next copy reads the settings, changes them and
    // saves, and nothing from the copy that closed may land on top afterwards. JUCE retries a
    // failed save when the settings are destroyed, which is after the claim has gone unless the
    // files are closed first.
    {
        const auto folder = juce::File::createTempFile("quarry-settings");
        folder.createDirectory();

        juce::PropertiesFile::Options options;
        options.applicationName = "Quarry";
        options.filenameSuffix = ".settings";
        options.osxLibrarySubFolder = "Application Support"; // JUCE asserts without one on macOS
        options.folderName = folder.getFullPathName();
        options.millisecondsBeforeSaving = -1;

        const auto name = uniqueName("settings");
        juce::File file;

        {
            InstanceClaim closing(name);
            expect(closing.take(0) == Outcome::ours, "the closing copy holds the claim");

            auto before = std::make_unique<juce::ApplicationProperties>();
            before->setStorageParameters(options);
            before->getUserSettings()->setValue("windowX", 1);
            expect(before->saveIfNeeded(), "the first settings save");
            file = before->getUserSettings()->getFile();

            // The last change of the session, which cannot be written: a folder is where the file
            // goes, and JUCE will not save over one on any platform. Making the file read-only
            // stops a save on Windows alone, since elsewhere JUCE renames a new file over it.
            const auto aside = file.getSiblingFile("aside");
            before->getUserSettings()->setValue("windowX", 2);
            expect(file.moveFileTo(aside) && file.createDirectory().wasOk(), "a folder takes the file's place");
            expect(! before->saveIfNeeded(), "the last save fails");
            closeSettingsThenRelease(*before, closing);
            expect(file.deleteFile() && aside.moveFileTo(file), "the file is back as it was");

            // The next copy starts the moment the claim is free.
            InstanceClaim next(name);
            expect(next.take(0) == Outcome::ours, "the next copy takes the claim once it is released");

            juce::ApplicationProperties after;
            after.setStorageParameters(options);
            expect(after.getUserSettings()->getIntValue("windowX") == 1, "the next copy reads what was on disk");
            after.getUserSettings()->setValue("volume", 7);
            expect(after.saveIfNeeded(), "the next copy saves its change");

            // The closing copy's settings go now, as an app's members do after shutdown().
            before.reset();
        }

        const auto onDisk = juce::PropertiesFile(file, options);
        expect(onDisk.getIntValue("volume") == 7 && onDisk.getIntValue("windowX") == 1,
               "nothing from the closed copy is written over the next copy's settings");

        folder.deleteRecursively();
    }

    if (failures == 0)
        std::cout << "  all instance claim checks passed" << std::endl;

    return failures == 0;
}

#endif // QUARRY_INSTANCE_CLAIM_TEST_H
