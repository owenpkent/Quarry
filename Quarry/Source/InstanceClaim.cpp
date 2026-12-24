#include "InstanceClaim.h"

#if JUCE_WINDOWS
// After JuceHeader.h, and only here: windows.h defines macros that collide with JUCE's names.
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

InstanceClaim::InstanceClaim(const juce::String& name) : mName(name) {}

InstanceClaim::~InstanceClaim()
{
    release();
}

InstanceClaim::Outcome InstanceClaim::take(int timeoutMs)
{
    if (mOwned)
        return Outcome::ours;

#if JUCE_WINDOWS
    if (mHandle == nullptr)
    {
        // Only the rights the claim uses. Asking for all of them (what CreateMutexW does) is
        // refused when the mutex already exists with other permissions, and that refusal is
        // another process holding it, not a reason to let this one in.
        mHandle = CreateMutexExW(nullptr, (juce::String("Local\\") + mName).toWideCharPointer(), 0,
                                 SYNCHRONIZE | MUTEX_MODIFY_STATE);

        if (mHandle == nullptr)
        {
            mLastError = GetLastError();
            return mLastError == ERROR_ACCESS_DENIED ? Outcome::held : Outcome::failed;
        }
    }

    const auto result = WaitForSingleObject(static_cast<HANDLE>(mHandle), static_cast<DWORD>(juce::jmax(0, timeoutMs)));

    // Abandoned: the last holder ended without letting go (it crashed). The claim is ours.
    if (result == WAIT_OBJECT_0 || result == WAIT_ABANDONED)
    {
        mOwned = true;
        return Outcome::ours;
    }

    if (result == WAIT_TIMEOUT)
        return Outcome::held;

    mLastError = GetLastError();
    return Outcome::failed;
#else
    // Not juce::InterProcessLock. Its POSIX lock file is one fixed file in /var/tmp for every
    // user, so a second user cannot open the first one's file, and when the open fails it still
    // reports the lock as taken. This one is per user, in the user's own application data, and
    // every step is checked: only a lock actually held is `ours`.
    //
    // flock, not fcntl: an fcntl lock belongs to the process, so a second claim in the same
    // process would be granted it; an flock lock belongs to the open file, so each claim is its
    // own owner, as each Quarry is. The system lets go when the process ends, however it ends.
    if (mFd < 0)
    {
        const auto folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                                .getChildFile("Quarry");

        if (! folder.isDirectory() && ! folder.createDirectory())
        {
            mLastError = (unsigned long) EACCES;
            return Outcome::failed;
        }

        mFd = open(folder.getChildFile(mName + ".lock").getFullPathName().toRawUTF8(), O_RDWR | O_CREAT | O_CLOEXEC,
                   0600);

        if (mFd < 0)
        {
            mLastError = (unsigned long) errno;
            return Outcome::failed;
        }
    }

    // Elapsed time, not a deadline: the counter is 32 bits and wraps, and an unsigned difference
    // stays right across the wrap where comparing against a deadline does not.
    const auto started = juce::Time::getMillisecondCounter();
    const auto timeout = (juce::uint32) juce::jmax(0, timeoutMs);

    for (;;)
    {
        if (flock(mFd, LOCK_EX | LOCK_NB) == 0)
        {
            mOwned = true;
            return Outcome::ours;
        }

        const auto error = errno;

        if (error != EWOULDBLOCK && error != EINTR)
        {
            mLastError = (unsigned long) error;
            return Outcome::failed;
        }

        if (juce::Time::getMillisecondCounter() - started >= timeout)
            return Outcome::held;

        juce::Thread::sleep(20);
    }
#endif
}

void InstanceClaim::release()
{
#if JUCE_WINDOWS
    if (mOwned)
        ReleaseMutex(static_cast<HANDLE>(mHandle));

    if (mHandle != nullptr)
        CloseHandle(static_cast<HANDLE>(mHandle));

    mHandle = nullptr;
#else
    if (mOwned)
        flock(mFd, LOCK_UN);

    if (mFd >= 0)
        close(mFd);

    mFd = -1;
#endif

    mOwned = false;
}
