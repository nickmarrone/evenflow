// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "clip_curves.hpp"
#include "control_cell.hpp"
#include "modulated_control.hpp"
#include "painted_parts.hpp"
#include "power_button.hpp"
#include "remove_button.hpp"
#include "setting_cell.hpp"
#include "source_displays.hpp"
#include "source_settings.hpp"
#include "source_tags.hpp"
#include "tab_head.hpp"
#include "typing.hpp"
#include "value_slider.hpp"

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/presets_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// The Source tab of the lower area (UI-91), for the Source that is selected. At the left all
// its settings: its tag, switch, name, colour and what can be done with it (MOD-17, MOD-18),
// its moving picture (UI-34), and its kind's settings (LFO-2 to LFO-9, ENV-1 to ENV-7, SEQ-1
// to SEQ-7, FOL-1 to FOL-6, RND-1 to RND-8, MAC-2), each of which another Source can be
// mapped to (MOD-19). At the right all its mappings, with their strength or range, curve,
// polarity, what each voice gets and how late they are (UI-5, UI-37), and the parameter last
// touched in a plugin's own editor (PLG-21).
//
// The cells and rows are made anew when what they show changes, after the click that
// changed it is over; the values follow the model ten times a second.
//
// The model must outlive the view.
class ModulationView final : public juce::Component,
                             public PaintsParts,
                             private juce::Timer,
                             private juce::AsyncUpdater {
public:
    ModulationView(ModulationModel& model, PresetsModel& presets, ClipCurvesModel& curves);
    ~ModulationView() override;

    ModulationView(const ModulationView&) = delete;
    ModulationView& operator=(const ModulationView&) = delete;
    ModulationView(ModulationView&&) = delete;
    ModulationView& operator=(ModulationView&&) = delete;

    // For the row of the tabs: what is shown, and "+ CV module".
    [[nodiscard]] juce::Component& head() noexcept { return head_; }
    [[nodiscard]] juce::Component& tools() noexcept { return add_; }

    // The Modulator whose mappings show, for Copy (PRJ-42); none for another Source.
    [[nodiscard]] std::optional<engine::ModulatorId> modulator_shown() const;
    // Duplicate, for that one, without its mappings.
    void duplicate_shown();
    void remove_shown();
    void say(const std::string& message) { done(message); }

    void paint(juce::Graphics& g) override;
    void resized() override;
    std::vector<PaintedPart> painted_parts() const override;

    // Brings the tab up to date with the model now.
    void refresh();

private:
    // One mapping.
    struct AmountRow {
        explicit AmountRow(const ModulationModel::AmountView& amount);
        engine::AmountId id{};
        juce::Label destination;
        juce::TextButton offset{"Offset"};
        juce::TextButton range{"Range"};
        juce::TextButton octaves{"1 V/oct"}; // where it moves a pitch or a frequency
        juce::Label says_octaves{{}, "an octave a volt"};
        // An Offset's strength, or a Range mapping's two ends.
        std::unique_ptr<ValueSlider> strength;
        std::unique_ptr<ValueSlider> minimum;
        std::unique_ptr<ValueSlider> maximum;
        // Of the strength (MOD-7).
        ModulatedControl moved;
        ValueSlider curve;
        juce::TextButton polarity; // an Offset's
        juce::TextButton plus{"+"};
        juce::Label voices;
        juce::Label lateness; // how late it is, if it is (FOL-7, FOL-8)
        RemoveButton remove;
    };
    // What a note has of its own (VOX-2), one of the three.
    class NoteChoice;
    struct SelectedModulator {
        ModulationModel::Target target;
        engine::ModulatorId id{};
        const engine::Modulator* modulator = nullptr;
    };

    void timerCallback() override;
    void handleAsyncUpdate() override;
    // What an edit said; the tab follows the model once this call is over.
    void done(std::string message);
    void make_head();
    void make_steps();
    void make_press_button();
    void rebuild_settings();
    void rebuild_amounts();
    void show_head();
    void show_settings();
    void show_pictures();
    void show_amounts();
    void show_touched();
    void layout_settings();
    void layout_amounts();
    [[nodiscard]] int columns() const;

    [[nodiscard]] std::optional<SelectedModulator> selected_modulator() const;
    [[nodiscard]] const ModulationModel::SequencerView* selected_sequencer() const;
    [[nodiscard]] const ModulationModel::MacroView* selected_macro() const;
    [[nodiscard]] std::string owner_name() const;
    template <class Edit>
    void edit_modulator(Edit&& edit);
    template <class Edit>
    void edit_sequencer(Edit&& edit);

    void show_colour_menu();
    void show_duplicate_menu();
    void show_move_menu();
    void show_add_menu();
    // The Sources that can move the strength of a mapping.
    void show_strength_menu(engine::AmountId amount, juce::Component& at);

    ModulationModel& model_;
    PresetsModel& presets_;
    ModulationModel::View view_;
    std::string message_;
    std::string settings_structure_; // what the cells were made for
    std::string amounts_structure_;  // and the rows

    TabHead head_{"Module head", "Module name", "Module owner"};
    juce::TextButton add_{"+ CV module"};

    // Over the settings.
    TagChip tag_;
    PowerButton on_{"On"};
    TypingLabel name_;
    juce::TextButton colour_{"Colour"};
    juce::TextButton duplicate_{"Duplicate"};
    juce::TextButton move_{"Move to"};
    juce::TextButton presets_button_{"Presets"};
    juce::TextButton per_voice_{"Per voice"};
    RemoveButton remove_;
    // The settings, in columns.
    juce::Viewport settings_view_;
    juce::Component settings_;
    std::vector<SourceSetting> items_;
    std::vector<std::unique_ptr<SettingCell>> cells_; // one for each item, or none
    juce::TextButton press_{"Retrigger"};
    juce::TextButton reseed_{"Reseed"};
    juce::TextButton set_default_{"Set default"}; // a Macro's
    std::vector<std::unique_ptr<NoteChoice>> notes_;
    juce::Label about_;
    // The pictures.
    OutputTrace trace_{model_};
    EnvelopeShape envelope_;
    WaveformPicker waveforms_;
    // What the selected clip has for Clip Modulation (UI-129).
    ClipCurves clip_curve_;
    StepDisplay step_display_;
    ControlCell step_value_{"Step", ModulationModel::step_control()};
    ControlCell step_count_{"Count",
                            ControlSpec{.min = 1.0,
                                        .max = engine::StepSequencer::max_steps,
                                        .default_value = engine::StepSequencer::default_steps,
                                        .unit = "",
                                        .decimals = 0}};
    juce::TextButton shift_left_{"<"};
    juce::TextButton shift_right_{">"};
    // The step typed into, picked on the display; it is kept for each.
    std::map<engine::ModulatorId, int> picked_steps_;
    // The Modulator the Retrigger button holds while it is down, and whether the click that
    // follows letting go of it is over already.
    std::optional<std::pair<ModulationModel::Target, engine::ModulatorId>> pressed_;
    bool let_go_ = false;

    // The mappings.
    juce::Label moves_;
    juce::TextButton touched_{"Touched parameter"};
    juce::TextButton map_{"Map"};
    juce::Viewport amounts_view_;
    juce::Component amounts_list_;
    std::vector<std::unique_ptr<AmountRow>> amounts_;

    juce::Rectangle<int> left_;
    juce::Rectangle<int> right_;
};

// Adds the kinds of Modulator to a menu, each of which is added to `target`; what the model
// says goes to `done`, unless `owner` has gone.
void add_modulator_items(juce::PopupMenu& menu, juce::Component& owner, ModulationModel& model,
                         const ModulationModel::Target& target,
                         std::function<void(const std::string&)> done);

} // namespace evenflow::app
