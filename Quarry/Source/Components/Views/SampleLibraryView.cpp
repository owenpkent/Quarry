//
// The Sample page's library. See SampleLibraryView.h and docs/design/library-browser.md.
//

#include "SampleLibraryView.h"

#include "QuarryLookAndFeel.h"
#include "UIDefines.h"
#include "Sampler/TakeDrag.h"

#include <okstudio/Obsidian.h>

#include <algorithm>

namespace browse = quarry::sampler::browse;

namespace
{
/** The page's rule: nothing a pointer has to hit is shorter than this. */
constexpr int hitHeight = 34;
constexpr int takeRowHeight = 44;
constexpr int navWidth = 190;
constexpr int detailWidth = 250;
constexpr int paneGap = 8;

/** Below this the detail pane goes away and its buttons move under the list. */
constexpr int wideThreshold = 700;

constexpr int gutterWidth = 76;
constexpr int thumbWidth = 50;
constexpr int thumbHeight = 28;
constexpr int lengthWidth = 56;

/** What the picked take's pane gives its title (two lines) and its waveform. */
constexpr int titleHeight = 38;
constexpr int waveHeight = 36;

constexpr int dotSize = 8;
constexpr int dotGap = 4;
constexpr int maxRowDots = 6;
constexpr int pillHeight = 26;
constexpr int pillGap = 6;

/** Where a fold arrow sits: the left 34 px of a year or month row, after its indent. */
constexpr int foldZoneWidth = 34;
constexpr int monthIndent = 14;
constexpr int dayIndent = 34;

constexpr int sortWidth = 128;
constexpr int showAllWidth = 90;
constexpr int clearFiltersWidth = 130;
constexpr int pickedLineHeight = 18;

constexpr int peakBuckets = 220;
constexpr int peakFramesPerBucket = 4096;
constexpr size_t peakCacheSize = 8;
constexpr int recentSearchLimit = 5;
constexpr int commonWordLimit = 12;

constexpr int thumbMaxWidth = 100;
constexpr int thumbMaxHeight = 56;
constexpr int largeMaxWidth = 460;
constexpr int largeMaxHeight = 192;
constexpr size_t thumbCacheSize = 400;
constexpr size_t largeCacheSize = 8;
constexpr juce::int64 maxPictureBytes = 64 * 1024 * 1024;

// Menu ids. Spaced so a recent search, a word and a fixed choice can never share one.
constexpr int menuNothing = 1;
constexpr int menuRecentBase = 100;
constexpr int menuWordBase = 200;

// Two lines of the detail pane hold ten pills at their narrowest; the menu in the narrow layout
// has more room, but not for a sidecar's worth of somebody else's tags.
constexpr int pillLimit = 12;
constexpr int menuTagLimit = 40;
constexpr int menuClearTags = 2;
constexpr int menuTagBase = 300;

/** A middle dot, built from its UTF-8 bytes so no non-ASCII literal sits in a narrow string. */
String dotSeparator()
{
    return " " + String::fromUTF8("\xc2\xb7") + " ";
}

String takesText(int inCount)
{
    return String(inCount) + (inCount == 1 ? " take" : " takes");
}

String lengthButtonText(browse::LengthBand inBand)
{
    switch (inBand)
    {
        case browse::LengthBand::any:               return "LENGTH";
        case browse::LengthBand::underHalfMinute:   return "< 30 s";
        case browse::LengthBand::halfToFiveMinutes: return "30 s - 5 min";
        case browse::LengthBand::overFiveMinutes:   return "> 5 min";
    }

    return "LENGTH";
}

String lengthMenuText(browse::LengthBand inBand)
{
    switch (inBand)
    {
        case browse::LengthBand::any:               return "Any";
        case browse::LengthBand::underHalfMinute:   return "Under 30 s";
        case browse::LengthBand::halfToFiveMinutes: return "30 s to 5 min";
        case browse::LengthBand::overFiveMinutes:   return "Over 5 min";
    }

    return "Any";
}

String sortMenuText(browse::Sort inSort)
{
    switch (inSort)
    {
        case browse::Sort::newest:  return "Newest";
        case browse::Sort::oldest:  return "Oldest";
        case browse::Sort::longest: return "Longest";
        case browse::Sort::name:    return "Name";
    }

    return "Newest";
}

/** A tag's colour: its own when it is one of the five, the dim text colour for any other. */
Colour tagColour(const String& inName)
{
    namespace tt = quarry::sampler::taketags;

    if (const auto index = tt::knownIndex(inName); index >= 0)
        return Colour((uint32) (0xff000000u | tt::knownTags()[(size_t) index].rgb));

    return TEXT_DIM;
}

/** The text on a filled pill of this colour: the page's near black or its main text, whichever
    reads better on it (checked at 4.5:1 for all five in Tests/take_tags_test.h). */
Colour textOnTag(const String& inName)
{
    namespace tt = quarry::sampler::taketags;

    const auto colour = tagColour(inName);
    const auto rgb = colour.getARGB() & 0x00ffffffu;

    return tt::darkTextOn(rgb) ? VOID_BG : TEXT_MAIN;
}

/** A glyph that says "sound" without having analysed anything: nine bars of fixed, varied
    height. What a take with no picture shows in the list and in the detail pane. */
void drawTile(Graphics& g, juce::Rectangle<float> inBounds)
{
    static constexpr float heights[9] = { 0.30f, 0.55f, 0.85f, 0.50f, 1.00f, 0.70f, 0.40f, 0.75f, 0.35f };

    g.setColour(WELL_BG);
    g.fillRoundedRectangle(inBounds, 3.0f);

    const auto glyph = inBounds.reduced(inBounds.getWidth() * 0.2f, inBounds.getHeight() * 0.2f);
    const auto slot = glyph.getWidth() / 9.0f;
    const auto barWidth = jmax(1.0f, slot * 0.55f);

    g.setColour(TEXT_DIM);

    for (int i = 0; i < 9; ++i)
    {
        const auto h = jmax(2.0f, glyph.getHeight() * heights[i]);
        const auto x = glyph.getX() + slot * (float) i + (slot - barWidth) * 0.5f;

        g.fillRoundedRectangle(x, glyph.getCentreY() - h * 0.5f, barWidth, h, barWidth * 0.5f);
    }
}

/** Scales down to fit inside the limits, keeping the shape; never up. */
Image fitWithin(const Image& inImage, int inMaxWidth, int inMaxHeight)
{
    const auto scale = jmin(1.0f,
                            (float) inMaxWidth / (float) inImage.getWidth(),
                            (float) inMaxHeight / (float) inImage.getHeight());

    if (scale >= 1.0f)
        return inImage;

    return inImage.rescaled(jmax(1, roundToInt((float) inImage.getWidth() * scale)),
                            jmax(1, roundToInt((float) inImage.getHeight() * scale)),
                            Graphics::highResamplingQuality);
}
} // namespace

//==============================================================================
SampleLibraryView::EmptyState::EmptyState(SampleLibraryView& inOwner) : owner(inOwner)
{
    // The text underneath is not a control, so the pointer goes through it; only the button is.
    setInterceptsMouseClicks(false, true);

    quarry::lnf::setRole(clearButton, quarry::lnf::Role::quiet);
    clearButton.setTitle("Clear the search and filters");
    clearButton.onClick = [this]() { owner._clearSearchAndFilters(); };
    addChildComponent(clearButton);
}

void SampleLibraryView::EmptyState::resized()
{
    clearButton.setBounds(16, 76, 90, hitHeight);
}

void SampleLibraryView::EmptyState::paint(Graphics& g)
{
    String first, second;
    auto canClear = false;
    owner._emptyLines(first, second, canClear);

    g.setColour(TEXT_DIM);
    g.setFont(UIDefines::ROW_TITLE_FONT());
    g.drawText(first, juce::Rectangle<int>(16, 22, getWidth() - 32, 22), Justification::centredLeft, true);

    g.setFont(UIDefines::ROW_META_FONT());
    g.drawText(second, juce::Rectangle<int>(16, 46, getWidth() - 32, 22), Justification::centredLeft, true);
}

