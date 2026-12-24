//
// The Sample page's source dropdown. Its own header so the tests can drive it without the page.
//

#ifndef PickChooser_h
#define PickChooser_h

#include <JuceHeader.h>

#include <functional>
#include <vector>

#include "SourceOrder.h"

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

    /** The arrow keys open the menu. On a closed box JUCE's own handler moves the selection
        straight to the next item, which changed what the box said without choosing it: the label
        named one source while Record took the pick. Through the menu, the keyboard chooses the
        way the mouse does, with the same check. Return and the rest are JUCE's. */
    bool keyPressed(const KeyPress& inKey) override
    {
        if (inKey.isKeyCode(KeyPress::upKey) || inKey.isKeyCode(KeyPress::downKey)
            || inKey.isKeyCode(KeyPress::leftKey) || inKey.isKeyCode(KeyPress::rightKey))
        {
            showPopup();
            return true;
        }

        return ComboBox::keyPressed(inKey);
    }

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

#endif // PickChooser_h
