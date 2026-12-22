//
// The Sample page's library: every take in one list, a navigation panel on its left, the picked
// take on its right, and search and filters above. See docs/design/library-browser.md.
//

#ifndef SampleLibraryView_h
#define SampleLibraryView_h

#include <JuceHeader.h>

#include "Sampler/LibraryBrowse.h"
#include "Sampler/SampleLibrary.h"
#include "Sampler/TakeTags.h"

#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

/**
 * The library half of the Sample page.
 *
 * It is given the scanned takes and tells the page what was asked for (transcribe, reveal,
 * delete, tag); it never scans the disk for takes and never deletes or writes anything. Every decision that is
 * not drawing (what a navigation row holds, what a search matches, how the list is ordered)
 * lives in Sampler/LibraryBrowse.h, where it is tested; this class only draws it and wires it up.
 *
 * Holds no Windows type and includes no Windows header, for the same reason SamplePageView does
 * not: windows.h's Rectangle() makes juce::Rectangle ambiguous in everything parsed after it.
 */
class SampleLibraryView : public Component
{
public:
    explicit SampleLibraryView();

    /** Joins both thread pools before anything they might touch goes away. */
    ~SampleLibraryView() override;

    /** Message thread. Replaces the takes. Keeps the selection by audio file, the scroll position
        where it can, and all browsing state. */
    void setEntries(std::vector<quarry::sampler::LibraryEntry> entries);

    /** Selects the take with this audio file and makes it visible: clears the search box, turns
        the filters off, sort back to newest, and shows Today if the take was captured today,
        otherwise All takes. `isNew` tags it NEW for this session. Returns false (and changes
        nothing) if no such take is loaded. */
    bool selectFile(const File& audioFile, bool isNew);

    /** nullptr when nothing is selected. Valid until the next setEntries. */
    const quarry::sampler::LibraryEntry* selectedEntry() const;

    /** TRANSCRIBE is unavailable while a recording runs; the page tells the view. */
    void setTranscribeAllowed(bool allowed);

    /** True if `source` is the take list, i.e. a drag that started there carries a take. The
        page's shouldDropFilesWhenDraggedExternally asks. */
    bool isTakeDragSource(const Component* source) const;

    /** Message thread. Sets the tags the view shows for a take, without reporting it. The page
        calls it to put a take's tags back when it could not write them. Does nothing if no
        such take is loaded. */
    void setTags(const File& audioFile, const StringArray& tags);

    void resized() override;
    void paint(Graphics& g) override;

    std::function<void()> onSelectionChanged;
    std::function<void(const quarry::sampler::LibraryEntry&)> onTranscribe, onReveal, onDelete;

    /** A tag was ticked or unticked on the picked take: which tag, and whether it is now on. The
        view has already changed its own copy and the screen. The entry is the take as it was
        before the change (its `tags` are the old ones, which is what the page puts back if it
        cannot save). What is reported is the one change and not the new list, because the list
        the view holds can be older than the file. */
    std::function<void(const quarry::sampler::LibraryEntry&, const String&, bool)> onTagToggled;

private:
    using Entry = quarry::sampler::LibraryEntry;
    using Scope = quarry::sampler::browse::Scope;

    enum class Tab { date, name, from, tags };

    static constexpr int numTabs = 4;

    /** What a rebuild does with the list's scroll position: a new place to look starts at the
        top, a rescan keeps where the person was, and a take asked for by name is scrolled to. */
    enum class Scroll { top, keep, toSelection };

    /** Worked out once per setEntries, so painting never calls tidyWindowTitle. */
    struct TakeInfo
    {
        String title, site, dayKey, meta, length;
    };

    /** One line of the take list. `band` is which alternating day it belongs to, and the edges say
        where a day opens and closes; both are meaningful only while the list is in date order. */
    struct TakeRow
    {
        int entry = 0;
        int band = 0;
        bool bandFirst = true, bandLast = true;
        String gutter;
    };

    /** One line of the navigation panel. */
    struct NavRow
    {
        enum class Kind { fixed, year, month, day, group };

        Kind kind = Kind::fixed;
        Scope scope;
        String label;
        int count = 0;
        int indent = 0;
        bool foldable = false, open = false;

        /** A tag row leads with a dot in the tag's colour; the untagged row's is a ring. */
        bool tagDot = false, hollowDot = false;
        Colour dotColour;
    };

    /** One pill on the picked take: a real button, filled in the tag's colour when the take has
        the tag and outlined when it does not. The component is the full 34 px hit height; the
        pill drawn inside it is shorter, so the target stays large and the picture stays small. */
    struct TagPill : public Button
    {
        TagPill(const String& inName, Colour inColour);