//==============================================================================
SampleLibraryView::SampleLibraryView() : mImagePool(1), mPeaksPool(1)
{
    setTitle("Library");

    mNow = Time::getCurrentTime();

    // The year being lived in starts open, every month shut.
    mOpenYears.insert(browse::yearKey(mNow));

    mThumbs.cap = thumbCacheSize;
    mThumbs.maxWidth = thumbMaxWidth;
    mThumbs.maxHeight = thumbMaxHeight;
    mLarge.cap = largeCacheSize;
    mLarge.maxWidth = largeMaxWidth;
    mLarge.maxHeight = largeMaxHeight;

    // Built like the page's other buttons: a dark control, the main text colour, a title for the
    // screen reader that does not change when the text does.
    const auto style = [](TextButton& inButton, const String& inTitle, const String& inTip) {
        inButton.setColour(TextButton::buttonColourId, CONTROL_BG);
        inButton.setColour(TextButton::textColourOffId, TEXT_MAIN);
        inButton.setTitle(inTitle);
        inButton.setTooltip(inTip);
    };

    //==========================================================================
    // Search and filters.
    mSearch.setTextToShowWhenEmpty("Search titles, sites and dates", TEXT_DIM);
    mSearch.setColour(TextEditor::backgroundColourId, PANEL_BOT);
    mSearch.setColour(TextEditor::textColourId, TEXT_MAIN);
    mSearch.setColour(TextEditor::outlineColourId, Colours::transparentBlack);
    mSearch.setTitle("Search takes");
    mSearch.onTextChange = [this]() { _rebuildList(Scroll::top); };
    mSearch.onReturnKey = [this]() { _rememberSearch(); };
    mSearch.onFocusLost = [this]() { _rememberSearch(); };
    addAndMakeVisible(mSearch);

    style(mWordsButton, "Words", "Pick a recent search or a word from your titles");
    mWordsButton.onClick = [this]() { _showWordsMenu(); };
    addAndMakeVisible(mWordsButton);

    style(mTagsButton, "Tag filter", "Show only takes with the tags you tick");
    mTagsButton.onClick = [this]() { _showTagFilterMenu(); };
    addAndMakeVisible(mTagsButton);

    style(mVideoButton, "Only takes with a picture", "Show only takes that have a picture");
    mVideoButton.setClickingTogglesState(true);
    mVideoButton.onClick = [this]() {
        mFilters.videoOnly = mVideoButton.getToggleState();
        _rebuildNav();
        _rebuildList(Scroll::top);
    };
    addAndMakeVisible(mVideoButton);

    style(mLengthButton, "Length filter", "Show only takes of a certain length");
    mLengthButton.onClick = [this]() { _showLengthMenu(); };
    addAndMakeVisible(mLengthButton);

    //==========================================================================
    // The navigation panel.
    const char* const tabNames[numTabs] = { "DATE", "NAME", "FROM", "TAGS" };
    const Tab tabs[numTabs] = { Tab::date, Tab::name, Tab::from, Tab::tags };

    for (int i = 0; i < numTabs; ++i)
    {
        auto& button = mTabButtons[i];

        button.setButtonText(tabNames[i]);
        style(button, String("Browse by ") + tabNames[i], String("Browse by ") + String(tabNames[i]).toLowerCase());
        button.setClickingTogglesState(true);
        button.setRadioGroupId(7201);
        button.setConnectedEdges((i > 0 ? Button::ConnectedOnLeft : 0) | (i < numTabs - 1 ? Button::ConnectedOnRight : 0));
        button.setToggleState(tabs[i] == mTab, dontSendNotification);
        button.onClick = [this, tab = tabs[i]]() { _setTab(tab); };
        addAndMakeVisible(button);
    }

    mNavList.setModel(&mNavModel);
    mNavList.setRowHeight(hitHeight);
    mNavList.setColour(ListBox::backgroundColourId, PANEL_BOT);
    mNavList.setColour(ListBox::outlineColourId, Colours::transparentBlack);
    mNavList.setTitle("Where to look");
    addAndMakeVisible(mNavList);

    //==========================================================================
    // Above the list.
    style(mOlderButton, "Older", "Step to the previous day or month with takes");
    mOlderButton.onClick = [this]() { _stepScope(+1); };
    addChildComponent(mOlderButton);

    style(mNewerButton, "Newer", "Step to the next day or month with takes");
    mNewerButton.onClick = [this]() { _stepScope(-1); };
    addChildComponent(mNewerButton);

    quarry::lnf::setRole(mShowAllButton, quarry::lnf::Role::quiet);
    mShowAllButton.setTitle("Show all takes");
    mShowAllButton.onClick = [this]() {
        mSearch.setText("", dontSendNotification);
        _setScope({ browse::ScopeKind::all, {} });
    };
    addChildComponent(mShowAllButton);

    quarry::lnf::setRole(mClearFiltersButton, quarry::lnf::Role::quiet);
    mClearFiltersButton.setTitle("Clear filters");
    mClearFiltersButton.onClick = [this]() {
        mFilters = {};
        _syncFilterControls();
        _rebuildNav();
        _rebuildList(Scroll::top);
    };
    addChildComponent(mClearFiltersButton);

    style(mSortButton, "Sort order", "Change the order of the list");
    mSortButton.onClick = [this]() { _showSortMenu(); };
    addAndMakeVisible(mSortButton);

    //==========================================================================
    // The list.
    mTakeList.setModel(&mTakeModel);
    mTakeList.setRowHeight(takeRowHeight);
    mTakeList.setColour(ListBox::backgroundColourId, PANEL_BOT);
    mTakeList.setColour(ListBox::outlineColourId, Colours::transparentBlack);
    mTakeList.setTitle("Takes");
    addAndMakeVisible(mTakeList);

    addChildComponent(mEmptyState);

    //==========================================================================
    // The picked take. The same three buttons the page's footer has had, with the same look.
    quarry::lnf::setRole(mAllOfThisButton, quarry::lnf::Role::quiet);
    mAllOfThisButton.setTitle("Show every take with this title");
    mAllOfThisButton.onClick = [this]() {
        if (mSelectedIndex < 0)
            return;

        // Copied first: the rebuilds below replace what a reference would point into.
        const auto title = mInfos[(size_t) mSelectedIndex].title;

        // The button's number counts every take of the title, so the filters go: left on, VIDEO
        // or a length would show fewer than the button just promised.
        mFilters = {};
        _syncFilterControls();

        _setTab(Tab::name);
        _setScope({ browse::ScopeKind::title, title });
    };
    addChildComponent(mAllOfThisButton);

    mTranscribeButton.setColour(TextButton::buttonColourId, CONTROL_BG);
    mTranscribeButton.setColour(TextButton::textColourOffId, TEXT_MAIN);
    mTranscribeButton.onClick = [this]() {
        if (const auto* entry = selectedEntry(); entry != nullptr && onTranscribe)
        {
            const auto copy = *entry; // the page may rescan from inside this call
            onTranscribe(copy);
        }
    };
    addAndMakeVisible(mTranscribeButton);

    mRevealButton.setColour(TextButton::buttonColourId, CONTROL_BG);
    mRevealButton.setColour(TextButton::textColourOffId, TEXT_MAIN);
    mRevealButton.onClick = [this]() {
        if (const auto* entry = selectedEntry(); entry != nullptr && onReveal)
        {
            const auto copy = *entry;
            onReveal(copy);
        }
    };
    addAndMakeVisible(mRevealButton);

    mDeleteButton.setColour(TextButton::buttonColourId, CONTROL_BG);
    mDeleteButton.setColour(TextButton::textColourOffId, TEXT_MAIN);
    mDeleteButton.onClick = [this]() {
        if (const auto* entry = selectedEntry(); entry != nullptr && onDelete)
        {
            const auto copy = *entry;
            onDelete(copy);
        }
    };
    addAndMakeVisible(mDeleteButton);

    mTakeTagsButton.setColour(TextButton::buttonColourId, CONTROL_BG);
    mTakeTagsButton.setColour(TextButton::textColourOffId, TEXT_MAIN);
    mTakeTagsButton.setTitle("Tags for this take");
    mTakeTagsButton.onClick = [this]() { _showTakeTagsMenu(); };
    addChildComponent(mTakeTagsButton);

    _rebuildNav();
    _rebuildList(Scroll::top);
}

SampleLibraryView::~SampleLibraryView()
{
    // Before any member the jobs might reach goes away. The jobs only publish through a
    // SafePointer, which is already empty by the time a closing view's queued publish runs.
    mImagePool.removeAllJobs(true, 4000);
    mPeaksPool.removeAllJobs(true, 4000);
}

//==============================================================================
// The public interface.

void SampleLibraryView::setEntries(std::vector<Entry> entries)
{
    mEntries = std::move(entries);

    // A picture that would not load may simply not have been finished when it was asked for (a
    // take's screenshot can land a moment after its sidecar), so a new scan is a new chance.
    mThumbs.failed.clear();
    mLarge.failed.clear();

    // Everything painting needs from a take that is not free to compute is worked out here,
    // once, so a repaint of a long list never calls tidyWindowTitle.
    mInfos.clear();
    mInfos.reserve(mEntries.size());

    for (const auto& entry : mEntries)
    {
        TakeInfo info;
        info.title = browse::takeTitle(entry);
        info.site = browse::siteOf(entry);
        info.dayKey = browse::dayKey(entry.capturedAt);
        info.length = browse::lengthText(entry.durationSec);
        info.meta = browse::timeText(entry.capturedAt) + dotSeparator() + info.site + dotSeparator()
                  + (browse::hasVideo(entry) ? "video" : "sound");
        mInfos.push_back(std::move(info));
    }

    _rebuildNav();
    _rebuildList(Scroll::keep);
}

bool SampleLibraryView::selectFile(const File& audioFile, bool isNew)
{
    int found = -1;

    for (int i = 0; i < (int) mEntries.size(); ++i)
        if (mEntries[(size_t) i].audioFile == audioFile)
        {
            found = i;
            break;
        }

    if (found < 0)
        return false;

    if (isNew)
        mNewFiles.insert(audioFile.getFullPathName());

    // A new take cannot be allowed to land hidden behind whatever was being looked at.
    mSearch.setText("", dontSendNotification);
    mFilters = {};
    mSort = browse::Sort::newest;
    _syncFilterControls();

    mNow = Time::getCurrentTime();
    mScope = browse::dayKey(mEntries[(size_t) found].capturedAt) == browse::dayKey(mNow)
                 ? Scope { browse::ScopeKind::today, {} }
                 : Scope { browse::ScopeKind::all, {} };

    mSelectedFile = audioFile;

    _rebuildNav();
    _rebuildList(Scroll::toSelection);

    if (const auto row = _navSelectedRow(); row >= 0)
        mNavList.scrollToEnsureRowIsOnscreen(row);

    return true;
}

const quarry::sampler::LibraryEntry* SampleLibraryView::selectedEntry() const
{
    if (! isPositiveAndBelow(mSelectedIndex, (int) mEntries.size()))
        return nullptr;

    return &mEntries[(size_t) mSelectedIndex];
}

void SampleLibraryView::setTranscribeAllowed(bool allowed)
{
    // The page says this several times a second, almost always the same answer.
    if (mTranscribeAllowed == allowed)
        return;

    mTranscribeAllowed = allowed;
    _updateButtons();
}

bool SampleLibraryView::isTakeDragSource(const Component* source) const
{
    return source != nullptr && source == &mTakeList;
}

void SampleLibraryView::setTags(const File& audioFile, const StringArray& tags)
{
    for (int i = 0; i < (int) mEntries.size(); ++i)
        if (mEntries[(size_t) i].audioFile == audioFile)
        {
            _applyTags(i, tags);
            return;
        }
}

//==============================================================================
// Layout.

