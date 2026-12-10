// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/control_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

namespace evenflow::app {

// The shared widget for a continuous control (UI-21). Wherever the app has
// one, it is a ValueSlider, so they all behave alike:
//   - the user can type a value in the text box, with its unit or an SI prefix;
//   - double-clicking resets it to its default;
//   - while it is dragged, a popup shows its value and unit.
// The parsing, range and wording come from ControlModel, so they are tested
// without a window.
class ValueSlider final : public juce::Slider {
public:
    explicit ValueSlider(ControlSpec spec);

    // The slider's value and text come from here.
    [[nodiscard]] const ControlModel& model() const noexcept { return model_; }

    juce::String getTextFromValue(double value) override;
    double getValueFromText(const juce::String& text) override;

private:
    ControlModel model_;
};

} // namespace evenflow::app
