#include <JuceHeader.h>

#if JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP

#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

#if JUCE_WINDOWS
// After JuceHeader.h, and only here: windows.h defines macros that collide with JUCE's names.
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#endif

/**
 * The standalone application.
 *
 * JUCE supplies one for the standalone build of a plugin, and this is that one (StandaloneFilterApp
 * in juce_audio_plugin_client_Standalone.cpp, JUCE 8.0.16) with a single thing added: one Quarry
 * at a time. JUCE's class lives in a .cpp and cannot be derived from, so the price of the addition
 * is this copy, which has to be read against JUCE's when JUCE is updated.
 *
 * Why one at a time. Two Quarry windows are two views of one captures folder and one settings
 * file, each unaware of the other: a take tagged in one is stale in the other, and the second to
 * close writes its settings over the first's. Nothing in Quarry is made for that, and nobody
 * needs a second window, so a second launch shows the first and goes away.
 *
 * What this does not cover: the plugin loaded in a host is another process this cannot see, and
 * a host can load it more than once. Those are the host's windows, not ours to refuse.
 */
namespace
{
/** One name for every copy of Quarry.exe, wherever it is installed, so a build from a checkout
    and the installed one are also one at a time. */
const char* const instanceLockName = "com.okstudio.quarry.standalone";

/** How long a second launch waits for a Quarry that holds the lock but has no window: one that
    is still starting, or one that is closing. Long enough for an ordinary close, so "quit and
    open again" works without a second try. */
constexpr int waitForOtherToLeaveMs = 3000;

#if JUCE_WINDOWS
/** A property on the main window, so a second launch can find it without knowing where the
    running copy was started from or what its window is titled. */
const wchar_t* const mainWindowProperty = L"com.okstudio.quarry.standalone.main";

/**
 * Brings the running Quarry's window to the front, restored if it was minimised. Done from
 * here, the process the person has just started, because Windows lets that process choose the
 * foreground window and would only flash the taskbar for the other. It needs nothing from the
 * running copy, so a Quarry that has stopped responding is also brought up, where it can be
 * seen and closed, instead of every launch after it doing nothing visible.
 */
bool showRunningInstance()
{
    HWND found = nullptr;

    EnumWindows([](HWND window, LPARAM context) -> BOOL
                {
                    if (GetPropW(window, mainWindowProperty) == nullptr)
                        return TRUE;

                    *reinterpret_cast<HWND*>(context) = window;
                    return FALSE;
                },
                reinterpret_cast<LPARAM>(&found));

    if (found == nullptr)
        return false;

    if (IsIconic(found))
        ShowWindow(found, SW_RESTORE);

    SetForegroundWindow(found);
    return true;
}
#endif

const char* const showYourselfMessage = "com.okstudio.quarry.standalone/show";

/**
 * The claim to being the one Quarry. Taken and given up on the message thread.
 *
 * On Windows this is a mutex in the login session's own namespace ("Local\"), not
 * juce::InterProcessLock, which asks for a machine-wide one first: with that, a second person
 * logged in to the same PC could not open Quarry while the first had it open, and could not be
 * shown the first person's window either. The system gives the mutex up when the process ends,
 * however it ends, so a crash does not lock Quarry out.
 */
class InstanceClaim
{
public:
    InstanceClaim() = default;
    ~InstanceClaim() { release(); }

    /** True when the claim is ours, waiting up to `timeoutMs` for another copy to give it up. */
    bool take(int timeoutMs)
    {
       #if JUCE_WINDOWS
        if (owned)
            return true;

        if (handle == nullptr)
            handle = CreateMutexW(nullptr, FALSE, (juce::String("Local\\") + instanceLockName).toWideCharPointer());

        // If the system will not make one there is no telling whether another copy is running,
        // and turning the person away from their own application is the worse mistake.
        if (handle == nullptr)
            return true;

        const auto result = WaitForSingleObject(handle, static_cast<DWORD>(juce::jmax(0, timeoutMs)));
        owned = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
        return owned;
       #else
        return lock.enter(timeoutMs);
       #endif
    }

    void release()
    {
       #if JUCE_WINDOWS
        if (handle == nullptr)
            return;

        if (owned)
            ReleaseMutex(handle);

        CloseHandle(handle);
        handle = nullptr;
        owned = false;
       #else
        lock.exit();
       #endif
    }

private:
   #if JUCE_WINDOWS
    HANDLE handle = nullptr;
    bool owned = false;
   #else
    juce::InterProcessLock lock { instanceLockName };
   #endif

    JUCE_DECLARE_NON_COPYABLE(InstanceClaim)
};
} // namespace