void SampleLibraryView::resized()
{
    auto area = getLocalBounds();
    mWide = getWidth() >= wideThreshold;

    // The search row: the box takes what the four buttons leave.
    auto top = area.removeFromTop(hitHeight);
    mLengthButton.setBounds(top.removeFromRight(130));
    top.removeFromRight(6);
    mVideoButton.setBounds(top.removeFromRight(80));
    top.removeFromRight(6);
    mTagsButton.setBounds(top.removeFromRight(88));
    top.removeFromRight(6);
    mWordsButton.setBounds(top.removeFromRight(90));
    top.removeFromRight(paneGap);
    mSearch.setBounds(top);
    area.removeFromTop(paneGap);

    // The navigation panel: four tabs, then its list.
    auto nav = area.removeFromLeft(navWidth);
    area.removeFromLeft(paneGap);

    auto tabs = nav.removeFromTop(hitHeight);
    const auto tabWidth = tabs.getWidth() / numTabs;

    for (int i = 0; i < numTabs - 1; ++i)
        mTabButtons[i].setBounds(tabs.removeFromLeft(tabWidth));

    mTabButtons[numTabs - 1].setBounds(tabs);

    nav.removeFromTop(4);
    mNavBounds = nav;
    mNavList.setBounds(nav);

    // The picked take, on the right when there is room for it.
    mDetailBounds = {};

    if (mWide)
    {
        mDetailBounds = area.removeFromRight(detailWidth);
        area.removeFromRight(paneGap);
    }
    else
    {
        // Without the pane the buttons go where the page's footer had them, with TAGS beside them
        // because the pills are on the pane that is not there, and the take they act on is named
        // on a line above them. The row in the list is not enough to say which that is: a list
        // can be scrolled, re-sorted or added to until the row is out of sight, and DELETE would
        // then be aimed at a take nothing on screen names.
        auto row = area.removeFromBottom(hitHeight);
        area.removeFromBottom(4);
        mPickedBounds = area.removeFromBottom(pickedLineHeight);
        area.removeFromBottom(4);

        const auto quarter = (row.getWidth() - 18) / 4;
        mTranscribeButton.setBounds(row.removeFromLeft(quarter));
        row.removeFromLeft(6);
        mRevealButton.setBounds(row.removeFromLeft(quarter));
        row.removeFromLeft(6);
        mTakeTagsButton.setBounds(row.removeFromLeft(quarter));
        row.removeFromLeft(6);
        mDeleteButton.setBounds(row);
    }

    // The heading and the list share what is left; _layoutHeading divides it, because the
    // heading is one line or two depending on what it has to hold.
    mCentreBounds = area;

    if (mWide)
    {
        auto pane = mDetailBounds.reduced(10);

        // The buttons take their room first, from the bottom up, so they keep their full height
        // and their place whatever height the pane has: they are what the pane is for. The
        // "all of this" slot is always reserved, because it comes and goes with the selection.
        mDeleteButton.setBounds(pane.removeFromBottom(hitHeight));
        pane.removeFromBottom(6);
        mRevealButton.setBounds(pane.removeFromBottom(hitHeight));
        pane.removeFromBottom(6);
        mTranscribeButton.setBounds(pane.removeFromBottom(hitHeight));
        pane.removeFromBottom(6);
        mAllOfThisButton.setBounds(pane.removeFromBottom(hitHeight));
        pane.removeFromBottom(8);

        // What is left is shared out from the top. The picture is the part that gives way in a
        // short window, and goes altogether before it becomes a sliver; the text, the waveform
        // and the pills say more in less room. The pills are two 34 px lines (the most they
        // wrap to), always reserved, so the layout does not move with the take; they are paid for
        // by a two line title and a shorter waveform.
        constexpr int textAndWave = titleHeight + 16 + 16 + 8 + waveHeight + 8 + 2 * hitHeight;
        auto pictureHeight = jmin(96, pane.getHeight() - textAndWave - 8);

        if (pictureHeight < 40)
            pictureHeight = 0;

        mDetailPicture = pane.removeFromTop(pictureHeight);

        if (pictureHeight > 0)
            pane.removeFromTop(8);

        mDetailTitle = pane.removeFromTop(titleHeight);
        mDetailWhen = pane.removeFromTop(16);
        mDetailFrom = pane.removeFromTop(16);
        pane.removeFromTop(8);
        mDetailWave = pane.removeFromTop(waveHeight);
        pane.removeFromTop(8);
        mDetailTags = pane.removeFromTop(2 * hitHeight);
    }
    else
    {
        mDetailPicture = mDetailTitle = mDetailWhen = mDetailFrom = mDetailWave = mDetailTags = {};
    }

    if (mWide)
        mPickedBounds = {};

    _updateButtons();
    _layoutHeading();
}

void SampleLibraryView::_layoutHeading()
{
    auto area = mCentreBounds;
    auto row = area.removeFromTop(hitHeight);
    mHeadingRow = row;

    mSortButton.setBounds(row.removeFromRight(sortWidth));
    row.removeFromRight(paneGap);

    // The arrows come first, so the text that says where you are does not jump sideways when they
    // appear and vanish more than the arrows themselves do.
    if (mOlderButton.isVisible())
    {
        mOlderButton.setBounds(row.removeFromLeft(hitHeight));
        row.removeFromLeft(4);
        mNewerButton.setBounds(row.removeFromLeft(hitHeight));
        row.removeFromLeft(paneGap);
    }
    else
    {
        mOlderButton.setBounds(row.getX(), row.getY(), hitHeight, hitHeight);
        mNewerButton.setBounds(row.getX() + hitHeight + 4, row.getY(), hitHeight, hitHeight);
        row.removeFromLeft(6);
    }

    // Only what is showing asks for room.
    const auto showAll = mShowAllButton.isVisible();
    const auto clear = mClearFiltersButton.isVisible();
    const auto actionsWidth = (showAll ? showAllWidth : 0) + (clear ? clearFiltersWidth : 0) + (showAll && clear ? 4 : 0);

    const auto font = UIDefines::ROW_TITLE_FONT();
    const auto wanted = GlyphArrangement::getStringWidthInt(font, mHeadingName)
                      + GlyphArrangement::getStringWidthInt(font, mHeadingCount) + 6;

    // SHOW ALL and CLEAR FILTERS are the way back out of a view with too little in it, so they
    // are never the part that gives way: beside the text when the column holds both, and on a
    // line of their own, at the cost of one row of the list, when it does not.
    const auto plan = browse::planHeading(row.getWidth(), wanted, actionsWidth);

    mHeadingTextBounds = row.removeFromLeft(plan.textWidth);

    auto actions = row;

    if (plan.actionsBelow)
    {
        area.removeFromTop(4);
        actions = area.removeFromTop(hitHeight);
    }
    else
    {
        actions.removeFromLeft(4);
    }

    // A column too narrow even for the two on their own line shares it between them.
    const auto share = showAll && clear && actions.getWidth() < actionsWidth;
    const auto showAllTakes = share ? (actions.getWidth() - 4) * showAllWidth / (showAllWidth + clearFiltersWidth)
                                    : showAllWidth;

    if (showAll)
    {
        mShowAllButton.setBounds(actions.removeFromLeft(jmin(showAllTakes, actions.getWidth())));
        actions.removeFromLeft(4);
    }

    if (clear)
        mClearFiltersButton.setBounds(actions.removeFromLeft(jmin(clearFiltersWidth, actions.getWidth())));

    area.removeFromTop(4);

    mListBounds = area;
    mTakeList.setBounds(area);
    mEmptyState.setBounds(area);
}

//==============================================================================
// Painting.

void SampleLibraryView::paint(Graphics& g)
{
    _paintHeading(g);
    _paintDetail(g);
    _paintPicked(g);
}

void SampleLibraryView::_paintPicked(Graphics& g)
{
    if (mWide || mPickedBounds.isEmpty())
        return;

    const auto* entry = selectedEntry();

    if (entry == nullptr)
        return;

    const auto& info = mInfos[(size_t) mSelectedIndex];
    const auto when = info.length + dotSeparator() + browse::whenText(entry->capturedAt, mNow);

    auto bounds = mPickedBounds;

    // When and how long are what tell two takes of one title apart, so they are shown whole and
    // the title is the part that ends in an ellipsis.
    const auto metaFont = UIDefines::ROW_META_FONT();
    const auto whenWidth = jmin(bounds.getWidth() / 2, GlyphArrangement::getStringWidthInt(metaFont, when) + 2);

    g.setColour(TEXT_DIM);
    g.setFont(metaFont);
    g.drawText(when, bounds.removeFromRight(whenWidth), Justification::centredRight, true);
    bounds.removeFromRight(8);

    g.setColour(TEXT_MAIN);
    g.setFont(UIDefines::ROW_TITLE_FONT());
    g.drawText(info.title, bounds, Justification::centredLeft, true);
}

void SampleLibraryView::_paintHeading(Graphics& g)
{
    auto bounds = mHeadingTextBounds;

    if (bounds.isEmpty())
        return;

    const auto font = UIDefines::ROW_TITLE_FONT();

    // Where you are comes before how many: the panel beside the list already has the count.
    const auto split = browse::splitHeadingText(bounds.getWidth(),
                                                GlyphArrangement::getStringWidthInt(font, mHeadingName) + 2,
                                                GlyphArrangement::getStringWidthInt(font, mHeadingCount) + 2);

    g.setFont(font);

    g.setColour(TEXT_MAIN);
    g.drawText(mHeadingName, bounds.removeFromLeft(split.nameWidth), Justification::centredLeft, true);

    if (split.countWidth > 0)
    {
        g.setColour(TEXT_DIM);
        g.drawText(mHeadingCount, bounds.removeFromLeft(split.countWidth), Justification::centredLeft, true);
    }
}

