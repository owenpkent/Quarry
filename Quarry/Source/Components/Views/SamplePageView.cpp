//
// The Sample page.
//

#include "SamplePageView.h"

#include "QuarryLookAndFeel.h"

#if JUCE_WINDOWS

#include "NnId.h"
#include "QuarryTooltips.h"
#include "SourceAudioManager.h"
#include "TakeNaming.h"
#include "TranscriptionManager.h"
#include "Views/UrlDrop.h"
#include <okstudio/Obsidian.h>

#include <algorithm>
#include <optional>

// Last, deliberately: these drag in the Windows audio headers. Everything below them pays
// for it, which is why this file spells out juce::Rectangle and reaches for
// Colours::transparentBlack: windows.h declares a Rectangle() that makes the unqualified
// name ambiguous, and wingdi.h defines TRANSPARENT as the integer 1, which turns
// UIDefines' colour of that name into a number halfway through an argument list.
#include "Sampler/SampleMath.h"
#include "Sampler/SampleRecorder.h"
#include "Sampler/ScreenRecorder.h"
#include "Sampler/TakeDrag.h"
#include <okstudio/WasapiProcessLoopback.h>

using okstudio::capture::WasapiProcessLoopback;

namespace
{
constexpr int rowHeight = 34; // The line's minimum hit target. Nothing here is smaller.

constexpr int buttonHeight = 36;

/** A list that moves about one row per wheel notch. JUCE scrolls 14 steps per unit of wheel
    and a Windows notch is 0.23 of a unit, so with its step of one row height a notch jumped
    more than three rows. ListBox puts that step back on every resize, so it is set after. */
class OneRowWheelList : public ListBox
{
public:
    using ListBox::ListBox;

    void resized() override
    {
        ListBox::resized();

        if (auto* viewport = getViewport())
            viewport->setSingleStepSizes(20, jmax(1, getRowHeight() / 3));
    }
};

/** The "with picture" switch, in the rail above the meter and in the narrow window under the
    chooser. The line's minimum hit target, like every other row. */
constexpr int pictureButtonHeight = 34;
constexpr int switchGap = 8;

/** The record button, which is the one thing this page is for and is sized to say so. */
constexpr int primaryButtonHeight = 46;

/** Wide enough for an application name and its meter, and no wider: everything past that
    belongs to the library, which is the half that actually grows. */
constexpr int railWidth = 340;
constexpr int columnGap = 14;
constexpr int headerHeight = 34;

/** The narrow window, which is the whole page when the captures are away: a dropdown, what is
    arriving, what is happening, and the one button. Sized to that and nothing more. */
constexpr int chooserHeight = 32;
constexpr int meterHeight = 14;
constexpr int capturesButtonHeight = 24;
constexpr int narrowWidth = 300;

/** The gutter an application's name sits in, to the left of its windows' titles.

    Wide enough for the names that actually turn up. It was 64, which truncated
    "wallpaper32" to "wallpaper..." and left a three-window group labelled with an
    ellipsis, which is the one thing the gutter exists to say. The titles pay for the
    extra, and they are already the wider column. */
constexpr int appGutterWidth = 78;

/** Where the group rule sits inside that gutter: far enough off the title to read as a
    margin rather than as an underline for the text beside it. */
constexpr int appGutterRuleInset = 6;

/** The level meter's column in a source row.

    It was 80, which is a quarter of the rail spent on a bar that is empty on most rows,
    while the window title next to it had about 150px and was truncating to nothing. The
    meter only has to show that something is playing and roughly how loud; the title has to
    be read. */
constexpr int meterColumnWidth = 44;

/** Two lines of it, because the one about an unsupported Windows is a sentence. */
constexpr int statusHeight = 34;

const String firstNotice = "Pick an application, then record.";

/** What the status line says when the picked window is no longer in the list. */
const String closedNotice = "The window you picked closed. Pick another.";
const String menuChangedNotice = "That item closed or changed while the menu was open. Pick again.";

/** The application's name as it is read, rather than as the process table spells it. The
    extension is not something anyone picking a source is choosing between. */
String appLabel(const String& processName)
{
    return processName.endsWithIgnoreCase(".exe") ? processName.dropLastCharacters(4)
                                                  : processName;
}

/** A meter that reads as a level rather than as a bar chart, matching the SOURCE strip. */
void drawMeter(Graphics& g, juce::Rectangle<int> bounds, float level, Colour fill)
{
    g.setColour(PANEL_BOT);
    g.fillRoundedRectangle(bounds.toFloat(), 2.0f);

    const auto filled = jlimit(0.0f, 1.0f, level);

    if (filled > 0.001f)
    {
        auto lit = bounds.toFloat().withWidth(bounds.toFloat().getWidth() * filled);
        g.setColour(fill);
        g.fillRoundedRectangle(lit, 2.0f);
    }
}

/** The record meter: one lane per side.

    Two lanes rather than one, because a single bar cannot tell a centred signal from one
    that has quietly lost a channel, and losing a channel is exactly the failure worth seeing
    before a take rather than after it. */
void drawStereoMeter(Graphics& g, juce::Rectangle<int> bounds, const float* levels, Colour fill)
{
    const auto lane = (bounds.getHeight() - 2) / 2;

    if (lane < 1)
        return;

    for (int side = 0; side < 2; ++side)
        drawMeter(g, bounds.withHeight(lane).withY(bounds.getY() + side * (lane + 2)),
                  levels[side], fill);
}
} // namespace

//==============================================================================
SamplePageView::SamplePageView(QuarryAudioProcessor& inProcessor)
    : mProcessor(inProcessor)
{
    mRecorder = std::make_unique<quarry::sampler::SampleRecorder>();
    mScreen = std::make_unique<quarry::sampler::ScreenRecorder>();

    // Asked once: the label that uses it is painted on every tick.
    mHostName = File::getSpecialLocation(File::hostApplicationPath).getFileNameWithoutExtension();

    if (mHostName.isEmpty())
        mHostName = "this host";

    mSourceList = std::make_unique<OneRowWheelList>("Sources", this);
    mSourceList->setRowHeight(rowHeight);
    mSourceList->setColour(ListBox::backgroundColourId, PANEL_BOT);
    mSourceList->setColour(ListBox::outlineColourId, Colours::transparentBlack);
    addAndMakeVisible(*mSourceList);

    mSourceFilter = std::make_unique<TextEditor>("Filter sources");
    mSourceFilter->setTextToShowWhenEmpty("filter windows", TEXT_DIM);
    mSourceFilter->setColour(TextEditor::backgroundColourId, PANEL_BOT);
    mSourceFilter->setColour(TextEditor::textColourId, TEXT_MAIN);
    mSourceFilter->setColour(TextEditor::outlineColourId, Colours::transparentBlack);
    mSourceFilter->onTextChange = [this]() { _applySourceFilter(false); }; // An edit always rebuilds.
    addAndMakeVisible(*mSourceFilter);

    // The same choice the list offers, for the window that has no room for a list. Added as a
    // child component rather than made visible: only one of the two is ever on screen.
    mSourceChooser = std::make_unique<PickChooser>("Source");
    mSourceChooser->setTextWhenNothingSelected(SourceOrder::chooserPrompt(SourceOrder::PickState::none));
    mSourceChooser->setTextWhenNoChoicesAvailable("No windows open");
    mSourceChooser->stillThere = [this](const SourceOrder::SourcePick& inPick) { return _pickIsLive(inPick); };
    mSourceChooser->onChoice = [this](const SourceOrder::MenuChoice& inChoice) { _chooserChoice(inChoice); };
    addChildComponent(*mSourceChooser);

    mStatusTip.text = [this]() {
        const auto said = mDownloadNote.resolve(mStatusText);
        return mStatusDetails.isNotEmpty() && said == mStatusDetailsFor ? said + "\n" + mStatusDetails : said;
    };
    addAndMakeVisible(mStatusTip);

    mRecordButton = std::make_unique<TextButton>("RECORD");
    quarry::lnf::setRole(*mRecordButton, quarry::lnf::Role::primary);
    mRecordButton->onClick = [this]() { _toggleRecording(); };
    mRecordButton->setTooltip("Start or stop recording (Space)");
    addAndMakeVisible(*mRecordButton);

    mFixVolumeButton = std::make_unique<TextButton>("SET TO 100%");
    mFixVolumeButton->setColour(TextButton::buttonColourId, CONTROL_BG);
    mFixVolumeButton->setColour(TextButton::textColourOffId, TEXT_MAIN);
    mFixVolumeButton->onClick = [this]() { _fixSelectedVolume(); };
    addAndMakeVisible(*mFixVolumeButton);

    // An on/off switch (quarry::lnf::setSwitch). The whole row is the hit target. Remembered between
    // launches, and only changeable between takes (see _updateEnablements).
    mPictureButton = std::make_unique<ToggleButton>("Record the picture");
    quarry::lnf::setSwitch(*mPictureButton);
    mPictureButton->setTitle("Record the picture too");
    mPictureButton->setTooltip("Also record the window's picture to an mp4 next to the wav");
    mPictureButton->setToggleState(TakeNaming::samplePicture(mProcessor.getValueTree()), dontSendNotification);
    mPictureButton->onClick = [this]() {
        mProcessor.getValueTree().setProperty(NnId::SamplePictureId, mPictureButton->getToggleState(), nullptr);
    };
    addAndMakeVisible(*mPictureButton);

    mSplitButton = std::make_unique<ToggleButton>("Split when title changes");
    quarry::lnf::setSwitch(*mSplitButton);
    mSplitButton->setTitle("Split when the title changes");
    mSplitButton->setToggleState(TakeNaming::sampleSplitTitle(mProcessor.getValueTree()), dontSendNotification);
    mSplitButton->onClick = [this]() {
        mProcessor.getValueTree().setProperty(NnId::SampleSplitTitleId, mSplitButton->getToggleState(), nullptr);
    };
    addAndMakeVisible(*mSplitButton);

    // Text, not a filled button: where captures are kept is a setting, and it was sitting at
    // the same visual weight as the list it describes. The path is on the tooltip, which is
    // where a fact you need once belongs.
    mFolderButton = std::make_unique<TextButton>("change folder");
    quarry::lnf::setRole(*mFolderButton, quarry::lnf::Role::quiet);
    mFolderButton->setTitle("Change folder");
    mFolderButton->onClick = [this]() { _chooseFolder(); };
    addAndMakeVisible(*mFolderButton);

    //==========================================================================
    // The library: everything captured so far, read back off its own sidecars.
    mLibraryView = std::make_unique<SampleLibraryView>();
    mLibraryView->onSelectionChanged = [this]() {
        // A scan or a delete lands here too, and the status line has already said what it has to.
        if (! mQuietSelection)
        {
            if (const auto* entry = mLibraryView->selectedEntry())
                mStatusText = quarry::sampler::browse::takeTitle(*entry);

            mDownloadNote.clear();
        }

        _updateEnablements();
        repaint();
    };
    mLibraryView->onTranscribe = [this](const quarry::sampler::LibraryEntry&) { _openSelectedInTranscribe(); };
    mLibraryView->onReveal = [this](const quarry::sampler::LibraryEntry&) { _revealSelected(); };
    mLibraryView->onDelete = [this](const quarry::sampler::LibraryEntry&) { _deleteSelected(); };
    mLibraryView->onTagToggled = [this](const quarry::sampler::LibraryEntry& before, const String& name, bool on) {
        _saveTag(before, name, on);
    };
    addAndMakeVisible(*mLibraryView);

    mLinkBox = std::make_unique<TextEditor>("Link");
    mLinkBox->setTextToShowWhenEmpty("paste a YouTube or other video link", TEXT_DIM);
    mLinkBox->setColour(TextEditor::backgroundColourId, PANEL_BOT);
    mLinkBox->setColour(TextEditor::textColourId, TEXT_MAIN);
    mLinkBox->setColour(TextEditor::outlineColourId, Colours::transparentBlack);
    mLinkBox->onReturnKey = [this]() { _submitLink(mLinkBox->getText()); };
    mLinkBox->addMouseListener(this, false);
    addAndMakeVisible(*mLinkBox);

    // The second row: where a download is saved, in what form, and whether the link is a whole
    // playlist. The folder and the form are remembered; the playlist box deliberately is not.
    mDownloadPathLabel = std::make_unique<Label>("DownloadPath");
    mDownloadPathLabel->setColour(Label::textColourId, TEXT_DIM);
    mDownloadPathLabel->setBorderSize({ 0, 6, 0, 0 });
    mDownloadPathLabel->setFont(UIDefines::LABEL_FONT());
    addAndMakeVisible(*mDownloadPathLabel);

    mDownloadChangeButton = std::make_unique<TextButton>("change");
    quarry::lnf::setRole(*mDownloadChangeButton, quarry::lnf::Role::quiet);
    mDownloadChangeButton->setTitle("Change download folder");
    mDownloadChangeButton->onClick = [this]() { _chooseDownloadFolder(); };
    addAndMakeVisible(*mDownloadChangeButton);

    {
        const char* const labels[3] = { "audio", "video", "both" };
        const auto chosen = TakeNaming::downloadMedia(mProcessor.getValueTree());

        for (int i = 0; i < 3; ++i)
        {
            auto button = std::make_unique<TextButton>(labels[i]);
            button->setClickingTogglesState(true);
            button->setRadioGroupId(7101);
            button->setColour(TextButton::buttonColourId, CONTROL_BG);
            button->setColour(TextButton::textColourOffId, TEXT_MAIN);
            button->setConnectedEdges((i > 0 ? Button::ConnectedOnLeft : 0)
                                      | (i < 2 ? Button::ConnectedOnRight : 0));
            button->setTitle(String("Download ") + labels[i]);
            button->setToggleState(chosen == labels[i], dontSendNotification);
            button->onClick = [this, label = String(labels[i])]() { _setMedia(label); };
            addAndMakeVisible(*button);
            mMediaButtons[i] = std::move(button);
        }
    }

    mPlaylistToggle = std::make_unique<ToggleButton>("whole playlist");
    mPlaylistToggle->setColour(ToggleButton::textColourId, TEXT_MAIN);
    mPlaylistToggle->setTooltip("Download every video in a playlist link, not just the one");
    addAndMakeVisible(*mPlaylistToggle);

    _refreshDownloadPath();

    const auto makeLibraryButton = [this](const String& inText, std::function<void()> inAction) {
        auto button = std::make_unique<TextButton>(inText);
        button->setColour(TextButton::buttonColourId, CONTROL_BG);
        button->setColour(TextButton::textColourOffId, TEXT_MAIN);
        button->onClick = std::move(inAction);
        addAndMakeVisible(*button);
        return button;
    };

    mDownloadButton = makeLibraryButton("DOWNLOAD", [this]() {
        // While a download runs this is its CANCEL: the progress strip that normally carries one is
        // hidden on this page, and with nothing selected TRANSCRIBE cannot reach the other page.
        if (mLinkState == LinkState::busy)
        {
            mProcessor.getTranscriptionManager()->cancelCurrentJob();
            mDownloadButton->setEnabled(false);
            return;
        }

        if (mLinkBox->getText().trim().isEmpty())
            _setLinkState(LinkState::failed, "paste a link first");
        else
            _submitLink(mLinkBox->getText());
    });

    // Quiet, like the folder control beside it: showing the captures at all is a preference,
    // not part of the job the page is doing.
    mCapturesButton = std::make_unique<TextButton>("hide captures");
    quarry::lnf::setRole(*mCapturesButton, quarry::lnf::Role::quiet);
    mCapturesButton->setTitle("Show or hide captures");
    mCapturesButton->onClick = [this]() { _setCapturesVisible(! mShowCaptures); };
    addAndMakeVisible(*mCapturesButton);

    mScanPool = std::make_unique<ThreadPool>(1);

    if (! WasapiProcessLoopback::isSupported())
        mStatusText = "This version of Windows cannot record a single application.";
    else
        mStatusText = firstNotice;

    _refreshSources();
    _rescanLibrary();

    // This scan covers everything downloaded so far; only later ones need another.
    if (auto* manager = mProcessor.getTranscriptionManager())
        mSeenDownloadSeq = manager->getDownloadSeq();

    // Last, because it lays the page out for whichever way it was left.
    _setCapturesVisible((bool) mProcessor.getValueTree()
                            .getProperty(NnId::CaptureBrowserVisibleId, true));

    _updateEnablements();

    startTimer(tickIntervalMs);
}

