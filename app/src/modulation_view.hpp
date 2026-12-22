// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "modulated_control.hpp"
#include "painted_parts.hpp"
#include "value_slider.hpp"

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/presets_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <deque>
#include <functional>
#include <map>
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
// Step sequencers follow the envelopes, each with what starts it; the panel of
// one has the display of its steps, which a stroke of the mouse draws across and
// a click picks one of to type (SEQ-7), its steps' count and the buttons that
// shift them, its direction, rate or synced length, glide, randomness, level and
// bias (SEQ-1 to SEQ-6), and its trigger and Retrigger button.
// Followers follow the step sequencers, each with the sound it listens to; the
// panel of one has that track and its tap point, its gain, filters, detector,
// rise and fall, scale, delay, level and bias (FOL-1 to FOL-6).
// Each Amount that cannot be in time with the sound says how late it is (UI-37).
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

    // The Modulator whose mappings show, for Copy (PRJ-42); none for another Source.
    [[nodiscard]] std::optional<engine::ModulatorId> modulator_shown() const;
    // Duplicate, for that one, without its mappings.
    void duplicate_shown();
    void say(const std::string& message) { done(message); }

    ModulationView(ModulationModel& model, PresetsModel& presets);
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
        std::vector<double> voices_; // where each voice is now, of one per voice
    };

    // A step sequencer's steps, as bars up from the centre line or down from
    // it, the one picked lit (SEQ-7). A click picks the step it lands on; a
    // stroke draws across them, one undo step to a stroke, and picks the last.
    // Each step is a part the window's tests can read.
    class StepDisplay final : public juce::Component,
                              public juce::SettableTooltipClient,
                              public PaintsParts {
    public:
        StepDisplay();
        // A step's value is from -100 to +100, as step_control() shows it.
        std::function<void(int step, double value, Gesture gesture)> on_draw;
        std::function<void(int step)> on_pick;

        void show(const engine::StepSequencer& sequencer, int picked);
        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;
        [[nodiscard]] std::vector<PaintedPart> painted_parts() const override;

    private:
        [[nodiscard]] juce::Rectangle<int> bounds_of(int step) const;
        [[nodiscard]] int step_at(float x) const;
        [[nodiscard]] double value_at(float y) const;
        // Sets each step from the last point of the stroke to this one, so that a
        // fast stroke leaves none out.
        void draw_to(juce::Point<float> at);

        std::array<double, engine::StepSequencer::max_steps> steps_{};
        int count_ = engine::StepSequencer::default_steps;
        int picked_ = 0;
        Gesture gesture_;
        std::optional<juce::Point<float>> last_;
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
        // An envelope's or a step sequencer's: what starts it; a follower's: what
        // it listens to.
        std::unique_ptr<juce::Label> trigger;
        std::unique_ptr<juce::TextButton> remove;
        // A Macro's: its value, and that moving (MAC-4).
        std::unique_ptr<ValueSlider> value;
        double default_value = 0.0;
        std::unique_ptr<ModulatedControl> modulated;
    };
    struct AmountRow {
        explicit AmountRow(const ModulationModel::AmountView& amount);
        engine::AmountId id{};
        juce::Label destination;
        // How late it is, if it is (FOL-7, FOL-8).
        juce::Label lateness;
        juce::Label voices;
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
    [[nodiscard]] const ModulationModel::SequencerView* selected_sequencer() const;
    [[nodiscard]] const ModulationModel::RandomView* selected_random() const;
    [[nodiscard]] const ModulationModel::FollowerView* selected_follower() const;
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
    void edit_sequencer(Edit&& edit);
    template <class Edit>
    void edit_random(Edit&& edit);
    template <class Edit>
    void edit_follower(Edit&& edit);
    template <class Edit>
    void edit_modulator(Edit&& edit);
    // Makes the envelope's panel, and the step sequencer's, once.
    void make_envelope_settings();
    void make_sequencer_settings();
    void make_random_settings();
    void make_follower_settings();
    // Holds the selected envelope or step sequencer while the button is down.
    void make_press_button(juce::TextButton& button);
    // True when a setting made or lost room for its value moving.
    bool show_modulator();
    bool show_lfo();
    bool show_envelope();
    bool show_sequencer();
    bool show_random();
    bool show_follower();
    // The trigger box of either, offering what can start it.
    static void show_triggers(ChoiceBox& box, const std::vector<ModulationModel::TriggerView>& triggers,
                              const engine::ModulatorTrigger& trigger);
    void show_colour_menu();
    // The same for the selected Macro, and its name.
    void show_macro_colour_menu();
    void show_macro();
    [[nodiscard]] const ModulationModel::MacroView* selected_macro() const;
    void show_duplicate_menu();
    void show_move_menu();
    void show_touched();
    // The Source picked has no row here.
    [[nodiscard]] bool maps_from_elsewhere() const;

    ModulationModel& model_;
    PresetsModel& presets_;
    juce::TextButton presets_button_{"Presets"};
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
    juce::TextButton add_project_sequencer_{"+ Project Sequencer"};
    juce::TextButton add_track_sequencer_{"+ Track Sequencer"};
    juce::TextButton add_project_follower_{"+ Project Follower"};
    juce::TextButton add_track_follower_{"+ Track Follower"};
    juce::TextButton add_project_random_{"+ Project Random"};
    juce::TextButton add_track_random_{"+ Track Random"};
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
    // The selected Macro's name, colour and default (MAC-2).
    juce::Component macro_header_;
    juce::Label macro_name_;
    juce::TextButton macro_colour_{"Colour"};
    juce::TextButton macro_default_{"Set default"};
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
    juce::TextButton per_voice_{"Per voice"};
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
    // The selected step sequencer's settings.
    juce::Component sequencer_settings_;
    StepDisplay step_display_;
    juce::Label step_label_;
    ValueSlider step_value_{ModulationModel::step_control()};
    juce::TextButton shift_left_{"<"};
    juce::TextButton shift_right_{">"};
    juce::Label count_label_;
    ValueSlider step_count_{ControlSpec{.min = 1.0,
                                        .max = engine::StepSequencer::max_steps,
                                        .default_value = engine::StepSequencer::default_steps,
                                        .unit = "",
                                        .decimals = 0}};
    ChoiceBox direction_;
    ChoiceBox length_;
    juce::TextButton sequencer_sync_{"Sync"};
    ChoiceBox sequencer_trigger_;
    juce::TextButton sequencer_press_{"Retrigger"};
    struct SequencerControl {
        explicit SequencerControl(ModulationModel::SequencerSetting shown)
            : setting(shown), slider(ModulationModel::sequencer_control(shown))
        {
        }
        ModulationModel::SequencerSetting setting;
        juce::Label label;
        ValueSlider slider;
        ModulatedControl modulated;
    };
    std::vector<std::unique_ptr<SequencerControl>> sequencer_controls_;
    // The selected random Modulator's settings.
    juce::Component random_settings_;
    ChoiceBox character_;
    ChoiceBox random_length_;
    juce::TextButton random_sync_{"Sync"};
    ChoiceBox random_trigger_;
    juce::TextButton random_press_{"Retrigger"};
    juce::TextButton reseed_{"Reseed"};
    struct RandomControl {
        explicit RandomControl(ModulationModel::RandomSetting shown)
            : setting(shown), slider(ModulationModel::random_control(shown))
        {
        }
        ModulationModel::RandomSetting setting;
        juce::Label label;
        ValueSlider slider;
        ModulatedControl modulated;
    };
    std::vector<std::unique_ptr<RandomControl>> random_controls_;
    // The selected follower's settings.
    juce::Component follower_settings_;
    ChoiceBox follower_source_;
    ChoiceBox follower_tap_;
    ChoiceBox follower_detect_;
    ChoiceBox follower_scale_;
    ChoiceBox follower_delay_note_;
    juce::TextButton follower_low_cut_{"Cut lows"};
    juce::TextButton follower_high_cut_{"Cut highs"};
    juce::TextButton follower_sync_{"Sync"};
    // The tracks its source box offers, in its order; none for its own.
    std::vector<std::optional<engine::TrackId>> follower_sources_;
    struct FollowerControl {
        explicit FollowerControl(std::size_t shown)
            : setting(shown), slider(ModulationModel::follower_control(shown))
        {
        }
        std::size_t setting;
        juce::Label label;
        ValueSlider slider;
        ModulatedControl modulated;
    };
    std::vector<std::unique_ptr<FollowerControl>> follower_controls_;
    // The step typed into, picked on the display; it is kept for each.
    std::map<engine::ModulatorId, int> picked_steps_;
    // The envelope or step sequencer the Retrigger button holds while it is down, and whether the
    // click that follows letting go of it is over already.
    std::optional<std::pair<ModulationModel::Target, engine::ModulatorId>> pressed_;
    bool let_go_ = false;
    // The rows, each list within its viewport.
    juce::Component source_list_;
    juce::Component amount_list_;
    juce::Viewport source_view_;
    juce::Viewport amount_view_;
    // The LFOs, the envelopes, the step sequencers, the followers, the random
    // Modulators, then the voices.
    std::vector<std::unique_ptr<SourceRow>> sources_;
    std::vector<std::unique_ptr<AmountRow>> amounts_;
};

} // namespace evenflow::app