void SampleLibraryView::_paintNavRow(Graphics& g, int inRow, int inWidth, int inHeight)
{
    if (! isPositiveAndBelow(inRow, (int) mNavRows.size()))
        return;

    const auto& row = mNavRows[(size_t) inRow];

    // While a search is on, the panel is not where you are, so no row claims to be.
    const auto selected = ! _searching() && row.scope == mScope;

    const auto full = juce::Rectangle<int>(0, 0, inWidth, inHeight);

    // One band, no stripes: the panel is a menu, and only the chosen row needs telling apart.
    quarry::lnf::listRowBackground(g, full, 0, selected, okstudio::obsidian::accentOf(*this).base, { false, false });

    auto text = full.withTrimmedRight(8);

    // The count first, right-aligned, so the numbers line up whatever the labels do.
    g.setColour(TEXT_DIM);
    g.setFont(UIDefines::ROW_META_FONT());
    g.drawText(String(row.count), text.removeFromRight(46), Justification::centredRight, false);
    text.removeFromRight(4);

    int labelX = 12;

    if (row.foldable)
    {
        const auto zone = juce::Rectangle<int>(row.indent, 0, foldZoneWidth, inHeight).toFloat();
        const auto c = zone.getCentre();

        Path arrow;

        if (row.open)
            arrow.addTriangle(c.x - 4.0f, c.y - 2.0f, c.x + 4.0f, c.y - 2.0f, c.x, c.y + 3.0f);
        else
            arrow.addTriangle(c.x - 2.0f, c.y - 4.0f, c.x - 2.0f, c.y + 4.0f, c.x + 3.0f, c.y);

        g.setColour(TEXT_DIM);
        g.fillPath(arrow);

        labelX = row.indent + foldZoneWidth;
    }
    else if (row.kind == NavRow::Kind::day)
    {
        labelX = row.indent + 20;
    }

    text.removeFromLeft(labelX);

    // An empty tag is still a place to go (it is how a tag with nothing under it is found to be
    // empty), so it is drawn quieter and not removed.
    const auto empty = row.tagDot && row.count == 0;

    if (row.tagDot)
    {
        const auto dot = juce::Rectangle<float>((float) text.getX(), (float) inHeight * 0.5f - dotSize * 0.5f,
                                                (float) dotSize, (float) dotSize);

        g.setColour(empty ? row.dotColour.withAlpha(0.45f) : row.dotColour);

        if (row.hollowDot)
            g.drawEllipse(dot.reduced(0.75f), 1.5f);
        else
            g.fillEllipse(dot);

        text.removeFromLeft(dotSize + 8);
    }

    g.setColour(empty ? TEXT_DIM : TEXT_MAIN);
    g.setFont(UIDefines::ROW_TITLE_FONT());
    g.drawText(row.label, text, Justification::centredLeft, true);
}

void SampleLibraryView::_paintTakeRow(Graphics& g, int inRow, int inWidth, int inHeight, bool inSelected)
{
    if (! isPositiveAndBelow(inRow, (int) mRows.size()))
        return;

    const auto& takeRow = mRows[(size_t) inRow];
    const auto& entry = mEntries[(size_t) takeRow.entry];
    const auto& info = mInfos[(size_t) takeRow.entry];

    const auto accent = okstudio::obsidian::accentOf(*this).base;
    const auto full = juce::Rectangle<int>(0, 0, inWidth, inHeight);

    // In date order a day is a band, exactly as an application is in the sources list. In the
    // other orders there is nothing to group, so it is the plain stripe with no gaps.
    const quarry::lnf::BandEdges edges = mBanded ? quarry::lnf::BandEdges { takeRow.bandFirst, takeRow.bandLast }
                                                 : quarry::lnf::BandEdges { false, false };

    quarry::lnf::listRowBackground(g, full, mBanded ? takeRow.band : inRow, inSelected, accent, edges);

    if (mBanded)
        quarry::lnf::listGroupRule(g, full, gutterWidth, edges);

    // The gutter: the day, on the first row of a band and on whichever row is at the top of the
    // view, so the day in view is always named.
    if (_rowShowsDay(inRow))
    {
        g.setColour(TEXT_DIM);
        g.setFont(UIDefines::LABEL_FONT());
        g.drawFittedText(takeRow.gutter, juce::Rectangle<int>(10, 0, gutterWidth - 14, inHeight),
                         Justification::centredLeft, 2, 0.9f);
    }

    // The picture, or the tile that stands in for it.
    const auto picture = juce::Rectangle<int>(gutterWidth + 8, (inHeight - thumbHeight) / 2, thumbWidth, thumbHeight);
    const auto image = _picture(mThumbs, entry.imageFile);

    if (image.isValid())
    {
        Path clip;
        clip.addRoundedRectangle(picture.toFloat(), 3.0f);

        Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(clip);
        g.drawImage(image, picture.toFloat(), RectanglePlacement::centred | RectanglePlacement::fillDestination);
    }
    else
    {
        drawTile(g, picture.toFloat());
    }

    // Right to left: the length, then the text takes what is left.
    auto text = full.withTrimmedLeft(picture.getRight() + 10).withTrimmedRight(10);

    g.setColour(TEXT_DIM);
    g.setFont(UIDefines::ROW_META_FONT());
    g.drawText(info.length, text.removeFromRight(lengthWidth), Justification::centredRight, false);
    text.removeFromRight(8);

    // A dot per tag, in the fixed tag order, just before the length. No tags, no dots and no gap.
    if (const auto dots = jmin(entry.tags.size(), maxRowDots); dots > 0)
    {
        const auto width = dots * dotSize + (dots - 1) * dotGap;
        auto slot = text.removeFromRight(width);
        text.removeFromRight(10);

        for (int i = 0; i < dots; ++i)
        {
            g.setColour(tagColour(entry.tags[i]));
            g.fillEllipse((float) (slot.getX() + i * (dotSize + dotGap)), (float) slot.getCentreY() - dotSize * 0.5f,
                          (float) dotSize, (float) dotSize);
        }
    }

    auto titleRow = juce::Rectangle<int>(text.getX(), 6, text.getWidth(), 18);
    const auto metaRow = juce::Rectangle<int>(text.getX(), 24, text.getWidth(), 14);

    // A take made in this session says so until the page is closed.
    if (mNewFiles.count(entry.audioFile.getFullPathName()) > 0)
    {
        const auto pill = titleRow.removeFromLeft(30).withSizeKeepingCentre(30, 14).toFloat();

        g.setColour(accent);
        g.fillRoundedRectangle(pill, 3.0f);

        g.setColour(VOID_BG);
        g.setFont(UIDefines::LABEL_FONT().withPointHeight(8.0f));
        g.drawText("NEW", pill, Justification::centred, false);

        titleRow.removeFromLeft(6);
    }

    g.setColour(TEXT_MAIN);
    g.setFont(UIDefines::ROW_TITLE_FONT());
    g.drawText(info.title, titleRow, Justification::centredLeft, true);

    g.setColour(TEXT_DIM);
    g.setFont(UIDefines::ROW_META_FONT());
    g.drawText(info.meta, metaRow, Justification::centredLeft, true);
}

void SampleLibraryView::_paintDetail(Graphics& g)
{
    if (! mWide || mDetailBounds.isEmpty())
        return;

    g.setColour(PANEL_BOT);
    g.fillRect(mDetailBounds);

    const auto* entry = selectedEntry();

    if (entry == nullptr)
    {
        g.setColour(TEXT_DIM);
        g.setFont(UIDefines::ROW_META_FONT());
        g.drawText("Pick a take to see it here.", mDetailPicture.withHeight(40), Justification::centredLeft, true);
        return;
    }

    const auto& info = mInfos[(size_t) mSelectedIndex];

    // The picture, aspect kept, on a well.
    g.setColour(WELL_BG);
    g.fillRoundedRectangle(mDetailPicture.toFloat(), 3.0f);

    const auto image = _picture(mLarge, entry->imageFile);

    if (image.isValid())
        g.drawImageWithin(image, mDetailPicture.getX(), mDetailPicture.getY(), mDetailPicture.getWidth(),
                          mDetailPicture.getHeight(), RectanglePlacement::centred);
    else
        drawTile(g, mDetailPicture.toFloat());

    // Never squeezed: with the scale pinned at 1 the text wraps or ends in an ellipsis instead.
    g.setColour(TEXT_MAIN);
    g.setFont(UIDefines::ROW_TITLE_FONT());
    g.drawFittedText(info.title, mDetailTitle, Justification::topLeft, 2, 1.0f);

    g.setColour(TEXT_DIM);
    g.setFont(UIDefines::ROW_META_FONT());
    g.drawText(info.length + dotSeparator() + browse::whenText(entry->capturedAt, mNow), mDetailWhen,
               Justification::centredLeft, true);
    g.drawText(info.site + dotSeparator() + (browse::hasVideo(*entry) ? "with video" : "sound only"), mDetailFrom,
               Justification::centredLeft, true);

    _paintWaveform(g, mDetailWave);
}

void SampleLibraryView::_paintWaveform(Graphics& g, juce::Rectangle<int> inBounds)
{
    if (inBounds.isEmpty())
        return;

    g.setColour(WELL_BG);
    g.fillRoundedRectangle(inBounds.toFloat(), 3.0f);

    const auto inner = inBounds.reduced(4, 4);
    const auto* peaks = mSelectedIndex >= 0
                            ? _peaksFor(mEntries[(size_t) mSelectedIndex].audioFile.getFullPathName())
                            : nullptr;

    // Not read yet, or unreadable: a flat line, so the strip is never an unexplained blank.
    if (peaks == nullptr || peaks->empty())
    {
        g.setColour(TEXT_DIM);
        g.fillRect(inner.getX(), inner.getCentreY(), inner.getWidth(), 1);
        return;
    }

    g.setColour(okstudio::obsidian::accentOf(*this).base);

    const auto count = (int) peaks->size();
    const auto step = (float) inner.getWidth() / (float) count;

    for (int i = 0; i < count; ++i)
    {
        const auto h = jmax(1.0f, (*peaks)[(size_t) i] * (float) inner.getHeight());

        g.fillRect((float) inner.getX() + step * (float) i, (float) inner.getCentreY() - h * 0.5f,
                   jmax(1.0f, step - 0.2f), h);
    }
}

//==============================================================================
// Rebuilding. The navigation panel depends on the takes, the filters, the tab and the folds; the
// list also depends on the scope, the search and the sort. Typing rebuilds only the list.

