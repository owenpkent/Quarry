#pragma once

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

//
// What Windows will tell us about the application behind a pid.
//
// Four signals were designed for; two are here. Process and window title always work.
// Browser tab URL works when the browser cooperates. The media session (track and artist)
// needs C++/WinRT and a compiler flag this project does not set yet, and the window
// screenshot is the third of them, below.
//
// Every field is allowed to be empty, and each signal fails on its own. A missing URL never
// costs you the title, because a capture that half-describes itself is worth much more than
// one that describes itself not at all.
//

namespace quarry::sampler
{

/** What Windows says about a window handle right now. Plain data, so the rules below are testable
    on every platform. */
struct WindowState
{
    /** The handle is a window. */
    bool exists = false;

    /** The process that owns it. Zero when it does not exist. */
    juce::uint32 ownerPid = 0;

    /** IsWindowVisible: the visible style is set. */
    bool visible = false;

    /** DWM has cloaked it (a suspended app, another virtual desktop). It can still be "visible". */
    bool cloaked = false;
};

/** The handle still names the window that was picked: it is a window, and its owner is the one it
    had when picked. Windows reuses handles, so existing is not enough. */
inline bool isSamePickedWindow(bool windowExists, juce::uint32 currentOwner, juce::uint32 pickedOwner)
{
    return windowExists && currentOwner != 0 && currentOwner == pickedOwner;
}

/** What a picked window is, as far as capturing it goes. Existence and eligibility are separate:
    only `gone` ends the pick, `notShowing` keeps it until the window is back. */
enum class PickedWindow
{
    usable,     // the window, owned by who it was, showing: it can be described and filmed
    notShowing, // the same window, hidden or cloaked: keep the pick, refuse to start
    gone        // destroyed, or the handle now belongs to another window: the pick is over
};

/** `tagLost` is that the window was tagged when it was listed and the tag is not there now. That
    settles it whoever owns the handle: Windows gives handles out again within one process too. */
inline PickedWindow judgePickedWindow(const WindowState& state, juce::uint32 pickedOwner, bool tagLost)
{
    if (tagLost || ! isSamePickedWindow(state.exists, state.ownerPid, pickedOwner))
        return PickedWindow::gone;

    return state.visible && ! state.cloaked ? PickedWindow::usable : PickedWindow::notShowing;
}

} // namespace quarry::sampler

#if JUCE_WINDOWS

namespace quarry::sampler
{

/** One window an application is showing, as offered to whoever is picking a source. */
struct SourceWindow
{
    /** The HWND, carried as an integer so this header stays clear of windows.h. */
    juce::uint64 handle = 0;

    juce::String title;
};

/**
 * Every visible top-level window behind a pid, frontmost first.
 *
 * The pid that owns a render session is not always the pid with the window: a browser renders
 * audio from a child that has none, so this walks up the process tree until a window turns up. Two
 * browser windows are two entries here and one process underneath, which is the whole reason this
 * exists: the pid cannot say which of them is making the sound, so the choice belongs to the person
 * who can see them.
 *
 * Empty when nothing in that line owns a window. A cloaked window is not listed, as in
 * desktopWindows(): it is not on any screen.
 *
 * A window without a title is not listed either, since nothing could be said of it. `picked` is the
 * exception: a player can clear its title for a moment while it loads, and the window somebody has
 * already picked is still that window.
 */
std::vector<SourceWindow> windowsOfSource(juce::uint32 processId, juce::uint64 picked = 0);

/** One window on the desktop, and the application behind it. */
struct DesktopWindow
{
    /** The HWND, carried as an integer so this header stays clear of windows.h. */
    juce::uint64 handle = 0;

    juce::String title;

    juce::uint32 processId = 0;

    /** "chrome.exe". Empty when the process would not say. */
    juce::String processName;
};

/**
 * Every window on the desktop a person could point at, frontmost first.
 *
 * windowsOfSource() answers "which windows does this pid own", which is only askable once
 * something is already making a sound. This is the other direction: everything that is open,
 * whether or not it holds an audio session, because a browser tab that is paused is exactly
 * the thing you want to arm the recorder on *before* you hit play on it.
 *
 * Process loopback does not need the target to be audible. Its stream is a clock: a silent
 * process still delivers zero-filled packets at the requested rate, so arming on a quiet
 * window and waiting is a supported way to use it, not a trick.
 *
 * Skips owned windows, untitled windows, and the cloaked shells Windows keeps around for
 * suspended UWP apps, all of which are things nobody means when they say "that window".
 * Quarry's own windows are skipped too. `picked` is listed without a title as well, as in
 * windowsOfSource().
 */
std::vector<DesktopWindow> desktopWindows(juce::uint64 picked = 0);

/**
 * The full path of a process's executable, or empty.
 *
 * The audio-session enumeration reports this for anything holding a session. A window picked
 * out of desktopWindows() may not be, and the capture sidecar still wants the path, so this
 * asks the process directly.
 */
juce::String executablePathOf(juce::uint32 processId);

WindowState windowState(juce::uint64 windowHandle);

/** The window exists and is owned by `ownerPid`, shown or not. Enough to say a click names a real
    window; not enough to describe or film it, which takes a ChosenWindow. */
bool isWindowOwnedBy(juce::uint64 windowHandle, juce::uint32 ownerPid);

//==============================================================================
/**
 * One window, held on to by who it is as well as by its handle.
 *
 * What takes one of these never looks for another. If the window has closed, the answer is
 * nothing: anything else is a window nobody chose, whose title, address and picture would end up in
 * the recording.
 *
 * Windows gives a closed window's handle out again, and it can go to another window of the same
 * process, title and all. So the window carries a tag, put there by a WindowTag. Windows takes that
 * away with the window it is on, and a new one starts with none. If the tag is there after
 * something was read through the handle, the handle meant the same window all along.
 */
struct PinnedWindow
{
    juce::uint64 handle = 0;
    std::wstring tag;            // the name of a property on the window, used once
    juce::int64 tagValue = 0;

