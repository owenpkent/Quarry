//
// Created by Damien Ronssin on 06.03.23.
//

#include "QuarryMainView.h"

#include "QuarryLookAndFeel.h"

#include "TakeNaming.h"
#include "Views/ActivityDrawerLayout.h"
#include "Views/ProgressStripLayout.h"
#include "Views/SampleBarLayout.h"
#include "Views/UrlDrop.h"

// Last, deliberately: this reaches the Windows audio stack, and windows.h defines a
// Rectangle() that makes juce::Rectangle ambiguous in anything parsed after it.
#if JUCE_WINDOWS
    #include "Views/SamplePageView.h"
#endif

namespace
{
/** The margin either side of the content, and the width that content has always been. Both
    were spelled out at every use before the window had a second size to be. */
constexpr int contentMargin = 29;
constexpr int wideContentWidth = 941;
constexpr int windowHeight = 755;

/** How wide the Sample page's content is with its captures showing: a 1300 window. The list of
    takes has a navigation panel on one side and the picked take on the other, and at the width
    Transcribe has always had a title in it was cut to a few characters. Transcribe keeps its
    own width, being laid out in absolute coordinates against it. */
constexpr int sampleContentWidth = 1242;

/** What a title bar's frame and a little air cost a window that is as wide as its display. */
constexpr int displaySlack = 24;

/** Where the content starts, under the wordmark and the toolbar. */
constexpr int contentTop = 86;

/** How tall the content is at full height: not the whole window under contentTop, because the
    update line sits below it. */
constexpr int wideContentHeight = 625;

// The footer divides its own width between a folder path and a status message, and the division
// is checked in Tests/sample_bar_test.h against SampleBarLayout's copy of that width. The check
// is only worth anything if the copy is this number.
static_assert(SampleBarLayout::X == contentMargin && SampleBarLayout::WIDTH == wideContentWidth,
              "SampleBarLayout no longer describes the bar this view places");

/** The Sample page's content width on the display this view is on: the wider one where it
    fits, and never under the width the page had before there was a wider one, so a small
    display gets what it always got. */
int sampleContentWidthFor(const juce::Component& inView)
{
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* display = displays.getDisplayForRect(inView.getScreenBounds());

    if (display == nullptr)
        display = displays.getPrimaryDisplay();

    if (display == nullptr)
        return wideContentWidth;

    const auto room = display->userArea.getWidth() - displaySlack - 2 * contentMargin;
    return juce::jlimit(wideContentWidth, sampleContentWidth, room);
}
} // namespace