SamplePageView::~SamplePageView()
{
    stopTimer();

    // Before anything the scan job captures by reference goes away.
    if (mScanPool != nullptr)
        mScanPool->removeAllJobs(true, 4000);

    // Before the recorder is destroyed, so the capture thread is joined while the buffers it
    // writes into are still there to be written to.
    //
    // Kept, not discarded. A host closes a plugin window whenever it likes (another track is
    // selected, the device is folded) and nothing about that says "throw the take away"; it
    // lands in the library like any other and is there when the window comes back. The same
    // as a source that vanishes mid-take: a sample that ends early is still a sample.
    //
    // Its picture is kept with it, by the same path a press of the record button takes.
    if (mRecorder != nullptr && mRecorder->isRecording())
    {
        auto written = false;
        _finishTake(written);
    }

    // Whatever is left: the tap is cleared before the screen recorder goes, and by now the
    // capture thread that called it has been joined.
    _discardPicture();
}

bool SamplePageView::_inHost() const
{
    return mProcessor.wrapperType != AudioProcessor::wrapperType_Standalone;
}

String SamplePageView::_everythingLabel() const
{
    // In a host "everything" leaves the host out, and the row has to say so: what is on the
    // label is what lands in the file.
    return _inHost() ? "Everything except " + mHostName : String("Everything this computer plays");
}

String SamplePageView::_finishTake(bool& outWritten, const String& stoppedBecause)
{
    // The sound stops first, at once: the picture is told to stop and the audio take ends,
    // and only then is the picture finished. Finishing can take a while (the encoder drains,
    // or the first frame was still awaited), and sound arriving meanwhile must not be kept
    // after the person pressed Stop.
    quarry::sampler::ScreenRecorder::Finished picture;
    const auto hadPicture = mTakeHasPicture;

    if (hadPicture)
        mScreen->requestStop();

    mRecorder->endCapture();

    // Its file is finished and closed before the recorder is asked to move it, and its
    // soundtrack ends where the picture does.
    if (hadPicture)
        picture = mScreen->finish();

    quarry::sampler::SampleRecorder::CompanionVideo companion;

    if (picture.ok)
    {
        companion.tempFile = picture.file;
        companion.width = picture.width;
        companion.height = picture.height;
        companion.fps = picture.fps;
        companion.durationSec = picture.durationSec;
    }

    // Never with a picture, which cannot be divided yet.
    if (mSplitting)
    {
        jassert(! hadPicture);
        mSplitting = false;
        return _finishPieces(outWritten, stoppedBecause);
    }

    mOneTakeNote = {};
    const auto written = mRecorder->stop(picture.ok ? &companion : nullptr);

    // Only now: the capture thread has been joined, so nothing is calling the tap.
    mRecorder->setTap(nullptr);

    // The file is not this page's any more. finish() deleted one that came to nothing, and stop()
    // took charge of one that is a recording.
    mTakeHasPicture = false;
    mPictureTempFile = File();
    mPictureStoppedNote = {};

    outWritten = written.ok;

    if (written.ok)
        mLastWrittenFile = written.audioFile;

    mStatusDetails = quarry::sampler::filedDetails(written);
    mStatusDetailsFor = quarry::sampler::filedStatus(written, hadPicture && ! picture.ok ? picture.message : String(), stoppedBecause);
    return mStatusDetailsFor;
}

String SamplePageView::_finishPieces(bool& outWritten, const String& stoppedBecause)
{
    const auto takes = mRecorder->stopPieces();
    outWritten = false;

    for (const auto& take : takes)
    {
        if (take.ok)
        {
            outWritten = true;
            mLastWrittenFile = take.audioFile;
        }
    }

    mStatusDetails = quarry::sampler::filedDetails(takes);
    mStatusDetailsFor = quarry::sampler::filedStatus(takes, stoppedBecause);
    return mStatusDetailsFor;
}

void SamplePageView::_discardPicture()
{
    if (mRecorder != nullptr && ! mRecorder->isRecording())
        mRecorder->setTap(nullptr);

    if (mScreen != nullptr)
        mScreen->discard();

    if (mPictureTempFile != File())
        mPictureTempFile.deleteFile();

    mTakeHasPicture = false;
}

//==============================================================================
void SamplePageView::resized()
{
    auto area = getLocalBounds().reduced(2);

    // Side by side rather than stacked halves. The sources are however many applications
    // happen to be making a sound, which is a handful; the library only ever grows. Splitting
    // the height evenly gave the short list the same room as the long one and got worse with
    // every capture, so the sources take a fixed rail and the library takes the rest.
    // With the captures turned off this is the whole page: a dropdown instead of the list,
    // and nothing that is not the act of recording. The window is sized to exactly this.
    if (! mShowCaptures)
    {
        auto column = area.reduced(4, 0);

        mHeaderBounds = {};
        mSourceFilter->setBounds({});
        mLibraryHeaderBounds = {};
        mSelectionBounds = {};

        mSourceChooser->setBounds(column.removeFromTop(chooserHeight));
        column.removeFromTop(8);

        mPictureButton->setBounds(column.removeFromTop(pictureButtonHeight));
        column.removeFromTop(switchGap);
        mSplitButton->setBounds(column.removeFromTop(pictureButtonHeight));
        column.removeFromTop(12);

        mCapturesButton->setBounds(column.removeFromBottom(capturesButtonHeight)
                                       .removeFromRight(130));
        column.removeFromBottom(8);

        mRecordButton->setBounds(column.removeFromBottom(primaryButtonHeight));
        column.removeFromBottom(10);

        mStatusBounds = column.removeFromBottom(statusHeight);
        mStatusTip.setBounds(mStatusBounds);
        column.removeFromBottom(4);

        mMeterBounds = column.removeFromBottom(meterHeight);
        return;
    }

    auto rail = area.removeFromLeft(railWidth);
    area.removeFromLeft(columnGap);

    auto library = area;

    //==========================================================================
    // The rail: pick something making a sound, then record it.
    mHeaderBounds = rail.removeFromTop(headerHeight);
    rail.removeFromTop(4);

    // From the foot upwards, so the record button keeps one place on the page however many
    // applications are listed above it. It is the only button down here: the page has one
    // action, and anything else standing beside it was competing with it for nothing.
    mRecordButton->setBounds(rail.removeFromBottom(primaryButtonHeight));
    rail.removeFromBottom(14);

    mStatusBounds = rail.removeFromBottom(statusHeight);
    mStatusTip.setBounds(mStatusBounds);
    rail.removeFromBottom(4);

    // The record meter sits directly above the status line, so what is arriving and what is
    // being said about it are read in one glance. Tall enough for two lanes and the gap that
    // keeps them apart.
    mMeterBounds = rail.removeFromBottom(14).reduced(6, 0);
    rail.removeFromBottom(12);

    // The two switches, between the meter and the volume fix. Always laid out and always on
    // screen, so they keep one place however the rows above them change.
    mSplitButton->setBounds(rail.removeFromBottom(pictureButtonHeight));
    rail.removeFromBottom(switchGap);
    mPictureButton->setBounds(rail.removeFromBottom(pictureButtonHeight));
    rail.removeFromBottom(10);

    // Only ever on screen when the selected application is playing below full volume, which
    // is the only time it means anything. Laid out either way so its arrival never moves the
    // name above it.
    mFixVolumeButton->setBounds(rail.removeFromBottom(buttonHeight));
    rail.removeFromBottom(10);

    // What is about to be recorded, named in full. The row above elides it, and on two
    // windows of one application the elided tail is the part that says which.
    mSelectionBounds = rail.removeFromBottom(66);
    rail.removeFromBottom(12);

    // The list is everything open now, not the two things making a noise, so it needs the same
    // way in that the library has had all along.
    mSourceFilter->setBounds(rail.removeFromTop(26));
    rail.removeFromTop(6);

    // Everything left over, the way the library list takes everything left over. A list with
    // room to grow reads as a list; it was only a hole when nothing else was in the column.
    rail.removeFromBottom(rail.getHeight() % rowHeight);
    mSourceList->setBounds(rail);

    //==========================================================================
    // The library: everything captured so far.
    if (! mShowCaptures)
        return;

    mLibraryHeaderBounds = library.removeFromTop(headerHeight);

    mCapturesButton->setBounds(mLibraryHeaderBounds.removeFromRight(130));
    mLibraryHeaderBounds.removeFromRight(6);

    // Where the captures are kept is a setting, not content, so it stops looking like a
    // control of the same weight as the list. The path it changes is its tooltip.
    mFolderButton->setBounds(mLibraryHeaderBounds.removeFromRight(130));
    mLibraryHeaderBounds.removeFromRight(12);

    library.removeFromTop(4);

    auto linkRow = library.removeFromTop(30);
    mDownloadButton->setBounds(linkRow.removeFromRight(110));
    linkRow.removeFromRight(6);
    mLinkBox->setBounds(linkRow);
    library.removeFromTop(6);

    auto optionsRow = library.removeFromTop(26);
    mPlaylistToggle->setBounds(optionsRow.removeFromRight(124));
    optionsRow.removeFromRight(8);

    for (int i = 2; i >= 0; --i)
        mMediaButtons[i]->setBounds(optionsRow.removeFromRight(i == 2 ? 50 : 54));

    optionsRow.removeFromRight(8);
    mDownloadChangeButton->setBounds(optionsRow.removeFromRight(64));
    mDownloadPathLabel->setBounds(optionsRow);
    library.removeFromTop(6);

    // The accent is resolved from the look and feel, which a component only has once it is in
    // the hierarchy, so it is applied here rather than in the constructor. Set apart from the
    // search field below it, which it otherwise reads as a twin of.
    const auto accent = okstudio::obsidian::accentOf(*this).base;
    mLinkBox->setColour(TextEditor::outlineColourId, accent);
    mLinkBox->setColour(TextEditor::focusedOutlineColourId, accent);

    // Everything left is the browser: it lays out its own search, navigation, list and picked
    // take, and carries the buttons the page's footer used to.
    mLibraryView->setBounds(library);
}

