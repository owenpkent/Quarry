//
// All of what the Sample page's status line says, for whoever points at it.
//

#ifndef StatusTip_h
#define StatusTip_h

#include <JuceHeader.h>

#include <functional>

/**
 * Lies over the status line, which the page draws itself in two lines that a long message does not
 * fit. Shows the whole message, and any details that go with it, as a tooltip, and gives the same to
 * a screen reader. Draws nothing.
 */
class StatusTip : public Component, public TooltipClient
{
public:
    /** What the line says now, in full. */
    std::function<String()> text;

    String getTooltip() override { return text != nullptr ? text() : String(); }

    std::unique_ptr<AccessibilityHandler> createAccessibilityHandler() override
    {
        struct Handler : AccessibilityHandler
        {
            explicit Handler(StatusTip& inTip) : AccessibilityHandler(inTip, AccessibilityRole::staticText), tip(inTip) {}
            String getTitle() const override { return tip.getTooltip(); }

            StatusTip& tip;
        };

        return std::make_unique<Handler>(*this);
    }
};

#endif // StatusTip_h
