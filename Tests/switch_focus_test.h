//
// The on/off switch's focus ring can be seen, in both states and every accent.
//
// focus_ring_test.h checks that a ring reaches the screen, on a plain ground. That passed while
// the switch's ring could not be seen: the switch's on track is filled with the accent, and its
// ring was drawn inside the track in the same accent, so turning focus on changed nothing a
// person could pick out (under 1.2:1 anywhere, in every accent). This draws the real switch,
// focused and not, and compares the two along the ring's straight edges, where the rule in
// docs/ACCESSIBILITY.md asks for 3:1 between the focused and unfocused pixel.
//

#ifndef QUARRY_SWITCH_FOCUS_TEST_H
#define QUARRY_SWITCH_FOCUS_TEST_H

#include <cmath>
#include <iostream>
#include <string>

#include <JuceHeader.h>

#include "QuarryLookAndFeel.h"

namespace switch_focus_test_utils
{
static int failures = 0;

static void check(bool condition, const std::string& what)
{
    if (! condition)
    {
        std::cout << "  FAILED: " << what << std::endl;
        ++failures;
    }
}

static double channel(juce::uint8 inValue)
{
    const double c = inValue / 255.0;
    return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

static double luminance(juce::Colour inColour)
{
    return 0.2126 * channel(inColour.getRed()) + 0.7152 * channel(inColour.getGreen())
           + 0.0722 * channel(inColour.getBlue());
}

static double contrast(juce::Colour a, juce::Colour b)
{
    const double la = luminance(a), lb = luminance(b);
    return (juce::jmax(la, lb) + 0.05) / (juce::jmin(la, lb) + 0.05);
}

/** The switch as the Sample page draws it: its row, on the page's panel. */
static juce::Image render(juce::Rectangle<int> inRow, quarry::lnf::SwitchLook inLook,
                          const okstudio::obsidian::Accent& inAccent)
{
    juce::Image image(juce::Image::ARGB, inRow.getWidth(), inRow.getHeight(), true);
    juce::Graphics g(image);
    g.fillAll(PANEL_BG);
    g.reduceClipRegion(inRow);
    quarry::lnf::drawSwitchFace(g, inRow, "Record the picture", inLook, inAccent);
    return image;
}
} // namespace switch_focus_test_utils

inline bool switch_focus_test()
{
    using namespace juce;
    using namespace switch_focus_test_utils;

    failures = 0;

    // The Sample page's switch row (pictureButtonHeight) at the narrow layout's width.
    const auto row = Rectangle<int>(0, 0, 340, 34);
    const auto track = quarry::lnf::switchTrack(row.toFloat());
    const auto ring = quarry::lnf::switchFocusBounds(track);

    // JUCE clips a component to its bounds, so a ring that leaves the row is partly lost.
    check(row.toFloat().contains(ring), "the switch's focus ring fits inside its row");

    // The straight runs of the ring's top and bottom edges: the two pixel rows of the 2 px
    // stroke, between the rounded ends.
    const int left = (int) std::ceil(ring.getX() + ring.getHeight() * 0.5f) + 1;
    const int right = (int) std::floor(ring.getRight() - ring.getHeight() * 0.5f) - 1;
    const int top = (int) ring.getY();
    const int bottom = (int) ring.getBottom() - 2;

    double weakest = 100.0;

    for (int index = 0; index < okstudio::obsidian::numAccents; ++index)
    {
        const auto accent = okstudio::obsidian::accentAt(index);
        const std::string name = okstudio::obsidian::accentChoices()[index].name;

        for (const bool on : { false, true })
        {
            const std::string state = name + (on ? ", on" : ", off");
            const auto plain = render(row, { true, on, false, false }, accent);
            const auto focused = render(row, { true, on, false, true }, accent);

            int faint = 0;
            for (const int y : { top, top + 1, bottom, bottom + 1 })
                for (int x = left; x < right; ++x)
                {
                    const double ratio = contrast(plain.getPixelAt(x, y), focused.getPixelAt(x, y));
                    weakest = jmin(weakest, ratio);
                    if (ratio < 3.0)
                        ++faint;
                }

            check(faint == 0, "focus shows along the switch's straight edges at 3:1 (" + state + ")");

            // The ring is around the switch, not on it: the track and the knob look the same
            // with focus as without, so focus never reads as a change of state.
            // Pixels of the pill itself, its glow and its border included: the box around it has
            // corners outside the pill, which the rounded ring is free to pass through.
            Path pill;
            pill.addRoundedRectangle(track.expanded(1.0f), track.getHeight() * 0.5f + 1.0f);

            int changed = 0;
            const auto box = track.expanded(1.0f).toNearestIntEdges();
            for (int y = box.getY(); y < box.getBottom(); ++y)
                for (int x = box.getX(); x < box.getRight(); ++x)
                    if (pill.contains(x + 0.5f, y + 0.5f) && plain.getPixelAt(x, y) != focused.getPixelAt(x, y))
                        ++changed;

            check(changed == 0, "focus leaves the track and knob as they are (" + state + ")");
        }
    }

    std::cout << "  weakest focus edge: " << weakest << ":1" << std::endl;

    if (failures == 0)
        std::cout << "  all switch focus checks passed" << std::endl;

    return failures == 0;
}

#endif // QUARRY_SWITCH_FOCUS_TEST_H