void SamplePageView::paint(Graphics& g)
{
    g.setColour(PANEL_BG);
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 4.0f);

    g.setColour(TEXT_DIM);
    g.setFont(UIDefines::LABEL_FONT());

    if (mShowCaptures)
        g.drawText("WINDOWS", mHeaderBounds.withTrimmedLeft(6),
                   Justification::centredLeft, false);

    if (mShowCaptures)
    {
        // The count belongs to the library, so it is drawn over the library rather than over
        // the list on the other side of the page. The folder path used to be here too, and was
        // a setting sitting at the same weight as the content.
        auto libraryHeader = mLibraryHeaderBounds.withTrimmedLeft(10);

        const auto scanning = mScanRunning.load();

        // Where you are is the browser's to say now; the header keeps the count of everything.
        const auto where = scanning ? String("reading ...") : String(mCapturedCount) + " captured";

        g.drawText("CAPTURES", libraryHeader.removeFromLeft(88), Justification::centredLeft, false);
        g.drawText(where, libraryHeader, Justification::centredLeft, true);
    }

    if (mShowCaptures)
    {
        _paintSelection(g);
    }

    if (mRecorder != nullptr && mRecorder->isRecording())
        drawStereoMeter(g, mMeterBounds, mRecordLevel, okstudio::obsidian::accentOf(*this).base);

    g.setColour(TEXT_MAIN);
    g.setFont(UIDefines::LABEL_FONT());

    // Two lines: "this version of Windows cannot record a single application" is a sentence,
    // and neither the rail nor the narrow window is wide enough to say it on one. Inset both
    // sides, because with the captures away there is nothing to the right to stop it.
    g.drawFittedText(mDownloadNote.resolve(mStatusText), mStatusBounds.reduced(6, 0), Justification::bottomLeft, 2);
}

void SamplePageView::_paintSelection(Graphics& g)
{
    auto area = mSelectionBounds.reduced(6, 0);

    if (area.getHeight() < 40)
        return;

    const auto recording = mRecorder != nullptr && mRecorder->isRecording();

    g.setColour(TEXT_DIM);
    g.setFont(UIDefines::LABEL_FONT().withHeight(11.0f));
    g.drawText(recording ? "RECORDING" : "SELECTED", area.removeFromTop(16),
               Justification::centredLeft, false);
    area.removeFromTop(8);

    if (recording)
    {
        // A clock rather than a sentence about seconds. The status line already says the
        // words; what a take needs at a glance is the number.
        const auto seconds = mRecorder->recordedSeconds();
        const auto minutes = (int) (seconds / 60.0);
        const auto clock = String(minutes).paddedLeft('0', 2) + ":"
                         + String(seconds - 60.0 * minutes, 1).paddedLeft('0', 4);

        g.setColour(TEXT_MAIN);
        g.setFont(Font(FontOptions(UIDefines::MONTSERRAT_SEMIBOLD())).withPointHeight(26.0f));
        g.drawText(clock, area.removeFromTop(38), Justification::centredLeft, false);
        return;
    }

    const auto everything = mPick.kind == SourceOrder::SourcePick::Kind::everything;
    const auto* source = _selectedSource();

    if (! everything && source == nullptr)
    {
        g.setColour(TEXT_DIM);
        g.drawFittedText(_selectionLost() ? SourceOrder::lostPickText(_pickState()) : String("Nothing picked yet."),
                         area, Justification::topLeft, 2);
        return;
    }

    // The full window title, wrapped. The row above elides it, and with two windows of one
    // application the elided tail is exactly the part that says which of them this is.
    // A window two processes record into leads with the process, so a long title wrapping to
    // the panel's last line cannot push out the one part that tells the two apart.
    const auto title = everything ? _everythingLabel()
                     : source->sharesWindow || source->saysProcessId ? _titleOf(*source)
                     : source->windowTitle.isNotEmpty() ? source->windowTitle
                                                        : appLabel(source->name);

    g.setColour(TEXT_MAIN);
    g.setFont(Font(FontOptions(UIDefines::MONTSERRAT_SEMIBOLD())).withPointHeight(12.0f));
    g.drawFittedText(title, area.removeFromTop(jmin(area.getHeight(), 54)), Justification::topLeft, 3);

    if (area.getHeight() < 20)
        return;

    area.removeFromTop(6);

    g.setFont(UIDefines::LABEL_FONT());
    g.setColour(TEXT_DIM);

    // Only when it adds something. On an application showing one window the title above is
    // already the process name, and saying it twice reads as a bug.
    const auto beneath = everything ? String("every application at once")
                       : source->sharesWindow || source->saysProcessId ? String()
                       : appLabel(source->name) != title ? appLabel(source->name)
                                                         : String();

    if (beneath.isNotEmpty())
        g.drawText(beneath, area.removeFromTop(18), Justification::topLeft, true);

    if (! everything && source->hasAudioSession && source->volume < 0.999f && area.getHeight() >= 18)
    {
        g.setColour(Colours::orange);
        g.drawText("playing at " + String(roundToInt(source->volume * 100.0f)) + "%, which is baked in",
                   area.removeFromTop(18), Justification::topLeft, true);
    }

    // Arming something silent is now allowed, so it has to be said. Otherwise a take started
    // ahead of a video reads as a broken recorder for as long as the video takes to start.
    if (! everything && ! source->hasAudioSession && area.getHeight() >= 18)
    {
        g.setColour(TEXT_DIM);
        g.drawText("silent for now, records when it plays", area.removeFromTop(18),
                   Justification::topLeft, true);
    }
}

//==============================================================================
void SamplePageView::_submitLink(const String& inText)
{
    const auto url = quarry::downloadableUrl(inText);

    if (url.isEmpty()) {
        if (inText.trim().isNotEmpty())
            _setLinkState(LinkState::failed, "not a link (needs http:// or https://)");

        return;
    }

    if (onDownloadRequested == nullptr)
        return;

    // A new download is the user starting something else: last one's warning has had its say.
    mDownloadNote.clear();
    mLinkRequestId = 0;

    _setLinkState(LinkState::busy, "starting download...");

    // The id is what this page waits on. A refusal published synchronously (no sidecar) is already
    // filed under it by the time this returns, and the next poll finds it.
    mLinkRequestId = onDownloadRequested(url, mPlaylistToggle->getToggleState());

    if (mLinkRequestId == 0)
        _setLinkState(LinkState::failed, "not a link (needs http:// or https://)");
}

void SamplePageView::prefillLink(const String& inUrl)
{
    // Only fills the box: starting the download is the user's call (Enter or DOWNLOAD). A running
    // download keeps the box, which is showing its progress.
    if (mLinkState == LinkState::busy)
        return;

    _setLinkState(LinkState::idle, {});
    mLinkBox->setText(inUrl, false);
    mLinkBox->grabKeyboardFocus();
}

void SamplePageView::_setLinkState(LinkState inState, const String& inText)
{
    mLinkState = inState;

    // Never notifying: this is the page speaking, not the user typing.
    mLinkBox->setText(inState == LinkState::idle ? String() : inText, false);
    mLinkBox->setReadOnly(inState != LinkState::idle);

    // Busy, the button is the way out: off until the poll sees this page's own request in the
    // client call that a cancel can interrupt.
    mDownloadButton->setButtonText(inState == LinkState::busy ? "CANCEL" : "DOWNLOAD");
    mDownloadButton->setEnabled(inState != LinkState::busy);
    mLinkBox->setColour(TextEditor::textColourId,
                        inState == LinkState::failed ? Colour(0xffe06c6c) : TEXT_MAIN);
    mLinkBox->applyColourToAllText(mLinkBox->findColour(TextEditor::textColourId));
}

void SamplePageView::mouseDown(const MouseEvent& event)
{
    // A failure stays until the field is clicked, which is the next thing a user does to type.
    if (event.eventComponent == mLinkBox.get() && mLinkState != LinkState::busy)
    {
        mDownloadNote.clear();

        if (mLinkState != LinkState::idle)
            _setLinkState(LinkState::idle, {});

        repaint();
    }
}

void SamplePageView::_finishLink(const TranscriptionManager::DownloadResult& inResult)
{
    mLinkRequestId = 0;

    if (inResult.cancelled)
    {
        _setLinkState(LinkState::idle, {});
        return;
    }

    if (! inResult.ok)
    {
        _setLinkState(LinkState::failed, inResult.message);
        return;
    }

    const auto root = _libraryRoot();
    File newest;

    // Files come wav first, so the first one under the capture folder is the one worth selecting.
    for (const auto& file : inResult.files)
    {
        if (file.hasFileExtension("wav") && file.isAChildOf(root))
        {
            newest = file;
            break;
        }
    }

    const auto failedText = inResult.failed > 0 ? ", " + String(inResult.failed) + " failed" : String();

    if (newest != File())
    {
        mStatusText = "Downloaded " + String((int) inResult.files.size()) + " file(s)" + failedText + ".";

        // The scan's automatic selection writes the capture's title over the status line. A partial
        // playlist is the one outcome that must still be readable after that.
        if (inResult.failed > 0)
            mDownloadNote.set(mStatusText);

        // Fetched by the person just now, so it is new to them, and it says what it is.
        mPendingSelect = newest;
        mPendingIsNew = true;
        mPendingSayTitle = true;
        _setLinkState(LinkState::idle, {});
        _rescanLibrary();
        return;
    }

    _setLinkState(LinkState::notice,
                  "saved " + String((int) inResult.files.size()) + " file(s) to "
                      + inResult.outDir.getFullPathName() + failedText);
}

bool SamplePageView::_selectFile(const File& inAudio, bool inIsNew, bool inSayTitle)
{
    // The view's own callback would write the title over the status line; whether that is wanted
    // is the caller's to say.
    mQuietSelection = true;
    const auto found = mLibraryView->selectFile(inAudio, inIsNew);
    mQuietSelection = false;

    if (! found)
        return false;

    if (inSayTitle)
    {
        if (const auto* entry = mLibraryView->selectedEntry())
        {
            mStatusText = quarry::sampler::browse::takeTitle(*entry);
            mDownloadNote.anchor(mStatusText);
        }
    }

    _updateEnablements();
    repaint();
    return true;
}

