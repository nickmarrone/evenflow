// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "choice_box.hpp"
#include "meter_bar.hpp"
#include "modulated_control.hpp"
#include "shared_scroll.hpp"
#include "value_slider.hpp"

#include <evenflow/app/grid_columns.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// The mixer strips (UI-50): one under each Grid column, in the same column, and
// those of the Returns and Main at the right, under their names (UI-71). A track's
// strip has its volume (MIX-1), pan (MIX-2), a Mute button (MIX-3) and a Solo
// button (MIX-4); Main's has its volume, and its name is a button that selects
// Main, so that the detail area shows the effects on it (MIX-7). Every strip,
// Main's too, has its meter (MIX-5) above the controls: the view polls the
// engine for the levels on its refresh timer.
//
// The strips scroll sideways with the Grid's columns (SharedScroll), so each
// stays under its column; the Returns' scroll apart from them, and Main's does
// not, so it is always reachable.
// A strip belongs to its track by id: when tracks are added, removed or moved,
// the strips are added, dropped or reordered with them, and what a strip's
// controls do goes to its track whatever its position has become.
//
// Volume and pan are ValueSliders, so they take typed values, reset on a
// double-click and show their value while dragged (UI-21). A Solo button
// soloes its track alone; with Shift held it adds to the tracks already
// soloed. A Return's, with Ctrl (Cmd on a Mac) held, makes it solo safe, or
// not any more, and says so (MIX-13).
//
// Under these a track's strip has its output (TRK-20, UI-31): Main or its Group,
// a hardware output by name, an Audio Track, or its Sends only; one the device lacks now is
// offered as missing (TRK-22). An Audio Track's has its input above that: the track
// it takes, "Mon", which is lit while that is heard (TRK-25), and where it taps
// it (TRK-24). A track that would close a loop is listed there with the loop, and
// cannot be chosen (TRK-27). Under its output, the track's delay (TRK-30), with a button
// that says its unit, ms or samples, and switches it. Then a Send to each Return, by the
// Return's name: its level, and a button that makes it pre-fader and then is lit (SEND-4).
// Last, the Macros of the first Stack in the track's chain that move something (MAC-6).
// "Inputs", "Outputs", "Sends", "Delays" and "Macros" beside the strips hide those rows on all
// of them at once; the delays start hidden.
// They make the strips taller: the view wants that height, and scrolls the
// strips up and down, all but Main's, where it gets less.
//
// What Offsets move shows it (MOD-6): a slider is tinted, with the value it has
// now beside the name for the volume and a Send, and beside the slider for the pan, and a
// Mute button is tinted and says whether the track is muted now. While a
// modulation Source is picked (MOD-10), each strip's volume, pan, Mute button
// (MIX-6) and Sends (SEND-3) are covered by Map buttons, which map the Source to
// them.
//
// The models (the Grid's holds what is selected) and the scroll must outlive the view.
class MixerView final : public juce::Component,
                        private juce::Timer,
                        private juce::ScrollBar::Listener,
                        private SharedScroll::Listener {
public:
    // The height the strips need without their inputs, outputs and Sends, which the view
    // always gets.
    static constexpr int min_height = 142;

    MixerView(MixerModel& model, GridModel& grid, ModulationModel& modulation,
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
    std::function<void()> on_height_changed;
    // The rows that are hidden, by the names of their buttons in lower case (UI-55).
    [[nodiscard]] std::set<std::string> hidden_rows() const;
    void hide_rows(const std::set<std::string>& hidden);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override;

private:
    struct SendRow {
        explicit SendRow(engine::TrackId to);
        engine::TrackId to;
        juce::Label name; // the Return's
        juce::TextButton pre{"Post"};
        ValueSlider level;
        ModulatedControl modulated{"Map Send"};
    };
    // A Macro of the first Stack in the track's chain (MAC-6).
    struct MacroRow {
        explicit MacroRow(engine::MacroId of);
        engine::MacroId macro;
        juce::Label name;
        ValueSlider value;
        double default_value = 0.0;
        ModulatedControl modulated{"Map Macro"};
    };
    struct Strip {
        Strip();
        juce::Component* home = nullptr; // its controls are in
        juce::Rectangle<int> frame;      // there
        bool is_return = false;
        bool is_group = false;
        ValueSlider volume;
        ValueSlider pan;
        juce::TextButton mute{"Mute"};
        juce::TextButton solo{"Solo"};
        juce::Label name;
        MeterBar meter;
        // The volume and pan as modulation moves them, and the buttons that
        // cover the controls while a modulation Source is picked.
        ModulatedControl volume_modulation{"Map volume"};
        ModulatedControl pan_modulation{"Map pan"};
        juce::TextButton map_mute{"Map mute"};
        std::vector<std::unique_ptr<SendRow>> sends; // in the Returns' order
        std::vector<std::unique_ptr<MacroRow>> macros;
        // Where the track's audio goes, and what each of its items stands for.
        ChoiceBox output;
        std::vector<engine::AudioOutput> outputs;
        // What an Audio Track takes in, and what each item stands for.
        ChoiceBox input;
        std::vector<engine::AudioInput> inputs;
        ChoiceBox tap;
        juce::TextButton monitor{"Mon"};
        bool has_tap = false; // its input is a track, at a tap point
        // The track's delay (TRK-30), and the unit it is in.
        ValueSlider delay;
        juce::TextButton delay_unit{"ms"};
        engine::TrackDelay::Unit delay_shown = engine::TrackDelay::Unit::ms;
    };
    // Paints the frames behind the strips, in the scrolled content.
    class Frames;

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
    void show_send(SendRow& row, const MixerModel::SendView& view, const juce::String& track);
    // The same for the Macros that move something.
    bool sync_macros(Strip& strip, const std::vector<ModulationModel::MacroView>& macros);
    void show_macro(MacroRow& row, const ModulationModel::MacroView& view,
                    const juce::String& track);
    void layout(Strip& strip, int x, int width);
    [[nodiscard]] juce::Rectangle<int> main_frame() const;
    // The pan's slider makes room for its value while that moves.
    static void layout_pan(Strip& strip);
    static void show_mute(Strip& strip, const MixerModel::StripView& view);
    static void show_solo(Strip& strip, const MixerModel::StripView& view);
    void show_output(Strip& strip, const MixerModel::OutputView& view);
    void show_input(Strip& strip, const std::optional<MixerModel::InputView>& view);
    // Lists where the audio of the track at this position could go, or what it could
    // take in, as the list opens.
    void offer_outputs(Strip& strip, std::size_t track);
    void offer_inputs(Strip& strip, std::size_t track);
    void make_routing(Strip& strip, engine::TrackId track);
    void make_delay(Strip& strip, engine::TrackId track);
    void show_delay(Strip& strip, const engine::TrackDelay& delay);
    // A button beside the strips that shows a row of all strips.
    void make_row_button(juce::TextButton& button, const juce::String& tip);
    [[nodiscard]] std::array<std::pair<std::string, juce::TextButton*>, 5> row_buttons();
    void apply_scroll();
    void height_changed();
    [[nodiscard]] int view_width() const;
    void told(const std::string& message) const;
    // The same for what a control's setter says, if anything.
    void say(const std::string& refusal) const;

    MixerModel& model_;
    GridModel& grid_;
    ModulationModel& modulation_;
    SharedScroll& shared_;
    double last_poll_ms_ = 0.0;
    juce::Component clip_;
    std::unique_ptr<Frames> content_;
    // The Returns' strips, which stand at the right beside Main's (UI-71).
    juce::Component returns_clip_;
    std::unique_ptr<Frames> returns_content_;
    grid_layout::GridPlan plan_;
    grid_layout::TrackColumns columns_;
    std::vector<engine::TrackId> ids_; // the tracks the strips are for
    std::vector<std::unique_ptr<Strip>> strips_; // the tracks', in order
    std::unique_ptr<Strip> main_;
    juce::TextButton select_main_{"Main"}; // in place of its strip's name
    juce::TextButton show_sends_{"Sends"};
    juce::TextButton show_outputs_{"Outputs"};
    juce::TextButton show_inputs_{"Inputs"};
    juce::TextButton show_delays_{"Delays"};
    juce::TextButton show_macros_{"Macros"};
    // The most Macros on a strip.
    std::size_t macros_ = 0;
    juce::ScrollBar vbar_{true};
    int scroll_y_ = 0;
    std::size_t returns_ = 0; // how many Sends each strip has
    bool any_tap_ = false;    // some strip has an input, so there is a row for taps
};

} // namespace evenflow::app
