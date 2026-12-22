// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <functional>
#include <vector>

namespace evenflow::app {

// The shared widget for one choice out of a list, in a view that keeps showing
// what the model has. A ComboBox tells of a choice a moment after the user made
// it. A view that refreshed itself in that moment would put the old choice back,
// and the user's would be lost; follow() leaves such a choice alone.
class ChoiceBox final : public juce::ComboBox {
public:
    ChoiceBox()
    {
        onChange = [this] {
            shown_ = getSelectedId();
            if (on_choice) {
                on_choice();
            }
        };
    }

    // Called before the list opens, for a box whose items are only worked out then: it
    // gives them with offer().
    std::function<void()> on_open;

    // Called when the user has chosen: use this, not onChange.
    std::function<void()> on_choice;

    // Shows this text, which the model has now, whether or not an item offered before
    // reads so, unless the user is choosing. For a box with on_open.
    void show_text(const juce::String& text)
    {
        if (is_choosing()) {
            return;
        }
        if (getText() != text) {
            setText(text, juce::dontSendNotification);
            shown_ = getSelectedId();
        }
    }

    // Marks that what it names is not there, such as an output that was unplugged.
    void show_missing(bool missing)
    {
        if (missing != is_missing(*this)) {
            getProperties().set(missing_property, missing);
            lookAndFeelChanged(); // the text makes room for the sign
            repaint();
        }
    }
    [[nodiscard]] static bool is_missing(const juce::ComboBox& box)
    {
        return static_cast<bool>(box.getProperties()[missing_property]);
    }

    void showPopup() override
    {
        if (on_open) {
            opening_ = true; // JUCE counts the list as open by now
            on_open();
            opening_ = false;
        }
        juce::ComboBox::showPopup();
    }

    // Shows the item with this id, which the model has now, unless the user is
    // choosing another.
    void follow(int id)
    {
        if (is_choosing()) {
            return;
        }
        shown_ = id;
        setSelectedId(id, juce::dontSendNotification);
    }

    // Offers these items, with ids from 1, and shows the one with this id, which
    // the model has now, unless the user is choosing another: false then, and the
    // items offered before stay. The items whose ids are in `barred` are listed, but
    // cannot be chosen.
    bool offer(const juce::StringArray& items, int id, const std::vector<int>& barred = {})
    {
        if (is_choosing()) {
            return false;
        }
        bool same = getNumItems() == items.size();
        for (int item = 0; same && item < items.size(); ++item) {
            same = getItemText(item) == items[item]
                   && isItemEnabled(item + 1) == !is_in(barred, item + 1);
        }
        if (!same) {
            clear(juce::dontSendNotification);
            addItemList(items, 1);
            for (const int item : barred) {
                setItemEnabled(item, false);
            }
        }
        shown_ = id;
        setSelectedId(id, juce::dontSendNotification);
        return true;
    }

private:
    static constexpr const char* missing_property = "missing";

    [[nodiscard]] bool is_choosing() const
    {
        return (isPopupActive() && !opening_) || getSelectedId() != shown_;
    }
    [[nodiscard]] static bool is_in(const std::vector<int>& ids, int id)
    {
        return std::ranges::find(ids, id) != ids.end();
    }

    bool opening_ = false;
    int shown_ = 0; // the last choice the model had, or was told of
};

} // namespace evenflow::app