void SamplePageView::_setMedia(const String& inMedia)
{
    mProcessor.getValueTree().setProperty(NnId::DownloadMediaId, inMedia, nullptr);
}

void SamplePageView::_refreshDownloadPath()
{
    const auto folder = TakeNaming::downloadFolder(mProcessor.getValueTree()).getFullPathName();
    const auto shown = folder.length() > 40 ? "..." + folder.substring(folder.length() - 37) : folder;

    mDownloadPathLabel->setText("download to  " + shown, dontSendNotification);
    mDownloadPathLabel->setTooltip(folder);
}

void SamplePageView::_chooseDownloadFolder()
{
    mFileChooser = std::make_unique<FileChooser>("Where downloads go",
                                                 TakeNaming::downloadFolder(mProcessor.getValueTree()));

    mFileChooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                              [this](const FileChooser& chooser)
                              {
                                  const auto chosen = chooser.getResult();

                                  if (chosen == File())
                                      return;

                                  mProcessor.getValueTree().setProperty(NnId::DownloadFolderId,
                                                                        chosen.getFullPathName(), nullptr);
                                  _refreshDownloadPath();
                              });
}

void SamplePageView::_rescanForOtherDownloads()
{
    auto* manager = mProcessor.getTranscriptionManager();

    if (manager == nullptr || manager->getDownloadSeq() == mSeenDownloadSeq)
        return;

    const auto root = _libraryRoot();
    auto rescan = false;

    for (const auto& result : manager->getDownloadsSince(mSeenDownloadSeq))
    {
        mSeenDownloadSeq = jmax(mSeenDownloadSeq, result.seq);

        // This page's own request is _finishLink's, which rescans and selects the new capture.
        if (! result.ok || result.requestId == mLinkRequestId)
            continue;

        // The activity drawer and a paste save into folders of their own choosing.
        for (const auto& file : result.files)
            rescan = rescan || file.isAChildOf(root);
    }

    if (rescan)
        _rescanLibrary();
}

void SamplePageView::_pollLink()
{
    _rescanForOtherDownloads();

    if (mLinkState != LinkState::busy)
        return;

    auto* manager = mProcessor.getTranscriptionManager();

    // The manager files one result per request under the id it handed out; only this page's own
    // counts, whatever else the activity drawer or a paste has queued.
    TranscriptionManager::DownloadResult result;

    if (manager->getDownloadResult(mLinkRequestId, result))
    {
        _finishLink(result);
        return;
    }

    const auto stage = manager->getCurrentStage();

    // A cancel kills whichever job holds the client, so it is offered only once that is ours.
    mDownloadButton->setEnabled(stage.cancellable && mLinkRequestId != 0
                                && manager->getRunningDownloadId() == mLinkRequestId);

    // Not the stage of a job queued ahead of this one, which would read as this download's.
    if (stage.active && manager->getRunningDownloadId() == mLinkRequestId) {
        auto text = stage.text.isNotEmpty() ? stage.text : String("downloading");

        if (stage.fraction >= 0.0)
            text += " " + String(roundToInt(stage.fraction * 100.0)) + "%";

        mLinkBox->setText(text, false);
    }
}

void SamplePageView::timerCallback()
{
    _pollLink();

    const auto recording = mRecorder != nullptr && mRecorder->isRecording();

    // Real elapsed time, not the interval the timer was asked for. A message thread that has
    // just been busy delivers a late tick, and a meter that moved a fixed step per tick would
    // stall and then lurch; this one covers the ground the missed frames would have.
    const auto now = Time::getMillisecondCounterHiRes();
    const auto elapsed = mLastTickMs > 0.0 ? jlimit(0.001, 0.25, (now - mLastTickMs) * 0.001)
                                           : tickIntervalMs * 0.001;
    mLastTickMs = now;

    // One pole towards whatever arrived, fast up and slow down. Snapping straight to the
    // peak and multiplying it down each tick is the same idea done coarsely: it steps
    // rather than slides, and it steps differently whenever the frame rate wobbles.
    const auto follow = [elapsed](float& shown, float target)
    {
        const auto tau = target > shown ? meterAttackSeconds : meterReleaseSeconds;
        shown += (target - shown) * (1.0f - std::exp(-(float) elapsed / tau));
    };

    if (recording)
    {
        const auto peaks = mRecorder->readPeaks();

        follow(mRecordLevel[0], peaks.left);
        follow(mRecordLevel[1], peaks.right);

        const auto failure = mRecorder->streamFailure();

        if (failure.isNotEmpty())
        {
            // The source went away mid-take. Keep what was captured rather than throwing it
            // out: a sample that ends early is still a sample.
            _toggleRecording(failure);
            repaint();
            return;
        }

        mRecorder->watchTitle();

        // The picture is separate from the take: if it dies the sound goes on, and the line
        // says so rather than ending the take. Asked every tick so the note appears the moment
        // it is raised and then stays.
        if (mTakeHasPicture && mPictureStoppedNote.isEmpty())
        {
            const auto pictureFailure = mScreen->failure();

            if (pictureFailure.isNotEmpty())
                mPictureStoppedNote = " (picture stopped: " + pictureFailure + ")";
        }

        // A tag that could not be saved says so for a few seconds first: this line is rewritten
        // on every tick, and the message would otherwise be gone before it could be read.
        if (Time::getCurrentTime() >= mStatusHeldUntil)
            mStatusText = "Recording " + String(mRecorder->recordedSeconds(), 1) + " s"
                        + (mPictureStoppedNote.isNotEmpty() ? mPictureStoppedNote
                           : mTakeHasPicture                ? String(", with picture")
                                                            : String())
                        + (! mSplitting ? mOneTakeNote
                                        : quarry::sampler::splitProgress(mRecorder->isWatching(), mRecorder->followsNowPlaying(),
                                                                         mRecorder->titleChanges()));
    }
    else
    {
        mRecordLevel[0] = 0.0f;
        mRecordLevel[1] = 0.0f;
    }

    // The row meters run on the same ballistics as the record meter. What is behind them only
    // arrives with each COM enumeration, four times a second, so without this they step; with
    // it they slide between the readings and read as levels rather than as samples of one.
    auto anySourceMoving = false;

    for (auto& row : mSources)
    {
        follow(row.shownPeak, row.peak);
        anySourceMoving |= row.shownPeak > 0.001f;
    }

    if (++mTicksSinceSources >= ticksPerSourceRefresh)
    {
        mTicksSinceSources = 0;

        // Only while the list can be seen. Behind the Transcribe page, or in a plugin window
        // the host has hidden, this was a round of COM and a walk of every window on the
        // desktop four times a second, on a message thread that in a host is not ours to
        // spend. The tick itself carries on, because the link poll and a running take ride it.
        if (isShowing())
        {
            _refreshSources();
            repaint();
        }

        return;
    }

    // Between enumerations only the parts that moved are redrawn. Repainting the library
    // sixty times a second to slide a meter would be a core spent on pixels that did not
    // change; a silent machine repaints nothing at all.
    if (recording)
    {
        repaint(mMeterBounds);
        repaint(mSelectionBounds);
        repaint(mStatusBounds);
    }

    if (anySourceMoving)
        mSourceList->repaint();
}