        void paintButton(Graphics& g, bool inOver, bool inDown) override;

        String tagName;
        Colour colour;
        bool on = false;
    };

    struct PeakEntry
    {
        String key;
        std::vector<float> peaks;
    };

    struct ImageCache
    {
        std::map<String, Image> images;
        std::set<String> pending, failed;
        std::deque<String> order;
        size_t cap = 0;
        int maxWidth = 0, maxHeight = 0;
    };

    /** A list that moves about one row for one notch of the wheel. A ListBox steps by its whole
        row height, and juce multiplies that again, so a 44 px row list jumps three takes at a
        notch and the one being looked for goes past. A third of a row per step lands a notch on
        about one row. */
    struct StepList : public ListBox
    {
        using ListBox::ListBox;

        void resized() override
        {
            ListBox::resized();

            if (auto* viewport = getViewport())
                viewport->setSingleStepSizes(20, jmax(1, getRowHeight() / 3));
        }
    };

    struct NavModel : public ListBoxModel
    {
        explicit NavModel(SampleLibraryView& inOwner) : owner(inOwner) {}

        int getNumRows() override;
        void paintListBoxItem(int row, Graphics& g, int width, int height, bool isSelected) override;
        void listBoxItemClicked(int row, const MouseEvent& event) override;
        String getNameForRow(int row) override;
        String getTooltipForRow(int row) override;

        SampleLibraryView& owner;
    };

    struct TakeModel : public ListBoxModel
    {
        explicit TakeModel(SampleLibraryView& inOwner) : owner(inOwner) {}

        int getNumRows() override;
        void paintListBoxItem(int row, Graphics& g, int width, int height, bool isSelected) override;
        void listBoxItemClicked(int row, const MouseEvent& event) override;
        void selectedRowsChanged(int lastRowSelected) override;
        void listWasScrolled() override;
        var getDragSourceDescription(const SparseSet<int>& rowsToDescribe) override;
        String getNameForRow(int row) override;
        String getTooltipForRow(int row) override;

        SampleLibraryView& owner;
    };

    /** Sits over the take list when it has nothing to show, because a ListBox paints its own
        background over anything the page draws beneath it. Lets clicks through except to its own
        button. */
    struct EmptyState : public Component
    {
        explicit EmptyState(SampleLibraryView& inOwner);

        void paint(Graphics& g) override;
        void resized() override;

        SampleLibraryView& owner;
        TextButton clearButton { "CLEAR" };
    };

    friend struct NavModel;
    friend struct TakeModel;
    friend struct EmptyState;

    //==========================================================================
    // State changes. Each ends in a rebuild, and a rebuild never calls back into these.
    void _rebuildNav();
    void _rebuildList(Scroll inScroll);
    void _setScope(const Scope& inScope);
    void _revealInTree(const Scope& inScope);
    void _setTab(Tab inTab);
    void _clearSearchAndFilters();
    void _syncFilterControls();
    void _rememberSearch();
    void _selectionChanged();

    void _stepScope(int inDirection);
    void _showWordsMenu();
    void _showLengthMenu();
    void _showSortMenu();
    void _showTagFilterMenu();
    void _showTakeTagsMenu();

    /** Ticks or unticks a tag on the picked take: changes the view's copy now, then tells the page. */
    void _toggleTag(const String& inName);

    /** Replaces one take's tags in the view. The picked take is held in the list even if it no
        longer belongs there (see mPinnedFile). */
    void _applyTags(int inIndex, const StringArray& inTags);

    void _rebuildPills();
    /** Rebuilds the list once no mouse button is held, so a take whose hold was just let go
        leaves it. `inTriesLeft` bounds the wait for the button. */
    void _dropReleasedTakeSoon(int inTriesLeft);
    void _layoutPills();
    bool _canTag() const;

    //==========================================================================
    // Derived state and layout.
    bool _searching() const;
    int _topRow() const;
    bool _rowShowsDay(int inRow) const;
    int _navSelectedRow() const;
    int _sameTitleCount(int inEntry) const;
    void _emptyLines(String& outFirst, String& outSecond, bool& outCanClear) const;
    void _updateChrome();
    void _layoutHeading();
    void _updateButtons();

    //==========================================================================
    // Painting. Split out so no one function is the whole view.
    void _paintTakeRow(Graphics& g, int inRow, int inWidth, int inHeight, bool inSelected);
    void _paintNavRow(Graphics& g, int inRow, int inWidth, int inHeight);
    void _paintHeading(Graphics& g);
    void _paintDetail(Graphics& g);
    void _paintPicked(Graphics& g);
    void _paintWaveform(Graphics& g, juce::Rectangle<int> inBounds);

