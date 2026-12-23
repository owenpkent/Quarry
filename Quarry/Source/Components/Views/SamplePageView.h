//
// The Sample page: pick an application, record it, keep it.
//

#ifndef SamplePageView_h
#define SamplePageView_h

#include <JuceHeader.h>

#include "PluginProcessor.h"
#include "TranscriptionManager.h"
#include "Sampler/SampleLibrary.h"
#include "UIDefines.h"
#include "QuarryLookAndFeel.h"
#include "SourceOrder.h"

#if JUCE_WINDOWS

#include <functional>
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
 * The source dropdown, with a popup of its own.
 *
 * JUCE's ComboBox closes its menu, then calls setSelectedId with an asynchronous notification, and
 * onChange runs later; a refresh that lands in between can rebuild the items or put the old
 * selection back, and the click is lost. So the menu is shown here, over a copy of the items and
 * of what each one stands for, and its result is resolved from that copy and handed over directly:
 * the combo's selected id and onChange are not part of choosing. The copy lives in the callback
 * until the result is consumed, so nothing that happens to the live list in between can change
 * what was clicked.
 */
class PickChooser : public ComboBox
{
public:
    explicit PickChooser(const String& inName) : ComboBox(inName) {}

    /** What each item stands for, id N at index N - 1. Set when the items are rebuilt, which is
        never while a menu is open. */
    std::vector<SourceOrder::SourcePick> picks;

    /** The live check for a row pick, asked when the result arrives. */
    std::function<bool(const SourceOrder::SourcePick&)> stillThere;

    /** The menu's result, resolved. Called once per menu, however it ended. */
    std::function<void(const SourceOrder::MenuChoice&)> onChoice;

    /** The menu is on screen, or on its way, or has closed and its result is not yet consumed. The
        items must not change in that time. */
    bool isMenuOpen() const noexcept { return mMenuOpen || isPopupActive(); }

    void showPopup() override
    {
        if (! isEnabled() || mMenuOpen)
        {
            // ComboBox marked itself active before calling this. With no menu of ours to clear
            // that later, a refusal here has to, or the box would never open again.
            if (! mMenuOpen)
                hidePopup();

            return;
        }

        mMenuOpen = true;

        // What JUCE's own showPopup does: the items, the current one ticked, the look and feel's
        // options (target, width, item height, one column), and a placeholder with no items.
        auto menu = *getRootMenu();

        if (menu.getNumItems() > 0)
        {
            const auto selectedId = getSelectedId();

            for (PopupMenu::MenuItemIterator iterator(menu, true); iterator.next();)
            {
                auto& item = iterator.getItem();

                if (item.itemID != 0)
                    item.isTicked = item.itemID == selectedId;
            }
        }
        else
        {
            menu.addItem(1, getTextWhenNoChoicesAvailable(), false, false);
        }

        auto& lf = getLookAndFeel();

        // The look and feel sizes the items from the combo's label, which is private to ComboBox.
        // A label positioned by the same look and feel has the same bounds.
        Label label;
        label.setBounds(0, 0, getWidth(), getHeight());
        lf.positionComboBoxText(*this, label);

        menu.setLookAndFeel(&lf);
        menu.showMenuAsync(lf.getOptionsForComboBoxPopupMenu(*this, label),
                           [safe = SafePointer<PickChooser>(this), snapshot = picks](int inResult) {
                               if (safe != nullptr)
                                   safe->_menuFinished(snapshot, inResult);
                           });
    }

private:
    void _menuFinished(const std::vector<SourceOrder::SourcePick>& inSnapshot, int inResult)
    {
        // Reopened for items again only now, with the result in hand.
        mMenuOpen = false;

        if (isPopupActive())
            hidePopup();

        if (auto* handler = getAccessibilityHandler())
            handler->grabFocus();

        const auto choice = SourceOrder::resolveMenuChoice(inSnapshot, inResult, stillThere);

        if (onChoice)
            onChoice(choice);
    }

