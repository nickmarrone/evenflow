// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"

#include <evenflow/app/meter_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace evenflow::app {

// Draws one meter (MIX-5): two horizontal bars, left over right, on the scale
// of MeterModel. Each shows the RMS solid, the peak bar lighter behind it, the
// peak marker as a line, and a mark at 0 dBFS. A box at the right end lights
// when a level went above 0 dBFS (SIG-2); clicking the meter clears it.
//
// The drawing only; what the bars show is worked out by MeterModel.
class MeterBar final : public juce::Component, public juce::SettableTooltipClient,
                       public PaintsParts {
public:
    MeterBar();

    // Shows `view`. Repaints only if it differs from what is shown.
    void show(const MeterModel::View& view);

    // Called when the user clicks the meter, to clear its clip indicator.
    std::function<void()> on_clear_clip;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;
    // Return clears it too; Tab comes here only while there is something to clear.
    bool keyPressed(const juce::KeyPress& key) override;
    // The peak, and on once it has clipped.
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;

private:
    MeterModel::View view_;
};

} // namespace evenflow::app