QuarryMainView::QuarryMainView(QuarryAudioProcessor& processor)
    : mProcessor(processor)
    , mVisualizationPanel(&processor)
    , mModelOptions(processor)
    , mNoteOptions(processor)
    , mQuantizePanel(processor)
{
    mProcessor.addListenerToStateValueTree(this);
    jassert(mProcessor.getValueTree().hasProperty(NnId::PlayheadCenteredId));

    mRecordButton = std::make_unique<DrawableButton>("RecordButton", DrawableButton::ButtonStyle::ImageRaw);
    mRecordButton->setClickingTogglesState(true);
    mRecordButton->setColour(DrawableButton::ColourIds::backgroundColourId, Colours::transparentBlack);
    mRecordButton->setColour(DrawableButton::ColourIds::backgroundOnColourId, Colours::transparentBlack);
    mRecordButton->setTooltip(QuarryTooltips::record);
    mRecordButton->setTitle("Record");
    mRecordButton->setHelpText(QuarryTooltips::record);

    // An empty ring at rest and a red ring with a dot while recording: the pair differs in shape
    // as well as in colour, so the armed state does not rest on hue alone.
    auto record_off_drawable = quarry::lnf::icon(okstudio::icons::record, TEXT_MAIN);
    auto record_on_drawable = quarry::lnf::icon(okstudio::icons::recording, RECORD_RED);

    mRecordButton->setImages(
        record_off_drawable.get(), nullptr, nullptr, nullptr, record_on_drawable.get(), nullptr, nullptr);

    mRecordButton->onClick = [this]() {
        bool is_on = mRecordButton->getToggleState();

        // Recording started
        if (is_on) {
            // Records from the input picked in the audio input panel, or from the host's audio
            // when none is picked. Only fails if a picked device could not be opened.
            if (!mProcessor.startRecording()) {
                mRecordButton->setToggleState(false, NotificationType::dontSendNotification);

                // Show why in the audio input panel, opening it if it isn't already up.
                mAudioInputView->refresh();
            }
        } else {
            // Recording has ended, set processor state to processing
            mProcessor.stopRecording();
        }

        updateEnablements();
    };

    mRecordButton->setToggleState(mProcessor.getState() == Recording, NotificationType::dontSendNotification);

    addAndMakeVisible(*mRecordButton);

    mClearButton = std::make_unique<DrawableButton>("ClearButton", DrawableButton::ButtonStyle::ImageRaw);
    mClearButton->setClickingTogglesState(false);
    mClearButton->setColour(DrawableButton::ColourIds::backgroundColourId, Colours::transparentBlack);
    mClearButton->setColour(DrawableButton::ColourIds::backgroundOnColourId, Colours::transparentBlack);
    mClearButton->setTooltip(QuarryTooltips::clear);
    mClearButton->setTitle("Clear audio and MIDI");
    mClearButton->setHelpText(QuarryTooltips::clear);

    auto bin_drawable = quarry::lnf::icon(okstudio::icons::trash, TEXT_MAIN);
    mClearButton->setImages(bin_drawable.get());

    mClearButton->onClick = [this]() {
        mProcessor.clear();
        mVisualizationPanel.clear();
        updateEnablements();
    };
    addAndMakeVisible(*mClearButton);


    mBackButton = std::make_unique<DrawableButton>("BackButton", DrawableButton::ButtonStyle::ImageRaw);
    mBackButton->setClickingTogglesState(false);
    mBackButton->setColour(DrawableButton::ColourIds::backgroundColourId, Colours::transparentBlack);
    mBackButton->setColour(DrawableButton::ColourIds::backgroundOnColourId, Colours::transparentBlack);
    auto back_icon_drawable = quarry::lnf::icon(okstudio::icons::skipToStart, TEXT_MAIN);
    mBackButton->setImages(back_icon_drawable.get());
    mBackButton->onClick = [this]() {
        mProcessor.getPlayer()->reset();
        mPlayPauseButton->setToggleState(false, sendNotification);
        mVisualizationPanel.getAudioMidiViewport().setViewPositionProportionately(0, 0);
    };
    mBackButton->setTooltip(QuarryTooltips::back);
    mBackButton->setTitle("Go to start");
    mBackButton->setHelpText(QuarryTooltips::back);
    addAndMakeVisible(*mBackButton);

    mPlayPauseButton = std::make_unique<DrawableButton>("PlayPauseButton", DrawableButton::ButtonStyle::ImageRaw);
    mPlayPauseButton->setClickingTogglesState(true);
    mPlayPauseButton->setColour(DrawableButton::ColourIds::backgroundColourId, Colours::transparentBlack);
    mPlayPauseButton->setColour(DrawableButton::ColourIds::backgroundOnColourId, Colours::transparentBlack);
    auto play_icon_drawable = quarry::lnf::icon(okstudio::icons::play, TEXT_MAIN);
    auto pause_icon_drawable = quarry::lnf::icon(okstudio::icons::pause, TEXT_MAIN);
    mPlayPauseButton->setImages(
        play_icon_drawable.get(), nullptr, nullptr, nullptr, pause_icon_drawable.get(), nullptr, nullptr, nullptr);

    mPlayPauseButton->onClick = [this]() {
        if (mProcessor.getState() == PopulatedAudioAndMidiRegions) {
            mProcessor.getPlayer()->setPlayingState(mPlayPauseButton->getToggleState());
        } else {
            mPlayPauseButton->setToggleState(false, sendNotification);
        }
    };
    mPlayPauseButton->setTooltip(QuarryTooltips::play_pause);
    mPlayPauseButton->setTitle("Play / Pause");
    mPlayPauseButton->setHelpText(QuarryTooltips::play_pause);

    addAndMakeVisible(*mPlayPauseButton);

    mCenterButton = std::make_unique<DrawableButton>("CenterButton", DrawableButton::ButtonStyle::ImageRaw);
    mCenterButton->setClickingTogglesState(true);
    mCenterButton->setColour(DrawableButton::ColourIds::backgroundColourId, Colours::transparentBlack);
    mCenterButton->setColour(DrawableButton::ColourIds::backgroundOnColourId, Colours::transparentBlack);
    // Arrows spreading from the centre line when the playhead is free to leave it, and drawing
    // in to it when it is held there. Shape as well as colour, for the same reason as record.
    auto center_icon_drawable_off = quarry::lnf::icon(okstudio::icons::unfoldHorizontal, TEXT_MAIN);
    auto center_icon_drawable_on =
        quarry::lnf::icon(okstudio::icons::foldHorizontal, okstudio::obsidian::accentOf(*this).base);
    mCenterButton->setImages(center_icon_drawable_off.get(),
                             nullptr,
                             nullptr,
                             nullptr,
                             center_icon_drawable_on.get(),
                             nullptr,
                             nullptr,
                             nullptr);
    mCenterButton->setTooltip(QuarryTooltips::center);
    mCenterButton->setTitle("Center playhead");
    mCenterButton->setHelpText(QuarryTooltips::center);

    mCenterButton->getToggleStateValue().referTo(
        mProcessor.getValueTree().getPropertyAsValue(NnId::PlayheadCenteredId, nullptr));
    QuarryMainView::valueTreePropertyChanged(mProcessor.getValueTree(), NnId::PlayheadCenteredId);
    addAndMakeVisible(*mCenterButton);

    mSampleBar = std::make_unique<SampleBar>(mProcessor);
    addAndMakeVisible(*mSampleBar);

    mUpdateCheck = std::make_unique<UpdateCheck>(mProcessor.wrapperType == AudioProcessor::wrapperType_Standalone);
    // The quit an install ends with loses a take that is still being recorded or transcribed,
    // and a Sample page capture, which has its own recorder and leaves the processor idle.
    mUpdateCheck->isBusy = [this] {
        const auto state = mProcessor.getState();
        if (state == Recording || state == Processing)
            return true;
#if JUCE_WINDOWS
        if (mSamplePage != nullptr && mSamplePage->isCapturing())
            return true;
#endif
        return false;
    };

    mSettingsButton = std::make_unique<DrawableButton>("SettingsButton", DrawableButton::ButtonStyle::ImageRaw);
    mSettingsButton->setClickingTogglesState(false);
    mSettingsButton->setColour(DrawableButton::ColourIds::backgroundColourId, TRANSPARENT);
    mSettingsButton->setColour(DrawableButton::ColourIds::backgroundOnColourId, CONTROL_BG);
    auto settings_icon_drawable = quarry::lnf::icon(okstudio::icons::settings, TEXT_MAIN);
    mSettingsButton->setImages(settings_icon_drawable.get());
    addAndMakeVisible(mSettingsButton.get());

    mSettingsMenu = std::make_unique<PopupMenu>();

    // Midi out
    int item_id = 0;
    auto midi_out_item = PopupMenu::Item("MIDI Out");
    midi_out_item.setID(++item_id);
    midi_out_item.setEnabled(true);
    mSettingsMenuItemsShouldBeTicked.emplace_back(midi_out_item.itemID, [this] {
        return static_cast<bool>(mProcessor.getValueTree().getProperty(NnId::MidiOut));
    });

    midi_out_item.setTicked(mSettingsMenuItemsShouldBeTicked.back().second());
    auto midi_out_action = [this] {
        bool midi_out_enabled = mProcessor.getValueTree().getProperty(NnId::MidiOut);
        mProcessor.getValueTree().setProperty(NnId::MidiOut, !midi_out_enabled, nullptr);
        _updateSettingsMenuTicks();
    };

    midi_out_item = midi_out_item.setAction(midi_out_action);
    mSettingsMenu->addItem(midi_out_item);

    // Reset zoom
    auto reset_zoom_item = PopupMenu::Item("Reset Zoom");
    reset_zoom_item.setID(++item_id);
    reset_zoom_item.setTicked(false);
    auto reset_zoom_action = [this] { mProcessor.getValueTree().setProperty(NnId::ZoomLevelId, 1.0, nullptr); };
    reset_zoom_item.setAction(reset_zoom_action);
    mSettingsMenu->addItem(reset_zoom_item);

    // Tooltip visibility
    auto tooltip_visibility_item = PopupMenu::Item("Show Tooltips");
    tooltip_visibility_item.setID(++item_id);
    tooltip_visibility_item.setEnabled(true);
    mSettingsMenuItemsShouldBeTicked.emplace_back(tooltip_visibility_item.itemID, [this] {
        return static_cast<bool>(mProcessor.getValueTree().getProperty(NnId::TooltipVisibleId));
    });

    tooltip_visibility_item.setTicked(mSettingsMenuItemsShouldBeTicked.back().second());
    auto tooltip_visibility_action = [this] {
        bool tooltip_visibility = mProcessor.getValueTree().getProperty(NnId::TooltipVisibleId);
        mProcessor.getValueTree().setPropertyExcludingListener(
            this, NnId::TooltipVisibleId, !tooltip_visibility, nullptr);
        _updateTooltipVisibility();
        _updateSettingsMenuTicks();
    };
    tooltip_visibility_item.setAction(tooltip_visibility_action);
    mSettingsMenu->addItem(tooltip_visibility_item);

    // Check for updates
    auto check_updates_item = PopupMenu::Item("Check for updates");
    check_updates_item.setID(++item_id);
    check_updates_item.setEnabled(true);
    check_updates_item.setTicked(false);
    check_updates_item.setAction([this] { mUpdateCheck->checkForUpdate(true); });
    mSettingsMenu->addSeparator();
    mSettingsMenu->addItem(check_updates_item);

    // The launch-time check is the one that can be switched off; the item above always works.
    auto startup_check_item = PopupMenu::Item("Check for updates at startup");
    startup_check_item.setID(++item_id);
    startup_check_item.setEnabled(true);
    mSettingsMenuItemsShouldBeTicked.emplace_back(startup_check_item.itemID,
                                                  [] { return UpdateCheck::isStartupCheckEnabled(); });
    startup_check_item.setTicked(mSettingsMenuItemsShouldBeTicked.back().second());
    startup_check_item.setAction([this] {
        UpdateCheck::setStartupCheckEnabled(!UpdateCheck::isStartupCheckEnabled());
        _updateSettingsMenuTicks();
    });
    mSettingsMenu->addItem(startup_check_item);

    // A top-level PopupMenu only ever uses the look and feel handed to it here; JUCE does
    // not walk up from the target component, so Obsidian never reaches it. The menu is
    // therefore drawn by stock LookAndFeel_V4's dark scheme, and only the font is ours.
    mPopupMenuLookAndFeel = std::make_unique<PopupMenuLookAndFeel>();
    mSettingsMenu->setLookAndFeel(mPopupMenuLookAndFeel.get());

    mSettingsButton->onClick = [this] {
        _updateSettingsMenuTicks();
        PopupMenu::Options options;
        options = options.withTargetComponent(mSettingsButton.get());

        mSettingsMenu->showMenuAsync(options);
    };

    mMuteButton = std::make_unique<DrawableButton>("MuteButton", DrawableButton::ButtonStyle::ImageRaw);
    mMuteButton->setClickingTogglesState(true);
    mMuteButton->setColour(DrawableButton::ColourIds::backgroundColourId, Colours::transparentBlack);
    mMuteButton->setColour(DrawableButton::ColourIds::backgroundOnColourId, Colours::transparentBlack);

    auto mute_on_drawable = quarry::lnf::icon(okstudio::icons::mute, TEXT_MAIN);
    auto mute_off_drawable = quarry::lnf::icon(okstudio::icons::unmute, TEXT_MAIN);

    mMuteButton->setImages(
        mute_off_drawable.get(), nullptr, nullptr, nullptr, mute_on_drawable.get(), nullptr, nullptr);
    mMuteButton->setClickingTogglesState(true);
    mMuteButton->setTooltip(QuarryTooltips::mute);
    mMuteButton->setTitle("Mute input");
    mMuteButton->setHelpText(QuarryTooltips::mute);

    mMuteButtonAttachment = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment>(
        mProcessor.getAPVTS(), ParameterHelpers::getIdStr(ParameterHelpers::MuteId), *mMuteButton);
    addAndMakeVisible(*mMuteButton);

    addAndMakeVisible(mVisualizationPanel);
    addAndMakeVisible(mModelOptions);
    addAndMakeVisible(mNoteOptions);
    addAndMakeVisible(mQuantizePanel);

    // Each section decides its own height and says so; the column is the only thing that knows
    // what is above and below it, so it does the stacking.
    const auto relayout_left_column = [this] { _layoutLeftColumn(); };
    mModelOptions.onPreferredHeightChanged = relayout_left_column;
    mNoteOptions.onPreferredHeightChanged = relayout_left_column;
    mQuantizePanel.onPreferredHeightChanged = relayout_left_column;

    mAudioInputView = std::make_unique<AudioInputView>(mProcessor);
    addAndMakeVisible(*mAudioInputView);

#if JUCE_WINDOWS
    // Two pages, one window, but no longer two peers: the window opens on Sample, and
    // Transcribe is where a capture takes you. Added after everything it covers, so the Sample
    // page draws over the transcribe controls rather than under them.
    mSamplePage = std::make_unique<SamplePageView>(mProcessor);
    addChildComponent(*mSamplePage);

    mBackToSamplesButton = std::make_unique<TextButton>("< SAMPLES");
    mBackToSamplesButton->setTooltip("Back to samples | Esc");
    mBackToSamplesButton->setColour(TextButton::buttonColourId, PANEL_BG);
    mBackToSamplesButton->setColour(TextButton::textColourOffId, TEXT_MAIN);
    mBackToSamplesButton->setWantsKeyboardFocus(false);
    mBackToSamplesButton->setTitle("Back to samples");
    quarry::lnf::setRole(*mBackToSamplesButton, quarry::lnf::Role::secondary);
    mBackToSamplesButton->onClick = [this]() { _showSamplePage(true); };
    addAndMakeVisible(*mBackToSamplesButton);

    // Loading a capture into the transcriber is the one thing that moves the window off the
    // Sample page. The page itself has no business knowing which view sits where, so it only
    // reports that it happened and this decides what that means.
    mSamplePage->onTranscribeRequested = [this]() { _showSamplePage(false); };

    mSamplePage->onDownloadRequested = [this](const String& inUrl, bool inPlaylist) {
        return _submitDownloadText(inUrl, inPlaylist);
    };
    mSamplePage->onPreferredWidthChanged = [this]() { _applyWindowSize(); };

    _showSamplePage(true);
#endif

    mBackgroundImage = ImageCache::getFromMemory(BinaryData::background_png, BinaryData::background_pngSize)
                           .rescaled(1000, 755, Graphics::ResamplingQuality::highResamplingQuality);

    _updateTooltipVisibility();

    setWantsKeyboardFocus(true);
    mPlayPauseButton->setWantsKeyboardFocus(false);
    mBackButton->setWantsKeyboardFocus(false);
    mRecordButton->setWantsKeyboardFocus(false);
    mCenterButton->setWantsKeyboardFocus(false);
    mSettingsButton->setWantsKeyboardFocus(false);
    mSettingsButton->setTooltip(QuarryTooltips::settings);
    mSettingsButton->setTitle("Settings");
    mSettingsButton->setHelpText(QuarryTooltips::settings);

    updateEnablements();

    addChildComponent(mUpdateCheck.get());
    if (UpdateCheck::isStartupCheckEnabled()) {
        mUpdateCheck->checkForUpdate(false);
    }

    // The installer relaunches the standalone with --updated or --update-blocked. A plugin has
    // no application object, and no command line of its own worth reading.
    if (mProcessor.wrapperType == AudioProcessor::wrapperType_Standalone) {
        if (auto* app = JUCEApplicationBase::getInstance()) {
            mUpdateCheck->showLaunchNotice(app->getCommandLineParameters());
        }
    }

    // The header's own progress readout: the stage feed the drawer's status line shows, in the
    // one free band of toolbar above the transport, for whoever never opens the drawer.
    mProgressStrip = std::make_unique<ProgressStrip>(
        [this]() { return mProcessor.getTranscriptionManager()->getCurrentStage(); },
        [this]() { return mProcessor.getTranscriptionManager()->getStageRevision(); },
        [this]() { mProcessor.getTranscriptionManager()->cancelCurrentJob(); });
    addChildComponent(*mProgressStrip);

    // Added last of everything in this view, so it paints over the left column and the footer
    // rather than under them -- an overlay has to actually sit on top to be one.
    auto* transcription_manager = mProcessor.getTranscriptionManager();

    // Middle dot as a separator, written as UTF-8 bytes rather than a literal character: MSVC
    // reads a source file's non-ASCII bytes by the machine's codepage unless told otherwise, and
    // a byte-escaped CharPointer_UTF8 sidesteps that regardless of how this file is saved.
    const String dot(CharPointer_UTF8("\xC2\xB7"));

    mActivityDrawer = std::make_unique<ActivityDrawer>(
        transcription_manager->getActivityLog(),
        [this, dot]() -> String {
            auto* manager = mProcessor.getTranscriptionManager();
            const auto status = manager->getSidecarStatus();

            String text;

            if (!status.configured) {
                text = "sidecar not configured";
            } else if (!status.probed) {
                text = "sidecar starting";
            } else if (status.error.isNotEmpty()) {
                text = "sidecar unreachable: " + status.error;
            } else {
                text = status.device;

                if (status.enginesKnown)
                    text += " " + dot + " " + status.engines.joinIntoString(", ");
            }

            const auto stage = manager->getCurrentStage();
            text += stage.active ? (" " + dot + " " + stage.text) : (" " + dot + " idle");

            return text;
        },
        [this](const String& inText) { _submitDownloadText(inText); });

    // A link dragged from a browser onto the waveform is only offered: the drawer opens with it
    // in the prompt, and Enter starts it.
    mVisualizationPanel.getCombinedAudioMidiRegion().onUrlDropped = [this](const String& inUrl) {
        _offerLink(inUrl);
    };

    mActivityDrawer->onClosed = [this]() { grabKeyboardFocus(); };
    addChildComponent(*mActivityDrawer);

    mSampleBar->onToggleActivity = [this]() { _toggleActivityDrawer(); };

    startTimerHz(30);
}