    bool isSet() const noexcept { return handle != 0; }
};

/**
 * Puts a tag on a window, so that it can be told from any other for as long as this lives.
 *
 * Made when a list first shows the window, and not later: by the time somebody has picked it, the
 * handle can be another window's. ListedWindows is what does that.
 *
 * window() is not set if there is no such window, or if it will not take a tag, as with an
 * application running as administrator.
 *
 * The tag is a number under a name no other program looks for. If this process dies it stays, and
 * goes with the window.
 */
class WindowTag
{
public:
    explicit WindowTag(juce::uint64 windowHandle);
    ~WindowTag();

    const PinnedWindow& window() const noexcept { return pinned; }

private:
    PinnedWindow pinned;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(WindowTag)
};

/** Whether it is still open. Once it is not, it never is again. */
bool isStillOpen(const PinnedWindow& window);

/** The title it has now, or empty if it is gone. Cheap enough to ask several times a second. */
juce::String titleOfPinned(const PinnedWindow& window);

//==============================================================================
/**
 * The window somebody picked, as the page, the recorder and the video all have it.
 *
 * A take's title, address, screenshot and video, and the titles it is divided by, come from the
 * window through `tag` and in no other way. Without a tag there is no telling this window from
 * the next one with its handle, so the take is its sound and nothing else. Nothing looks for a
 * window of its own accord.
 */
struct ChosenWindow
{
    juce::uint64 handle = 0;     // 0 when what was picked has no window
    juce::uint32 ownerPid = 0;   // the process that owned it when it was listed
    std::shared_ptr<const WindowTag> tag;

    /** Why there is no tag, to be read out: "sound only: " and this. Empty when there is one. */
    juce::String soundOnly;

    bool isSet() const noexcept { return handle != 0; }
};

/**
 * The windows a list offers. Each is tagged the first time it is seen, and keeps that one tag for as
 * long as it is open, listed or not. The tag's number, its `mark`, goes with whatever is made from
 * the list (a row, an item in a menu that stays open), so what is picked there in the end is the
 * window that was shown, or nothing. Nothing is tagged at the pick: a window that has taken the
 * handle since would get the tag and pass for the one that was shown.
 *
 * For one thread. The tags come off when this goes, except from a window that is still picked.
 */
class ListedWindows
{
public:
    struct Seen
    {
        juce::int64 mark = 0;        // 0 for a window that cannot be tagged
        juce::uint32 ownerPid = 0;   // 0 when there is no such window any more
        juce::String title;
    };

    /** What the window is, read after it was tagged and so certainly all of one window. */
    Seen see(juce::uint64 windowHandle);

    /** It is the window that was seen with this mark and it is still open, showing or not. One that
        could not be tagged is only known to have the handle and the owner it had. */
    bool isOpen(juce::uint64 windowHandle, juce::uint32 ownerPid, juce::int64 mark) const;

    /** The window that was seen with this mark, to be recorded, or nothing if it has closed. */
    std::optional<ChosenWindow> choose(juce::uint64 windowHandle, juce::uint32 ownerPid, juce::int64 mark) const;

    /** Lets go of the windows that have closed. */
    void forgetClosed();

private:
    std::map<juce::uint64, std::shared_ptr<const WindowTag>> tags;
};

/** judgePickedWindow() of the window as it is now. */
PickedWindow checkPickedWindow(const ChosenWindow& window);

/** It can be described and filmed: it is certainly the window that was picked, and it is showing. */
bool canBeShown(const ChosenWindow& window);

/** What a window is showing, for one piece of a recording. */
struct PinnedReading
{
    juce::String url;
    juce::Image image;
};

/**
 * The address and picture of a window, if `stillShowing(title)` agrees both before and after
 * they were read, and nothing otherwise: a title that moved on in between means there is no
 * telling which of the two the reading is of.
 *
 * The address comes from UI Automation, and Chrome turns on renderer accessibility when a client of
 * that appears. The browser pays for it, so this is asked when a take starts and not polled.
 *
 * May take a while, since it waits on the other application, and there is no limit to that: a
 * window can answer that it is there and then hang. Call it on a thread that has COM and that
 * nobody waits for. A window that is not responding is skipped.
 */
PinnedReading readPinned(const PinnedWindow& window, const std::function<bool(const juce::String&)>& stillShowing);

/** Keeps this code loaded until the process ends, for a thread that has to be left behind in it. */
void keepThisModuleLoaded();

} // namespace quarry::sampler

#endif // JUCE_WINDOWS