void SampleLibraryView::_rebuildNav()
{
    mNow = Time::getCurrentTime();
    mTree = browse::dateTree(mEntries, mFilters);
    mNavRows.clear();

    const auto addFixed = [this](browse::ScopeKind inKind) {
        NavRow row;
        row.scope = { inKind, {} };
        row.label = browse::scopeName(row.scope, mNow);
        row.count = browse::countIn(mEntries, row.scope, mFilters, mNow);
        mNavRows.push_back(std::move(row));
    };

    const auto addGroups = [this](const std::vector<browse::Group>& inGroups, browse::ScopeKind inKind) {
        for (const auto& group : inGroups)
        {
            NavRow row;
            row.kind = NavRow::Kind::group;
            row.scope = { inKind, group.label };
            row.label = group.label;
            row.count = group.count;
            mNavRows.push_back(std::move(row));
        }
    };

    addFixed(browse::ScopeKind::all);

    switch (mTab)
    {
        case Tab::date:
        {
            addFixed(browse::ScopeKind::today);
            addFixed(browse::ScopeKind::yesterday);
            addFixed(browse::ScopeKind::lastWeek);

            for (const auto& year : mTree)
            {
                NavRow yearRow;
                yearRow.kind = NavRow::Kind::year;
                yearRow.scope = { browse::ScopeKind::year, year.key };
                yearRow.label = year.key;
                yearRow.count = year.count;
                yearRow.foldable = true;
                yearRow.open = mOpenYears.count(year.key) > 0;
                mNavRows.push_back(yearRow);

                if (! yearRow.open)
                    continue;

                for (const auto& month : year.months)
                {
                    NavRow monthRow;
                    monthRow.kind = NavRow::Kind::month;
                    monthRow.scope = { browse::ScopeKind::month, month.key };
                    monthRow.label = browse::monthName(month.key);
                    monthRow.count = month.count;
                    monthRow.indent = monthIndent;
                    monthRow.foldable = true;
                    monthRow.open = mOpenMonths.count(month.key) > 0;
                    mNavRows.push_back(monthRow);

                    if (! monthRow.open)
                        continue;

                    for (const auto& day : month.days)
                    {
                        NavRow dayRow;
                        dayRow.kind = NavRow::Kind::day;
                        dayRow.scope = { browse::ScopeKind::day, day.key };
                        dayRow.label = browse::dayHeading(day.key, mNow);
                        dayRow.count = day.count;
                        dayRow.indent = dayIndent;
                        mNavRows.push_back(dayRow);
                    }
                }
            }
            break;
        }

        case Tab::name:
            addGroups(browse::titleGroups(mEntries, mFilters), browse::ScopeKind::title);
            break;

        case Tab::from:
            addGroups(browse::siteGroups(mEntries, mFilters), browse::ScopeKind::site);
            addFixed(browse::ScopeKind::withVideo);
            addFixed(browse::ScopeKind::soundOnly);
            break;

        case Tab::tags:
            for (const auto& group : browse::tagGroups(mEntries, mFilters))
            {
                NavRow row;
                row.kind = NavRow::Kind::group;
                row.scope = group.untagged ? Scope { browse::ScopeKind::untagged, {} }
                                           : Scope { browse::ScopeKind::tag, group.label };
                row.label = group.label;
                row.count = group.count;
                row.tagDot = true;
                row.hollowDot = group.untagged;
                row.dotColour = group.untagged ? TEXT_DIM : tagColour(group.label);
                mNavRows.push_back(std::move(row));
            }
            break;
    }

    mNavList.updateContent();
    mNavList.repaint();
}

void SampleLibraryView::_rebuildList(Scroll inScroll)
{
    mNow = Time::getCurrentTime();

    const auto viewY = mTakeList.getViewport()->getViewPositionY();
    const auto viewHeight = mTakeList.getViewport()->getViewHeight();
    const auto previousRow = mTakeList.getSelectedRow();

    // The list's own selection callbacks are ours to ignore while it is being rebuilt: the
    // answer is worked out below, once, from the stored file.
    mRebuilding = true;

    browse::Query query;
    query.scope = mScope;
    query.text = mSearch.getText();
    query.filters = mFilters;
    query.sort = mSort;

    auto shown = browse::apply(mEntries, query, mNow);

    // A new place to look, search, filter or order ends the hold on a take whose tag change moved
    // it out of view; a rescan or the tag change itself (both Scroll::keep) does not.
    if (inScroll != Scroll::keep)
        mPinnedFile = File();

    if (mPinnedFile != File())
    {
        for (int i = 0; i < (int) mEntries.size(); ++i)
            if (mEntries[(size_t) i].audioFile == mPinnedFile)
            {
                // Put back where it was in the list, so it does not jump as it stays.
                if (std::find(shown.begin(), shown.end(), i) == shown.end())
                    shown.insert(shown.begin() + jlimit(0, (int) shown.size(), previousRow), i);

                break;
            }
    }

    mBanded = mSort == browse::Sort::newest || mSort == browse::Sort::oldest;

    mRows.clear();
    mRows.reserve(shown.size());

    std::map<String, String> gutters;
    String previousDay;
    int band = -1;

    for (size_t i = 0; i < shown.size(); ++i)
    {
        const auto index = shown[i];
        const auto& day = mInfos[(size_t) index].dayKey;

        TakeRow row;
        row.entry = index;
        row.bandFirst = ! mBanded || i == 0 || day != previousDay;

        if (mBanded && row.bandFirst)
            ++band;

        row.band = band;

        auto found = gutters.find(day);

        if (found == gutters.end())
            found = gutters.emplace(day, browse::dayHeading(day, mNow).toUpperCase()).first;

        row.gutter = found->second;
        previousDay = day;
        mRows.push_back(std::move(row));
    }

    for (size_t i = 0; i < mRows.size(); ++i)
        mRows[i].bandLast = ! mBanded || i + 1 == mRows.size() || mRows[i + 1].bandFirst;

    // The selection is the file. If it is still shown it stays; if not, the first row takes over.
    int selectRow = -1;

    for (int i = 0; i < (int) mRows.size(); ++i)
        if (mEntries[(size_t) mRows[(size_t) i].entry].audioFile == mSelectedFile)
        {
            selectRow = i;
            break;
        }

    // Gone from the list. When the list is otherwise where it was (a delete, a rescan) the take
    // that moved up into its place is the one to pick: the first row could be far out of sight,
    // and DELETE pressed again would then remove a take nobody was looking at.
    const auto replaced = selectRow < 0 && ! mRows.empty();

    if (replaced)
        selectRow = inScroll == Scroll::keep ? jlimit(0, (int) mRows.size() - 1, previousRow) : 0;

    // The heading is laid out now, because it can take a second line and the list's height with
    // it, and what follows has to know how many rows are on screen.
    _updateChrome();

    // Shown from the top, a kept selection further down than the first screen would be out of
    // sight with DELETE still aimed at it (and in the narrow layout nothing else says which take
    // that is). The first row takes over, as it does when the selection is gone.
    if (inScroll == Scroll::top)
        selectRow = browse::selectionFromTop(selectRow, mTakeList.getHeight() / jmax(1, mTakeList.getRowHeight()));

    mTakeList.updateContent();

    if (selectRow >= 0)
        mTakeList.selectRow(selectRow, true, true);
    else
        mTakeList.deselectAllRows();

    if (inScroll == Scroll::top)
        mTakeList.getViewport()->setViewPosition(0, 0);
    else if (inScroll == Scroll::keep)
    {
        // The list is where it was, measured from the picked take and not from the top: rows
        // that arrive or leave above it (a rescan finding new takes, a take leaving) would
        // otherwise slide it down or up, and with enough of them out of sight. A picked take
        // the person had scrolled away from is theirs to leave, and the list keeps its place.
        const auto rowHeight = mTakeList.getRowHeight();
        const auto wasInView = browse::rowInView(viewY, viewHeight, rowHeight, previousRow);

        mTakeList.getViewport()->setViewPosition(0, browse::viewAfterRebuild(viewY, viewHeight, rowHeight, previousRow,
                                                                              replaced ? -1 : selectRow));

        // Whole, not just in part; and a selection the view chose itself must be on screen.
        if (selectRow >= 0 && (replaced || wasInView))
            mTakeList.scrollToEnsureRowIsOnscreen(selectRow);
    }
    else if (selectRow >= 0)
        mTakeList.scrollToEnsureRowIsOnscreen(selectRow);

    mRebuilding = false;

    if (selectRow >= 0)
    {
        mSelectedIndex = mRows[(size_t) selectRow].entry;
        mSelectedFile = mEntries[(size_t) mSelectedIndex].audioFile;
    }
    else
    {
        mSelectedIndex = -1;
        mSelectedFile = File();
    }

    mTakeList.repaint();
    _selectionChanged();
}

void SampleLibraryView::_selectionChanged()
{
    _updateButtons();
    _requestPeaks();
    repaint(mDetailBounds);
    repaint(mPickedBounds);

    if (mSelectedFile != mReportedFile)
    {
        mReportedFile = mSelectedFile;

        if (onSelectionChanged)
            onSelectionChanged();
    }
}

void SampleLibraryView::_revealInTree(const Scope& inScope)
{
    // Where the scope lives has to be open, or the panel would be showing a place it cannot
    // point at. A month or year clicked is opened by the same rule: it is the scope's own row.
    if (inScope.kind == browse::ScopeKind::day)
    {
        mOpenYears.insert(inScope.value.substring(0, 4));
        mOpenMonths.insert(inScope.value.substring(0, 7));
    }
    else if (inScope.kind == browse::ScopeKind::month)
    {
        mOpenYears.insert(inScope.value.substring(0, 4));
        mOpenMonths.insert(inScope.value);
    }
    else if (inScope.kind == browse::ScopeKind::year)
    {
        mOpenYears.insert(inScope.value);
    }
}

void SampleLibraryView::_setScope(const Scope& inScope)
{
    mScope = inScope;

    // A search ignores the panel, so picking a place in the panel ends the search.
    if (mSearch.getText().isNotEmpty())
        mSearch.setText("", dontSendNotification);

    _revealInTree(inScope);
    _rebuildNav();
    _rebuildList(Scroll::top);

    if (const auto row = _navSelectedRow(); row >= 0)
        mNavList.scrollToEnsureRowIsOnscreen(row);
}

void SampleLibraryView::_stepScope(int inDirection)
{
    const auto next = browse::stepped(mScope, mTree, inDirection, mNow);

    if (next != mScope)
        _setScope(next);
}

