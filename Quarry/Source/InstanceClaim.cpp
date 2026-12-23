#include "InstanceClaim.h"

#if JUCE_WINDOWS
// After JuceHeader.h, and only here: windows.h defines macros that collide with JUCE's names.
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#endif

#if JUCE_WINDOWS
InstanceClaim::InstanceClaim(const juce::String& name) : mName(name) {}
#else
InstanceClaim::InstanceClaim(const juce::String& name) : mName(name), mLock(name) {}
#endif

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
    mOwned = mLock.enter(timeoutMs);
    return mOwned ? Outcome::ours : Outcome::held;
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
    // Only a lock that was entered is exited: JUCE asserts on any other.
    if (mOwned)
        mLock.exit();
#endif

    mOwned = false;
}