void SamplePageView::_refreshSources()
{
    if (! WasapiProcessLoopback::isSupported())
        return;

    std::vector<SourceRow> found;

    // Pass one: what is holding an audio session. These are the only rows that can carry a
    // meter or a volume warning, so they are gathered first and the window pass defers to them.
    //
    // Nothing is filtered on level any more. It used to be, because the list was the only way
    // to reach a source and a hundred silent sessions would have buried the one playing; now
    // the list holds every window on the desktop anyway and the filter box is how you get
    // through it. What loudness still decides is the order.
    const auto self = (uint32) GetCurrentProcessId();

    // Who owns each window, asked once. A window is listed under the process that owns it
    // however it was found: the session pass reports a browser's windows under its audio child
    // while a tab plays, and that child comes and goes, so ranking by it would swap rows.
    //
    // The picked window is found even while it has no title, as long as it is still that window. What
    // it is and who makes its sound are looked at as for any other row.
    const auto picked = mPick.isWindow() && mListedWindows.isOpen(mPick.key.windowHandle, mPick.key.ownerPid, mPick.key.mark)
                          ? mPick.key.windowHandle
                          : (uint64) 0;
    const auto desktop = quarry::sampler::desktopWindows(picked);

    std::map<uint64, std::pair<uint32, String>> ownerOf;
    std::map<uint64, int> stackingOf;

    for (const auto& window : desktop)
    {
        ownerOf[window.handle] = { window.processId, window.processName };
        stackingOf.emplace(window.handle, (int) stackingOf.size());
    }

    // What the merge needs besides SourceOrder::SessionReport, kept beside it.
    struct Reported
    {
        SourceOrder::SessionReport report;
        String title;
        String sessionName;
        String ownerName;
    };

    std::vector<Reported> reported;

    for (const auto& session : WasapiProcessLoopback::sessions())
    {
        // Quarry holds a session of its own for the preview synth, and offering to record
        // ourselves would be a loop with a menu item.
        if (session.processId == self)
            continue;

        Reported entry;
        entry.report.pid     = session.processId;
        entry.report.owner   = session.processId;
        entry.report.peak    = session.peak;
        entry.report.volume  = session.volume;
        entry.report.playing = session.isPlaying;
        entry.sessionName    = session.processName;
        entry.ownerName      = session.processName;

        // An application showing several windows gets a row for each of them. Which one made
        // the sound is not a question the pid can answer - a browser is one process behind all
        // of its windows - so the choice is offered here instead of guessed at later.
        //
        // This is on the refresh timer, so it is paid four times a second. An EnumWindows pass
        // is cheap; the process snapshot behind parentOf() is not, and is only reached for a
        // session whose own pid owns no window. The desktop pass below adds one EnumWindows and
        // one OpenProcess per distinct process. If any of it ever shows up in a profile, the
        // fix is one snapshot per refresh shared across every session rather than one per.
        const auto windows = quarry::sampler::windowsOfSource(session.processId, picked);

        if (windows.empty())
        {
            reported.push_back(entry);
            continue;
        }

        for (const auto& window : windows)
        {
            auto perWindow = entry;
            perWindow.report.window = window.handle;
            perWindow.title = window.title;

            const auto owner = ownerOf.find(window.handle);

            if (owner != ownerOf.end())
            {
                perWindow.report.owner = owner->second.first;

                if (owner->second.second.isNotEmpty())
                    perWindow.ownerName = owner->second.second;
            }
            else
            {
                DWORD ownerPid = 0;
                GetWindowThreadProcessId((HWND) (uintptr_t) window.handle, &ownerPid);

                if (ownerPid != 0)
                    perWindow.report.owner = (uint32) ownerPid;
            }

            reported.push_back(std::move(perWindow));
        }
    }

    // One row per (session pid, window), as always; only sessions of one pid reporting one window
    // merge, because two rows with one key would break the held slots. The row records the
    // session's own pid, as it always did: the owner is only for ranking and grouping.
    {
        std::vector<SourceOrder::SessionReport> reports;
        reports.reserve(reported.size());

        for (const auto& entry : reported)
            reports.push_back(entry.report);

        for (const auto& merged : SourceOrder::mergeSessions(reports))
        {
            const auto source = reported.begin() + (std::ptrdiff_t) merged.first;

            SourceRow row;
            row.processId       = merged.key.processId;
            row.name            = source->sessionName;
            row.volume          = merged.volume;
            row.peak            = merged.peak;
            row.isPlaying       = merged.playing;
            row.hasAudioSession = true;
            row.windowHandle    = merged.key.windowHandle;
            row.ownerPid        = merged.key.ownerPid;
            row.windowTitle     = source->title;
            row.ownerName       = source->ownerName;
            found.push_back(std::move(row));
        }
    }

    // Pass two: everything else that is open. Process loopback does not need its target to be
    // audible - the stream is a clock and a silent process still delivers - so a paused tab is
    // a thing you can arm the recorder on and then go press play. That is the normal way round
    // and the old list could not express it at all.
    for (const auto& window : desktop)
    {
        // A window some session already reports is covered, whoever owns it, as it always was.
        const auto covered = std::any_of(found.begin(), found.end(), [&](const SourceRow& row) {
            return row.windowHandle == window.handle;
        });

        if (covered)
            continue;

        SourceRow row;
        row.processId   = window.processId;
        row.name        = window.processName.isNotEmpty() ? window.processName
                                                          : String("pid ") + String((int) window.processId);
        row.windowHandle = window.handle;
        row.windowTitle  = window.title;
        row.ownerPid     = window.processId;
        row.ownerName    = row.name;

        found.push_back(std::move(row));
    }

    // Each window is tagged the first time it is listed, and the row is what was read through the
    // tag. One that closed since it was enumerated, or whose handle is another application's by now,
    // is left out: the next refresh has whatever is there.
    mListedWindows.forgetClosed();
    std::map<uint64, quarry::sampler::ListedWindows::Seen> seen;

    for (auto& row : found)
    {
        if (row.windowHandle == 0)
            continue;

        auto known = seen.find(row.windowHandle);

        if (known == seen.end())
            known = seen.emplace(row.windowHandle, mListedWindows.see(row.windowHandle)).first;

        row.gone = known->second.ownerPid != row.ownerPid;
        row.windowMark = known->second.mark;
        row.windowTitle = known->second.title;
    }

    found.erase(std::remove_if(found.begin(), found.end(), [](const SourceRow& row) { return row.gone; }), found.end());

    // Carry each row's meter position over from the last enumeration. Without this every refresh
    // would restart the level from zero and the bar would tick rather than move. Matched by
    // SourceOrder::key, so a row whose recorded process changed starts its meter afresh.
    const auto now = Time::getMillisecondCounter();

    for (auto& row : found)
    {
        const auto rowKey = _keyOf(row);

        for (const auto& previous : mSources)
            if (! previous.gone && _keyOf(previous) == rowKey)
            {
                row.shownPeak = previous.shownPeak;
                break;
            }
    }

    // Sound is remembered per application, not per row: a helper row that drops out for a refresh
    // would otherwise take the application's hold with it. The loudest of an owner's rows speaks
    // for it, and an owner with no row left is forgotten.
    {
        std::vector<std::pair<uint32, bool>> loudness;
        loudness.reserve(found.size());

        for (const auto& row : found)
            loudness.emplace_back(row.ownerPid, row.peak > 0.0001f);

        SourceOrder::hearApplications(mApplicationHearing, loudness, now);
    }

    // Audible first, then the rest by name, with each row kept where it was wherever it can be:
    // SourceOrder.h says why. Applications stay together whatever their levels are doing: the
    // grouped painting below reads them as adjacent and so does the eye.
    std::vector<SourceOrder::Entry> entries;
    entries.reserve(found.size());

    for (const auto& row : found)
        entries.push_back({row.processId, row.windowHandle,
                           SourceOrder::audible(mApplicationHearing[row.ownerPid], now, audibleHoldMs),
                           row.hasAudioSession, row.ownerPid, row.ownerName, row.windowMark});

    std::vector<SourceOrder::Key> previousOrder;
    previousOrder.reserve(mSources.size());

    for (const auto& row : mSources)
        if (! row.gone)
            previousOrder.push_back(_keyOf(row));

    // The pointer is on the list, scrollbar included. The ranking below is the same either way;
    // what changes is whether the visible rows follow it. See _applySourceFilter.
    const auto hold = mSourceList != nullptr && mSourceList->isMouseOverOrDragging(true);

    std::vector<SourceRow> ordered;
    ordered.reserve(found.size());

    for (const auto index : SourceOrder::order(entries, previousOrder))
        ordered.push_back(found[index]);

    // Which rows have to say a window title to be told apart, settled once the order is fixed.
    // Counted by owner, the same grouping the order and the painted bands use.
    for (size_t i = 0; i < ordered.size(); ++i)
    {
        const auto siblings = std::count_if(ordered.begin(), ordered.end(), [&](const SourceRow& row) {
            return row.ownerPid == ordered[i].ownerPid;
        });

        ordered[i].oneOfSeveral = siblings > 1;
    }

    for (auto& row : ordered)
        if (const auto at = stackingOf.find(row.windowHandle); row.windowHandle != 0 && at != stackingOf.end())
            row.stacking = at->second;

    std::vector<SourceOrder::Key> orderedKeys;
    orderedKeys.reserve(ordered.size());

    for (const auto& row : ordered)
        orderedKeys.push_back(_keyOf(row));

    for (size_t i = 0; i < ordered.size(); ++i)
        ordered[i].sharesWindow = SourceOrder::sharesWindow(orderedKeys, i);

    std::vector<SourceOrder::Name> names;
    names.reserve(ordered.size());

    for (const auto& row : ordered)
        names.push_back(_nameOf(row));

    for (size_t i = 0; i < ordered.size(); ++i)
        ordered[i].saysProcessId = SourceOrder::needsProcessId(names, i);

    mSources = std::move(ordered);
    _dropPickIfWindowGone();
    _followSound(now);
    _applySourceFilter(hold);
}

void SamplePageView::_followSound(uint32 inNowMs)
{
    // The source of a take never changes while it is being recorded.
    if (! mFollowingSound || (mRecorder != nullptr && mRecorder->isRecording()))
        return;

    std::vector<SourceOrder::SoundRow> rows;
    rows.reserve(mSources.size());

    for (const auto& source : mSources)
    {
        SourceOrder::SoundRow row;
        row.key = _keyOf(source);
        row.audible = SourceOrder::audible(mApplicationHearing[source.ownerPid], inNowMs, audibleHoldMs);
        row.hasAudioSession = source.hasAudioSession;
        row.peak = source.peak;
        row.stacking = source.stacking;
        row.gone = source.gone;
        rows.push_back(row);
    }

    const auto next = SourceOrder::followSound(mPick, mFollowingSound, rows);

    if (next == mPick)
        return;

    if (! next.isRow())
    {
        _unpick();
        _clearNotice(mFollowedNotice);
        return;
    }

    // Refused when the window closed since it was listed. The next refresh looks again.
    if (! _pick(next, PickedBy::sound))
        return;

    // Said, so that a pick nobody made is not a surprise, but never over what became of a take.
    const auto heard = std::any_of(rows.begin(), rows.end(), [&](const SourceOrder::SoundRow& row) {
        return row.key == next.key && row.audible;
    });

    if (const auto* source = _selectedSource();
        source != nullptr && heard && (mStatusText.isEmpty() || mStatusText == firstNotice))
    {
        mFollowedNotice = "Ready to record " + _titleOf(*source) + ", because it is playing. Pick another to change it."
                        + _soundOnlyNote();
        mStatusText = mFollowedNotice;
    }
}

void SamplePageView::_applySourceFilter(bool hold)
{
    // Placeholders belong to the last refresh's slots; this call decides them afresh.
    mSources.erase(std::remove_if(mSources.begin(), mSources.end(), [](const SourceRow& row) { return row.gone; }),
                   mSources.end());

    const auto wanted = mSourceFilter != nullptr ? mSourceFilter->getText().trim() : String();

    std::vector<SourceOrder::Key> rowKeys;
    std::vector<bool> matches;
    rowKeys.reserve(mSources.size());
    matches.reserve(mSources.size());

    for (const auto& row : mSources)
    {
        rowKeys.push_back(_keyOf(row));

        // The selection always survives the filter. Typing to find the next thing to record
        // should not silently drop what is already armed, or worse, what is being recorded.
        const auto isSelected = _isSelected(row);

        matches.push_back(wanted.isEmpty() || isSelected
                          || row.name.containsIgnoreCase(wanted)
                          || row.windowTitle.containsIgnoreCase(wanted));
    }

    // Held, the slots are what was showing and nothing this refresh found can change them: a new
    // sibling, a title that now matches, a second session, a key that changed all leave the row
    // at each position as it was. A slot whose row closed gets a dimmed copy of what it was.
    auto shown = SourceOrder::shown(rowKeys, matches, mShownIdentities, hold);

    for (size_t position = 0; position < shown.size(); ++position)
    {
        if (shown[position] != SourceOrder::gone)
            continue;

        const auto& slot = mShownIdentities[position];

        // What that slot showed last refresh, so the placeholder says what the person last saw.
        SourceRow placeholder;

        if (position < mShownRows.size())
            placeholder = mShownRows[position];
        else
        {
            placeholder.ownerPid = slot.ownerPid;
            placeholder.windowHandle = slot.windowHandle;
            placeholder.windowMark = slot.mark;
            placeholder.processId = slot.processId;
        }

        placeholder.gone = true;
        placeholder.peak = 0.0f;
        placeholder.shownPeak = 0.0f;
        placeholder.hasAudioSession = false;

        mSources.push_back(std::move(placeholder));
        shown[position] = mSources.size() - 1;
    }

    // Compared row for row, not by count. A window closing while another opens leaves the
    // length alone and every label wrong, which used to be a rare enough coincidence to
    // ignore and is not now that the list holds the whole desktop.
    //
    // Against identities rather than against mShownSources, which by now indexes a vector that
    // has already been replaced: an index survives the refresh, what it pointed at does not.
    std::vector<SourceOrder::Key> identities;
    identities.reserve(shown.size());

    for (const auto index : shown)
        identities.push_back(_keyOf(mSources[index]));

    const auto changedShape = identities != mShownIdentities;

    // The dropdown's items carry the titles they were made with, so a new title is a new item.
    auto changedTitles = false;

    for (size_t i = 0; i < shown.size() && i < mShownRows.size(); ++i)
        changedTitles = changedTitles || mSources[shown[i]].windowTitle != mShownRows[i].windowTitle;

    // One copy per slot, replaced every refresh: bounded by the list, and what a slot's
    // placeholder is drawn from if its row closes.
    std::vector<SourceRow> shownRows;
    shownRows.reserve(shown.size());

    for (const auto index : shown)
        shownRows.push_back(mSources[index]);

    mShownRows = std::move(shownRows);
    mShownSources = std::move(shown);
    mShownIdentities = std::move(identities);

    // A menu that was open when the list last changed was left alone; its items catch up here
    // once it has closed.
    if (mChooserStale || changedShape || changedTitles)
        _rebuildChooser();

    if (changedShape)
    {
        mSourceList->updateContent();

        // The list is as tall as its contents, so a row arriving or leaving moves everything
        // under it. Without this the detail block below would keep the old list's height.
        resized();
    }
    else
    {
        mSourceList->repaint(); // Same rows, new meters: no need to rebuild the list.
    }

    // The choice follows the window, so the dropdown is told even when the rows did not change
    // shape: a pid moving under a window keeps its id, a closed window clears it, and picking
    // that entry again is then a change.
    _syncChooserSelection();

    _clearLostNotice();

    _updateEnablements();
}

//==============================================================================
int SamplePageView::getNumRows()
{
    // One more than there are applications: row zero is "everything", which is always
    // offered because it is the fallback when nothing else here can work.
    return (int) mShownSources.size() + 1;
}

int SamplePageView::_sourceBandIndex(int inRow) const
{
    // Row zero is "everything", which belongs to no application and takes band zero. The
    // rest count a new band each time the process changes, walking from the top so the
    // phase follows the data and not wherever the viewport happens to start.
    if (inRow <= 0)
        return 0;

    auto band = 1;

    for (auto i = 1; i < inRow; ++i)
        if (_shownSource(i).ownerPid != _shownSource(i - 1).ownerPid)
            ++band;

    return band;
}

quarry::lnf::BandEdges SamplePageView::_sourceBandEdges(int inRow) const
{
    // Row zero is "everything", a band of one: it opens and closes itself.
    if (inRow <= 0)
        return {};

    const auto index = inRow - 1;
    const auto last = (int) mShownSources.size() - 1;
    const auto pid = _shownSource(index).ownerPid;

    return { index == 0 || _shownSource(index - 1).ownerPid != pid,
             index >= last || _shownSource(index + 1).ownerPid != pid };
}