void SampleLibraryView::_setTab(Tab inTab)
{
    mTab = inTab;

    for (int i = 0; i < numTabs; ++i)
        mTabButtons[i].setToggleState(i == (int) inTab, dontSendNotification);

    _rebuildNav();
    mNavList.getViewport()->setViewPosition(0, 0);
}

void SampleLibraryView::_syncFilterControls()
{
    mVideoButton.setToggleState(mFilters.videoOnly, dontSendNotification);
    mLengthButton.setButtonText(lengthButtonText(mFilters.length));

    // Like LENGTH, the chip says when it is doing something: how many tags are ticked.
    mTagsButton.setButtonText(mFilters.tags.isEmpty() ? String("TAGS") : "TAGS (" + String(mFilters.tags.size()) + ")");
}

void SampleLibraryView::_clearSearchAndFilters()
{
    // The scope goes too: "no takes match" in Today is cured by showing more than Today, and a
    // button that left the empty list as it was would be worse than none.
    mSearch.setText("", dontSendNotification);
    mFilters = {};
    mScope = { browse::ScopeKind::all, {} };
    _syncFilterControls();
    _rebuildNav();
    _rebuildList(Scroll::top);
}

void SampleLibraryView::_rememberSearch()
{
    const auto text = mSearch.getText().trim();

    if (text.isEmpty())
        return;

    mRecentSearches.removeString(text, true);
    mRecentSearches.insert(0, text);

    while (mRecentSearches.size() > recentSearchLimit)
        mRecentSearches.remove(mRecentSearches.size() - 1);
}

//==============================================================================
// Derived state.

bool SampleLibraryView::_searching() const
{
    return mSearch.getText().trim().isNotEmpty();
}

int SampleLibraryView::_topRow() const
{
    const auto* viewport = mTakeList.getViewport();

    if (viewport == nullptr || mRows.empty())
        return 0;

    return jlimit(0, (int) mRows.size() - 1, viewport->getViewPositionY() / takeRowHeight);
}

bool SampleLibraryView::_rowShowsDay(int inRow) const
{
    if (! isPositiveAndBelow(inRow, (int) mRows.size()))
        return false;

    // Sorted by anything but date there are no bands: each row carries its own short date.
    return ! mBanded || mRows[(size_t) inRow].bandFirst || inRow == _topRow();
}

int SampleLibraryView::_navSelectedRow() const
{
    if (_searching())
        return -1;

    for (int i = 0; i < (int) mNavRows.size(); ++i)
        if (mNavRows[(size_t) i].scope == mScope)
            return i;

    return -1;
}

int SampleLibraryView::_sameTitleCount(int inEntry) const
{
    if (! isPositiveAndBelow(inEntry, (int) mInfos.size()))
        return 0;

    const auto& title = mInfos[(size_t) inEntry].title;
    int count = 0;

    for (const auto& info : mInfos)
        if (info.title == title)
            ++count;

    return count;
}

void SampleLibraryView::_emptyLines(String& outFirst, String& outSecond, bool& outCanClear) const
{
    outSecond = {};
    outCanClear = false;

    if (mEntries.empty())
    {
        outFirst = "No takes yet. Record something and it lands here.";
        return;
    }

    outFirst = "No takes match.";
    outCanClear = true;

    StringArray narrowing;

    if (_searching())
        narrowing.add("the search \"" + mSearch.getText().trim() + "\"");
    else if (mScope.kind != browse::ScopeKind::all)
        narrowing.add(browse::scopeName(mScope, mNow));

    if (mFilters.videoOnly)
        narrowing.add("the VIDEO filter");

    if (mFilters.length != browse::LengthBand::any)
        narrowing.add("the length filter (" + lengthMenuText(mFilters.length).toLowerCase() + ")");

    if (mFilters.tags.size() > 0)
        narrowing.add("the tag filter (" + mFilters.tags.joinIntoString(", ") + ")");

    if (narrowing.size() > 0)
        outSecond = "Narrowed by " + narrowing.joinIntoString(", ") + ".";
}

void SampleLibraryView::_updateChrome()
{
    const auto searching = _searching();
    const auto count = (int) mRows.size();

    mHeadingName = searching ? "Search: \"" + mSearch.getText().trim() + "\"" : browse::scopeName(mScope, mNow);
    mHeadingCount = dotSeparator() + takesText(count);

    const auto arrows = browse::canStep(mScope) && ! searching;
    mOlderButton.setVisible(arrows);
    mNewerButton.setVisible(arrows);

    if (arrows)
    {
        mOlderButton.setEnabled(browse::stepped(mScope, mTree, +1, mNow) != mScope);
        mNewerButton.setEnabled(browse::stepped(mScope, mTree, -1, mNow) != mScope);
    }

    mShowAllButton.setVisible(mScope.kind != browse::ScopeKind::all || searching);
    mClearFiltersButton.setVisible(mFilters.any());

    mLengthButton.setButtonText(lengthButtonText(mFilters.length));
    _syncFilterControls();
    mSortButton.setButtonText("SORT: " + sortMenuText(mSort).toUpperCase());

    String first, second;
    auto canClear = false;
    _emptyLines(first, second, canClear);

    mEmptyState.clearButton.setVisible(canClear);
    mEmptyState.setVisible(mRows.empty());
    mEmptyState.repaint();

    mNavList.repaint();
    _layoutHeading();
    repaint();
}

void SampleLibraryView::_updateButtons()
{
    const auto have = mSelectedIndex >= 0;

    mTranscribeButton.setEnabled(have && mTranscribeAllowed);
    mRevealButton.setEnabled(have);
    mDeleteButton.setEnabled(have);

    const auto same = have ? _sameTitleCount(mSelectedIndex) : 0;

    mAllOfThisButton.setButtonText("ALL " + String(same) + " TAKES OF THIS");
    mAllOfThisButton.setVisible(mWide && same > 1);

    // Under the list in place of the pills, so it is there only when the pane is not.
    mTakeTagsButton.setVisible(! mWide);
    mTakeTagsButton.setEnabled(_canTag());
    mTakeTagsButton.setTooltip(! have ? String("Pick a take to tag it")
                                      : _canTag() ? String("Tag this take")
                                                  : String("This take has no sidecar file, so it cannot be tagged"));

    _rebuildPills();
}

bool SampleLibraryView::_canTag() const
{
    const auto* entry = selectedEntry();

    // The sidecar is where tags live; a take scanned without one has nowhere to keep them. A
    // sidecar deleted since the scan is caught by the write, which then says it failed.
    return entry != nullptr && entry->sidecarFile != File();
}

void SampleLibraryView::_rebuildPills()
{
    const auto* entry = selectedEntry();

    // The five, then any other tag the take carries, so an unknown tag can be taken off too. No
    // more pills than two lines of the pane could ever show: the rest would be built, kept up to
    // date on every refresh, and never drawn.
    StringArray names;

    if (entry != nullptr)
        names = quarry::sampler::taketags::controlNames(entry->tags, pillLimit);

    auto same = names.size() == (int) mPills.size();

    for (int i = 0; same && i < names.size(); ++i)
        same = mPills[(size_t) i]->tagName == names[i];

    if (! same)
    {
        // Often reached from inside one of these pills' own click handler (taking an unknown tag
        // off removes its pill), so the old ones are hidden now and destroyed on the next turn of
        // the message loop, after that handler has returned.
        auto retired = std::make_shared<std::vector<std::unique_ptr<TagPill>>>(std::move(mPills));
        mPills.clear();

        for (auto& old : *retired)
            old->setVisible(false);

        MessageManager::callAsync([retired]() {});

        for (const auto& name : names)
        {
            auto pill = std::make_unique<TagPill>(name, tagColour(name));
            pill->onClick = [this, name]() { _toggleTag(name); };
            addAndMakeVisible(*pill);
            mPills.push_back(std::move(pill));
        }
    }

    const auto canTag = _canTag();

    for (auto& pill : mPills)
    {
        pill->on = entry != nullptr && quarry::sampler::taketags::has(entry->tags, pill->tagName);
        pill->setEnabled(canTag);
        pill->setTitle(pill->tagName + (pill->on ? ", on" : ", off"));
        pill->setTooltip(! canTag ? String("This take has no sidecar file, so it cannot be tagged")
                                  : pill->on ? "Click to take the " + pill->tagName + " tag off this take"
                                             : "Click to tag this take " + pill->tagName);
        pill->repaint();
    }

    _layoutPills();
}

void SampleLibraryView::_layoutPills()
{
    const auto font = UIDefines::ROW_META_FONT();

    auto x = mDetailTags.getX();
    auto line = 0;

    for (auto& pill : mPills)
    {
        if (! mWide || mDetailTags.isEmpty())
        {
            pill->setVisible(false);
            continue;
        }

        const auto wanted = GlyphArrangement::getStringWidthInt(font, pill->tagName) + 24;
        const auto width = jlimit(44, jmin(100, mDetailTags.getWidth()), wanted);

        if (x > mDetailTags.getX() && x + width > mDetailTags.getRight())
        {
            ++line;
            x = mDetailTags.getX();
        }

        // Two lines is all the pane has room for. A take with more tags than that keeps them (the
        // row's dots still show them); the pills that do not fit are not drawn.
        if (line >= 2)
        {
            pill->setVisible(false);
            continue;
        }

        pill->setBounds(x, mDetailTags.getY() + line * hitHeight, width, hitHeight);
        pill->setVisible(true);
        x += width + pillGap;
    }
}

void SampleLibraryView::_toggleTag(const String& inName)
{
    const auto* entry = selectedEntry();

    if (entry == nullptr || ! _canTag())
        return;

    // Copied before the change: it is what the page puts back if the write fails, and the
    // reference above would point at the changed entry once _applyTags has run.
    const auto before = *entry;
    const auto after = quarry::sampler::taketags::toggled(entry->tags, inName);
    const auto on = quarry::sampler::taketags::has(after, inName);

    _applyTags(mSelectedIndex, after);

    if (onTagToggled)
        onTagToggled(before, inName, on);
}