    //==========================================================================
    // Pictures and peaks, read off the message thread and published back through a SafePointer.
    Image _picture(ImageCache& ioCache, const File& inFile);
    void _imageArrived(bool inLarge, const String& inKey, const Image& inImage);
    void _requestPeaks();
    const std::vector<float>* _peaksFor(const String& inKey) const;
    void _peaksArrived(const String& inKey, std::vector<float> inPeaks, bool inComputed);

    //==========================================================================
    // The takes and what is derived from them. mInfos runs parallel to mEntries; mRows holds
    // indices into both, in list order.
    std::vector<Entry> mEntries;
    std::vector<TakeInfo> mInfos;
    std::vector<TakeRow> mRows;
    std::set<String> mNewFiles;

    /** Sampled once per rebuild and reused by painting, so a list does not change its mind about
        what "Today" is halfway through one repaint. */
    Time mNow;

    // What is being looked at.
    Scope mScope;
    quarry::sampler::browse::Filters mFilters;
    quarry::sampler::browse::Sort mSort = quarry::sampler::browse::Sort::newest;
    Tab mTab = Tab::date;
    bool mBanded = true;

    std::set<String> mOpenYears, mOpenMonths;
    std::vector<quarry::sampler::browse::YearNode> mTree;
    std::vector<NavRow> mNavRows;
    StringArray mRecentSearches;

    /** The selection is the file, not the row, so a rescan or a new filter does not lose it. */
    File mSelectedFile;

    /** The file the page was last told about, so a callback fires when the take really changed
        and not each time a rebuild reaches the same answer. */
    File mReportedFile;
    int mSelectedIndex = -1;

    /** The take whose tag change moved it out of the current scope or filter. It stays in the
        list, picked, until the selection or the query changes, so it does not vanish from under
        the pointer that just ticked it. */
    File mPinnedFile;

    bool mRebuilding = false;
    bool mTranscribeAllowed = true;

    // Laid out in resized() and drawn in paint(), so the two cannot drift apart.
    juce::Rectangle<int> mNavBounds, mCentreBounds, mListBounds, mHeadingRow, mHeadingTextBounds, mDetailBounds;
    juce::Rectangle<int> mDetailPicture, mDetailTitle, mDetailWhen, mDetailFrom, mDetailWave, mDetailTags;
    juce::Rectangle<int> mPickedBounds; // the narrow layout's line naming the picked take
    String mHeadingName, mHeadingCount;
    bool mWide = true;

    //==========================================================================
    NavModel mNavModel { *this };
    TakeModel mTakeModel { *this };

    TextEditor mSearch { "Search" };
    TextButton mWordsButton { "WORDS" };
    TextButton mTagsButton { "TAGS" };
    TextButton mVideoButton { "VIDEO" };
    TextButton mLengthButton { "LENGTH" };

    TextButton mTabButtons[numTabs];
    StepList mNavList { "Navigation", nullptr };

    TextButton mOlderButton { "<" };
    TextButton mNewerButton { ">" };
    TextButton mShowAllButton { "SHOW ALL" };
    TextButton mClearFiltersButton { "CLEAR FILTERS" };
    TextButton mSortButton { "SORT: NEWEST" };

    StepList mTakeList { "Takes", nullptr };
    EmptyState mEmptyState { *this };

    TextButton mAllOfThisButton { "ALL TAKES OF THIS" };
    TextButton mTranscribeButton { "TRANSCRIBE" };
    TextButton mRevealButton { "SHOW IN FOLDER" };
    TextButton mDeleteButton { "DELETE" };

    /** Only without the pane: the pills are the way to tag when it is there. */
    TextButton mTakeTagsButton { "TAGS" };

    /** The pills for the picked take, rebuilt when the take or its tags change. */
    std::vector<std::unique_ptr<TagPill>> mPills;

    ImageCache mThumbs, mLarge;
    std::deque<PeakEntry> mPeaks;

    /** The file whose waveform is being read now, so a rebuild does not ask for it again. */
    String mPeaksInFlight;

    /** Bumped for every peaks request. A job whose number is no longer current stops: the person
        has already moved on, and only the take they are looking at needs its waveform. Shared
        with the jobs, which read it on the pool's thread and so must not reach it through the view. */
    std::shared_ptr<std::atomic<int>> mPeaksGeneration { std::make_shared<std::atomic<int>>(0) };

    // Declared last so they are destroyed first, though the destructor joins them explicitly.
    ThreadPool mImagePool;
    ThreadPool mPeaksPool;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SampleLibraryView)
};

#endif // SampleLibraryView_h
