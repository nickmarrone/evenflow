// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tool_window.hpp"

#include <evenflow/app/freeze_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// *Bounce* (BNC-1): what becomes audio, where its sound is taken, and where it goes; and while
// it is rendered, how far that is.
class BouncePage final : public juce::Component, private juce::Timer {
public:
    explicit BouncePage(FreezeModel& model);

    void begin(BounceOffer offer);

    void resized() override;

private:
    void timerCallback() override;
    [[nodiscard]] engine::BounceSettings settings() const;
    void show();
    void bounce();
    void cancel();
    void close();

    FreezeModel& model_;
    BounceOffer offer_;
    bool rendering_ = false; // what this window has begun
    juce::Label what_caption_{{}, "What"};
    juce::ComboBox what_;
    juce::Label loop_caption_{{}, "Loop"};
    juce::ComboBox loop_;
    juce::Label taken_caption_{{}, "Taken"};
    juce::ComboBox taken_;
    juce::Label goes_caption_{{}, "Goes"};
    juce::ComboBox goes_;
    juce::ToggleButton tail_{"Tail: let it ring out"};
    juce::Label message_;
    juce::TextButton cancel_{"Cancel"};
    juce::TextButton bounce_{"Bounce"};
};

using BounceWindow = ToolWindow<BouncePage>;

} // namespace evenflow::app