void SampleLibraryView::_applyTags(int inIndex, const StringArray& inTags)
{
    if (! isPositiveAndBelow(inIndex, (int) mEntries.size()))
        return;

    auto& entry = mEntries[(size_t) inIndex];
    entry.tags = quarry::sampler::taketags::normalise(inTags);
    entry.searchText = quarry::sampler::SampleLibrary::searchTextFor(entry);

    // The take being ticked may no longer belong in the scope or filter it is being looked at
    // through. It is held in the list, picked, until the selection or the query changes.
    if (entry.audioFile == mSelectedFile)
        mPinnedFile = entry.audioFile;

    _rebuildNav();
    _rebuildList(Scroll::keep);
}

//==============================================================================
// Menus.

void SampleLibraryView::_showWordsMenu()
{
    PopupMenu menu;

    const auto recent = mRecentSearches;
    const auto common = browse::commonWords(mEntries, commonWordLimit);

    if (recent.size() > 0)
    {
        menu.addSectionHeader("Recent searches");

        for (int i = 0; i < recent.size(); ++i)
            menu.addItem(menuRecentBase + i, recent[i]);
    }

    if (! common.empty())
    {
        menu.addSectionHeader("Common in your titles");

        for (size_t i = 0; i < common.size(); ++i)
            menu.addItem(menuWordBase + (int) i, common[i].label + "  (" + String(common[i].count) + ")");
    }

    if (recent.isEmpty() && common.empty())
        menu.addItem(menuNothing, "Nothing to suggest yet", false, false);

    Component::SafePointer<SampleLibraryView> safe(this);

    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&mWordsButton),
                       [safe, recent, common](int inResult) {
                           if (safe == nullptr || inResult < menuRecentBase)
                               return;

                           if (inResult >= menuWordBase)
                           {
                               const auto index = (size_t) (inResult - menuWordBase);

                               if (index >= common.size())
                                   return;

                               // A word is added to what is there, so words build up a search.
                               auto text = safe->mSearch.getText().trim();
                               text = text.isEmpty() ? common[index].label : text + " " + common[index].label;
                               safe->mSearch.setText(text, true);
                           }
                           else
                           {
                               const auto index = inResult - menuRecentBase;

                               if (index < recent.size())
                                   safe->mSearch.setText(recent[index], true);
                           }
                       });
}

void SampleLibraryView::_showLengthMenu()
{
    PopupMenu menu;

    const browse::LengthBand bands[4] = { browse::LengthBand::any, browse::LengthBand::underHalfMinute,
                                          browse::LengthBand::halfToFiveMinutes,
                                          browse::LengthBand::overFiveMinutes };

    for (int i = 0; i < 4; ++i)
        menu.addItem(i + 1, lengthMenuText(bands[i]), true, mFilters.length == bands[i]);

    Component::SafePointer<SampleLibraryView> safe(this);

    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&mLengthButton), [safe, bands](int inResult) {
        if (safe == nullptr || inResult < 1 || inResult > 4)
            return;

        safe->mFilters.length = bands[inResult - 1];
        safe->_syncFilterControls();
        safe->_rebuildNav();
        safe->_rebuildList(Scroll::top);
    });
}

void SampleLibraryView::_showSortMenu()
{
    PopupMenu menu;

    const browse::Sort orders[4] = { browse::Sort::newest, browse::Sort::oldest, browse::Sort::longest,
                                     browse::Sort::name };

    for (int i = 0; i < 4; ++i)
        menu.addItem(i + 1, sortMenuText(orders[i]), true, mSort == orders[i]);

    Component::SafePointer<SampleLibraryView> safe(this);

    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&mSortButton), [safe, orders](int inResult) {
        if (safe == nullptr || inResult < 1 || inResult > 4)
            return;

        // To the picked take, not to the top: the order changed, what is picked did not, and
        // DELETE must not be left aimed at a row that scrolled out of sight.
        safe->mSort = orders[inResult - 1];
        safe->_rebuildList(Scroll::toSelection);
    });
}

void SampleLibraryView::_showTagFilterMenu()
{
    namespace tt = quarry::sampler::taketags;

    // The five, then any other tag in use in the library, then any ticked one that is no longer
    // used anywhere, so a tick can always be undone.
    StringArray names;

    for (const auto& group : browse::tagGroups(mEntries, {}))
        if (! group.untagged)
            names.add(group.label);

    for (const auto& ticked : mFilters.tags)
        names.addIfNotAlreadyThere(ticked, true);

    PopupMenu menu;

    for (int i = 0; i < names.size(); ++i)
        menu.addItem(menuTagBase + i, names[i], true, tt::has(mFilters.tags, names[i]));

    if (! mFilters.tags.isEmpty())
    {
        menu.addSeparator();
        menu.addItem(menuClearTags, "Clear");
    }

    Component::SafePointer<SampleLibraryView> safe(this);

    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&mTagsButton), [safe, names](int inResult) {
        if (safe == nullptr)
            return;

        if (inResult == menuClearTags)
            safe->mFilters.tags.clear();
        else if (inResult >= menuTagBase && inResult - menuTagBase < names.size())
            safe->mFilters.tags = tt::toggled(safe->mFilters.tags, names[inResult - menuTagBase]);
        else
            return;

        safe->_syncFilterControls();
        safe->_rebuildNav();
        safe->_rebuildList(Scroll::top);
    });
}

void SampleLibraryView::_showTakeTagsMenu()
{
    namespace tt = quarry::sampler::taketags;

    const auto* entry = selectedEntry();

    if (entry == nullptr || ! _canTag())
        return;

    const auto names = tt::controlNames(entry->tags, menuTagLimit);

    PopupMenu menu;

    for (int i = 0; i < names.size(); ++i)
        menu.addItem(menuTagBase + i, names[i], true, tt::has(entry->tags, names[i]));

    Component::SafePointer<SampleLibraryView> safe(this);

    // The menu is for this take. If another is selected by the time an item is chosen (a download
    // landing selects the new take), the choice is dropped, not applied to the newcomer.
    const auto take = entry->audioFile;

    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&mTakeTagsButton), [safe, names, take](int inResult) {
        if (safe != nullptr && safe->mSelectedFile == take && inResult >= menuTagBase && inResult - menuTagBase < names.size())
            safe->_toggleTag(names[inResult - menuTagBase]);
    });
}

void SampleLibraryView::_dropReleasedTakeSoon(int inTriesLeft)
{
    Component::SafePointer<SampleLibraryView> safe(this);

    Timer::callAfterDelay(40, [safe, inTriesLeft]() {
        if (safe == nullptr)
            return;

        // Not under a held button: the rows would move beneath the click, and a drag begun on
        // one take could end up carrying its neighbour. Asked of the system, because a drag out
        // to another application is not reported here.
        if (inTriesLeft > 0 && ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown())
        {
            safe->_dropReleasedTakeSoon(inTriesLeft - 1);
            return;
        }

        auto& list = safe->mTakeList;
        const auto before = list.getSelectedRow();

        safe->_rebuildList(Scroll::keep);

        // If the take that left was above the picked one, the view moves up with it, so the
        // picked row is still where the pointer is.
        const auto after = list.getSelectedRow();

        if (after >= 0 && after < before)
            if (auto* viewport = list.getViewport())
                viewport->setViewPosition(0, jmax(0, viewport->getViewPositionY() - (before - after) * list.getRowHeight()));
    });
}

//==============================================================================
// A pill on the picked take.

SampleLibraryView::TagPill::TagPill(const String& inName, Colour inColour)
    : Button(inName), tagName(inName), colour(inColour)
{
}

void SampleLibraryView::TagPill::paintButton(Graphics& g, bool inOver, bool inDown)
{
    // The component is the full hit height; the pill is the shorter shape drawn in the middle.
    const auto pill = getLocalBounds().toFloat().withSizeKeepingCentre((float) getWidth(), (float) pillHeight);
    const auto radius = pill.getHeight() * 0.5f;
    const auto fade = isEnabled() ? 1.0f : 0.4f;

    if (on)
    {
        g.setColour((inOver || inDown ? colour.brighter(0.15f) : colour).withMultipliedAlpha(fade));
        g.fillRoundedRectangle(pill, radius);

        g.setColour(textOnTag(tagName).withMultipliedAlpha(fade));
    }
    else
    {
        if (inOver || inDown)
        {
            g.setColour(colour.withAlpha(0.18f * fade));
            g.fillRoundedRectangle(pill, radius);
        }

        g.setColour(colour.withMultipliedAlpha(fade));
        g.drawRoundedRectangle(pill.reduced(0.75f), radius, 1.5f);

        g.setColour(TEXT_MAIN.withMultipliedAlpha(fade));
    }

    g.setFont(UIDefines::ROW_META_FONT());
    g.drawText(tagName, pill.toNearestInt().reduced(8, 0), Justification::centred, true);

    if (quarry::lnf::shouldShowFocus(*this))
        quarry::lnf::focusRing(g, pill, radius, okstudio::obsidian::accentOf(*this).base);
}

//==============================================================================
// Pictures and peaks. Read off the message thread; the message thread only ever sees finished
// results. Each publish goes through a SafePointer, made here and not on the pool's thread.

Image SampleLibraryView::_picture(ImageCache& ioCache, const File& inFile)
{
    if (inFile == File())
        return {};

    const auto key = inFile.getFullPathName();

    if (const auto found = ioCache.images.find(key); found != ioCache.images.end())
        return found->second;

    // Asked for once: a load in flight, or one that failed, is not asked for again.
    if (ioCache.failed.count(key) > 0 || ioCache.pending.count(key) > 0)
        return {};

    ioCache.pending.insert(key);

    const auto large = &ioCache == &mLarge;
    const auto maxWidth = ioCache.maxWidth;
    const auto maxHeight = ioCache.maxHeight;

    Component::SafePointer<SampleLibraryView> safe(this);

    mImagePool.addJob([safe, inFile, key, large, maxWidth, maxHeight]() {
        // A screenshot is a few megabytes. Anything far beyond that is not one, and decoding it
        // would hold the one picture thread while every other row waits.
        Image image;

        if (inFile.getSize() <= maxPictureBytes)
            image = ImageFileFormat::loadFrom(inFile);

        if (image.isValid())
            image = fitWithin(image, maxWidth, maxHeight);

        MessageManager::callAsync([safe, key, large, image]() {
            if (safe != nullptr)
                safe->_imageArrived(large, key, image);
        });
    });

    return {};
}

