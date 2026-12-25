#include <JuceHeader.h>

#include <okstudio/Obsidian.h>

#include "UIDefines.h"
#include "Features.h"
#include "BasicPitchCNN.h"
#include <vector>
#include "test_utils.h"
#include "features_test.h"
#include "cnn_test.h"
#include "perf_test.h"
#include "notes_test.h"
#include "key_estimate_test.h"
#include "sampler_test.h"
#include "library_browse_test.h"
#include "title_split_test.h"
#include "take_tags_test.h"
#include "screen_test.h"
#include "take_drag_test.h"
#include "sidecar_integration_test.h"
#include "activity_log_test.h"
#include "focus_ring_test.h"
#include "switch_focus_test.h"
#include "engine_catalog_test.h"
#include "left_column_test.h"
#include "sample_bar_test.h"
#include "source_order_test.h"
#include "icon_test.h"
#include "activity_drawer_test.h"
#include "activity_format_test.h"
#include "progress_strip_test.h"
#include "stage_caption_test.h"
#include "url_drop_test.h"
#include "download_ledger_test.h"
#include "audio_utils_test.h"
#include "update_policy_test.h"
#include "key_repeat_latch_test.h"
#include "update_network_test.h"
#include "update_signature_test.h"
// Deliberately last: SidecarClient.h (pulled in by sidecar_client_test.h) drags in <windows.h>,
// whose wingdi.h pollutes the global namespace (TRANSPARENT as a macro, a global Rectangle
// function that collides with juce::Rectangle) badly enough to break UIDefines.h and
// focus_ring_test.h if it lands before them in this file's one translation unit. Same reason
// TranscriptionManager.cpp includes SidecarClient.h last.
#include "sidecar_client_test.h"
#include "take_tag_lock_test.h" // needs <windows.h>, so after the line above
#include "instance_claim_test.h"

int main()
{
    // The window's typefaces, set once for the whole run and never unset.
    //
    // Two of these tests measure strings against a width, and a measurement is only worth
    // anything in the font the string is actually drawn in: Obsidian's ui() resolves to whatever
    // setUiTypefaces was handed, and a Font built with no typeface of its own draws in the
    // default sans. The editor points both at Montserrat, so the tests have to as well.
    //
    // It happens here rather than inside the test that first needed it. Both of those calls are
    // process-wide with no way to scope them to one case, so a test that set them was silently
    // deciding what every test after it in this file would measure -- and a test that measured
    // correctly only because sample_bar_test ran first would start measuring in the platform
    // default the day somebody reordered the list below. That is the same class of error
    // SampleBarLayout's STATUS_FLOOR comment describes, where two of three numbers were wrong
    // and neither was wrong in a way anybody could see.
    okstudio::obsidian::setUiTypefaces(UIDefines::MONTSERRAT_REGULAR(), UIDefines::MONTSERRAT_SEMIBOLD());
    juce::LookAndFeel::getDefaultLookAndFeel().setDefaultSansSerifTypeface(UIDefines::MONTSERRAT_REGULAR());

    int result = 0;

    std::cout << std::endl << "FEATURE TEST" << std::endl;
    result |= !feature_test();

    std::cout << std::endl << "CNN TEST" << std::endl;
    result |= !cnn_test();

    std::cout << std::endl << "PERF TEST" << std::endl;
    result |= !perf_test();

    std::cout << std::endl << "NOTES TEST" << std::endl;
    result |= !notes_test();

    std::cout << std::endl << "KEY ESTIMATE TEST" << std::endl;
    result |= !key_estimate_test();

    std::cout << std::endl << "SAMPLER TEST" << std::endl;
    result |= !sampler_test();

    std::cout << std::endl << "LIBRARY BROWSE TEST" << std::endl;
    result |= !library_browse_test();

    std::cout << std::endl << "TITLE SPLIT TEST" << std::endl;
    result |= !title_split_test();

    std::cout << std::endl << "TAKE TAGS TEST" << std::endl;
    result |= !take_tags_test();

    std::cout << std::endl << "SCREEN TEST" << std::endl;
    result |= !screen_test();

    std::cout << std::endl << "TAKE DRAG TEST" << std::endl;
    result |= !take_drag_test();

    std::cout << std::endl << "SIDECAR INTEGRATION TEST" << std::endl;
    result |= !sidecar_integration_test();

    std::cout << std::endl << "SIDECAR CLIENT TEST" << std::endl;
    result |= !sidecar_client_test();

    std::cout << std::endl << "ACTIVITY LOG TEST" << std::endl;
    result |= !activity_log_test();

    std::cout << std::endl << "FOCUS RING TEST" << std::endl;
    result |= !focus_ring_test();

    std::cout << std::endl << "SWITCH FOCUS TEST" << std::endl;
    result |= !switch_focus_test();

    std::cout << std::endl << "ENGINE CATALOG TEST" << std::endl;
    result |= !engine_catalog_test();

    std::cout << std::endl << "LEFT COLUMN TEST" << std::endl;
    result |= !left_column_test();

    std::cout << std::endl << "SAMPLE BAR TEST" << std::endl;
    result |= !sample_bar_test();

    std::cout << std::endl << "SOURCE ORDER TEST" << std::endl;
    result |= !source_order_test();

    std::cout << std::endl << "ICON TEST" << std::endl;
    result |= !icon_test();

    std::cout << std::endl << "ACTIVITY DRAWER TEST" << std::endl;
    result |= !activity_drawer_test();

    std::cout << std::endl << "ACTIVITY FORMAT TEST" << std::endl;
    result |= !activity_format_test();

    std::cout << std::endl << "PROGRESS STRIP TEST" << std::endl;
    result |= !progress_strip_test();

    std::cout << std::endl << "STAGE CAPTION TEST" << std::endl;
    result |= !stage_caption_test();

    std::cout << std::endl << "URL DROP TEST" << std::endl;
    result |= !url_drop_test();
    std::cout << std::endl << "AUDIO UTILS TEST" << std::endl;
    result |= !audio_utils_test();

    std::cout << std::endl << "UPDATE POLICY TEST" << std::endl;
    result |= !update_policy_test();

    std::cout << std::endl << "KEY REPEAT LATCH TEST" << std::endl;
    result |= !key_repeat_latch_test();

    std::cout << std::endl << "UPDATE NETWORK TEST" << std::endl;
    result |= !update_network_test();

    std::cout << std::endl << "UPDATE SIGNATURE TEST" << std::endl;
    result |= !update_signature_test();

    std::cout << std::endl << "DOWNLOAD LEDGER TEST" << std::endl;
    result |= !download_ledger_test();

    std::cout << std::endl << "TAKE TAG LOCK TEST" << std::endl;
    result |= !take_tag_lock_test();

    std::cout << std::endl << "INSTANCE CLAIM TEST" << std::endl;
    result |= !instance_claim_test();

    return result;
}