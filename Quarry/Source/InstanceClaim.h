#pragma once

#include <JuceHeader.h>

/**
 * The claim to being the one Quarry (see StandaloneApp.cpp). Taken and given up on one thread,
 * the message thread: on Windows the claim belongs to the thread that took it.
 *
 * On Windows it is a mutex in the login session's own namespace ("Local\"), not
 * juce::InterProcessLock, which asks for a machine-wide one first: with that, a second person
 * logged in to the same PC could not open Quarry while the first had it open. Elsewhere it is
 * an flock on a file in the user's own application data. Either way the system gives the claim
 * up when the process ends, however it ends, so a crash does not lock Quarry out.
 *
 * Its own file so the unit tests can drive it.
 */
class InstanceClaim
{
public:
    enum class Outcome
    {
        ours,   // this process holds the claim
        held,   // another process has it
        failed  // the system would not say either way
    };

    explicit InstanceClaim(const juce::String& name);
    ~InstanceClaim();

    /** Takes the claim, waiting up to `timeoutMs` for another process to give it up. */
    Outcome take(int timeoutMs);

    /** Gives the claim up if it is held. Safe to call when it is not, and more than once. */
    void release();

    /** The system's error code when the last outcome was `failed`. */
    unsigned long errorCode() const { return mLastError; }

private:
    juce::String mName;
    bool mOwned = false;
    unsigned long mLastError = 0;

#if JUCE_WINDOWS
    void* mHandle = nullptr;
#else
    int mFd = -1;
#endif

    JUCE_DECLARE_NON_COPYABLE(InstanceClaim)
};

/**
 * Ends the settings' life, then gives up the claim: the next copy must not read the settings while
 * this one can still write them. Saving is not enough on its own. A save that fails leaves the file
 * dirty, and JUCE's PropertiesFile tries again in its destructor, which would otherwise run after
 * the claim had gone, over the settings the next copy had read and changed by then. closeFiles()
 * runs that last attempt here, before the release. A template so this header needs no
 * juce_data_structures; `Settings` is a juce::ApplicationProperties.
 */
template <typename Settings>
void closeSettingsThenRelease(Settings& settings, InstanceClaim& claim)
{
    settings.saveIfNeeded();
    settings.closeFiles();
    claim.release();
}
