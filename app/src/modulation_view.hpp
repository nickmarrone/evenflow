// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "value_slider.hpp"

#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <string>
#include <vector>

namespace evenflow::app {

// The modulation area of the detail area (LFO-1, MOD-10, UI-5): the selected
// track's LFOs at the left, each with its rate, a Map button that picks it as
// the Source of a mapping, and a button that removes it; and at the right the
// modulation panel, listing the selected LFO's Amounts with their Destination,
// strength, curve and mode, and a button that removes each.
//
// While a Source is picked, the mixer's strips offer to map their volume; the
// Map button reads "Cancel" until a volume is clicked.
//
// The rows are rebuilt when what they show changes, after the click that
// changed it is over; the values follow the model ten times a second.
//
// The model must outlive the view.
class ModulationView final : public juce::Component,
                             private juce::Timer,
                             private juce::AsyncUpdater {
public:
    static constexpr int preferred_height = 96;

    explicit ModulationView(ModulationModel& model);
    ~ModulationView() override;

    ModulationView(const ModulationView&) = delete;
    ModulationView& operator=(const ModulationView&) = delete;
    ModulationView(ModulationView&&) = delete;
    ModulationView& operator=(ModulationView&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;

    // Brings the rows up to date with the model now.
    void refresh();

private:
    struct LfoRow {
        LfoRow();
        engine::ModulatorId id{};
        juce::TextButton name;
        ValueSlider rate;
        juce::TextButton map{"Map"};
        juce::TextButton remove{"x"};
    };
    struct AmountRow {
        AmountRow();
        engine::AmountId id{};
        juce::Label destination;
        ValueSlider strength;
        juce::Label curve;
        juce::Label mode;
        juce::TextButton remove{"x"};
    };

    void timerCallback() override;
    void handleAsyncUpdate() override;
    // What an edit said; the rows follow the model once this call is over.
    void done(std::string message);
    void rebuild();
    void show_values();

    ModulationModel& model_;
    ModulationModel::View view_;
    // What the rows were built for: they are rebuilt when it changes.
    std::string structure_;
    std::string message_;
    juce::Label title_;
    juce::TextButton add_lfo_{"+ LFO"};
    juce::Label panel_title_;
    std::vector<std::unique_ptr<LfoRow>> lfos_;
    std::vector<std::unique_ptr<AmountRow>> amounts_;
};

} // namespace evenflow::app
