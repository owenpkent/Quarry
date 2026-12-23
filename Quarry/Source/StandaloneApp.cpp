#include <JuceHeader.h>

#if JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP

#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

#include "InstanceClaim.h"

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

enum class Shown
{
    noWindow,      // no running Quarry has a main window (yet, or any more)
    broughtUp,     // asked to restore and come to the front
    notResponding  // found, but its window has stopped answering Windows
};

/**
 * Brings the running Quarry's window to the front, restored if it was minimised. Done from
 * here, the process the person has just started, because Windows lets that process choose the
 * foreground window and would only flash the taskbar for the other.
 *
 * Nothing here waits on the other process: the restore is posted (ShowWindowAsync), and the
 * foreground request is best effort, as Windows may refuse it. A window that has stopped
 * answering is not touched at all, because even posting to it does nothing, and the person is
 * told instead (see claimOnlyInstance).
 */
Shown showRunningInstance()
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
        return Shown::noWindow;

    if (IsHungAppWindow(found))
        return Shown::notResponding;

    if (IsIconic(found))
        ShowWindowAsync(found, SW_RESTORE);

    SetForegroundWindow(found);
    return Shown::broughtUp;
}
#endif

} // namespace

//==============================================================================
class QuarryStandaloneApp final : public juce::JUCEApplication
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
        const auto refusal = claimOnlyInstance();

        if (refusal.has_value())
        {
            // Nothing has been read or opened: no settings, no audio device, no window.
            if (refusal->isEmpty())
            {
                quit();
                return;
            }

            juce::NativeMessageBox::showAsync(juce::MessageBoxOptions()
                                                  .withIconType(juce::MessageBoxIconType::InfoIcon)
                                                  .withTitle(getApplicationName())
                                                  .withMessage(*refusal)
                                                  .withButton("OK"),
                                              [](int) { juce::JUCEApplicationBase::quit(); });
            return;
        }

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
     * Nothing when this is the only Quarry and should carry on starting. Otherwise this one goes
     * away, after saying why when the reason is not already on screen: an empty string means the
     * running Quarry's window was brought forward and nothing needs saying.
     *
     * Owning the claim and bringing a window forward are separate outcomes. A Quarry that holds
     * the claim with no window is waited for (still starting, or closing: quit and open again, or
     * the updater restarting it), and takes this one's place if it goes. One that has stopped
     * responding is not waited on, and the person is told how to close it.
     */
    std::optional<juce::String> claimOnlyInstance()
    {
        auto outcome = claim.take(0);

        if (outcome == InstanceClaim::Outcome::ours)
            return std::nullopt;

       #if JUCE_WINDOWS
        const auto notResponding = juce::String("Quarry is already open but not responding. Close it from Task Manager, "
                                                "then open Quarry again.");

        switch (showRunningInstance())
        {
            case Shown::broughtUp:     return juce::String();
            case Shown::notResponding: return notResponding;
            case Shown::noWindow:      break;
        }
       #endif

        if (outcome == InstanceClaim::Outcome::held)
        {
            outcome = claim.take(waitForOtherToLeaveMs);

            if (outcome == InstanceClaim::Outcome::ours)
                return std::nullopt;

           #if JUCE_WINDOWS
            // It may have finished starting while this one waited.
            switch (showRunningInstance())
            {
                case Shown::broughtUp:     return juce::String();
                case Shown::notResponding: return notResponding;
                case Shown::noWindow:      break;
            }
           #endif
        }

        if (outcome == InstanceClaim::Outcome::failed)
            return "Quarry could not check whether it is already open (system error "
                   + juce::String((juce::int64) claim.errorCode()) + "), so it has not opened a second copy. "
                   "Try again; if this keeps happening, restart the computer.";

       #if JUCE_WINDOWS
        return juce::String("Quarry is already open, but its window could not be found. If it does not appear, "
                            "close it from Task Manager, then open Quarry again.");
       #else
        // There is no way to bring another process's window forward from here on these systems
        // that works for every copy (JUCE's broadcast does nothing on Linux, and on macOS reaches
        // only a copy started from the same path), so this one says so instead of trying.
        return juce::String("Quarry is already open. Switch to its window from the dock or taskbar.");
       #endif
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
    InstanceClaim claim { instanceLockName };
};

// What JUCE's standalone wrapper calls to make the application, in place of its own class.
juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication()
{
    return new QuarryStandaloneApp();
}

#endif // JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP
