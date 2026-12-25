//
// The Sample page: pick an application, record it, keep it.
//

#ifndef SamplePageView_h
#define SamplePageView_h

#include <JuceHeader.h>

#include "PluginProcessor.h"
#include "TranscriptionManager.h"
#include "Sampler/SampleLibrary.h"
#include "SampleLibraryView.h"
#include "UIDefines.h"
#include "QuarryLookAndFeel.h"
#include "SourceOrder.h"
#include "PickChooser.h"
#include "StatusTip.h"

#if JUCE_WINDOWS

#include "Sampler/SourceIdentity.h"

#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace quarry::sampler
{
class SampleRecorder;
class ScreenRecorder;
}


/**
 * Quarry's second page.
 *
 * The Transcribe page turns audio into MIDI. This one captures audio in the first place,
 * from a single application rather than from the whole machine, and keeps it with an honest
 * record of where it came from.
 *
 * Deliberately holds no Windows types. The recorder underneath reaches WASAPI, and
 * windows.h defines a Rectangle() that makes juce::Rectangle ambiguous in everything parsed
 * after it, so the recorder is held behind a pointer and its header is included only by
 * this view's .cpp. SourceRow exists for the same reason: it is what the kit's AudioSession
 * looks like once the COM has been left behind.
 */
class SamplePageView
    : public Component
    , public Timer
    , public ListBoxModel
    , public DragAndDropContainer
{
public:
    explicit SamplePageView(QuarryAudioProcessor& inProcessor);

    ~SamplePageView() override;

    void resized() override;

    void paint(Graphics& g) override;

    void timerCallback() override;

    void mouseDown(const MouseEvent& event) override;

    //==========================================================================
    int getNumRows() override;

    void paintListBoxItem(int row, Graphics& g, int width, int height, bool isSelected) override;

    void listBoxItemClicked(int row, const MouseEvent& event) override;

    /** A take dragged out of the library and past the edge of the window becomes a file drag, so
        it can be dropped on a track in a DAW. See Sampler/TakeDrag.h. */
    bool shouldDropFilesWhenDraggedExternally(const DragAndDropTarget::SourceDetails& details,
                                              StringArray& files,
                                              bool& canMoveFiles) override;

    /** Called once a capture has been loaded into the transcriber, so the window can follow it
        there. This page knows nothing about where the other page lives; the view that owns
        both of them decides what following means. */
    std::function<void()> onTranscribeRequested;

    /** Puts a link in the box and focuses it, without starting anything. */
    void prefillLink(const String& inUrl);

    /** The same as a click on RECORD: starts a take, or stops the one running, and does nothing
        while the button is disabled. For the space bar, which the view that owns this page hears. */
    void triggerRecord() { mRecordButton->triggerClick(); }

    /** Called with a cleaned URL when the "paste a link" field submits one. The page does not
        know how a download starts; the view that owns the processor and both pages does, and
        it is the same entry point the activity drawer, Ctrl+V and a link drop use. Returns the
        id of the request it queued (0 if it queued nothing), which is how this page tells its
        own completion from the other surfaces'. */
    std::function<std::uint32_t(const String&, bool)> onDownloadRequested;

    /** Called when the page starts or stops wanting a narrow window, so whoever owns the
        window can resize it. */
    std::function<void()> onPreferredWidthChanged;

    /** True when only the source rail is showing, so the window has no use for the rest of
        its width. */
    bool wantsNarrowWindow() const { return ! mShowCaptures; }

    /** How wide and how tall the page needs to be in that state. */
    int narrowContentWidth() const;
    int narrowContentHeight() const;

    /** True while a process or Everything capture is running. Destroying the page ends the
        take there and keeps it, so anything that quits the app asks this first. */
    bool isCapturing() const;

private:
    /** One thing you can record: an application, or one window of an application showing
        several. Two browser windows are two rows and one process. What a row is, and what keeps
        it in place from one refresh to the next, is described in SourceOrder.h. */
    struct SourceRow
    {
        /** The process Record captures: the audio session's pid, or for a window with no session
            its owner. */
        uint32 processId = 0;

        /** Describes `processId`. */
        String name;

        /** The session's volume (the lowest, if one process reports the window twice), which is
            what is baked into the take. */
        float volume = 1.0f;

        /** The loudest of the row's sessions. */
        float peak = 0.0f;
        bool isPlaying = false;

        /** True when the application holds an audio session, so there is a level to meter and
            a volume to warn about. False for a window that is merely open, which is most of
            them and is a perfectly good thing to arm the recorder on. */
        bool hasAudioSession = false;

        /** Where the row's meter actually sits, as opposed to `peak`, which is where it is
            heading. Carried across refreshes so the level glides between enumerations rather
            than stepping four times a second. */
        float shownPeak = 0.0f;

        /** Which window this row stands for, or 0 when the application showed none. */
        uint64 windowHandle = 0;
        String windowTitle;

        /** The window's place on the desktop, front to back (0 is the frontmost). Larger for a
            row with no window. Only for following the sound; the list's order is its own. */
        int stacking = std::numeric_limits<int>::max();

        /** What tells the window from a later one with its handle (SourceOrder::Key::mark). */
        int64 windowMark = 0;

        /** True when the application had more than one window, so the title is what tells
            this row apart from its siblings and the name no longer does. */
        bool oneOfSeveral = false;

        /** True when another row records a different process into this same window, so the
            title is not enough and the process has to be named too (SourceOrder::sharesWindow). */
        bool sharesWindow = false;

        /** True when another row of a different process would read the same, so the process id has
            to be said (SourceOrder::needsProcessId). */
        bool saysProcessId = false;

        /** The process that owns the window, and its name; for a session with no window, the
            session's own. Rows are grouped, ranked and banded by this. Together with the window and
            `processId` it is the row's identity (SourceOrder::Key). */
        uint32 ownerPid = 0;
        String ownerName;

        /** A stand-in for a row that closed while the pointer was on the list. It keeps the
            slot, so the rows below it do not move, and it is drawn dimmed and cannot be picked.
            It has no level and no session. */
        bool gone = false;
    };

    void _refreshSources();

    /** Works out which rows of mSources are showing. Split from the enumeration so typing in the
        box costs a string compare rather than a round of COM.

        Not held, that is the rows the filter box matches. Held, which is the pointer on the
        list, it is the rows it showed before, in their places, with the filter ignored: a row
        that closed stays as a dimmed placeholder, and a row with no place waits for the pointer
        to leave. See SourceOrder::shown. */
    void _applySourceFilter(bool hold);

    /** `stoppedBecause` is why a recording ends by itself, and empty when somebody pressed Stop. */
    void _toggleRecording(const String& stoppedBecause = {});

    void _fixSelectedVolume();

    void _chooseFolder();

    /** The row currently selected, or nothing if the window it named has gone. Never a
        placeholder, and never another window of the same application. */
    const SourceRow* _selectedSource() const;

    /** What tells the row from another in writing. */
    static SourceOrder::Name _nameOf(const SourceRow& inRow);

    static SourceOrder::Key _keyOf(const SourceRow& inRow);

    /** What a row is called wherever it is named on its own: the row, the status line, the
        panel. The window title for one of several windows; the process before it as well when
        another process records into the same window; otherwise the application. */
    static String _titleOf(const SourceRow& inRow);

    /** This row is the chosen one: the same key, which is the same window under the same owner
        recorded from the same process. */
    bool _isSelected(const SourceRow& inRow) const;

    /** What clicking this row, or its item in the dropdown, picks. */
    static SourceOrder::SourcePick _pickOf(const SourceRow& inRow);

    /** Makes this the choice, takes hold of its window (mChosen) and takes down the notice that the
        last one closed. False, with the choice left as it was, if its window has closed. One made
        by hand ends following the sound. */
    enum class PickedBy { hand, sound };
    bool _pick(const SourceOrder::SourcePick& inPick, PickedBy inBy = PickedBy::hand);

    /** Lets go of the choice and of its window. */
    void _unpick();

    /** " Sound only: why." for a chosen window that could not be tagged, else empty. */
    String _soundOnlyNote() const;

    /** Clears a status line about the pick that is no longer so. Any other message is left alone. */
    void _clearNotice(const String& inNotice);

    /** A window or session was picked and no row has it any more. */
    bool _selectionLost() const;

    /** Where the pick stands against the rows, which is also what is said of it. */
    SourceOrder::PickState _pickState() const;

    /** Clears what was said of a lost pick, once it is no longer so. */
    void _clearLostNotice();

    /** Drops a window pick whose window has closed, whoever has its handle now (asked of
        Windows), and says so once. A window that still exists but has no row (hidden, minimised
        to the tray, another virtual desktop) keeps its pick. */
    void _dropPickIfWindowGone();

    void _syncChooserSelection();

    /** The row at a list position, counting from zero past the "everything" row. */
    const SourceRow& _shownSource(int inListRow) const;

    /** Which alternating band a source row belongs to.

        One band is one application, not one row, so every window of an application shares a
        tint and the next application flips. Row zero ("everything") is its own band. */
    int _sourceBandIndex(int inRow) const;

    /** Whether a source row opens or closes its application's band, which is what decides
        where the gap between one application and the next is drawn. */
    quarry::lnf::BandEdges _sourceBandEdges(int inRow) const;

    void _updateEnablements();

    /** The block under the source list: what is about to be recorded, or the clock while it
        is being recorded. The rail used to hold six hundred pixels of nothing here. */
    void _paintSelection(Graphics& g);

    File _libraryRoot() const;

    QuarryAudioProcessor& mProcessor;

    std::unique_ptr<quarry::sampler::SampleRecorder> mRecorder;

    /** True when this is a plugin in someone else's process rather than the standalone. */
    bool _inHost() const;

    /** What the first row is called: it records a different thing in a host, and says so. */
    String _everythingLabel() const;

    /** The host's name, for that label. Only meaningful when _inHost(). */
    String mHostName;

    /** The picture that goes with a take, when "with picture" is on. Created with the page and
        idle until a take asks for it; it is also the audio recorder's tap while one runs. */
    std::unique_ptr<quarry::sampler::ScreenRecorder> mScreen;

    /** True while the current take has a picture running, and the temp file it writes to. */
    bool mTakeHasPicture = false;
    File mPictureTempFile;

    /** What to add to the status line of a take that has no picture, or no longer: that it stopped
        midway, or that the window could not be held on to. Empty otherwise. */
    String mPictureStoppedNote;

    /** True while the current take is divided at each change of title. */
    bool mSplitting = false;

    /** Why the current take is not divided although the switch is on. Shown all through it. */
    String mOneTakeNote;

    /** _finishTake() for a take that is divided: files every piece. */
    String _finishPieces(bool& outWritten, const String& stoppedBecause);

    /** Ends a take's picture without keeping it. Safe when there is none. */
    void _discardPicture();

    /** Ends the running take and keeps it, picture included: the picture is finished first,
        then the recorder files both. Returns the line for the status text, and whether the
        take was written. The record button and the page's destructor both end a take here. */
    String _finishTake(bool& outWritten, const String& stoppedBecause = {});

    /** Rebuilds the dropdown from mSources. Only when the list changes shape: doing it every
        refresh would shut a menu under the pointer four times a second. */
    void _rebuildChooser();

    /** A dropdown menu's result, already resolved from the items it was built with. */
    void _chooserChoice(const SourceOrder::MenuChoice& inChoice);

    /** A pick of a row still names something that can be picked: a window that exists under its
        owner (asked of Windows, not of the list), or a session some row still has. */
    bool _pickIsLive(const SourceOrder::SourcePick& inPick) const;

    std::unique_ptr<ListBox> mSourceList;

    /** Everything open is a long list, and the one you want has a name you can type. Matches
        on the application and on the window title, because either is what you remember. */
    std::unique_ptr<TextEditor> mSourceFilter;

    /** The same choice as the list, for the narrow window, where a list of one visible row
        and a great deal of nothing was most of what the window was. */
    std::unique_ptr<PickChooser> mSourceChooser;

    /** The list changed while the menu was open, so its items were left alone. Rebuilt when the
        menu's result has been consumed, or at the first refresh after. */
    bool mChooserStale = false;
    std::unique_ptr<TextButton> mRecordButton;
    std::unique_ptr<TextButton> mFixVolumeButton;

    /** "Record the picture": a switch that also films the window to an mp4 beside the wav.
        Persisted. */
    std::unique_ptr<ToggleButton> mPictureButton;

    /** Whether a take of one window is divided where that window's title changes. Persisted. */
    std::unique_ptr<ToggleButton> mSplitButton;
    std::unique_ptr<TextButton> mFolderButton;

    /** The whole of the browser: navigation, search, the list and the picked take. It is given the
        scan and says what was asked for; see SampleLibraryView.h. */
    std::unique_ptr<SampleLibraryView> mLibraryView;

    /** "paste a link to download". Also the download's status line, because the activity
        drawer cannot open on this page: busy it is read-only and shows the stage, failed it
        shows the error until it is clicked again. */
    std::unique_ptr<TextEditor> mLinkBox;

    /** Submits the link box through the same path as Enter. Reads CANCEL while this page's own
        request is running, and is enabled then only if that request is the one in the client. */
    std::unique_ptr<TextButton> mDownloadButton;

    /** idle: waiting for a link. busy: a download is running. failed: the error, in red.
        notice: a plain message (where the files went). Both of the last two clear when the
        field is clicked; a partial-playlist warning is also held in mDownloadNote. */
    enum class LinkState { idle, busy, failed, notice };

    /** The second row: where downloads go, in what form, and whether to take a whole playlist. */
    std::unique_ptr<Label> mDownloadPathLabel;
    std::unique_ptr<TextButton> mDownloadChangeButton;
    std::unique_ptr<TextButton> mMediaButtons[3];
    std::unique_ptr<ToggleButton> mPlaylistToggle;

    /** The request this page submitted and is waiting on; 0 when it is not waiting. */
    std::uint32_t mLinkRequestId = 0;

    /** The last download publication this page has looked at, whoever requested it. */
    std::uint32_t mSeenDownloadSeq = 0;

    /** A partial-download warning ("Downloaded 1 file(s), 1 failed.") that survives the automatic
        selection of the new capture. It clears when the next download starts, the link box is
        clicked or a row is picked. */
    quarry::DownloadNote mDownloadNote;

    /** A file to select once the next library scan has found it, whether it is tagged NEW, and
        whether selecting it should also say its title on the status line. A take that was just
        recorded keeps the line that says where it was saved. */
    File mPendingSelect;
    bool mPendingIsNew = false;
    bool mPendingSayTitle = true;

    /** The audio file the last finished take was written to. Set by _finishTake. */
    File mLastWrittenFile;

    /** True while the page itself is changing the view's entries or selection, so the view's
        selection callback does not write over a status line the page has just set. */
    bool mQuietSelection = false;

    /** How many takes the last scan found, for the header. */
    int mCapturedCount = 0;
    std::atomic<bool> mRescanAgain { false };

    void _chooseDownloadFolder();
    void _refreshDownloadPath();
    void _setMedia(const String& inMedia);
    void _finishLink(const TranscriptionManager::DownloadResult& inResult);

    /** Selects a capture in the library. False if it does not hold it (yet). */
    bool _selectFile(const File& inAudio, bool inIsNew, bool inSayTitle);

    LinkState mLinkState = LinkState::idle;

    void _submitLink(const String& inText);
    void _setLinkState(LinkState inState, const String& inText);
    void _pollLink();
    void _rescanForOtherDownloads();

    std::unique_ptr<FileChooser> mFileChooser;

    void _rescanLibrary();

    /** Shows or hides the captures half of the page, and remembers which. */
    void _setCapturesVisible(bool shouldShow);

    void _openSelectedInTranscribe();
    void _revealSelected();
    void _deleteSelected();
    void _saveTag(const quarry::sampler::LibraryEntry& inBefore, const String& inName, bool inOn);
    const quarry::sampler::LibraryEntry* _selectedEntry() const;

    std::unique_ptr<TextButton> mCapturesButton;

    bool mShowCaptures = true;

    // The scan is disk work, so it happens off the message thread and the result is handed
    // back through this. A page that stalls on a cold cache would be a page nobody opens.
    std::unique_ptr<ThreadPool> mScanPool;
    std::atomic<bool> mScanRunning { false };

    /** Every window and session the last enumeration found, before the filter box, in rank
        order, followed by a placeholder for each slot whose row closed while the pointer was on
        the list. The rows live here and nowhere else, so the meter ballistics have one place to
        write to. Anything that wants real sources skips `gone` rows. */
    std::vector<SourceRow> mSources;

    /** Indices into mSources, in list order: what the filter box left showing. Indices rather
        than copies, because the level on a copy would stop moving the moment it was taken. */
    std::vector<size_t> mShownSources;

    /** The same rows named by what they are rather than by where they sit (SourceOrder::key), so
        a refresh can tell a list that changed from one that only moved. An index cannot: it
        outlives the vector it points into. While the pointer is on the list this is the list of
        slots, and it does not change. */
    std::vector<SourceOrder::Key> mShownIdentities;

    /** A copy of the row at each slot of mShownSources, parallel to mShownIdentities, as of the
        last refresh: what a slot is drawn as if its row closes while the pointer is on the list.
        One per slot, replaced each refresh, so it cannot grow. */
    std::vector<SourceRow> mShownRows;

    /** What the person picked: one value (a row's key, everything, or nothing), made only by a
        click, matched against the live rows every time it is read. The owner is in the key: a
        window handle can be reused by another application, so the handle alone does not name the
        window that was picked. See SourceOrder::SourcePick. */
    SourceOrder::SourcePick mPick;

    /** The window of mPick, with the tag it got when it was listed. Everything that describes or
        films a window is given this and nothing else. Changed only together with mPick. */
    quarry::sampler::ChosenWindow mChosen;

    /** Every window the list has shown and that is still open, each with its tag. */
    quarry::sampler::ListedWindows mListedWindows;

    /** Nobody has picked anything since this page was made, so the pick is Quarry's and moves with the sound.
        Over for good at the first pick by hand: when that window closes, Record asks for another and
        does not go on with something else. See SourceOrder::followSound. */
    bool mFollowingSound = true;

    /** What the status line last said about a pick of Quarry's own. */
    String mFollowedNotice;

    /** Each application's sound history, by owner pid, carried across refreshes and dropped when
        the owner has no row left. The list ranks by it (SourceOrder.h), so a helper row that
        disappears for a refresh does not make its application silent. */
    std::map<uint32, SourceOrder::Hearing> mApplicationHearing;

    // Laid out in resized() and drawn in paint(), so the two cannot drift apart.
    Rectangle<int> mHeaderBounds;
    Rectangle<int> mLibraryHeaderBounds;
    Rectangle<int> mSelectionBounds;
    Rectangle<int> mStatusBounds;
    Rectangle<int> mMeterBounds;

    String mStatusText;

    /** Over the status line: all of it, and mStatusDetails while it still says what they are about. */
    StatusTip mStatusTip;
    String mStatusDetails;
    String mStatusDetailsFor;

    /** While recording the status line is rewritten every tick; until this time it is left
        alone, so a failure reported during a take can be read. */
    Time mStatusHeldUntil;

    /** The message a failed tag save put on the status line, so a save that then succeeds can
        take it back: "click the tag again", left up after the click worked, invites undoing it. */
    String mTagFailureText;

    /** What the meter is showing, per side. Not the raw peak: it decays towards it. */
    float mRecordLevel[2] { 0.0f, 0.0f };

    int mTicksSinceSources = 0;

    /** When the last tick ran, so the meter moves by elapsed time rather than by tick count.
        Zero until the first one. */
    double mLastTickMs = 0.0;

    // The tick the meter and the clock move on. Sixty times a second: the ballistics below
    // are smooth at any rate, but the screen can only show as many positions as it is given,
    // and at thirty the fall is a visible staircase.
    static constexpr int tickIntervalMs = 16;

    // How often the session list is re-enumerated, counted in ticks. Every refresh is a round
    // of COM, which is a good deal slower than a meter wants to be; the two used to share one
    // timer and the meter is what paid for it. Sixteen ticks lands on the 250 ms this was. If
    // the enumeration ever shows up in a profile, the fix is a cached enumerator in the kit.
    static constexpr int ticksPerSourceRefresh = 16;

    // How long an application counts as audible once it goes quiet, for the list order. Long
    // enough that the gaps in music do not move its rows; short enough that something that has
    // stopped gives up the top of the list soon after.
    static constexpr uint32 audibleHoldMs = 3000;

    /** One refresh of following the sound: picks what is playing, until somebody picks by hand. */
    void _followSound(uint32 inNowMs);

    // Meter ballistics, as time constants rather than per-tick factors, so a late frame moves
    // the bar exactly as far as the two early frames it replaced. Rise almost at once, because
    // a meter that lags what it is metering is worse than none; fall away slowly, because a
    // transient that has vanished before the eye arrives was never shown at all.
    static constexpr float meterAttackSeconds = 0.010f;
    static constexpr float meterReleaseSeconds = 0.320f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SamplePageView)
};

#endif // JUCE_WINDOWS

#endif // SamplePageView_h