QuarryMainView::~QuarryMainView()
{
    mProcessor.removeListenerFromStateValueTree(this);
    LookAndFeel::setDefaultLookAndFeel(nullptr);
}

void QuarryMainView::resized()
{
    mRecordButton->setBounds(537, 43, 35, 35);
    mClearButton->setBounds(589, 43, 35, 35);

    // Tall enough for the big record button under the level meter.
    mAudioInputView->setBounds(29, 86, 941, 40);

    mBackButton->setBounds(682, 43, 35, 35);
    mPlayPauseButton->setBounds(734, 43, 35, 35);
    mCenterButton->setBounds(786, 43, 35, 35);
    mSettingsButton->setBounds(838, 43, 35, 35);

    mMuteButton->setBounds(931, 43, 35, 35);

    mVisualizationPanel.setBounds(328, 140, 642, 491);

    _layoutLeftColumn();

    // The window grew by 60 px to seat this; nothing above it moved.
    mSampleBar->setBounds(contentMargin, LeftColumnLayout::SAMPLE_BAR_TOP, wideContentWidth, SampleBarLayout::HEIGHT);

    mActivityDrawer->setBounds(ActivityDrawerLayout::X,
                               ActivityDrawerLayout::top(),
                               ActivityDrawerLayout::WIDTH,
                               ActivityDrawerLayout::HEIGHT);

    mProgressStrip->setBounds(ProgressStripLayout::X,
                              ProgressStripLayout::Y,
                              ProgressStripLayout::WIDTH,
                              ProgressStripLayout::HEIGHT);

#if JUCE_WINDOWS
    const auto narrow = getWidth() < wideContentWidth + 2 * contentMargin;
#else
    const auto narrow = false;
#endif

    // There is no room for it in the narrow window, and an empty rectangle keeps it off screen
    // without touching a visibility this does not own.
    mUpdateCheck->setBounds(narrow ? juce::Rectangle<int>()
                                   : juce::Rectangle<int>(contentMargin, 717, getWidth() - 2 * contentMargin, 24));

#if JUCE_WINDOWS
    // Between the wordmark and the transport, which is the only clear span in the toolbar.
    // Where the two page tabs used to sit, now that there is one way to go rather than two.
    mBackToSamplesButton->setBounds(295, 43, 130, 35);

    const auto content = getWidth() - 2 * contentMargin;

    // The whole content area: everything from under the toolbar to above the update line, so
    // the Sample page covers the transcribe layout entirely rather than sitting in a hole
    // punched out of it. Narrow, the window was sized to the page, so the page takes what is
    // under the toolbar and the margin is what is left.
    mSamplePage->setBounds(contentMargin, contentTop, content,
                           narrow ? getHeight() - contentTop - contentMargin : wideContentHeight);

    // The settings gear is the other thing that survives into a window of another width, and
    // its place at Transcribe's width was chosen to sit left of a transport that is not there.
    // Only the Sample page is ever another width, narrower or wider.
    if (getWidth() != wideContentWidth + 2 * contentMargin)
        mSettingsButton->setBounds(getWidth() - 65, 43, 35, 35);
#endif
}