    bool mMenuOpen = false;
};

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
    /** The library list is a second ListBox on the same page, and ListBoxModel cannot be
        implemented twice by one class. This is the second one. */
    struct LibraryModel : public ListBoxModel
    {
        explicit LibraryModel(SamplePageView& inOwner) : owner(inOwner) {}

        int getNumRows() override;
        void paintListBoxItem(int row, Graphics& g, int width, int height, bool isSelected) override;
        void listBoxItemClicked(int row, const MouseEvent& event) override;
        var getDragSourceDescription(const SparseSet<int>& rowsToDescribe) override;
        String getTooltipForRow(int row) override;

        SamplePageView& owner;
    };

    friend struct LibraryModel;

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

        /** True when the application had more than one window, so the title is what tells
            this row apart from its siblings and the name no longer does. */
        bool oneOfSeveral = false;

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

    void _toggleRecording();

    void _fixSelectedVolume();

    void _chooseFolder();

    /** The row currently selected, or nothing if the window it named has gone. Never a
        placeholder, and never another window of the same application. */
    const SourceRow* _selectedSource() const;

    static SourceOrder::Key _keyOf(const SourceRow& inRow);

    /** This row is the chosen one: the same key, which is the same window under the same owner
        recorded from the same process. */
    bool _isSelected(const SourceRow& inRow) const;

    /** Makes this row the choice, and takes down the notice that the last pick closed. */
    void _pick(const SourceRow& inRow);

    /** Clears "The window you picked closed" if it is still what the status says. */
    void _clearClosedNotice();

    /** A window or session was picked and no row has it any more. */
    bool _selectionLost() const;

    /** What to say when the pick has no row: depends on whether it is a window or a session. */
    String _lostPickText() const;

    /** Drops a window pick whose window was destroyed or taken over by another process (asked of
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

    /** The column headings over the library, so its numbers say what they are. */
    void _paintLibraryColumns(Graphics& g);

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

    /** What to add to the status line once the picture has stopped mid-take. Empty until then. */
    String mPictureStoppedNote;

    /** Ends a take's picture without keeping it. Safe when there is none. */
    void _discardPicture();

    /** Ends the running take and keeps it, picture included: the picture is finished first,
        then the recorder files both. Returns the line for the status text, and whether the
        take was written. The record button and the page's destructor both end a take here. */
    String _finishTake(bool& outWritten);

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
    std::unique_ptr<TextButton> mFolderButton;

    std::unique_ptr<LibraryModel> mLibraryModel;
    std::unique_ptr<ListBox> mLibraryList;
    std::unique_ptr<TextEditor> mSearchBox;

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

    /** A file to select once the next library scan has found it. */
    File mPendingSelect;
    std::atomic<bool> mRescanAgain { false };

    void _chooseDownloadFolder();
    void _refreshDownloadPath();
    void _setMedia(const String& inMedia);
    void _finishLink(const TranscriptionManager::DownloadResult& inResult);

    /** Browses to a capture and selects it. False if the library does not hold it (yet). */
    bool _selectFile(const File& inAudio);

    LinkState mLinkState = LinkState::idle;

    void _submitLink(const String& inText);
    void _setLinkState(LinkState inState, const String& inText);
    void _pollLink();
    void _rescanForOtherDownloads();
    std::unique_ptr<TextButton> mTranscribeButton;
    std::unique_ptr<TextButton> mRevealButton;
    std::unique_ptr<TextButton> mDeleteButton;

    std::unique_ptr<FileChooser> mFileChooser;

    void _rescanLibrary();

    /** Rebuilds what the captures panel is showing: the folders and takes inside the folder
        being browsed, or, when there is something in the search box, matches from everywhere. */
    void _rebuildBrowse();

    /** Descends into `folder`, or back up to its parent. Refuses anything outside the capture
        folder: what is out there is not this application's business. */
    void _enterFolder(const File& folder);

    /** Shows or hides the captures half of the page, and remembers which. */
    void _setCapturesVisible(bool shouldShow);

    /** 1 when there is a folder to go back up to, 0 otherwise. The row it accounts for is the
        ".." at the top of the list. */
    int _upRowCount() const;
    void _openSelectedInTranscribe();
    void _revealSelected();
    void _deleteSelected();
    const quarry::sampler::LibraryEntry* _selectedEntry() const;

    std::unique_ptr<TextButton> mCapturesButton;

    std::vector<quarry::sampler::LibraryEntry> mAllEntries;

    /** The takes on screen: those inside mBrowseFolder, or the search results. */
    std::vector<quarry::sampler::LibraryEntry> mShownEntries;
    int mSelectedEntryRow = -1;

    /** Which folder is being looked at, and the folders inside it that hold captures, with how
        many each holds. Derived from the scan rather than from another walk of the disk. */
    File mBrowseFolder;
    std::vector<File> mBrowseFolders;
    std::vector<int> mBrowseCounts;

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

    /** The pick is Quarry's, made because that application was playing, and moves with the sound
        until the person picks something themselves. See SourceOrder::followSound. */
    bool mPickIsAutomatic = false;

    /** Each application's sound history, by owner pid, carried across refreshes and dropped when
        the owner has no row left. The list ranks by it (SourceOrder.h), so a helper row that
        disappears for a refresh does not make its application silent. */
    std::map<uint32, SourceOrder::Hearing> mApplicationHearing;

    // Laid out in resized() and drawn in paint(), so the two cannot drift apart.
    Rectangle<int> mHeaderBounds;
    Rectangle<int> mLibraryHeaderBounds;
    Rectangle<int> mLibraryColumnsBounds;
    Rectangle<int> mSelectionBounds;
    Rectangle<int> mStatusBounds;
    Rectangle<int> mMeterBounds;

    String mStatusText;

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

    /** One refresh of following the sound: picks what is playing while the pick is Quarry's. */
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
