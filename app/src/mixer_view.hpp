// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "frozen_parts.hpp"
#include "level_controls.hpp"
#include "modulated_control.hpp"
#include "shared_scroll.hpp"
#include "value_slider.hpp"

#include <evenflow/app/window_frame.hpp>
#include <evenflow/app/grid_columns.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/input_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/strip_layout.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// The mixer strips (UI-50, UI-75): one under each Grid column, in the same column, and
// those of the Returns and Main at the right, under their names (UI-71). Every strip has
// its level: the volume (MIX-1), typed in the number over the fader, and the meter with its
// clip light (MIX-5), for which the view polls the engine on its refresh timer. Main's has
// nothing else. A track's has Mute (MIX-3) and Solo (MIX-4), and rows, which say the same
// all the way across; what they are is said once, at the left:
//   - the pan (MIX-2);
//   - a Send to each Return: its level, and a button that makes it pre-fader (SEND-4);
//   - an Audio Track's input (TRK-23), and under it where it is taken (TRK-24) and "Mon",
//     which is lit while it is heard (TRK-25);
//   - the output (TRK-20), one the device lacks being offered as missing (TRK-22). A track
//     that would close a loop is listed with the loop, and cannot be chosen (TRK-27);
//   - the delay (TRK-30), with a button that says its unit and switches it;
//   - the Macros of the first Stack in the track's chain that move something (MAC-6).
// Under Mute and Solo are *Cue*, once there is a cue output, and A and B, the sides of the
// crossfader (UI-160). They do not scroll, and stay in Perform. A track of voltages has none.
// These and each kind of row but the pan are hidden on all strips by "Hide" beside the name, and shown
// again from "Hidden rows" (UI-31). Where there is less room than the rows need they
// scroll, under the levels; where there is room for few, there are none, and "Show all
// rows" asks the window for more (UI-76). strip_layout.hpp says where everything stands.
//
// The strips scroll sideways with the Grid's columns (SharedScroll); the Returns' scroll
// apart from them. A strip belongs to its track by id: when tracks are added, removed or
// moved, the strips are too, and what a strip's controls do goes to its track whatever its
// position has become.
//
// A Solo button soloes its track alone; with Shift held it adds to the tracks already
// soloed. A Return's, with Ctrl (Cmd on a Mac) held, makes it solo safe, or not any more,
// which a line in it shows (MIX-13).
//
// What Offsets move shows it (MOD-6) on its slider, and a Mute button is tinted and says
// whether the track is muted now. While a modulation Source is picked (MOD-10), what it can
// move is covered by Map buttons, which map the Source to it.
//
// The models (the Grid's holds what is selected) and the scroll must outlive the view.
class MixerView final : public juce::Component,
                        private juce::Timer,
                        private juce::ScrollBar::Listener,
                        private SharedScroll::Listener {
public:
    MixerView(MixerModel& model, InputModel& inputs, GridModel& grid, ModulationModel& modulation,
              SharedScroll& scroll);
    ~MixerView() override;

    MixerView(const MixerView&) = delete;
    MixerView& operator=(const MixerView&) = delete;
    MixerView(MixerView&&) = delete;
    MixerView& operator=(MixerView&&) = delete;

    // Told why a click did nothing, or nothing (empty) when it did. The window
    // sets it.
    std::function<void(const std::string&)> on_message;

    // The height at which the strips show whole, and what is called when that
    // changes. The window sets it.
    [[nodiscard]] int wanted_height() const;
    // The least: level, Mute and Solo, Cue and the sides; and the height in Perform.
    [[nodiscard]] int least_height() const { return strip_height_for(0, sides_height(large())); }
    [[nodiscard]] int height_in_perform() const { return strip_height_in_perform + sides_height(true); }
    std::function<void()> on_height_changed;
    // The kinds of row that are hidden (FrameChoices::hidden_rows).
    [[nodiscard]] const std::set<std::string>& hidden_rows() const { return hidden_; }
    void hide_rows(const std::set<std::string>& hidden);
    // Whether Cue and the sides of the crossfader are among those shown; and shows them.
    [[nodiscard]] bool shows_sides() const { return !hidden_.contains("crossfader"); }
    void show_sides();
    // Whether the window makes room for all rows, and what is called when the user asks for
    // that or no longer does.
    void show_all_rows(bool all);
    std::function<void(bool)> on_all_rows;

    void paint(juce::Graphics& g) override;
    // Its strips stand under the columns of the Grid, in both layouts (UI-51).
    void show_layout(WindowLayout layout);
    // The Timeline lies over those of the tracks, whose controls are in its rows (UI-121).
    void show_timeline(bool shown);
    void resized() override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;

    // It must outlive this.
    void show_freezing(const FreezeModel& freezing) { freezing_ = &freezing; }

private:
    struct SendRow {
        explicit SendRow(engine::TrackId to);
        engine::TrackId to;
        juce::TextButton pre{"Post"};
        ValueSlider level;
        ModulatedControl modulated{"Map Send"};
    };
    // A Macro of the first Stack in the track's chain (MAC-6).
    struct MacroRow {
        explicit MacroRow(engine::MacroId of);
        engine::MacroId macro;
        juce::Label name; // short, with the whole one as its tip
        ValueSlider value;
        double default_value = 0.0;
        ModulatedControl modulated{"Map Macro"};
    };
    class Frames;
    // Strips that scroll together, with their rows, which scroll up and down in their part.
    struct Pane {
        juce::Component clip;
        std::unique_ptr<Frames> strips;
        juce::Component rows_clip;
        juce::Component rows;
    };
    struct Strip : LevelControls {
        Strip();
        Pane* pane = nullptr; // Main's is in none
        int x = 0;
        int width = 0;
        bool shows_inputs = false;
        bool is_return = false;
        bool is_group = false;
        FrozenWord frozen;
        [[nodiscard]] bool can_arm() const { return !is_group && !is_return; }
        juce::TextButton cue{"Cue"};
        juce::TextButton side_a{"A"};
        juce::TextButton side_b{"B"};
        ValueSlider pan;
        // The pan as modulation moves it, and the button that covers it while a
        // modulation Source is picked.
        ModulatedControl pan_modulation{"Map pan"};
        std::vector<std::unique_ptr<SendRow>> sends; // in the Returns' order
        std::vector<std::unique_ptr<MacroRow>> macros;
        // Where the track's audio goes, and what each of its items stands for.
        ChoiceBox output;
        std::vector<engine::AudioOutput> outputs;
        // What an Audio Track takes in, and what each item stands for.
        ChoiceBox input;
        std::vector<engine::AudioInput> inputs;
        ChoiceBox tap;
        juce::TextButton monitor{"Auto"};
        juce::Label waits; // what holds it back while it is played live (LAT-8)
        bool has_tap = false; // its input is a track, at a tap point
        // The track's delay (TRK-30), and the unit it is in.
        ValueSlider delay;
        juce::TextButton delay_unit{"ms"};
        engine::TrackDelay::Unit delay_shown = engine::TrackDelay::Unit::ms;
    };
    class RowNames;

    void timerCallback() override;
    void scroll_moved() override;
    void scrollBarMoved(juce::ScrollBar* bar, double new_start) override;
    void sync_strips();
    void show_state();
    void make_strip(Strip& strip, engine::TrackId track);
    static void name_controls(Strip& strip, const juce::String& track);
    // Gives the strip a row for each of its Sends, and says whether that changed
    // anything.
    bool sync_sends(Strip& strip, engine::TrackId track,
                    const std::vector<MixerModel::SendView>& sends);
    void make_send(SendRow& row, engine::TrackId track, juce::Component& home);
    // Each says whether its tag came, went or has another width.
    bool show_send(SendRow& row, const MixerModel::SendView& view, const juce::String& track);
    // The same for the Macros that move something.
    bool sync_macros(Strip& strip, const std::vector<ModulationModel::MacroView>& macros);
    bool show_macro(MacroRow& row, const ModulationModel::MacroView& view,
                    const juce::String& track);
    void layout(Strip& strip, int x, int width);
    [[nodiscard]] juce::Rectangle<int> main_frame() const;
    void layout_main();
    static void layout_level(Strip& strip, juce::Rectangle<int> area);
    void show_output(Strip& strip, const MixerModel::OutputView& view);
    void show_input(Strip& strip, const std::optional<MixerModel::InputView>& view);
    // Lists where the audio of the track at this position could go, or what it could
    // take in, as the list opens.
    void offer_outputs(Strip& strip, std::size_t track);
    void offer_inputs(Strip& strip, std::size_t track);
    void make_routing(Strip& strip, engine::TrackId track);
    void make_sides(Strip& strip, engine::TrackId track);
    void show_sides(Strip& strip, const MixerModel::StripView& view) const;
    [[nodiscard]] int sides_height(bool perform) const;
    void make_delay(Strip& strip, engine::TrackId track);
    void show_delay(Strip& strip, const engine::TrackDelay& delay);
    void offer_hidden();
    // The button that hides the row and those of its kind, if it stands in it.
    [[nodiscard]] juce::TextButton* hides_with(std::size_t row);
    [[nodiscard]] juce::String row_name(const StripRow& row) const;
    void apply_scroll();
    [[nodiscard]] bool large() const { return sizes_ == grid_layout::perform_sizes; }
    [[nodiscard]] std::vector<StripRow> rows_now() const;
    void rows_changed();
    [[nodiscard]] int view_width() const;
    void told(const std::string& message) const;
    // The same for what a control's setter says, if anything.
    void say(const std::string& refusal) const;

    MixerModel& model_;
    InputModel& inputs_;
    GridModel& grid_;
    const FreezeModel* freezing_ = nullptr;
    ModulationModel& modulation_;
    SharedScroll& shared_;
    double last_poll_ms_ = 0.0;
    Pane tracks_;
    Pane pinned_; // the Returns'
    juce::Component names_clip_;
    std::unique_ptr<RowNames> names_;
    grid_layout::GridSizes sizes_ = grid_layout::build_sizes;
    grid_layout::GridPlan plan_;
    grid_layout::TrackColumns columns_;
    StripPlan strip_plan_;
    StripContent content_;
    std::vector<StripRow> rows_ = strip_rows({}, {});
    std::set<std::string> hidden_;
    std::vector<juce::String> send_names_;
    std::vector<engine::TrackId> ids_; // the tracks the strips are for
    std::vector<std::unique_ptr<Strip>> strips_; // the tracks', in order
    std::unique_ptr<Strip> main_;
    std::map<std::string, juce::TextButton> hide_; // by the kind of row
    juce::TextButton show_hidden_{"Hidden rows"};
    juce::TextButton all_rows_{"Show all rows"};
    juce::ScrollBar vbar_{true};
    int scroll_y_ = 0;
    bool timeline_ = false; // shown
};

} // namespace evenflow::app