void QuarryMainView::_layoutLeftColumn()
{
    int y = LeftColumnLayout::TOP;

    const auto place = [&](Component& inSection, int inHeight) {
        inSection.setBounds(LeftColumnLayout::X, y, LeftColumnLayout::WIDTH, inHeight);
        y += inHeight + LeftColumnLayout::GAP;
    };

    place(mModelOptions, mModelOptions.preferredHeight());
    place(mNoteOptions, mNoteOptions.preferredHeight());
    place(mQuantizePanel, mQuantizePanel.preferredHeight());

    // Everything expanded at once is the tall case, and it has to clear the sample bar. The
    // arithmetic is checked in Tests (left_column_test.h) rather than trusted here, because the
    // three heights live in three files and nothing else would notice one of them growing.
    jassert(y - LeftColumnLayout::GAP <= LeftColumnLayout::BOTTOM_LIMIT);
}

void QuarryMainView::parentHierarchyChanged()
{
    _applyWindowSize();
}

void QuarryMainView::_applyWindowSize()
{
#if JUCE_WINDOWS
    if (mSamplePage == nullptr)
        return;

    // Only the Sample page is any width but Transcribe's: narrow with its captures hidden, and
    // wider than Transcribe with them showing. Transcribe is laid out in absolute coordinates
    // that assume its own width, so anything putting it back on screen puts the width back too.
    const auto sampling = mSamplePage->isVisible();
    const auto narrow = sampling && mSamplePage->wantsNarrowWindow();

    const auto content = narrow ? mSamplePage->narrowContentWidth()
                       : sampling ? sampleContentWidthFor(*this)
                                  : wideContentWidth;

    const auto width = content + 2 * contentMargin;

    // The toolbar above the page, the page, and the margin under it. Full height otherwise,
    // where the number covers a transcribe layout laid out against it.
    const auto height = narrow ? contentTop + mSamplePage->narrowContentHeight() + contentMargin
                               : windowHeight;

    if (auto* editor = findParentComponentOfClass<AudioProcessorEditor>())
        if (editor->getWidth() != width || editor->getHeight() != height)
            editor->setSize(width, height);
#endif
}