void SamplePageView::paintListBoxItem(int row, Graphics& g, int width, int height, bool)
{
    if (! isPositiveAndBelow(row, getNumRows()))
        return;

    const auto isEverything = row == 0;
    const auto chosen = isEverything
                          ? mPick.kind == SourceOrder::SourcePick::Kind::everything
                          : _isSelected(_shownSource(row - 1));

    const auto fullRow = juce::Rectangle<int>(0, 0, width, height);
    const auto edges = _sourceBandEdges(row);

    // The band is one application, not one row, and the gap at its edges is what actually
    // separates one application from the next. See listRowBackground.
    quarry::lnf::listRowBackground(g, fullRow, _sourceBandIndex(row), chosen,
                                   okstudio::obsidian::accentOf(*this).base, edges);

    auto bounds = fullRow.reduced(2, 1);

    // The accent bar takes the left three pixels of a selected row, so the text starts
    // after it rather than under it. Unselected rows keep the same indent so nothing
    // shifts sideways as the selection moves.
    bounds.removeFromLeft(3);

    g.setColour(TEXT_MAIN);
    g.setFont(UIDefines::ROW_TITLE_FONT());

    if (isEverything)
    {
        // The caveat trails the choice it applies to. Right-aligned in its own column it sat
        // level with the header above and read as a label for the whole list.
        auto text = bounds.reduced(8, 0);
        const auto label = _everythingLabel();

        const auto labelWidth = GlyphArrangement::getStringWidthInt(g.getCurrentFont(), label);
        g.drawText(label, text.removeFromLeft(labelWidth + 12), Justification::centredLeft, true);

        // "guessed", not a sentence about it: the rail is narrow, and this is the same word
        // the library puts on the captures that come out of this choice.
        g.setColour(TEXT_DIM);
        g.setFont(UIDefines::ROW_META_FONT());
        g.drawText("source guessed", text, Justification::centredLeft, true);
        return;
    }

    const auto& source = _shownSource(row - 1);

    auto text = bounds.reduced(8, 0);
    auto meter = text.removeFromRight(meterColumnWidth).withSizeKeepingCentre(meterColumnWidth, 6);
    text.removeFromRight(10);

    // A window that closed while the pointer was on the list keeps its place so nothing moves,
    // dimmed, with no meter and no volume: it says what was there and cannot be picked.
    const auto textAlpha = source.gone ? 0.4f : 1.0f;

    // The volume the app is set to is baked into anything captured from it, so it is said
    // here rather than discovered afterwards in a file that came back quiet.
    if (! source.gone && source.hasAudioSession && source.volume < 0.999f)
    {
        auto warning = text.removeFromRight(70);
        g.setFont(UIDefines::ROW_META_FONT());
        g.setColour(Colours::orange);
        g.drawText(String(roundToInt(source.volume * 100.0f)) + "%", warning,
                   Justification::centredRight, false);
        g.setColour(chosen ? TEXT_MAIN : TEXT_DIM);
    }

    const auto accent = chosen ? okstudio::obsidian::accentOf(*this).base : TEXT_DIM;

    // A window with no audio session has no level, and an empty meter track sitting there
    // would read as silence rather than as "nothing to meter". Most of the list is in that
    // state now, so the track is drawn only where there is something to put in it.
    const auto paintMeter = [&](juce::Rectangle<int> inBounds) {
        if (! source.gone && source.hasAudioSession)
            drawMeter(g, inBounds, source.shownPeak, accent);
    };

    // One window, so the application is the row. Its name is the thing being picked, so it
    // takes TEXT_MAIN like a title would, and there is no gutter to rule off.
    if (! source.oneOfSeveral)
    {
        g.setColour(TEXT_MAIN.withMultipliedAlpha(textAlpha));
        g.drawText(source.saysProcessId ? _titleOf(source) : appLabel(source.name), text, Justification::centredLeft, true);
        paintMeter(meter);
        return;
    }

    // Several rows, one application. The title is the only thing that says which is which, so
    // it gets the room and it gets TEXT_MAIN; the name is printed once, against the first of
    // its windows, and left off the rest. Repeated down every row it was a column of
    // identical cells, which costs a read and settles nothing.
    //
    // What was missing was anything holding the group together, which left every row after
    // the first as an orphan with an empty column where the name would be. The band behind
    // the whole application and the rule down its gutter are that, and the name column keeps
    // its width on every row so the titles still line up.
    const auto index = row - 1;
    const auto firstOfGroup = index == 0 || _shownSource(index - 1).ownerPid != source.ownerPid;

    auto label = text.removeFromLeft(appGutterWidth);

    if (firstOfGroup)
    {
        g.setColour(TEXT_DIM.withMultipliedAlpha(textAlpha));
        g.setFont(UIDefines::ROW_META_FONT());
        g.drawText(appLabel(source.name), label, Justification::centredLeft, true);
    }

    quarry::lnf::listGroupRule(g, fullRow, text.getX() - appGutterRuleInset, edges);

    g.setColour(TEXT_MAIN.withMultipliedAlpha(textAlpha));
    g.setFont(UIDefines::ROW_TITLE_FONT());
    g.drawText(_titleOf(source), text, Justification::centredLeft, true);

    paintMeter(meter);
}

void SamplePageView::listBoxItemClicked(int row, const MouseEvent&)
{
    if (! isPositiveAndBelow(row, getNumRows()))
        return;

    // Changing source mid-take would splice two applications into one file, so the choice is
    // locked while recording rather than silently ignored.
    if (mRecorder != nullptr && mRecorder->isRecording())
        return;

    if (row == 0)
    {
        _pick(SourceOrder::SourcePick::everythingPick());
        mStatusText = _inHost() ? "Ready to record everything except " + mHostName + ". The source will be a guess."
                                : String("Ready to record everything. The source will be a guess.");
    }
    else
    {
        const auto& picked = _shownSource(row - 1);

        if (picked.gone)
        {
            mStatusText = "That window closed.";
            repaint();
            return;
        }

        // Asked of Windows, not of the list, which is up to a quarter of a second old: a window
        // that closed since keeps the previous pick rather than replacing it with one that cannot
        // be recorded.
        if (const auto pick = _pickOf(picked); ! _pickIsLive(pick) || ! _pick(pick))
        {
            mStatusText = "That window closed.";
            repaint();
            return;
        }

        // Say the window back, because on a row that is one of several it is the only part
        // that identifies what was picked.
        const auto what = _titleOf(picked);

        mStatusText = picked.hasAudioSession
                        ? "Ready to record " + what
                        : "Ready to record " + what + ". Nothing playing yet.";
        mStatusText += _soundOnlyNote();
    }

    _updateEnablements();
    repaint();
}

//==============================================================================
const SamplePageView::SourceRow& SamplePageView::_shownSource(int inListRow) const
{
    jassert(isPositiveAndBelow(inListRow, (int) mShownSources.size()));
    return mSources[mShownSources[(size_t) inListRow]];
}

const SamplePageView::SourceRow* SamplePageView::_selectedSource() const
{
    // By the pick, against the live rows: the row that was chosen is the one recorded. A closed
    // window resolves to nothing, never to another window of the same application, and a window
    // handle that comes back under another owner is another key.
    std::vector<SourceOrder::Key> keys;
    std::vector<bool> isGone;

    for (const auto& source : mSources)
    {
        keys.push_back(_keyOf(source));
        isGone.push_back(source.gone);
    }

    const auto index = SourceOrder::resolvePick(mPick, keys, isGone);
    return index == SourceOrder::none ? nullptr : &mSources[index];
}

String SamplePageView::_titleOf(const SourceRow& inRow)
{
    if (inRow.sharesWindow || inRow.saysProcessId)
        return SourceOrder::fullName(_nameOf(inRow), inRow.saysProcessId);

    return inRow.oneOfSeveral && inRow.windowTitle.isNotEmpty() ? inRow.windowTitle : inRow.name;
}

SourceOrder::Name SamplePageView::_nameOf(const SourceRow& inRow)
{
    return { appLabel(inRow.name), inRow.windowTitle, inRow.processId, inRow.sharesWindow,
             inRow.sharesWindow || (inRow.oneOfSeveral && inRow.windowTitle.isNotEmpty()) };
}

SourceOrder::Key SamplePageView::_keyOf(const SourceRow& inRow)
{
    return SourceOrder::key(inRow.ownerPid, inRow.windowHandle, inRow.processId, inRow.windowMark);
}

bool SamplePageView::_isSelected(const SourceRow& inRow) const
{
    return mPick.isRow() && ! inRow.gone && _keyOf(inRow) == mPick.key;
}

SourceOrder::SourcePick SamplePageView::_pickOf(const SourceRow& inRow)
{
    return SourceOrder::SourcePick::onRow(_keyOf(inRow));
}

bool SamplePageView::_pick(const SourceOrder::SourcePick& inPick, PickedBy inBy)
{
    // The window the row or the item was made from, by the mark it got then. Never one that has its
    // handle now.
    auto chosen = inPick.isWindow()
                    ? mListedWindows.choose(inPick.key.windowHandle, inPick.key.ownerPid, inPick.key.mark)
                    : std::make_optional(quarry::sampler::ChosenWindow());

    if (! chosen.has_value())
        return false;

    mPick = inPick;
    mChosen = std::move(*chosen);

    if (inBy == PickedBy::hand)
        mFollowingSound = false;

    _clearNotice(mFollowedNotice);
    _clearNotice(closedNotice);
    _clearNotice(menuChangedNotice);
    _clearLostNotice();
    return true;
}

void SamplePageView::_unpick()
{
    mPick = {};
    mChosen = {};
}

String SamplePageView::_soundOnlyNote() const
{
    return mChosen.soundOnly.isEmpty() ? String() : " Sound only: " + mChosen.soundOnly + ".";
}

void SamplePageView::_clearNotice(const String& inNotice)
{
    if (mStatusText == inNotice)
        mStatusText = {};
}

void SamplePageView::_clearLostNotice()
{
    using State = SourceOrder::PickState;
    const auto now = _pickState();

    for (const auto state : { State::soundMoved, State::notShowing, State::stopped })
        if (state != now)
            _clearNotice(SourceOrder::lostPickText(state));
}

SourceOrder::PickState SamplePageView::_pickState() const
{
    std::vector<SourceOrder::Key> keys;
    std::vector<bool> isGone;

    for (const auto& source : mSources)
    {
        keys.push_back(_keyOf(source));
        isGone.push_back(source.gone);
    }

    return SourceOrder::pickState(mPick, keys, isGone);
}

bool SamplePageView::_selectionLost() const
{
    return mPick.isRow() && _selectedSource() == nullptr;
}

void SamplePageView::_dropPickIfWindowGone()
{
    if (! mPick.isWindow())
        return;

    const auto state = quarry::sampler::windowState(mPick.key.windowHandle);
    const auto tagLost = mChosen.tag != nullptr && ! quarry::sampler::isStillOpen(mChosen.tag->window());

    // Only the pure rule decides, so it is the one the tests exercise.
    if (! SourceOrder::shouldClearPick(mPick, _selectedSource() != nullptr, state.exists, state.ownerPid, tagLost))
        return;

    // Cleared, not kept: the handle is free for Windows to give to another window, and a pick that
    // outlived its window could come back as that one.
    _unpick();

    // Said once (the pick is gone, so it cannot be said again), and never over a take's own
    // status: a running take is not affected and its message is the one that matters. Not said
    // for a pick Quarry made itself, which is made again from what is playing.
    if (! mFollowingSound && ! (mRecorder != nullptr && mRecorder->isRecording()))
        mStatusText = closedNotice;
}

File SamplePageView::_libraryRoot() const
{
    return TakeNaming::captureFolder(mProcessor.getValueTree());
}

