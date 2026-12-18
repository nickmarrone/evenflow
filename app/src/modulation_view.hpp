// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "modulated_control.hpp"
#include "painted_parts.hpp"
#include "value_slider.hpp"

#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// The modulation area of the detail area (LFO-1, MOD-10, UI-5): the Project's
// LFOs and the selected track's at the left, each with its rate, or the length of
// its cycle if it is synced, a Map button
// that picks it as the Source of a mapping, and a button that removes it; below
// them the pitch, gate and velocity of the track's voices (CV-17), each with a Map
// button; and at the right the modulation panel: the settings of the selected
// Source if it is an LFO (LFO-2 to LFO-9), then the selected Source's Amounts with
// their Destination, strength, curve, unipolar switch and mode, and a button that removes each.
// Above an LFO's settings are its name, which a click edits, its On switch,
// colour, Duplicate and Move to menus, and the display of its output (MOD-17,
// MOD-18, UI-34); while a Source is picked, each of its settings can be mapped
// (MOD-19).
// Envelopes are listed after the LFOs, each with what starts it (MOD-21) in place
// of a rate; the panel of one has its times, levels and curves (ENV-1 to ENV-7),
// its mode, the trigger to pick, and a Retrigger button that holds it while it is
// pressed.
// Each list scrolls when it is longer than the area.
//
// While a Source is picked, the mixer's strips offer to map their volume and
// the chain its CV levels and voices' pitches, and each Offset listed here its
// strength, so another Source may be selected to get at its mappings; the Map
// button reads "Cancel" until one is clicked.
// The parameter last touched in a plugin's own editor is named above the panel
// (PLG-21); while a Source is picked, clicking it there maps it.
// When another track is selected meanwhile, the panel names the Source and has
// the Cancel button.
//
// The rows are rebuilt when what they show changes, after the click that
// changed it is over; the values follow the model ten times a second.
//
// The model must outlive the view.
class ModulationView final : public juce::Component,
                             public PaintsParts,
                             private juce::Timer,
                             private juce::AsyncUpdater {
public:
    static constexpr int preferred_height = 192;

    explicit ModulationView(ModulationModel& model);
    ~ModulationView() override;

    ModulationView(const ModulationView&) = delete;
    ModulationView& operator=(const ModulationView&) = delete;
    ModulationView(ModulationView&&) = delete;
    ModulationView& operator=(ModulationView&&) = delete;

    void paint(juce::Graphics& g) override;
    void resized() override;
    std::vector<PaintedPart> painted_parts() const override;

    // Brings the rows up to date with the model now.
    void refresh();

private:
    // The output of an LFO over the last seconds, newest at the right, with a
    // mark where it is now (UI-34). It asks for the output itself, faster than
    // the view refreshes.
    class OutputTrace final : public juce::Component, private juce::Timer {
    public:
        explicit OutputTrace(ModulationModel& model);
        ~OutputTrace() override;
        OutputTrace(const OutputTrace&) = delete;
        OutputTrace& operator=(const OutputTrace&) = delete;
        OutputTrace(OutputTrace&&) = delete;
        OutputTrace& operator=(OutputTrace&&) = delete;

        // Starts again for another LFO; none stops it.
        void follow(std::optional<engine::ModulatorId> modulator, juce::Colour colour);
        void paint(juce::Graphics& g) override;

    private:
        void timerCallback() override;

        ModulationModel& model_;
        std::optional<engine::ModulatorId> modulator_;
        juce::Colour colour_;
        std::deque<double> outputs_;
    };

    struct SourceRow {
        // With the Modulator, if it is one.
        explicit SourceRow(const engine::ModulationSource& shown,
                           const engine::Modulator* modulator = nullptr);
        engine::ModulationSource source;
        juce::TextButton name;
        juce::TextButton map{"Map"};
        // An LFO's: the rate, or if it is synced, the cycle in its place.
        std::unique_ptr<ValueSlider> rate;
        std::unique_ptr<ChoiceBox> cycle;
        // An envelope's: what starts it.
        std::unique_ptr<juce::Label> trigger;
        std::unique_ptr<juce::TextButton> remove;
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
    SourceRow& add_source(const engine::ModulationSource& source,
                          const engine::Modulator* modulator = nullptr);
    void show_source(SourceRow& row, const std::string& name);
    // The selected Source, if it is an LFO, an envelope, or either.
    [[nodiscard]] const ModulationModel::LfoView* selected_lfo() const;
    [[nodiscard]] const ModulationModel::EnvelopeView* selected_envelope() const;
    struct SelectedModulator {
        ModulationModel::Target target;
        engine::ModulatorId id{};
        const engine::Modulator* modulator = nullptr;
    };
    [[nodiscard]] std::optional<SelectedModulator> selected_modulator() const;
    // Edits the selected LFO, envelope or Modulator, if there is one.
    template <class Edit>
    void edit_lfo(Edit&& edit);
    template <class Edit>
    void edit_envelope(Edit&& edit);
    template <class Edit>
    void edit_modulator(Edit&& edit);
    // Makes the envelope's panel, once.
    void make_envelope_settings();
    // True when a setting made or lost room for its value moving.
    bool show_modulator();
    bool show_lfo();
    bool show_envelope();
    void show_colour_menu();
    void show_duplicate_menu();
    void show_move_menu();
    void show_touched();
    // The Source picked has no row here.
    [[nodiscard]] bool maps_from_elsewhere() const;

    ModulationModel& model_;
    ModulationModel::View view_;
    // What the rows were built for: they are rebuilt when it changes.
    std::string structure_;
    // The selected Source that the list was last scrolled to.
    std::optional<engine::ModulationSource> revealed_;
    std::string message_;
    juce::Label title_;
    juce::TextButton add_project_lfo_{"+ Project LFO"};
    juce::TextButton add_track_lfo_{"+ Track LFO"};
    juce::TextButton add_project_envelope_{"+ Project Envelope"};
    juce::TextButton add_track_envelope_{"+ Track Envelope"};
    juce::Label panel_title_;
    juce::TextButton cancel_{"Cancel"};
    juce::TextButton touched_;
    // The selected Modulator's name, its switch, and what can be done with it
    // (MOD-17, MOD-18), above its kind's settings.
    juce::Component modulator_header_;
    // The selected LFO's settings.
    juce::Component lfo_settings_;
    ChoiceBox waveform_;
    juce::TextButton hold_{"Hold"};
    juce::TextButton retrigger_{"Retrigger"};
    juce::TextButton sync_{"Sync"};
    juce::TextButton times_ten_{"x10"};
    juce::Label lfo_name_;
    juce::TextButton on_{"On"};
    juce::TextButton colour_{"Colour"};
    juce::TextButton duplicate_{"Duplicate"};
    juce::TextButton move_{"Move to"};
    OutputTrace trace_{model_};
    struct LfoControl {
        explicit LfoControl(ModulationModel::LfoSetting shown)
            : setting(shown), slider(ModulationModel::lfo_control(shown))
        {
        }
        ModulationModel::LfoSetting setting;
        juce::Label label;
        ValueSlider slider;
        ModulatedControl modulated;
    };
    std::vector<std::unique_ptr<LfoControl>> lfo_controls_;
    // The selected envelope's settings.
    juce::Component envelope_settings_;
    ChoiceBox mode_;
    ChoiceBox trigger_;
    juce::TextButton press_{"Retrigger"};
    juce::TextButton from_zero_{"From zero"};
    juce::TextButton legato_{"Legato"};
    struct EnvelopeControl {
        explicit EnvelopeControl(ModulationModel::EnvelopeSetting shown)
            : setting(shown), slider(ModulationModel::envelope_control(shown))
        {
        }
        ModulationModel::EnvelopeSetting setting;
        juce::Label label;
        ValueSlider slider;
        ModulatedControl modulated;
    };
    std::vector<std::unique_ptr<EnvelopeControl>> envelope_controls_;
    // The envelope the Retrigger button holds while it is down, and whether the
    // click that follows letting go of it is over already.
    std::optional<std::pair<ModulationModel::Target, engine::ModulatorId>> pressed_;
    bool let_go_ = false;
    // The rows, each list within its viewport.
    juce::Component source_list_;
    juce::Component amount_list_;
    juce::Viewport source_view_;
    juce::Viewport amount_view_;
    // The LFOs, the envelopes, then the voices.
    std::vector<std::unique_ptr<SourceRow>> sources_;
    std::vector<std::unique_ptr<AmountRow>> amounts_;
};

} // namespace evenflow::app