std::uint32_t QuarryMainView::_submitDownloadText(const String& inText, bool inPlaylist)
{
    auto* manager = mProcessor.getTranscriptionManager();
    const auto url = quarry::downloadableUrl(inText);

    if (url.isNotEmpty()) {
        // Where and in what form come from the settings the Sample page edits, so every way in
        // (drawer, paste, drop, the link box) saves the same thing in the same place.
        const auto& state = mProcessor.getValueTree();

        TranscriptionManager::DownloadOptions options;
        options.outDir = TakeNaming::downloadFolder(state);
        options.libraryRoot = TakeNaming::captureFolder(state);
        options.media = TakeNaming::downloadMedia(state);
        options.playlist = inPlaylist;

        return manager->requestDownload(url, options);
    }

    manager->getActivityLog().add(quarry::ActivityLine::Kind::Error, "not a URL: " + inText);
    return 0;
}

void QuarryMainView::_showActivityDrawer()
{
    if (!mActivityDrawer->isVisible())
        _toggleActivityDrawer();
}

void QuarryMainView::_offerLink(const String& inUrl)
{
#if JUCE_WINDOWS
    if (mSamplePage != nullptr && mSamplePage->isVisible()) {
        mSamplePage->prefillLink(inUrl);
        return;
    }
#endif

    mActivityDrawer->setPromptText(inUrl);
    _showActivityDrawer();
    mActivityDrawer->open();
}