void SamplePageView::_updateEnablements()
{
    const auto recording = mRecorder != nullptr && mRecorder->isRecording();
    const auto* source = _selectedSource();
    const auto everything = mPick.kind == SourceOrder::SourcePick::Kind::everything;

    // Title alongside text, not instead of it. JUCE's button handler returns the component
    // title when there is one and only falls back to the button text when there is not, so
    // a title set once at construction announces "Record" to a screen reader while the
    // button says STOP. Either both move or neither is set.
    mRecordButton->setButtonText(recording ? "STOP" : "RECORD");
    mRecordButton->setTitle(recording ? "Stop recording" : "Record");

    // Only on screen when it has something to fix. A permanent button for a rare problem is
    // a control that is dead almost always, which teaches you to stop looking at that corner
    // of the page; and when it did appear it had to explain itself, because nothing about a
    // standing "SET TO 100%" says what it acts on or why you would want it.
    // Not in the narrow window, which has room for the act of recording and nothing else.
    const auto quiet = mShowCaptures && ! recording && source != nullptr && source->hasAudioSession
                    && source->volume < 0.999f;

    mFixVolumeButton->setVisible(quiet);
    mFixVolumeButton->setEnabled(quiet);

    // Braced. Without them the second line sat outside the `if`, ran on every refresh, and
    // dereferenced a null `source` -- which is what the page holds until something is picked,
    // so the app took an access violation building its own first window and never drew one.
    if (quiet)
    {
        mFixVolumeButton->setButtonText("TURN " + appLabel(source->name).toUpperCase() + " UP TO 100%");
        mFixVolumeButton->setTitle("Turn " + appLabel(source->name) + " up to 100%");
    }

    // Everything is always recordable: it is the path that does not need process loopback,
    // and so the one that still works on a Windows too old for the rest of this page.
    mRecordButton->setEnabled(recording
                              || everything
                              || (source != nullptr && WasapiProcessLoopback::isSupported()));

    mFolderButton->setEnabled(! recording);

    // Changeable between takes only: a take is either filmed or not from its first second.
    // A source with no window stays clickable, since the choice is remembered and the next
    // source may have one; the tooltip says why a take of this one would be sound only.
    const auto noWindow = ! everything && source != nullptr && source->windowHandle == 0;
    mPictureButton->setEnabled(! recording);
    mPictureButton->setTooltip(noWindow ? "This source has no window to record"
                                        : "Also record the window's picture to an mp4 next to the wav");

    // The same rule: settled when a take starts, and remembered for the next source even when
    // this one cannot use it.
    mSplitButton->setEnabled(! recording);
    mSplitButton->setTooltip(everything ? String("Pick one window to use this. Everything is always one take")
                             : noWindow ? String("This source has no window, so it is always one take")
                                        : String("Start a new take for each song. Goes by what the application tells Windows it is "
                                                 "playing, or by the window's title if it says nothing. Sound only for now"));

    mFolderButton->setTooltip("Captures are kept in " + _libraryRoot().getFullPathName());

    if (mLibraryView != nullptr)
        mLibraryView->setTranscribeAllowed(! recording);
}

//==============================================================================
bool SamplePageView::isCapturing() const
{
    return mRecorder != nullptr && mRecorder->isRecording();
}

void SamplePageView::_toggleRecording(const String& stoppedBecause)
{
    if (mRecorder == nullptr)
        return;

    if (mRecorder->isRecording())
    {
        auto written = false;
        mStatusText = _finishTake(written, stoppedBecause);

        mRecordLevel[0] = 0.0f;
        mRecordLevel[1] = 0.0f;

        // A take that just landed should be in the list without being asked for, selected and
        // tagged NEW. The status line keeps saying where it was saved rather than its title.
        if (written)
        {
            mPendingSelect = mLastWrittenFile;
            mPendingIsNew = true;
            mPendingSayTitle = false;
            _rescanLibrary();
        }

        _updateEnablements();
        repaint();
        return;
    }

    const auto everything = mPick.kind == SourceOrder::SourcePick::Kind::everything;

    // A window pick is checked with Windows now, not against the list, which is up to a quarter of
    // a second old: the window may have closed since, and its application's other windows are not
    // it. Closed ends the pick; hidden or cloaked keeps it and refuses to start, so it works
    // again when the window is showing. Nothing is opened until this passes, so a refusal leaves
    // no audio and no picture behind.
    if (mChosen.isSet())
    {
        switch (quarry::sampler::checkPickedWindow(mChosen))
        {
            case quarry::sampler::PickedWindow::usable:
                break;

            case quarry::sampler::PickedWindow::notShowing:
                mStatusText = SourceOrder::lostPickText(SourceOrder::PickState::notShowing);
                repaint();
                return;

            case quarry::sampler::PickedWindow::gone:
                _unpick();
                mStatusText = closedNotice;
                _syncChooserSelection();
                _updateEnablements();
                repaint();
                return;
        }
    }

    const auto* source = _selectedSource();

    if (! everything && source == nullptr)
    {
        mStatusText = _selectionLost() ? SourceOrder::lostPickText(_pickState()) : String("Pick an application first.");
        repaint();
        return;
    }

    // Whether this take is filmed is settled before the sound starts, because the screen
    // recorder has to be the audio recorder's tap before the first block is delivered.
    quarry::sampler::ScreenRecorder::Target pictureTarget;
    auto wantPicture = false;
    auto pictureSkippedNote = String();

    if (mPictureButton->getToggleState())
    {
        if (everything)
        {
            pictureTarget.primaryMonitor = true;
            wantPicture = true;
        }
        else if (mChosen.tag != nullptr)
        {
            pictureTarget.window = mChosen;
            wantPicture = true;
        }
        else if (! mChosen.isSet())
        {
            pictureSkippedNote = " (sound only: this source has no window)";
        }
    }

    // Said for as long as the take runs, picture wanted or not: it has no title or address either, and
    // is not divided.
    const auto splitWanted = mSplitButton->getToggleState();
    mPictureStoppedNote = mChosen.soundOnly.isEmpty() ? String()
                        : (splitWanted ? " (one take, sound only: " : " (sound only: ") + mChosen.soundOnly + ")";

    // Whether it is divided, too. When it is not, although the switch is on, the status line says why
    // for as long as the take runs: finding out after an hour would be too late.
    mSplitting = false;
    mOneTakeNote = {};

    if (splitWanted)
    {
        quarry::sampler::SplitChances chances;
        chances.everything = everything;
        chances.hasWindow = mChosen.isSet();
        chances.withPicture = wantPicture;
        chances.tagged = mChosen.tag != nullptr;

        const auto why = quarry::sampler::whyOneTake(chances);
        mSplitting = why.isEmpty();

        if (! mSplitting && mChosen.soundOnly.isEmpty())
            mOneTakeNote = " (one take: " + why + ")";
    }

    mRecorder->setSplitting(mSplitting);

    if (wantPicture)
        mRecorder->setTap(mScreen.get());

    Result started = Result::ok();
    String what;

    if (everything)
    {
        // In a host the endpoint is the wrong thing to record: it carries the host's own
        // output, this plugin's audition voice with it, so the take would be the session
        // played back into itself. There "everything" is the machine minus the host's process
        // tree, which is the same exclusion the list already makes by leaving the host out.
        //
        // That needs process loopback. Without it the choice is refused rather than quietly
        // served from the endpoint, because a take with the host in it is not what was asked for.
        if (! _inHost())
            started = mRecorder->startEndpoint(_libraryRoot());
        else if (WasapiProcessLoopback::isSupported())
            started = mRecorder->startEverythingExcept((uint32) GetCurrentProcessId(), _libraryRoot());
        else
            started = Result::fail("This version of Windows cannot leave " + mHostName
                                   + " out of the recording. Use the standalone Quarry for this.");

        what = "everything";
    }
    else
    {
        okstudio::capture::AudioSession session;
        session.processId   = source->processId;
        session.processName = source->name;
        session.volume      = source->volume;
        session.peak        = source->peak;
        session.isPlaying   = source->isPlaying;

        // The executable path is not carried on the row, and the sidecar wants it, so it is
        // fetched fresh here from the one session that matches. A window that holds no session
        // matches nothing, so the process is asked directly instead.
        for (const auto& live : WasapiProcessLoopback::sessions())
            if (live.processId == source->processId)
                session.executablePath = live.executablePath;

        if (session.executablePath.isEmpty())
            session.executablePath = quarry::sampler::executablePathOf(source->processId);

        // The window that was picked, so the take is described by that window, or by none, or the
        // start fails.
        started = mRecorder->start(session, _libraryRoot(), mChosen);

        what = _titleOf(*source);
    }

    if (started.failed())
    {
        mRecorder->setTap(nullptr);
        mSplitting = false;
        mOneTakeNote = {};
        mPictureStoppedNote = {};
        mStatusText = started.getErrorMessage();
        _updateEnablements();
        repaint();
        return;
    }

    mStatusText = "Recording " + what + " ..." + pictureSkippedNote + mPictureStoppedNote;

    if (wantPicture)
    {
        // The audio is running, so its rate is known, which the picture's soundtrack needs. The
        // temp file lives in the capture folder so that filing it beside the wav is a rename
        // on one volume. A dot and a .part ending keep the library scan and Explorer's
        // thumbnails away from a file that is not finished.
        const auto root = _libraryRoot();
        auto pictureStarted = Result::ok();

        if (! root.createDirectory())
        {
            pictureStarted = Result::fail("could not make the capture folder");
        }
        else
        {
            mPictureTempFile = root.getChildFile(".quarry-picture-"
                                                 + String::toHexString(Random::getSystemRandom().nextInt64())
                                                 + ".mp4.part");
            pictureStarted = mScreen->start(pictureTarget, mPictureTempFile, mRecorder->sampleRate());
        }

        if (pictureStarted.wasOk())
        {
            mTakeHasPicture = true;
            mStatusText = "Recording " + what + ", with picture";
        }
        else
        {
            // The sound is already running and stays running; only the picture is given up.
            mPictureTempFile = File();
            // Said for as long as the take runs: finding out afterwards would be too late.
            mPictureStoppedNote = " (sound only: " + pictureStarted.getErrorMessage() + ")";
            mStatusText = "Recording " + what + mPictureStoppedNote;
        }
    }

    _updateEnablements();
    repaint();
}

void SamplePageView::_fixSelectedVolume()
{
    const auto* source = _selectedSource();

    if (source == nullptr)
        return;

    const auto name = appLabel(source->name);
    const bool set = WasapiProcessLoopback::setSessionVolume(source->processId, 1.0f);

    // Read it back rather than trust the call. An application can hold several sessions; the
    // warning is the lowest of them, and Windows is asked to set one, the first it lists. Saying
    // "back to full volume" with another still at 30% sends a quiet take out the door.
    _refreshSources();

    const auto* after = _selectedSource();

    if (! set)
        mStatusText = "Could not change that application's volume.";
    else if (after == nullptr || ! after->hasAudioSession)
        mStatusText = "Set " + name + " to full volume, but could not check it: its sound has stopped.";
    else if (after->volume < 0.999f)
        mStatusText = name + " has another sound still at " + String(roundToInt(after->volume * 100.0f))
                    + "%. Raise it in the Windows Volume Mixer.";
    else
        mStatusText = "Set " + name + " back to full volume.";

    repaint();
}

//==============================================================================
// The library.

bool SamplePageView::shouldDropFilesWhenDraggedExternally(const DragAndDropTarget::SourceDetails& details,
                                                          StringArray& files,
                                                          bool& canMoveFiles)
{
    // Offered as a copy. A move would take the take out of the library and leave its sidecar
    // describing nothing.
    canMoveFiles = false;

    if (mLibraryView == nullptr || ! mLibraryView->isTakeDragSource(details.sourceComponent.get()))
        return false;

    return quarry::sampler::filesForTakeDrag(details.description, files);
}

const quarry::sampler::LibraryEntry* SamplePageView::_selectedEntry() const
{
    return mLibraryView != nullptr ? mLibraryView->selectedEntry() : nullptr;
}