void SampleLibraryView::_imageArrived(bool inLarge, const String& inKey, const Image& inImage)
{
    auto& cache = inLarge ? mLarge : mThumbs;

    cache.pending.erase(inKey);

    if (inImage.isValid())
    {
        cache.images[inKey] = inImage;
        cache.order.push_back(inKey);

        // Oldest out first. Simple, and a take scrolled back to is just loaded again.
        while (cache.images.size() > cache.cap && ! cache.order.empty())
        {
            cache.images.erase(cache.order.front());
            cache.order.pop_front();
        }
    }
    else
    {
        cache.failed.insert(inKey);
    }

    if (inLarge)
        repaint(mDetailPicture);
    else
        mTakeList.repaint();
}

void SampleLibraryView::_requestPeaks()
{
    if (mSelectedIndex < 0)
        return;

    const auto file = mEntries[(size_t) mSelectedIndex].audioFile;
    const auto key = file.getFullPathName();

    // Already drawn, or already being read: every rebuild of the list comes through here, and a
    // keystroke in the search box must not restart the job for the take that is still selected.
    if (_peaksFor(key) != nullptr || key == mPeaksInFlight)
        return;

    mPeaksInFlight = key;

    // A request for a different take makes the ones before it stale. A person arrowing down a
    // list asks for a dozen waveforms and wants one of them.
    const auto generation = ++(*mPeaksGeneration);

    Component::SafePointer<SampleLibraryView> safe(this);

    // The counter is shared, not reached through `this`: the job reads it on the pool's thread,
    // and must be able to do so even if the view has gone by then.
    mPeaksPool.addJob([current = mPeaksGeneration, safe, file, key, generation]() {
        std::vector<float> peaks;
        auto computed = false;

        {
            AudioFormatManager formats;
            formats.registerBasicFormats();

            const std::unique_ptr<AudioFormatReader> reader(formats.createReaderFor(file));

            if (reader == nullptr || reader->lengthInSamples <= 0)
            {
                // Unreadable for now: missing, locked, or still being finished by the recorder.
                // Nothing is kept, so the next time the take is looked at it is tried again.
            }
            else
            {
                const auto length = reader->lengthInSamples;
                AudioBuffer<float> buffer((int) jmax(1u, reader->numChannels), peakFramesPerBucket);

                peaks.assign((size_t) peakBuckets, 0.0f);
                auto aborted = false;

                for (int bucket = 0; bucket < peakBuckets; ++bucket)
                {
                    auto* job = ThreadPoolJob::getCurrentThreadPoolJob();

                    if (current->load() != generation || (job != nullptr && job->shouldExit()))
                    {
                        aborted = true;
                        break;
                    }

                    // The start of each bucket stands for all of it: the strip is a sketch of the
                    // take's shape, and reading every sample of a long one is what it must not do.
                    const auto start = length * bucket / peakBuckets;
                    const auto end = length * (bucket + 1) / peakBuckets;
                    // std::clamp and not jmin/jmax: naming the 64-bit type on those brings JUCE's
                    // SIMD overloads into the running, which GCC then fails to build.
                    const auto frames = (int) std::clamp<juce::int64>(end - start, 1, peakFramesPerBucket);

                    buffer.clear();
                    reader->read(&buffer, 0, frames, start, true, true);

                    float peak = 0.0f;

                    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                        peak = jmax(peak, buffer.getMagnitude(channel, 0, frames));

                    peaks[(size_t) bucket] = peak;
                }

                if (! aborted)
                {
                    // Scaled so a quiet take is still a shape, but not so far that a take of
                    // hiss is drawn as a loud one.
                    const auto loudest = jmax(0.05f, *std::max_element(peaks.begin(), peaks.end()));

                    for (auto& peak : peaks)
                        peak = jmin(1.0f, peak / loudest);

                    computed = true;
                }
            }
        }

        MessageManager::callAsync([safe, key, peaks = std::move(peaks), computed]() mutable {
            if (safe != nullptr)
                safe->_peaksArrived(key, std::move(peaks), computed);
        });
    });
}

const std::vector<float>* SampleLibraryView::_peaksFor(const String& inKey) const
{
    for (const auto& entry : mPeaks)
        if (entry.key == inKey)
            return &entry.peaks;

    return nullptr;
}

void SampleLibraryView::_peaksArrived(const String& inKey, std::vector<float> inPeaks, bool inComputed)
{
    // Only the newest request is in flight; an older job reporting in late leaves that alone.
    if (inKey == mPeaksInFlight)
        mPeaksInFlight = {};

    // An abandoned job, or a file that could not be read, publishes nothing worth keeping.
    if (! inComputed || _peaksFor(inKey) != nullptr)
        return;

    mPeaks.push_back({ inKey, std::move(inPeaks) });

    while (mPeaks.size() > peakCacheSize)
        mPeaks.pop_front();

    repaint(mDetailWave);
}

//==============================================================================
// The navigation list's model.

int SampleLibraryView::NavModel::getNumRows()
{
    return (int) owner.mNavRows.size();
}

void SampleLibraryView::NavModel::paintListBoxItem(int row, Graphics& g, int width, int height, bool)
{
    owner._paintNavRow(g, row, width, height);
}

void SampleLibraryView::NavModel::listBoxItemClicked(int row, const MouseEvent& event)
{
    if (! isPositiveAndBelow(row, getNumRows()))
        return;

    // Copied: both branches rebuild the rows this would otherwise point into.
    const auto navRow = owner.mNavRows[(size_t) row];

    // The arrow only folds. Nothing else about the view moves.
    if (navRow.foldable && event.x >= navRow.indent && event.x < navRow.indent + foldZoneWidth)
    {
        auto& openSet = navRow.kind == NavRow::Kind::year ? owner.mOpenYears : owner.mOpenMonths;

        if (navRow.open)
            openSet.erase(navRow.scope.value);
        else
            openSet.insert(navRow.scope.value);

        owner._rebuildNav();
        return;
    }

    owner._setScope(navRow.scope);
}

String SampleLibraryView::NavModel::getNameForRow(int row)
{
    if (! isPositiveAndBelow(row, getNumRows()))
        return {};

    const auto& navRow = owner.mNavRows[(size_t) row];
    return navRow.label + ", " + takesText(navRow.count);
}

String SampleLibraryView::NavModel::getTooltipForRow(int row)
{
    if (! isPositiveAndBelow(row, getNumRows()))
        return {};

    // Long names are elided in the row; the whole of one is here.
    const auto& navRow = owner.mNavRows[(size_t) row];
    return navRow.kind == NavRow::Kind::group ? navRow.label : String();
}

//==============================================================================
// The take list's model.

int SampleLibraryView::TakeModel::getNumRows()
{
    return (int) owner.mRows.size();
}

void SampleLibraryView::TakeModel::paintListBoxItem(int row, Graphics& g, int width, int height, bool isSelected)
{
    owner._paintTakeRow(g, row, width, height, isSelected);
}

void SampleLibraryView::TakeModel::listBoxItemClicked(int row, const MouseEvent& event)
{
    if (! isPositiveAndBelow(row, getNumRows()))
        return;

    // A click on a day's name goes to that day; the press that made it has already selected the
    // row, and the day contains it, so the selection survives the change of scope.
    if (event.x < gutterWidth && owner._rowShowsDay(row))
    {
        const auto day = owner.mInfos[(size_t) owner.mRows[(size_t) row].entry].dayKey;
        owner._setScope({ browse::ScopeKind::day, day });
    }
}

void SampleLibraryView::TakeModel::selectedRowsChanged(int lastRowSelected)
{
    if (owner.mRebuilding)
        return;

    if (! isPositiveAndBelow(lastRowSelected, getNumRows()))
    {
        // A list that has a take selected keeps one: a click on the blank below the last row, or
        // a modifier click, must not leave the detail pane describing something not highlighted.
        for (int i = 0; i < getNumRows(); ++i)
            if (owner.mEntries[(size_t) owner.mRows[(size_t) i].entry].audioFile == owner.mSelectedFile)
            {
                owner.mTakeList.selectRow(i, true, true);
                return;
            }

        return;
    }

    owner.mSelectedIndex = owner.mRows[(size_t) lastRowSelected].entry;
    owner.mSelectedFile = owner.mEntries[(size_t) owner.mSelectedIndex].audioFile;

    // Picking another take lets go of the one that was being held in the list. It leaves once
    // the click is over and not now, because rebuilding here would move the rows under it; left
    // until some later rebuild, it would stay listed (and selectable) in a view it no longer
    // belongs to, one more row than the panel's count.
    if (owner.mPinnedFile != File() && owner.mSelectedFile != owner.mPinnedFile)
    {
        owner.mPinnedFile = File();
        owner._dropReleasedTakeSoon(250);
    }

    owner._selectionChanged();
}

void SampleLibraryView::TakeModel::listWasScrolled()
{
    // The day named at the top of the view follows the scroll.
    if (owner.mBanded)
        owner.mTakeList.repaint();
}

var SampleLibraryView::TakeModel::getDragSourceDescription(const SparseSet<int>& rowsToDescribe)
{
    if (rowsToDescribe.size() != 1 || ! isPositiveAndBelow(rowsToDescribe[0], getNumRows()))
        return {};

    return quarry::sampler::takeDragDescription(
        owner.mEntries[(size_t) owner.mRows[(size_t) rowsToDescribe[0]].entry].audioFile);
}

String SampleLibraryView::TakeModel::getNameForRow(int row)
{
    if (! isPositiveAndBelow(row, getNumRows()))
        return {};

    const auto index = (size_t) owner.mRows[(size_t) row].entry;

    return owner.mInfos[index].title + ", " + browse::whenText(owner.mEntries[index].capturedAt, owner.mNow) + ", "
         + owner.mInfos[index].length;
}

String SampleLibraryView::TakeModel::getTooltipForRow(int row)
{
    if (! isPositiveAndBelow(row, getNumRows()))
        return {};

    return owner.mInfos[(size_t) owner.mRows[(size_t) row].entry].title;
}