//==============================================================================
class QuarryStandaloneApp final : public juce::JUCEApplication,
                                  private juce::ActionListener
{
public:
    QuarryStandaloneApp()
    {
        juce::PropertiesFile::Options options;

        options.applicationName     = juce::CharPointer_UTF8(JucePlugin_Name);
        options.filenameSuffix      = ".settings";
        options.osxLibrarySubFolder = "Application Support";
       #if JUCE_LINUX || JUCE_BSD
        options.folderName          = "~/.config";
       #else
        options.folderName          = "";
       #endif

        appProperties.setStorageParameters(options);
    }

    const juce::String getApplicationName() override    { return juce::CharPointer_UTF8(JucePlugin_Name); }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }

    // JUCE's own single-instance switch is left off. It makes a second launch exit before any of
    // this class runs, and relies on the first copy to answer a message and raise itself, which
    // a copy that has hung never does and which Windows does not let it do anyway.
    bool moreThanOneInstanceAllowed() override                { return true; }
    void anotherInstanceStarted(const juce::String&) override {}

    //==============================================================================
    void initialise(const juce::String&) override
    {
        if (! claimOnlyInstance())
        {
            quit();
            return;
        }

        juce::MessageManager::getInstance()->registerBroadcastListener(this);

        mainWindow = juce::rawToUniquePtr(createWindow());

        if (mainWindow != nullptr)
        {
           #if JUCE_STANDALONE_FILTER_WINDOW_USE_KIOSK_MODE
            juce::Desktop::getInstance().setKioskModeComponent(mainWindow.get(), false);
           #endif

            mainWindow->setVisible(true);

           #if JUCE_WINDOWS
            if (auto* handle = mainWindow->getWindowHandle())
                SetPropW(static_cast<HWND>(handle), mainWindowProperty, reinterpret_cast<HANDLE>(1));
           #endif
        }
        else
        {
            pluginHolder = createPluginHolder();
        }
    }

    void shutdown() override
    {
        juce::MessageManager::getInstance()->deregisterBroadcastListener(this);

       #if JUCE_WINDOWS
        if (mainWindow != nullptr)
            if (auto* handle = mainWindow->getWindowHandle())
                RemovePropW(static_cast<HWND>(handle), mainWindowProperty);
       #endif

        pluginHolder = nullptr;
        mainWindow = nullptr;
        appProperties.saveIfNeeded();

        // Last, so the next Quarry does not start reading the settings this one is still saving.
        claim.release();
    }

    //==============================================================================
    void systemRequestedQuit() override
    {
        if (pluginHolder != nullptr)
            pluginHolder->savePluginState();

        if (mainWindow != nullptr)
            mainWindow->pluginHolder->savePluginState();

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
        {
            juce::Timer::callAfterDelay(100, []()
            {
                if (auto app = juce::JUCEApplicationBase::getInstance())
                    app->systemRequestedQuit();
            });
        }
        else
        {
            quit();
        }
    }

private:
    /**
     * True when this is the only Quarry and should carry on starting. False when another is
     * running: it has been shown (or asked to show itself), and this one should go away.
     */
    bool claimOnlyInstance()
    {
        if (claim.take(0))
            return true;

       #if JUCE_WINDOWS
        if (showRunningInstance())
            return false;
       #else
        // Elsewhere the running copy is asked to come forward, and there is no telling from here
        // whether it heard.
        juce::MessageManager::broadcastMessage(showYourselfMessage);
       #endif

        // The lock is held and there is no window to show: the other copy is still starting, or
        // it is on its way out (the person closed it and opened it again, or an update is
        // restarting it). Wait for it to go, and take its place if it does.
        return claim.take(waitForOtherToLeaveMs);
    }

    void actionListenerCallback(const juce::String& message) override
    {
        if (message != showYourselfMessage || mainWindow == nullptr)
            return;

        if (mainWindow->isMinimised())
            mainWindow->setMinimised(false);

        mainWindow->toFront(true);
    }

    juce::StandaloneFilterWindow* createWindow()
    {
        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty())
        {
            // No displays are available, so no window will be created!
            jassertfalse;
            return nullptr;
        }

        return new juce::StandaloneFilterWindow(getApplicationName(),
                                                juce::LookAndFeel::getDefaultLookAndFeel().findColour(
                                                    juce::ResizableWindow::backgroundColourId),
                                                createPluginHolder());
    }

    std::unique_ptr<juce::StandalonePluginHolder> createPluginHolder()
    {
        constexpr auto autoOpenMidiDevices =
       #if (JUCE_ANDROID || JUCE_IOS) && ! JUCE_DONT_AUTO_OPEN_MIDI_DEVICES_ON_MOBILE
                true;
       #else
                false;
       #endif

       #ifdef JucePlugin_PreferredChannelConfigurations
        constexpr juce::StandalonePluginHolder::PluginInOuts channels[] { JucePlugin_PreferredChannelConfigurations };
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig(channels,
                                                                                    juce::numElementsInArray(channels));
       #else
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig;
       #endif

        return std::make_unique<juce::StandalonePluginHolder>(appProperties.getUserSettings(),
                                                              false,
                                                              juce::String {},
                                                              nullptr,
                                                              channelConfig,
                                                              autoOpenMidiDevices);
    }

    juce::ApplicationProperties appProperties;
    std::unique_ptr<juce::StandaloneFilterWindow> mainWindow;
    std::unique_ptr<juce::StandalonePluginHolder> pluginHolder;
    InstanceClaim claim;
};

// What JUCE's standalone wrapper calls to make the application, in place of its own class.
juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication()
{
    return new QuarryStandaloneApp();
}

#endif // JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP
