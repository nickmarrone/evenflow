// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "value_slider.hpp"

#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The modulation area of the detail area (LFO-1, MOD-10, UI-5): the Project's
// LFOs and the selected track's at the left, each with its rate, a Map button
// that picks it as the Source of a mapping, and a button that removes it; and
// at the right the modulation panel, listing the selected LFO's Amounts with
// their Destination, strength, curve, unipolar switch and mode, and a button that removes each.
// Each list scrolls when it is longer than the area.
//
// While a Source is picked, the mixer's strips offer to map their volume and
// the chain its CV levels, and each Offset listed here its strength, so another
// LFO may be selected to get at its mappings; the Map button reads "Cancel" until one is clicked.
// When another track is selected meanwhile, the panel names the Source and has
// the Cancel button.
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
        explicit AmountRow(const ModulationModel::AmountView& amount);
        engine::AmountId id{};
        juce::Label destination;
        // An Offset's strength, or a Range mapping's two ends.
        std::unique_ptr<ValueSlider> strength;
        std::unique_ptr<ValueSlider> minimum;
        std::unique_ptr<ValueSlider> maximum;
        // An Offset's: maps the Source picked to its strength (MOD-7), and shows
        // that moving.
        std::unique_ptr<juce::TextButton> map;
        juce::Label modulated;
        ValueSlider curve;
        // An Offset's.
        juce::TextButton polarity;
        juce::TextButton mode;
        juce::TextButton remove{"x"};
    };

    void timerCallback() override;
    void handleAsyncUpdate() override;
    // What an edit said; the rows follow the model once this call is over.
    void done(std::string message);
    void rebuild();
    void show_values();
    // The Source picked is an LFO that has no row here.
    [[nodiscard]] bool maps_from_elsewhere() const;

    ModulationModel& model_;
    ModulationModel::View view_;
    // What the rows were built for: they are rebuilt when it changes.
    std::string structure_;
    // The selected LFO that the list was last scrolled to.
    std::optional<engine::ModulatorId> revealed_;
    std::string message_;
    juce::Label title_;
    juce::TextButton add_project_lfo_{"+ Project LFO"};
    juce::TextButton add_track_lfo_{"+ Track LFO"};
    juce::Label panel_title_;
    juce::TextButton cancel_{"Cancel"};
    // The rows, each list within its viewport.
    juce::Component lfo_list_;
    juce::Component amount_list_;
    juce::Viewport lfo_view_;
    juce::Viewport amount_view_;
    std::vector<std::unique_ptr<LfoRow>> lfos_;
    std::vector<std::unique_ptr<AmountRow>> amounts_;
};

} // namespace evenflow::app