void QuarryMainView::_toggleActivityDrawer()
{
    if (mActivityDrawer->isVisible()) {
        mActivityDrawer->close();
        return;
    }

#if JUCE_WINDOWS
    // The drawer sits in Transcribe's absolute coordinates, and the Sample page can be a narrow
    // window those coordinates fall outside of. Opened there it would hang half off screen, so
    // the key and the footer button both go quiet until Transcribe is showing.
    if (mSamplePage != nullptr && mSamplePage->isVisible())
        return;
#endif

    mActivityDrawer->open();
}

void QuarryMainView::_showSamplePage(bool inShouldShow)
{
#if JUCE_WINDOWS
    if (mSamplePage == nullptr)
        return;

    mSamplePage->setVisible(inShouldShow);

    // Leaving Transcribe takes its overlay with it: the drawer is laid out in Transcribe's
    // coordinates, and nothing on Sample can reopen it (see _toggleActivityDrawer).
    if (inShouldShow && mActivityDrawer != nullptr && mActivityDrawer->isVisible())
        mActivityDrawer->close();

    const auto transcribing = ! inShouldShow;

    mVisualizationPanel.setVisible(transcribing);

    // Not setVisible: the strip decides its own visibility from the stage, and only needs to know
    // which page is up so a take running behind Sample cannot surface over it.
    if (mProgressStrip != nullptr)
        mProgressStrip->setPageShowing(transcribing);
    mModelOptions.setVisible(transcribing);
    mNoteOptions.setVisible(transcribing);
    mQuantizePanel.setVisible(transcribing);
    mAudioInputView->setVisible(transcribing);
    mSampleBar->setVisible(transcribing);

    // Only meaningful on the page it leaves.
    mBackToSamplesButton->setVisible(transcribing);

    // The transport goes with Transcribe. A play button over a page with nothing to play, and
    // a record button that means something else entirely, would both be worse than absent.
    mRecordButton->setVisible(transcribing);
    mClearButton->setVisible(transcribing);
    mBackButton->setVisible(transcribing);
    mPlayPauseButton->setVisible(transcribing);
    mCenterButton->setVisible(transcribing);
    mMuteButton->setVisible(transcribing);

    // Leaving Sample can mean leaving a narrow window, and Transcribe cannot be drawn in one.
    _applyWindowSize();

    repaint();
#else
    ignoreUnused(inShouldShow);
#endif
}

