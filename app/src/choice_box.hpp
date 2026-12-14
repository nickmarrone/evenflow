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

private:
    int shown_ = 0; // the last choice the model had, or was told of
};

} // namespace evenflow::app