void SamplePageView::_rescanLibrary()
{
    if (mScanPool == nullptr)
        return;

    // A scan already running started before whatever asked for this one, so it may miss it:
    // run again once it lands rather than dropping the request.
    if (mScanRunning.exchange(true))
    {
        mRescanAgain.store(true);
        return;
    }

    const auto root = _libraryRoot();

    mScanPool->addJob([this, root]() {
        auto found = quarry::sampler::SampleLibrary::scan(root);

        // Back to the message thread to publish. The SafePointer is what makes closing the
        // window mid-scan safe rather than a race nobody would ever reproduce on purpose.
        Component::SafePointer<SamplePageView> safe(this);

        MessageManager::callAsync([safe, found = std::move(found)]() mutable {
            if (safe == nullptr)
                return;

            safe->mCapturedCount = (int) found.size();
            safe->mScanRunning.store(false);

            safe->mQuietSelection = true;
            safe->mLibraryView->setEntries(std::move(found));
            safe->mQuietSelection = false;

            safe->_updateEnablements();
            safe->repaint();

            const auto again = safe->mRescanAgain.exchange(false);

            if (safe->mPendingSelect != File()
                && (safe->_selectFile(safe->mPendingSelect, safe->mPendingIsNew, safe->mPendingSayTitle) || ! again))
            {
                safe->mPendingSelect = File();
                safe->mPendingIsNew = false;
                safe->mPendingSayTitle = true;
            }

            if (again)
                safe->_rescanLibrary();
        });
    });
}

int SamplePageView::narrowContentWidth() const
{
    return narrowWidth;
}

int SamplePageView::narrowContentHeight() const
{
    // Everything the narrow page lays out, plus the page's own inset. Spelled out rather than
    // measured so the window is sized before the layout runs rather than after it.
    return 4 + chooserHeight + 8 + pictureButtonHeight + switchGap + pictureButtonHeight + 12 + meterHeight + 4 + statusHeight + 10 + primaryButtonHeight
         + 8 + capturesButtonHeight;
}

void SamplePageView::_rebuildChooser()
{
    if (mSourceChooser == nullptr)
        return;

    // Never under an open menu, nor between its closing and its result being consumed (isMenuOpen
    // covers both). The menu works on a copy of the items and what each stands for (PickChooser),
    // and the items are replaced only when no menu can still be about to report. New rows appear
    // the next time it opens.
    if (mSourceChooser->isMenuOpen())
    {
        mChooserStale = true;
        return;
    }

    mChooserStale = false;
    mSourceChooser->clear(dontSendNotification);
    mSourceChooser->picks.clear();

    // Ids are positions in the chooser's picks, one-based: the item is its pick, not a place in a list.
    mSourceChooser->addItem(_everythingLabel(), 1);
    mSourceChooser->picks.push_back(SourceOrder::SourcePick::everythingPick());

    for (size_t i = 0; i < mShownSources.size(); ++i)
    {
        const auto& source = mSources[mShownSources[i]];

        if (source.gone)
            continue;

        // The window title is what tells two of one application apart, so it is what the item
        // leads with; the name follows it for the ones showing a single window.
        // A row that needs more than that is called what the list calls it.
        auto label = source.sharesWindow || source.saysProcessId ? _titleOf(source)
                   : source.oneOfSeveral && source.windowTitle.isNotEmpty()
                       ? appLabel(source.name) + "  " + source.windowTitle
                       : appLabel(source.name);

        // addItem refuses an empty string, and a process can come back without a name.
        if (label.trim().isEmpty())
            label = "pid " + String((int) source.processId);

        mSourceChooser->picks.push_back(_pickOf(source));
        mSourceChooser->addItem(label, (int) mSourceChooser->picks.size());
    }

    _syncChooserSelection();
}

bool SamplePageView::_pickIsLive(const SourceOrder::SourcePick& inPick) const
{
    if (! inPick.isRow())
        return true;

    std::vector<SourceOrder::Key> keys;
    std::vector<bool> isGone;

    for (const auto& source : mSources)
    {
        keys.push_back(_keyOf(source));
        isGone.push_back(source.gone);
    }

    // A window the list does not show is asked of Windows: a window that is only hidden is still
    // the one that was meant (Record says when it is not showing).
    return SourceOrder::pickStillThere(inPick, keys, isGone, [this](const SourceOrder::Key& inKey) {
        return mListedWindows.isOpen(inKey.windowHandle, inKey.ownerPid, inKey.mark);
    });
}

void SamplePageView::_chooserChoice(const SourceOrder::MenuChoice& inChoice)
{
    using Kind = SourceOrder::MenuChoice::Kind;

    // Changing source mid-take is locked, as in the list.
    const auto locked = mRecorder != nullptr && mRecorder->isRecording();

    if (! locked && inChoice.kind != Kind::dismissed)
    {
        // The pick is what the item meant when the menu was built, checked live by the chooser and
        // once more as the window is taken hold of.
        if (inChoice.kind == Kind::closed || ! _pick(inChoice.pick))
            mStatusText = menuChangedNotice;
        else if (mChosen.soundOnly.isNotEmpty())
            mStatusText = "Ready to record." + _soundOnlyNote();
        else if (mStatusText.contains(" Sound only: "))
            mStatusText = {}; // Said of the last pick, or of this one before it was picked again.
    }

    // The menu is gone and its result consumed: items held back while it was open are rebuilt now
    // (which also syncs the shown selection to the pick), else just the selection.
    if (mChooserStale)
        _rebuildChooser();
    else
        _syncChooserSelection();

    _updateEnablements();
    repaint();
}

void SamplePageView::_syncChooserSelection()
{
    // Not while the menu is open: its ticked item and result belong to the menu.
    if (mSourceChooser == nullptr || mSourceChooser->isMenuOpen())
        return;

    // Follows the pick rather than carrying its own: the list and the dropdown are two ways of
    // saying the same thing and must not be able to disagree. An item is selected when its pick is
    // the current one and a live row has it, so a pid changing under a window moves nothing and a
    // closed one selects nothing.
    int wanted = 0;

    for (size_t i = 0; i < mSourceChooser->picks.size(); ++i)
    {
        if (mSourceChooser->picks[i] != mPick)
            continue;

        if (mPick.kind == SourceOrder::SourcePick::Kind::everything || _selectedSource() != nullptr)
            wanted = (int) i + 1;

        break;
    }

    // A pick that is hidden for now has no item. The box says so, and it goes when the window is back.
    const auto* source = _selectedSource();
    mSourceChooser->setTextWhenNothingSelected(
        SourceOrder::chooserPrompt(_pickState(), source != nullptr ? _titleOf(*source) : String()));
    mSourceChooser->setSelectedId(wanted, dontSendNotification);
}

void SamplePageView::_setCapturesVisible(bool shouldShow)
{
    const auto was = mShowCaptures;

    mShowCaptures = shouldShow;
    mProcessor.getValueTree().setProperty(NnId::CaptureBrowserVisibleId, shouldShow, nullptr);

    mCapturesButton->setButtonText(shouldShow ? "hide captures" : "captures");
    mCapturesButton->setTitle(shouldShow ? "Hide captures" : "Show captures");

    for (auto* part : { static_cast<Component*>(mLibraryView.get()),
                        static_cast<Component*>(mLinkBox.get()),
                        static_cast<Component*>(mDownloadButton.get()),
                        static_cast<Component*>(mDownloadPathLabel.get()),
                        static_cast<Component*>(mDownloadChangeButton.get()),
                        static_cast<Component*>(mMediaButtons[0].get()),
                        static_cast<Component*>(mMediaButtons[1].get()),
                        static_cast<Component*>(mMediaButtons[2].get()),
                        static_cast<Component*>(mPlaylistToggle.get()),
                        static_cast<Component*>(mFolderButton.get()),
                        static_cast<Component*>(mSourceList.get()),
                        static_cast<Component*>(mSourceFilter.get()) })
        if (part != nullptr)
            part->setVisible(shouldShow);

    // The dropdown stands in for the list, so exactly one of them is up at a time.

    if (mSourceChooser != nullptr)
    {
        mSourceChooser->setVisible(! shouldShow);
        _rebuildChooser();
    }

    // Before laying out, because the window is about to change width and resized() should run
    // against the size the page is going to have rather than the one it is leaving.
    if (was != shouldShow && onPreferredWidthChanged)
        onPreferredWidthChanged();

    resized();
    repaint();
}

void SamplePageView::_openSelectedInTranscribe()
{
    const auto* entry = _selectedEntry();

    if (entry == nullptr)
        return;

    // The entire reason this page lives inside Quarry rather than beside it: a captured
    // sample is one click from the transcriber, and from the player that comes with it.
    if (auto* audio = mProcessor.getSourceAudioManager(); audio != nullptr && audio->onFileDrop(entry->audioFile))
    {
        // Left in place for the return trip, which lands back on this page with the status
        // line still saying what happened.
        mStatusText = "Loaded " + entry->displayName() + " into Transcribe.";
        repaint();

        // Last, because it takes this page off screen.
        if (onTranscribeRequested)
            onTranscribeRequested();

        return;
    }

    mStatusText = "Could not load that sample into Transcribe.";
    repaint();
}

void SamplePageView::_revealSelected()
{
    if (const auto* entry = _selectedEntry())
        entry->audioFile.revealToUser();
}

void SamplePageView::_deleteSelected()
{
    const auto* entry = _selectedEntry();

    if (entry == nullptr)
        return;

    const auto name = entry->displayName();

    // To the recycle bin, not gone. A browser whose delete button is final is one you stop
    // trusting with anything you care about.
    mStatusText = quarry::sampler::SampleLibrary::remove(*entry)
                    ? "Moved " + name + " to the recycle bin."
                    : "Could not delete " + name + ".";

    _rescanLibrary();
    repaint();
}

void SamplePageView::_saveTag(const quarry::sampler::LibraryEntry& inBefore, const String& inName, bool inOn)
{
    StringArray onDisk;

    // On the message thread, as delete is: a few hundred bytes to a file beside the take, and the
    // view has already shown the change, so there is nothing to wait for and nothing to hide. A
    // sidecar that cannot be written is refused at once, a swap that fails gives up within
    // 60 ms (SampleLibrary::replaceText), and a take another Quarry is saving is refused at once
    // rather than waited for. What is left is a folder on a share that has stalled, which holds
    // this up as it holds up delete and every other thing the page does with a file.
    bool busy = false;

    if (! quarry::sampler::SampleLibrary::setTag(inBefore, inName, inOn, onDisk, &busy))
    {
        // The sidecar is untouched, so what is on disk is what the take had before. Put the view
        // back to it rather than leave a tag on screen that a rescan would take away.
        mLibraryView->setTags(inBefore.audioFile, inBefore.tags);
        mStatusText = busy ? "Another Quarry is saving tags for " + inBefore.displayName() + ". Click the tag again."
                           : "Could not save the tags for " + inBefore.displayName() + ".";
        mStatusHeldUntil = Time::getCurrentTime() + RelativeTime::seconds(6.0);
        mTagFailureText = mStatusText;
        repaint();
        return;
    }

    // Saved. A failure message still showing is out of date, and following it would undo this.
    // Only that message goes: anything else on the status line since is left as it is.
    if (mTagFailureText.isNotEmpty() && mStatusText == mTagFailureText)
    {
        mStatusText = "Saved the tags for " + inBefore.displayName() + ".";
        mStatusHeldUntil = {};
        repaint();
    }

    mTagFailureText = {};

    // The file is the record. It can hold a tag the view had not seen (the view's copy is from the
    // last scan), and then what the view guessed is not what is there.
    if (onDisk != quarry::sampler::taketags::toggled(inBefore.tags, inName))
        mLibraryView->setTags(inBefore.audioFile, onDisk);

    // A scan that is running may have read this sidecar before the write, and would then put the
    // old tags back when it lands. Another once it finishes reads the new ones.
    if (mScanRunning.load())
        mRescanAgain.store(true);
}

void SamplePageView::_chooseFolder()
{
    mFileChooser = std::make_unique<FileChooser>("Where captured samples go", _libraryRoot());

    mFileChooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                              [this](const FileChooser& chooser)
                              {
                                  const auto chosen = chooser.getResult();

                                  if (chosen == File())
                                      return;

                                  mProcessor.getValueTree().setProperty(NnId::CaptureFolderId,
                                                                        chosen.getFullPathName(),
                                                                        nullptr);
                                  _rescanLibrary();
                                  repaint();
                              });
}

#endif // JUCE_WINDOWS