void QuarryMainView::paint(Graphics& g)
{
    // The image is the size of Transcribe's window. The Sample page can be wider, and there the
    // image is stretched across rather than left to end part way: it is a soft gradient with
    // nothing in it to distort. At Transcribe's width or under, it is drawn as it always was.
    if (getWidth() > mBackgroundImage.getWidth())
        g.drawImage(mBackgroundImage, 0, 0, getWidth(), mBackgroundImage.getHeight(), 0, 0,
                    mBackgroundImage.getWidth(), mBackgroundImage.getHeight());
    else
        g.drawImageAt(mBackgroundImage, 0, 0);

    // The wordmark used to be baked into background.png, which is why renaming
    // the project never changed it. Drawn as text it follows the product name.
    g.setColour(TEXT_MAIN);
    g.setFont(Font(FontOptions(UIDefines::MONTSERRAT_BOLD())).withPointHeight(26.0f).withExtraKerningFactor(0.16f));
    g.drawText("QUARRY", 30, 22, 400, 34, Justification::centredLeft, false);

    g.setColour(TEXT_DIM);
    g.setFont(Font(FontOptions(UIDefines::MONTSERRAT_SEMIBOLD())).withPointHeight(9.0f).withExtraKerningFactor(0.34f));
    g.drawText("OK STUDIO", 32, 56, 400, 14, Justification::centredLeft, false);
}

void QuarryMainView::timerCallback()
{
    auto processor_state = mProcessor.getState();
    if (mRecordButton->getToggleState() && processor_state != Recording) {
        mRecordButton->setToggleState(false, sendNotification);
        updateEnablements();
    }

    if (mPlayPauseButton->getToggleState() != mProcessor.getPlayer()->isPlaying()) {
        mPlayPauseButton->setToggleState(mProcessor.getPlayer()->isPlaying(), sendNotification);
    }

    if (mPrevState != processor_state) {
        mPrevState = processor_state;
        updateEnablements();
    }

    // The strip has no timer of its own while it is idle, which is nearly always: this tick is
    // what notices a job starting. Costs one atomic load unless the stage actually moved.
    if (mProgressStrip != nullptr)
        mProgressStrip->pollStage();
}

void QuarryMainView::repaintPianoRoll()
{
    mVisualizationPanel.repaintPianoRoll();
}

bool QuarryMainView::keyStateChanged(bool isKeyDown)
{
#if JUCE_WINDOWS
    // The record key came up: its next press is a click again. Asked of the keyboard, not
    // inferred from the event, because this is called for every key that changes.
    if (!isKeyDown && !KeyPress::isKeyCurrentlyDown(KeyPress::spaceKey) && !KeyPress::isKeyCurrentlyDown('r')) {
        mSampleRecordKey.release();
    }
#else
    ignoreUnused(isKeyDown);
#endif

    return false;
}

void QuarryMainView::focusLost(FocusChangeType)
{
#if JUCE_WINDOWS
    // A key released while another window has the focus never reports its release here.
    if (!hasKeyboardFocus(true)) {
        mSampleRecordKey.release();
    }
#endif
}

void QuarryMainView::focusOfChildComponentChanged(FocusChangeType)
{
#if JUCE_WINDOWS
    if (!hasKeyboardFocus(true)) {
        mSampleRecordKey.release();
    }
#endif
}

bool QuarryMainView::keyPressed(const KeyPress& key)
{
    if (key == KeyPress(KeyPress::spaceKey, ModifierKeys::shiftModifier, 0)) {
        mBackButton->triggerClick();
        return true;
    }

#if JUCE_WINDOWS
    // On the Sample page the space bar is RECORD: it starts a take and stops the one running. So
    // is r, which records on the other page. Both used to reach that page's hidden transport and
    // record button from here. A focused text box takes its own space before this is asked.
    //
    // A held key arrives as a stream of key presses. Only the first is a click: without the latch
    // a held space bar stopped the take on the first repeat and started another on the next. The
    // repeats are still consumed, so they do not fall through to the other page's shortcuts.
    if (mSamplePage != nullptr && mSamplePage->isVisible()
        && (key == KeyPress::spaceKey || key == KeyPress('r', juce::ModifierKeys::noModifiers, 0))) {
        if (mSampleRecordKey.press()) {
            mSamplePage->triggerRecord();
        }

        return true;
    }
#endif

    if (key == KeyPress::spaceKey) {
        mPlayPauseButton->triggerClick();
        return true;
    }

    if (key == KeyPress(KeyPress::backspaceKey, ModifierKeys::shiftModifier, 0)) {
        mClearButton->triggerClick();
        return true;
    }

    if (key == KeyPress('r', juce::ModifierKeys::noModifiers, 0)) {
        mRecordButton->triggerClick();
        return true;
    }

    if (key == KeyPress('m', juce::ModifierKeys::noModifiers, 0)) {
        mMuteButton->triggerClick();
        return true;
    }

    if (key == KeyPress('c', juce::ModifierKeys::noModifiers, 0)) {
        mCenterButton->triggerClick();
        return true;
    }

    if (key == KeyPress(',', juce::ModifierKeys::noModifiers, 0)) {
        mSettingsButton->triggerClick();
        return true;
    }

    // Ctrl+V / Cmd+V with a link on the clipboard offers it (link box or drawer prompt) and starts
    // nothing. A focused TextEditor consumes its own paste before the event bubbles up to this
    // view, and anything that is not a link is left alone by returning false.
    if (key == KeyPress('v', juce::ModifierKeys::commandModifier, 0)) {
        const auto url = quarry::downloadableUrl(SystemClipboard::getTextFromClipboard());

        if (url.isNotEmpty()) {
            _offerLink(url);
            return true;
        }

        return false;
    }

    if (key == KeyPress('`', juce::ModifierKeys::noModifiers, 0)) {
        _toggleActivityDrawer();
        return true;
    }

#if JUCE_WINDOWS
    // Escape is free here and reads as "back out of this". The guard matches the one the
    // button is built under, and the null check covers the window between construction of
    // the view and of the sample page.
    if (key == KeyPress(KeyPress::escapeKey) && mBackToSamplesButton != nullptr
        && mBackToSamplesButton->isVisible())
    {
        mBackToSamplesButton->triggerClick();
        return true;
    }
#endif

    return false;
}

