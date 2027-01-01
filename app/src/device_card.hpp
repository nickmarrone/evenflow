// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/look.hpp>
#include <evenflow/app/meter_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace evenflow::app {

class FoldButton;
class PowerButton;

// The card of a Device in the Chain tab (UI-82), open or folded: its name, its round
// switch, its state in words, and the button that folds it. What is in an open card
// is its owner's: it goes in content_area().
class DeviceCard final : public juce::Component {
public:
    static constexpr int folded_width = 40;
    static constexpr int head_height = 32;

    explicit DeviceCard(const juce::String& name);
    ~DeviceCard() override;

    void show_name(const juce::String& name);
    void show_state(look::CardState state);
    void show_enabled(bool enabled); // the switch, whatever the state
    // Room in the head for what its owner puts there, before the button that folds it.
    void keep_head(int width);
    void show_folded(bool folded);
    void show_switch(bool shown); // for a Device that can be switched off
    void show_warning(const juce::String& words); // in the head; empty for none
    void show_selected(bool selected);
    void show_level(const MeterModel::View& level); // of a folded card that is on
    // In place of its level, a light that is on while notes go through (UI-162).
    void show_notes(bool notes);

    [[nodiscard]] look::CardState state() const noexcept { return state_; }
    [[nodiscard]] bool folded() const noexcept { return folded_; }
    [[nodiscard]] bool selected() const noexcept { return selected_; }
    [[nodiscard]] juce::Rectangle<int> content_area() const;

    std::function<void()> on_fold;
    std::function<void()> on_switch;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    // A group, named after the Device, whose value is its state.
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:

    juce::String name_;
    std::unique_ptr<PowerButton> power_;
    std::unique_ptr<FoldButton> fold_;
    look::CardState state_ = look::CardState::on;
    MeterModel::View level_;
    std::optional<bool> notes_;
    bool folded_ = false;
    bool selected_ = false;
    int head_room_ = 0;
    juce::String warning_;
};

} // namespace evenflow::app
