// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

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

    // Called when the user has chosen: use this, not onChange.
    std::function<void()> on_choice;

    // Shows the item with this id, which the model has now, unless the user is
    // choosing another.
    void follow(int id)
    {
        if (isPopupActive() || getSelectedId() != shown_) {
            return;
        }
        shown_ = id;
        setSelectedId(id, juce::dontSendNotification);
    }

    // Offers these items, with ids from 1, and shows the one with this id, which
    // the model has now, unless the user is choosing another: false then, and the
    // items offered before stay.
    bool offer(const juce::StringArray& items, int id)
    {
        if (isPopupActive() || getSelectedId() != shown_) {
            return false;
        }
        bool same = getNumItems() == items.size();
        for (int item = 0; same && item < items.size(); ++item) {
            same = getItemText(item) == items[item];
        }
        if (!same) {
            clear(juce::dontSendNotification);
            addItemList(items, 1);
        }
        shown_ = id;
        setSelectedId(id, juce::dontSendNotification);
        return true;
    }

private:
    int shown_ = 0; // the last choice the model had, or was told of
};

} // namespace evenflow::app
