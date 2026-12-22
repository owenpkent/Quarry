#pragma once

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>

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
    gone        // destroyed, or the handle now belongs to another process: the pick is over
};

inline PickedWindow judgePickedWindow(const WindowState& state, juce::uint32 pickedOwner)
{
    if (! isSamePickedWindow(state.exists, state.ownerPid, pickedOwner))
        return PickedWindow::gone;

    return state.visible && ! state.cloaked ? PickedWindow::usable : PickedWindow::notShowing;
}

/** Whether a take describes a window at all. A choice with no window handle is a session: its
    audio only, with no title, address or picture, because anything found for it would be a guess
    about a window nobody chose. */
inline bool describesWindow(juce::uint64 windowHandle)
{
    return windowHandle != 0;
}

} // namespace quarry::sampler

#if JUCE_WINDOWS

namespace quarry::sampler
{

struct SourceIdentity
{
    /** The frontmost visible top-level window belonging to the process, or to whichever
        ancestor of it has one. Empty if nothing owns a window. */
    juce::String windowTitle;

    /** True when that process owned more than one window it could have been, so the title is
        one of several. A browser with two windows open is one process, and nothing about the
        pid says which of them made the sound. */
    bool windowTitleIsAmbiguous = false;

    /** The address bar, for a browser that will say. Empty for everything else. */
    juce::String url;
};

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
 * The same walk up the process tree that identifySource does, but returning all of what it
 * finds rather than one of it. Two browser windows are two entries here and one process
 * underneath, which is the whole reason this exists: the pid cannot say which of them is
 * making the sound, so the choice belongs to the person who can see them.
 *
 * Empty when nothing in that line owns a window. A cloaked window is not listed, as in
 * desktopWindows(): it is not on any screen.
 */
std::vector<SourceWindow> windowsOfSource(juce::uint32 processId);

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
 * Quarry's own windows are skipped too.
 */
std::vector<DesktopWindow> desktopWindows();

/**
 * The full path of a process's executable, or empty.
 *
 * The audio-session enumeration reports this for anything holding a session. A window picked
 * out of desktopWindows() may not be, and the capture sidecar still wants the path, so this
 * asks the process directly.
 */
juce::String executablePathOf(juce::uint32 processId);

/**
 * Title and, where there is one, the URL.
 *
 * The pid that owns a render session is not always the pid with the window: a browser
 * renders audio from a child that has none, so this walks up the process tree until a
 * window turns up, which is exactly the case the sampler exists to serve.
 *
 * `windowHandle` names which of the application's windows the take is of, as chosen from
 * windowsOfSource(). A chosen window is never replaced by a guess: it is used only while it is
 * still a window owned by `ownerPid` (the process that owned it when it was picked), visible and
 * not cloaked, and otherwise the identity comes back empty. Pass 0 to let this pick, which is only
 * ever a guess when the application is showing more than one; `windowTitleIsAmbiguous` says when
 * it was. `ownerPid` is ignored for 0. Whoever has an explicit choice that names no window (a
 * session pick) must not call this at all: SampleRecorder::start does not, so that take carries no
 * title, address or picture. Only a caller that never had a choice to respect (a guess of what
 * is playing) passes 0.
 *
 * Reading the URL uses UI Automation, and Chrome turns on renderer accessibility when a UIA
 * client appears. That is a real cost paid by the browser, not by us, and it is the reason
 * this is a deliberate call at the start of a take rather than something polled.
 */
SourceIdentity identifySource(juce::uint32 processId, juce::uint64 windowHandle = 0,
                              juce::uint32 ownerPid = 0);

WindowState windowState(juce::uint64 windowHandle);

/** judgePickedWindow() of the window as it is now. */
PickedWindow checkPickedWindow(juce::uint64 windowHandle, juce::uint32 ownerPid);

/** The window exists and is owned by `ownerPid`, shown or not. Enough to say a click names a real
    window; not enough to capture it. */
bool isWindowOwnedBy(juce::uint64 windowHandle, juce::uint32 ownerPid);

/** The one check for capturing a picked window: a window, owned by `ownerPid`, visible and not
    DWM-cloaked. Record, the recorder and the picture all use it. */
bool isPickableWindow(juce::uint64 windowHandle, juce::uint32 ownerPid);

/**
 * A picture of the source's window, downscaled, or a null image. Same rule for a chosen window as
 * identifySource: only that window, only while it is owned by `ownerPid` and showing, else a null
 * image. With 0 it is a guess; a session pick must not ask.
 *
 * Taken when recording starts and written when it stops, because by then the window may
 * show something else entirely and the sample is a record of what was playing, not of what
 * happened to be on screen afterwards.
 */
juce::Image captureWindowImage(juce::uint32 processId, juce::uint64 windowHandle = 0,
                               juce::uint32 ownerPid = 0);

} // namespace quarry::sampler

#endif // JUCE_WINDOWS