void QuarryMainView::updateEnablements()
{
    auto current_state = mProcessor.getState();
    mPrevState = current_state;

    if (current_state == EmptyAudioAndMidiRegions) {
        mRecordButton->setEnabled(true);
        mClearButton->setEnabled(false);
        mPlayPauseButton->setEnabled(false);
        mBackButton->setEnabled(false);
        mCenterButton->setEnabled(false);
    } else if (current_state == Recording) {
        mRecordButton->setEnabled(true);
        mClearButton->setEnabled(false);
        mPlayPauseButton->setEnabled(false);
        mBackButton->setEnabled(false);
        mCenterButton->setEnabled(false);
    } else if (current_state == Processing) {
        mRecordButton->setEnabled(false);
        mClearButton->setEnabled(false);
        mPlayPauseButton->setEnabled(false);
        mBackButton->setEnabled(false);
        mCenterButton->setEnabled(false);
    } else if (current_state == PopulatedAudioAndMidiRegions) {
        mRecordButton->setEnabled(false);
        mClearButton->setEnabled(true);
        mPlayPauseButton->setEnabled(true);
        mBackButton->setEnabled(true);
        mCenterButton->setEnabled(true);
    }

    // Derived every time, from the notes themselves, rather than switched on once inside the
    // branch above. Two reasons it is not part of that branch.
    //
    // The affordance is a claim about the data, not about the state: a take reaches
    // PopulatedAudioAndMidiRegions with an empty note vector whenever a transcription is
    // cancelled before it produces anything, and its audio really is playable, so the state is
    // right and only the drag is wrong. Reading the vector is the single source of truth for
    // that; a state meaning "populated but empty" would be a second one, free to disagree.
    //
    // And setting it in one branch only ever set it true. Every other state left the handle
    // showing whatever it last had, so hiding it depended on VisualizationPanel::clear happening
    // to run. Computed here, every path through this function agrees on it.
    mVisualizationPanel.setMidiFileDragComponentVisible(
        current_state == PopulatedAudioAndMidiRegions
        && !mProcessor.getTranscriptionManager()->getNoteEventVector().empty());

    if (mAudioInputView != nullptr)
        mAudioInputView->updateEnablements();

    repaint();
}

void QuarryMainView::valueTreePropertyChanged(ValueTree& treeWhosePropertyHasChanged, const Identifier& property)
{
    if (property == NnId::PlayheadCenteredId) {
        bool should_center = treeWhosePropertyHasChanged.getProperty(property);
        mCenterButton->setToggleState(should_center, sendNotification);
        mVisualizationPanel.getCombinedAudioMidiRegion().setCenterView(should_center);
    }

    if (property == NnId::TooltipVisibleId) {
        _updateTooltipVisibility();
    }
}

void QuarryMainView::_updateSettingsMenuTicks()
{
    std::vector<int> ticked_items;

    for (auto& [item_id, should_be_ticked_lambda]: mSettingsMenuItemsShouldBeTicked) {
        if (should_be_ticked_lambda != nullptr) {
            if (should_be_ticked_lambda()) {
                ticked_items.emplace_back(item_id);
            }
        }
    }

    for (PopupMenu::MenuItemIterator iterator(*mSettingsMenu, true); iterator.next();) {
        auto& item = iterator.getItem();
        bool is_ticked = std::find(ticked_items.begin(), ticked_items.end(), item.itemID) != ticked_items.end();
        item.setTicked(is_ticked);
    }
}

void QuarryMainView::_updateTooltipVisibility()
{
    if (mProcessor.getValueTree().getProperty(NnId::TooltipVisibleId, true)) {
        if (mTooltipWindow == nullptr) {
            mTooltipWindow = std::make_unique<TooltipWindow>(this, 800);
            mTooltipWindow->setOpaque(false);
        }
    } else {
        mTooltipWindow = nullptr;
    }
}
