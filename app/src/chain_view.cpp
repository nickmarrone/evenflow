// SPDX-License-Identifier: AGPL-3.0-or-later

#include "chain_view.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include "preset_menu.hpp"

#include "choice_box.hpp"
#include "keyboard_focus.hpp"
#include "meter_bar.hpp"
#include "painted_parts.hpp"
#include "tap_points.hpp"
#include "track_text.hpp"
#include "modulated_control.hpp"
#include "value_slider.hpp"

#include <evenflow/app/grid_layout.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/meter_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/engine/compressor_curve.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <exception>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 5;
constexpr int left_width = 168;
constexpr const char* select_hint = "Select a track, or Main, to see its chain.";
constexpr int add_width = 190;
constexpr int row_height = 24;
constexpr int parameters_width = 100;
constexpr int editor_width = 60;
constexpr int outputs_width = 84;
constexpr int gap = 6;
constexpr int power_width = 48;
constexpr int move_width = 28;
constexpr int instrument_width = 476;
constexpr int presets_width = 64;
constexpr int midi_out_width = 220;
constexpr int midi_in_width = 270;
constexpr int channel_width = 64;
constexpr int effect_width = 426;
constexpr int built_in_effect_width = 240;
constexpr int effect_setting_width = 217;
constexpr int effect_setting_label_width = 76;
constexpr int effect_setting_now_width = 60;
constexpr int sidechain_width = 400;
constexpr int sidechain_caption_width = 130;
constexpr int sidechain_tap_width = 128;
constexpr int listen_width = 60;
constexpr int cv_width = 300;
constexpr int clock_width = 420;
constexpr int clock_reset_run_width = 360;
constexpr int pitch_gate_outputs_width = 420;
constexpr int pitch_gate_voices_width = 220;
constexpr int setting_label_width = 62;
constexpr int setting_width = 214;
constexpr int stack_width = 420;
constexpr int path_width = 620;
constexpr int layer_width = 420;
constexpr int zones_width = 520;

// The plugin is loaded, so it can show its parameters and its editor.
bool runs(const InstrumentStatus& status)
{
    using State = InstrumentStatus::State;
    return status.state == State::ready || status.state == State::scanning;
}

bool needs_attention(const InstrumentStatus& status)
{
    using State = InstrumentStatus::State;
    return status.state == State::not_found || status.state == State::no_host
           || status.state == State::not_loaded || status.state == State::crashed
           || status.state == State::no_audio;
}

// The button that opens a plugin's parameters reloads one that crashed, which
// has none to show (PLG-12).
void show_parameters_or_reload(juce::TextButton& button, const InstrumentStatus& status)
{
    const bool crashed = status.state == InstrumentStatus::State::crashed;
    button.setButtonText(crashed ? "Reload" : "Parameters...");
    button.setTooltip(crashed ? "Loads the plugin again, with its state from the last save or "
                                "autosave"
                              : "Lists the plugin's parameters, to search and change them");
    button.setEnabled(crashed || runs(status));
}

// What a screen reader calls a device: its kind, and which of them it is.
juce::String numbered(const juce::String& kind, std::size_t index)
{
    return kind + " " + juce::String(index + 1);
}

// The card of the device that one view of a track has more than the one before.
juce::String added_card(const ChainModel::View& before, const ChainModel::View& after)
{
    if (after.pitch_gate && !before.pitch_gate) {
        return "Pitch and gate";
    }
    if (after.instrument_stack && !before.instrument_stack) {
        return "Instrument";
    }
    if (after.effects.size() > before.effects.size()) {
        return numbered("Effect", after.effects.size() - 1);
    }
    if (after.cv_devices.size() > before.cv_devices.size()) {
        return numbered("CV level", after.cv_devices.size() - 1);
    }
    if (after.clock_devices.size() > before.clock_devices.size()) {
        return numbered("Clock", after.clock_devices.size() - 1);
    }
    return {};
}

// What the cards are built for: the track and its devices, not their values.
std::string structure_of(const ChainModel::View& view)
{
    if (!view.shown) {
        return {};
    }
    std::string key = std::to_string(view.target.project) + ":"
                      + std::to_string(static_cast<std::uint64_t>(view.target.track))
                      + (view.takes_instrument ? "m" : "a");
    if (view.pitch_gate) {
        key += " p" + std::to_string(static_cast<std::uint64_t>(view.pitch_gate->id)) + "x"
               + std::to_string(view.pitch_gate->voices.size());
    }
    if (view.instrument_stack) {
        key += " t" + std::to_string(static_cast<std::uint64_t>(view.instrument_stack->id));
    }
    if (view.instrument_sidechain.shown) {
        key += " i" + std::to_string(static_cast<std::uint64_t>(view.instrument_device)) + "s";
    }
    // Inside a Stack: the Layer shown, and its Stack's Layers (UI-32).
    key += " l" + std::to_string(static_cast<std::uint64_t>(view.target.layer));
    if (view.stack) {
        for (const auto& layer : view.stack->layers) {
            key += " /" + std::to_string(static_cast<std::uint64_t>(layer.id));
        }
    }
    for (const auto& effect : view.effects) {
        key += " e" + std::to_string(static_cast<std::uint64_t>(effect.id))
               + (effect.sidechain.shown ? "s" : "") + (effect.stack ? "t" : "");
    }
    for (const auto& device : view.cv_devices) {
        key += " c" + std::to_string(static_cast<std::uint64_t>(device.id)) + "/"
               + std::to_string(device.output.span_volts);
    }
    for (const auto& device : view.clock_devices) {
        key += " k" + std::to_string(static_cast<std::uint64_t>(device.id));
    }
    return key;
}

// A button that shows which CV output a device sends to, orange when the audio
// device has no such output now, and a menu of the others under it when clicked.
class CvOutputButton final : public juce::TextButton {
public:
    // `label` goes before the output's name ("Gate: CV 2"), if there is one.
    explicit CvOutputButton(juce::String label = {}) : label_(std::move(label))
    {
        setTitle(label_.isEmpty() ? juce::String("Output") : label_ + " output");
    }

    void update(const ChainModel::CvOutputView& output, const std::vector<CvOutputChoice>& choices)
    {
        current_ = output.name;
        names_.clear();
        for (const CvOutputChoice& choice : choices) {
            names_.push_back(choice.name);
        }
        const juce::String name = !output.name     ? (label_.isEmpty() ? "No output" : "none")
                                  : !output.found ? juce::String(*output.name) + " (missing)"
                                                  : juce::String(*output.name);
        setButtonText(label_.isEmpty() ? name : label_ + ": " + name);
        setColour(textColourOffId, output.found ? getLookAndFeel().findColour(textColourOffId)
                                                : parts::to_juce(look::warning));
    }

    [[nodiscard]] const std::vector<std::string>& names() const { return names_; }
    [[nodiscard]] const std::optional<std::string>& current() const { return current_; }

private:
    juce::String label_;
    std::vector<std::string> names_;
    std::optional<std::string> current_;
};

} // namespace

// ---- The cards ---------------------------------------------------------------

// One device in the row: a rounded panel with a line of text above its controls.
class ChainView::Card : public juce::Component, public PaintsParts {
public:
    Card(ChainView& owner, const ChainModel::Target& target) : owner_(owner), target_(target) {}

    // The Device it is the card of, which a click on the card selects; none for others.
    [[nodiscard]] virtual engine::DeviceId device() const { return {}; }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isLeftButtonDown() && device() != engine::DeviceId{}) {
            // The keys for Copy and Duplicate go to what was clicked last.
            if (auto* const view = findParentComponentOfClass<ChainView>()) {
                view->grabKeyboardFocus();
            }
            model().select_device(device(), event.mods.isShiftDown());
            done({});
        }
    }
    void show_selected(const std::vector<engine::DeviceId>& devices)
    {
        const bool selected = device() != engine::DeviceId{}
                              && std::ranges::find(devices, device()) != devices.end();
        if (selected != selected_) {
            selected_ = selected;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::panel));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 4.0f);
        g.setColour(selected_ ? parts::to_juce(look::ink) : parts::to_juce(look::line));
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(selected_ ? 1.0f : 0.5f), 4.0f,
                               selected_ ? 2.0f : 1.0f);
        g.setFont(parts::font(look::smallest_text));
        g.setColour(warning_ ? parts::to_juce(look::warning) : parts::to_juce(look::muted));
        g.drawText(caption_, caption_area(), juce::Justification::centredLeft, true);
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        if (caption_.isNotEmpty()) {
            parts.push_back({.role = "text",
                             .name = "Caption",
                             .value = caption_,
                             .bounds = caption_area(),
                             .colour = warning_ ? parts::to_juce(look::warning) : parts::to_juce(look::muted)});
        }
        if (selected_) {
            parts.push_back({.role = "marker",
                             .name = "Selected",
                             .value = {},
                             .bounds = getLocalBounds(),
                             .colour = parts::to_juce(look::ink)});
        }
        return parts;
    }

    [[nodiscard]] virtual int width() const = 0;
    [[nodiscard]] virtual int height() const { return ChainView::card_height; }
    // Brings the card's text and controls up to date with the model.
    virtual void update(const ChainModel::View& view) = 0;

protected:
    [[nodiscard]] juce::Rectangle<int> first_row() const
    {
        return getLocalBounds().reduced(6, 3).removeFromTop(row_height);
    }
    [[nodiscard]] juce::Rectangle<int> second_row() const
    {
        return getLocalBounds().reduced(6, 3).removeFromBottom(row_height);
    }
    [[nodiscard]] virtual juce::Rectangle<int> caption_area() const { return first_row(); }

    // The button of a plugin's further outputs (PLG-61, PLG-62), at the end of the first
    // row, for a plugin that has any. The caption goes beside it.
    void add_outputs_button(juce::TextButton& button)
    {
        add_button(button, "Says how many of the plugin's further outputs are not heard, and "
                           "adds tracks for them");
        button.setVisible(false);
    }
    void show_outputs_button(juce::TextButton& button, const ChainModel::OutputsView& outputs)
    {
        if (button.isVisible() != (outputs.count > 0)) {
            button.setVisible(outputs.count > 0);
            repaint();
        }
    }
    // The button of the device's presets (DEV-3), in the first row, `before` its end.
    void add_presets_button(juce::TextButton& button)
    {
        add_button(button, "Loads a preset, and saves the settings as one or as the default");
        button.onClick = [this, &button] {
            show_presets(button, owner_, owner_.presets_, owner_.presets_.of(device()),
                         [owner = &owner_](const std::string& message) { owner->done(message); });
        };
    }
    void place_presets_button(juce::TextButton& button, int before) const
    {
        button.setBounds(first_row().withTrimmedRight(before).removeFromRight(presets_width));
    }
    void place_outputs_button(juce::TextButton& button) const
    {
        button.setBounds(first_row().removeFromRight(outputs_width));
    }
    [[nodiscard]] juce::Rectangle<int> beside(const juce::TextButton& button) const
    {
        return first_row().withTrimmedRight(button.isVisible() ? outputs_width + gap : 0);
    }

    void set_caption(const juce::String& caption, bool warning)
    {
        if (caption != caption_ || warning != warning_) {
            caption_ = caption;
            warning_ = warning;
            repaint();
        }
    }

    // `title` is what a screen reader calls a button whose text is its value.
    void add_button(juce::TextButton& button, const juce::String& tooltip,
                    const juce::String& title = {})
    {
        if (title.isNotEmpty()) {
            button.setTitle(title);
        }
        button.setTooltip(tooltip);
        keep_focus_away(button);
        addAndMakeVisible(button);
    }

    // Adds the button of a CV output, which `what` says the use of; `chosen` sends
    // the device there, or to none.
    void add_output_button(CvOutputButton& button, const juce::String& what,
                           std::function<std::string(const std::optional<std::string>&)> chosen)
    {
        add_button(button, "The CV output " + what + "; mark outputs as CV in the audio settings");
        button.onClick = [this, &button, chosen = std::move(chosen)] {
            show_names(button, button.names(), button.current(), "None: send nothing", chosen);
        };
    }

    // What the card can do through the view that holds it.
    [[nodiscard]] ChainModel& model() const { return owner_.model_; }
    [[nodiscard]] ModulationModel& modulation() const { return owner_.modulation_; }
    void done(std::string message) { owner_.done(std::move(message)); }
    void show_instruments(juce::Component& under) { owner_.show_instruments(under); }
    void show_parameters(engine::DeviceId device, const std::string& title)
    {
        owner_.show_parameters(device, title);
    }
    void show_outputs(juce::Component& under, engine::DeviceId device)
    {
        owner_.show_outputs(under, target_, device);
    }
    void show_editor(engine::DeviceId device) { done(owner_.editors_.open(device)); }
    void show_names(juce::Component& under, const std::vector<std::string>& names,
                    const std::optional<std::string>& current, const juce::String& none,
                    PickName chosen, const TrackItems& tracks = {})
    {
        owner_.show_names(under, names, current, none, std::move(chosen), tracks);
    }

    ChainView& owner_;
    // The track the card was made for: an edit from it is for that track, found by
    // id when it is made, whatever is selected by then.
    ChainModel::Target target_;

private:
    juce::String caption_;
    bool warning_ = false;
    bool selected_ = false;
};

namespace {

using Card = ChainView::Card;

// The MIDI channels as a menu lists them.
std::vector<std::string> channel_names()
{
    std::vector<std::string> names;
    for (int channel = 1; channel <= 16; ++channel) {
        names.push_back(std::to_string(channel));
    }
    return names;
}

// A MIDI Track's Instrument (TRK-1, PLG-4).
// The two buttons of a card for states A and B (DEV-1): one shows the state its device is
// in and goes to the other, one makes the other the same.
class StateButtons {
public:
    static constexpr int width = 30 + 44;

    void show(bool in_b, bool enabled)
    {
        change.setButtonText(in_b ? "B" : "A");
        copy.setButtonText(in_b ? "> A" : "> B");
        change.setEnabled(enabled);
        copy.setEnabled(enabled);
    }
    void place(juce::Rectangle<int> area)
    {
        change.setBounds(area.removeFromLeft(30));
        copy.setBounds(area);
    }

    juce::TextButton change{"A"};
    juce::TextButton copy{"> B"};
};

class InstrumentCard final : public Card {
public:
    InstrumentCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(pick_, "Picks the Instrument this MIDI Track plays through", "Choose");
        pick_.onClick = [this] { show_instruments(pick_); };
        add_presets_button(presets_);
        add_button(remove_, "Takes the Instrument off this MIDI Track");
        remove_.onClick = [this] {
            done(pitch_gate_ ? model().remove_pitch_gate_device(target_)
                             : model().remove_instrument(target_));
        };
        add_button(parameters_, "Lists the Instrument's parameters, to search and change them");
        parameters_.onClick = [this] {
            if (crashed_) {
                done(model().reload_plugin(target_, device_));
            } else {
                show_parameters(device_, plugin_);
            }
        };
        add_button(editor_, "Opens the Instrument's own window");
        editor_.onClick = [this] { show_editor(device_); };
        add_outputs_button(outputs_);
        outputs_.onClick = [this] { show_outputs(outputs_, device_); };
        add_button(power_, "Switches the Instrument off: it then plays nothing and is not run",
                   "Power");
        power_.onClick = [this] { done(model().set_device_enabled(target_, device_, !enabled_)); };
        add_button(states_.change, "Goes from one of the device's two states to the other",
                   "State A or B");
        states_.change.onClick = [this] { done(model().switch_state(target_, device_)); };
        add_button(states_.copy, "Makes the other state the same as this one",
                   "Copy to the other state");
        states_.copy.onClick = [this] { done(model().copy_to_other_state(target_, device_)); };
    }

    int width() const override { return instrument_width; }
    engine::DeviceId device() const override { return device_; }

    void update(const ChainModel::View& view) override
    {
        pitch_gate_ = view.pitch_gate.has_value();
        enabled_ = view.instrument_enabled;
        power_.setButtonText(enabled_ ? "On" : "Off");
        power_.setEnabled(view.instrument.has_value());
        show_outputs_button(outputs_, view.instrument_outputs);
        states_.show(view.instrument_in_b, view.instrument.has_value());
        presets_.setEnabled(view.instrument.has_value());
        if (pitch_gate_) {
            // The device makes CV, not sound: it has no parameters to list and
            // nothing to switch off.
            set_caption("Instrument: pitch and gate device (CV)", false);
            pick_.setButtonText("Replace...");
            remove_.setEnabled(true);
            device_ = view.pitch_gate->id;
            plugin_.clear();
            crashed_ = false;
            parameters_.setButtonText("Parameters...");
            parameters_.setEnabled(false);
            editor_.setEnabled(false);
            return;
        }
        if (view.instrument) {
            set_caption("Instrument: " + juce::String(view.instrument->text)
                            + (enabled_ ? "" : " (off)"),
                        needs_attention(*view.instrument));
        } else {
            set_caption("Instrument: none", false);
        }
        pick_.setButtonText(view.instrument ? "Replace..." : "Choose...");
        remove_.setEnabled(view.instrument.has_value());
        device_ = view.instrument_device;
        plugin_ = view.instrument ? view.instrument->text : std::string{};
        crashed_ = view.instrument && view.instrument->state == InstrumentStatus::State::crashed;
        if (view.instrument) {
            show_parameters_or_reload(parameters_, *view.instrument);
        } else {
            parameters_.setButtonText("Parameters...");
            parameters_.setEnabled(false);
        }
        editor_.setEnabled(view.instrument && runs(*view.instrument));
    }

    void resized() override
    {
        auto row = second_row();
        power_.setBounds(row.removeFromLeft(power_width));
        row.removeFromLeft(gap);
        pick_.setBounds(row.removeFromLeft(110));
        row.removeFromLeft(gap);
        remove_.setBounds(row.removeFromLeft(80));
        row.removeFromLeft(gap);
        parameters_.setBounds(row.removeFromLeft(parameters_width));
        row.removeFromLeft(gap);
        editor_.setBounds(row.removeFromLeft(editor_width));
        place_outputs_button(outputs_);
        // The second row is full. Beside "Outputs...", whether that is shown or not.
        states_.place(first_row()
                          .withTrimmedRight(outputs_width + gap)
                          .removeFromRight(StateButtons::width));
        place_presets_button(presets_, outputs_width + gap + StateButtons::width + gap);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withTrimmedRight(outputs_width + gap + StateButtons::width + gap
                                            + presets_width + gap);
    }

private:
    juce::TextButton outputs_{"Outputs..."};
    juce::TextButton pick_{"Choose..."};
    juce::TextButton remove_{"Remove"};
    juce::TextButton parameters_{"Parameters..."};
    juce::TextButton editor_{"Editor"};
    juce::TextButton power_{"On"};
    StateButtons states_;
    juce::TextButton presets_{"Presets"};
    engine::DeviceId device_{};
    bool enabled_ = true;
    bool pitch_gate_ = false;
    bool crashed_ = false;
    std::string plugin_;
};

// What a MIDI Track plays live, and when it is heard (TRK-10, TRK-11).
class MidiInCard final : public Card {
public:
    MidiInCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(port_, "The MIDI input port this track plays from, or another MIDI Track whose "
                          "notes it takes; name ports in the audio settings",
                   "Port");
        port_.onClick = [this] {
            show_names(port_, ports_, current_.port, "All ports",
                       [chain = &model(), target = target_](const std::optional<std::string>& port) {
                           return chain->set_midi_input_port(target, port);
                       },
                       {.tracks = model().midi_input_tracks(target_),
                        .current = current_.track,
                        .chosen = [chain = &model(), target = target_](engine::TrackId from) {
                            return chain->set_midi_input_track(target, from);
                        }});
        };
        add_button(channel_, "The MIDI channel this track plays, 1 to 16, or all of them",
                   "Channel");
        channel_.onClick = [this] {
            show_names(channel_, channel_names(),
                       current_.channel ? std::optional(std::to_string(*current_.channel))
                                        : std::nullopt,
                       "All channels",
                       [chain = &model(), target = target_](const std::optional<std::string>& channel) {
                           return chain->set_midi_input_channel(
                               target, channel ? std::optional(juce::String(*channel).getIntValue())
                                               : std::nullopt);
                       });
        };
        add_button(monitor_, "When what comes in is heard. Auto: while the track is selected. "
                             "On: always. Off: never",
                   "Monitor");
        monitor_.onClick = [this] {
            std::vector<std::string> names;
            for (const auto& [monitor, name] : monitors) {
                names.emplace_back(name);
            }
            show_names(monitor_, names, name_of(current_.monitor), {},
                       [chain = &model(), target = target_](const std::optional<std::string>& chosen) {
                           for (const auto& [monitor, name] : monitors) {
                               if (chosen == name) {
                                   return chain->set_midi_monitor(target, monitor);
                               }
                           }
                           return std::string{};
                       });
        };
    }

    int width() const override { return midi_in_width; }

    void update(const ChainModel::View& view) override
    {
        const bool missing = !view.midi_input.port_found;
        current_ = view.midi_input.source;
        ports_ = view.midi_input_ports;
        set_caption("MIDI in", missing);
        port_.setButtonText(current_.track   ? utf8(view.midi_input.track)
                            : !current_.port ? juce::String("All ports")
                            : missing        ? juce::String(*current_.port) + " (missing)"
                                             : juce::String(*current_.port));
        channel_.setEnabled(!current_.track);
        channel_.setButtonText(current_.channel ? "Ch " + juce::String(int{*current_.channel})
                                                : juce::String("All ch"));
        monitor_.setButtonText(name_of(current_.monitor));
    }

    void resized() override
    {
        auto row = second_row();
        monitor_.setBounds(row.removeFromRight(power_width));
        row.removeFromRight(gap);
        channel_.setBounds(row.removeFromRight(channel_width));
        row.removeFromRight(gap);
        port_.setBounds(row);
    }

private:
    static constexpr std::array<std::pair<engine::MidiMonitor, const char*>, 3> monitors{
        {{engine::MidiMonitor::automatic, "Auto"},
         {engine::MidiMonitor::on, "On"},
         {engine::MidiMonitor::off, "Off"}}};
    static const char* name_of(engine::MidiMonitor wanted)
    {
        for (const auto& [monitor, name] : monitors) {
            if (monitor == wanted) {
                return name;
            }
        }
        return "";
    }

    juce::TextButton port_{"All ports"};
    juce::TextButton channel_{"All ch"};
    juce::TextButton monitor_{"Auto"};
    std::vector<std::string> ports_;
    engine::MidiInputSource current_;
};

// Where a MIDI Track with no Instrument sends its notes (TRK-12).
class MidiOutCard final : public Card {
public:
    MidiOutCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(port_, "The MIDI output port this track's notes are sent to, or another MIDI Track "
                          "whose Instrument they play", "Port");
        port_.onClick = [this] {
            show_names(port_, ports_, port_name(), "None: send nowhere",
                       [chain = &model(), target = target_](const std::optional<std::string>& port) {
                           return chain->set_midi_port(target, port);
                       },
                       {.tracks = model().midi_output_tracks(target_),
                        .current = current_ ? current_->track : std::nullopt,
                        .chosen = [chain = &model(), target = target_](engine::TrackId to) {
                            return chain->set_midi_output_track(target, to);
                        }});
        };
        add_button(channel_, "The MIDI channel, 1 to 16", "Channel");
        channel_.onClick = [this] {
            show_names(channel_, channel_names(), std::to_string(channel()), {},
                       [chain = &model(), target = target_](const std::optional<std::string>& channel) {
                           return channel ? chain->set_midi_channel(
                                                target, juce::String(*channel).getIntValue())
                                          : std::string{};
                       });
        };
    }

    int width() const override { return midi_out_width; }

    void update(const ChainModel::View& view) override
    {
        const auto& output = view.midi_output;
        ports_ = view.midi_output_ports;
        current_ = output.target;
        const bool missing = output.target && !output.port_found;
        set_caption(output.in_use ? "MIDI out" : "MIDI out: the Instrument plays",
                    missing);
        port_.setButtonText(!current_         ? juce::String("No port")
                            : current_->track ? utf8(output.track)
                            : missing         ? juce::String(current_->port) + " (missing)"
                                              : juce::String(current_->port));
        channel_.setButtonText("Ch " + juce::String(channel()));
        port_.setEnabled(output.in_use);
        channel_.setEnabled(output.in_use && output.target.has_value());
    }

    void resized() override
    {
        auto row = second_row();
        channel_.setBounds(row.removeFromRight(channel_width));
        row.removeFromRight(gap);
        port_.setBounds(row);
    }

private:
    [[nodiscard]] std::optional<std::string> port_name() const
    {
        return current_ && !current_->track ? std::optional(current_->port) : std::nullopt;
    }
    [[nodiscard]] int channel() const
    {
        return current_ ? current_->channel : engine::MidiOutputTarget::min_channel;
    }

    juce::TextButton port_{"No port"};
    juce::TextButton channel_{"Ch 1"};
    std::vector<std::string> ports_;
    std::optional<engine::MidiOutputTarget> current_;
};

// How many voices the pitch and gate device has (CV-10), and which of them plays
// a new note (CV-15).
class PitchGateVoicesCard final : public Card {
public:
    PitchGateVoicesCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(count_, "How many notes the device plays at once, each on outputs of its own; "
                           "one voice plays the last note held",
                   "Voices");
        count_.onClick = [this] {
            std::vector<std::string> counts;
            for (std::size_t count = 1; count <= engine::PitchGateDevice::max_voices; ++count) {
                counts.push_back(std::to_string(count));
            }
            show_names(count_, counts, std::to_string(current_count_), {},
                       [chain = &model(), target = target_](const std::optional<std::string>& count) {
                           return count ? chain->set_pitch_gate_voices(
                                              target, static_cast<std::size_t>(
                                                          juce::String(*count).getIntValue()))
                                        : std::string{};
                       });
        };
        add_button(allocation_, "Which free voice plays a new note. Rotate: the next in turn. "
                                "Reuse: the one that last played the same pitch. Lowest: the "
                                "lowest numbered",
                   "Voice allocation");
        allocation_.onClick = [this] {
            std::vector<std::string> names;
            for (const auto& [allocation, name] : allocations) {
                names.emplace_back(name);
            }
            show_names(allocation_, names, name_of(current_allocation_), {},
                       [chain = &model(), target = target_](const std::optional<std::string>& chosen) {
                           for (const auto& [allocation, name] : allocations) {
                               if (chosen == name) {
                                   return chain->set_voice_allocation(target, allocation);
                               }
                           }
                           return std::string{};
                       });
        };
    }

    int width() const override { return pitch_gate_voices_width; }

    void update(const ChainModel::View& view) override
    {
        if (!view.pitch_gate) {
            return;
        }
        current_count_ = view.pitch_gate->voices.size();
        current_allocation_ = view.pitch_gate->allocation;
        set_caption("Pitch and gate", false);
        count_.setButtonText(current_count_ == 1 ? juce::String("1 voice")
                                                 : juce::String(current_count_) + " voices");
        allocation_.setButtonText(name_of(current_allocation_));
        // One voice plays every note.
        allocation_.setEnabled(current_count_ > 1);
    }

    void resized() override
    {
        auto row = second_row();
        count_.setBounds(row.removeFromLeft((row.getWidth() - gap) / 2));
        row.removeFromLeft(gap);
        allocation_.setBounds(row);
    }

private:
    static constexpr std::array<std::pair<engine::VoiceAllocation, const char*>, 3> allocations{
        {{engine::VoiceAllocation::rotate, "Rotate"},
         {engine::VoiceAllocation::reuse, "Reuse"},
         {engine::VoiceAllocation::lowest, "Lowest"}}};
    static const char* name_of(engine::VoiceAllocation wanted)
    {
        for (const auto& [allocation, name] : allocations) {
            if (allocation == wanted) {
                return name;
            }
        }
        return "";
    }

    juce::TextButton count_{"1 voice"};
    juce::TextButton allocation_{"Rotate"};
    std::size_t current_count_ = 1;
    engine::VoiceAllocation current_allocation_ = engine::VoiceAllocation::rotate;
};

// Where one voice of the pitch and gate device sends its pitch, gate and
// velocity (CV-10): a CV output each, or nowhere; and what modulation adds to the
// pitch (CV-17).
class PitchGateOutputsCard final : public Card {
public:
    PitchGateOutputsCard(ChainView& owner, const ChainModel::Target& target, std::size_t voice)
        : Card(owner, target), voice_(voice)
    {
        set_up(pitch_, &engine::PitchGateVoiceOutputs::pitch,
               "the pitch (1 V per octave) is sent to");
        set_up(gate_, &engine::PitchGateVoiceOutputs::gate,
               "the gate is sent to: high while a note is held");
        set_up(velocity_, &engine::PitchGateVoiceOutputs::velocity,
               "the velocity is sent to; none sends no velocity");
        added_.setJustificationType(juce::Justification::centredRight);
        added_.setColour(juce::Label::textColourId, parts::to_juce(look::ink));
        added_.setTitle("Added to the pitch");
        added_.setTooltip("What modulation adds to the pitch, in semitones");
        addChildComponent(added_);
        // Over the pitch's button while a Source is picked to map (MOD-10).
        add_button(map_, "Modulates this voice's pitch with the Source picked");
        map_.setColour(juce::TextButton::buttonColourId, parts::to_juce(look::source_colour(look::Source::note)));
        map_.setTitle("Map pitch");
        map_.onClick = [this] { done(modulation().click_voice_pitch(device_, voice_)); };
        map_.setVisible(false);
    }

    int width() const override { return pitch_gate_outputs_width; }

    void update(const ChainModel::View& view) override
    {
        if (!view.pitch_gate || voice_ >= view.pitch_gate->voices.size()) {
            return;
        }
        device_ = view.pitch_gate->id;
        const ChainModel::PitchGateVoiceView& voice = view.pitch_gate->voices[voice_];
        pitch_.update(voice.pitch, view.cv_outputs);
        gate_.update(voice.gate, view.cv_outputs);
        velocity_.update(voice.velocity, view.cv_outputs);
        set_caption("Voice " + juce::String(voice_ + 1) + ": CV outputs",
                    !voice.pitch.found || !voice.gate.found || !voice.velocity.found);
        // MOD-6: the value moving; there is no control to mark.
        const ControlModulation& pitch = voice.pitch_modulation;
        added_.setVisible(pitch.any());
        if (pitch.any()) {
            added_.setText(pitch.now ? "Pitch " + juce::String(*pitch.now >= 0.0 ? "+" : "")
                                           + juce::String(*pitch.now, 2) + " st"
                                     : juce::String("Pitch ~"),
                           juce::dontSendNotification);
        }
        map_.setVisible(modulation().mapping());
        // VOX-5: said before it is mapped.
        const std::string voices =
            modulation().mapped_voices(engine::VoicePitchDestination{device_, voice_});
        map_.setButtonText("Map pitch" + juce::String(voices.empty() ? "" : ": " + voices));
    }

    void resized() override
    {
        added_.setBounds(first_row().removeFromRight(added_width));
        auto row = second_row();
        const int each = (row.getWidth() - 2 * gap) / 3;
        map_.setBounds(row.withWidth(each));
        pitch_.setBounds(row.removeFromLeft(each));
        row.removeFromLeft(gap);
        gate_.setBounds(row.removeFromLeft(each));
        row.removeFromLeft(gap);
        velocity_.setBounds(row);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withTrimmedRight(added_width);
    }

private:
    static constexpr int added_width = 120;

    void set_up(CvOutputButton& button, ChainModel::PitchGateOutput which,
                const juce::String& what)
    {
        add_output_button(button, what,
                          [chain = &model(), target = target_, voice = voice_,
                           which](const std::optional<std::string>& output) {
                              return chain->set_pitch_gate_output(target, voice, which, output);
                          });
    }

    std::size_t voice_;
    CvOutputButton pitch_{"Pitch"};
    CvOutputButton gate_{"Gate"};
    CvOutputButton velocity_{"Velocity"};
    engine::DeviceId device_{};
    juce::Label added_;
    juce::TextButton map_{"Map pitch"};
};

// A card of labelled sliders for settings of the pitch and gate device, two
// to a row (CV-11..CV-14, UI-21).
class PitchGateSettingsCard final : public Card {
public:
    struct Entry {
        PitchGateSetting setting;
        const char* label;
        const char* tip;
    };

    PitchGateSettingsCard(ChainView& owner, const ChainModel::Target& target,
                          const std::vector<Entry>& entries)
        : Card(owner, target)
    {
        for (const Entry& entry : entries) {
            auto control = std::make_unique<Control>(entry);
            Control& added = *control;
            added.label.setText(entry.label, juce::dontSendNotification);
            added.label.setTooltip(entry.tip);
            added.label.setInterceptsMouseClicks(false, false);
            addAndMakeVisible(added.label);
            added.slider.setTitle(entry.label);
            added.slider.setSliderStyle(juce::Slider::LinearHorizontal);
            added.slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 70, row_height);
            keep_focus_away(added.slider);
            added.slider.setTooltip(juce::String(entry.tip) + "; double-click for the default");
            const ControlSpec spec = ChainModel::pitch_gate_control(entry.setting);
            if (spec.decimals == 0) {
                added.slider.setRange(spec.min, spec.max, 1.0);
            }
            added.slider.onValueChange = [this, &added] {
                const std::string message = model().set_pitch_gate_setting(
                    target_, added.setting, added.slider.getValue(), added.slider.gesture());
                if (message != said_) {
                    said_ = message;
                    done(message);
                }
            };
            addAndMakeVisible(added.slider);
            controls_.push_back(std::move(control));
        }
    }

    int width() const override { return 2 * setting_width + gap + 2 * 6; }

    void update(const ChainModel::View& view) override
    {
        if (!view.pitch_gate) {
            return;
        }
        for (auto& control : controls_) {
            const double value = view.pitch_gate->value(control->setting);
            control->slider.follow(value);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(6, 3);
        auto top = area.removeFromTop(row_height);
        auto bottom = area.removeFromBottom(row_height);
        for (std::size_t n = 0; n < controls_.size(); ++n) {
            auto& row = n < 2 ? top : bottom;
            auto cell = (n % 2 == 0) ? row.removeFromLeft(setting_width) : row.removeFromRight(setting_width);
            controls_[n]->label.setBounds(cell.removeFromLeft(setting_label_width));
            controls_[n]->slider.setBounds(cell);
        }
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override { return {}; }

private:
    struct Control {
        explicit Control(const Entry& entry)
            : setting(entry.setting), slider(ChainModel::pitch_gate_control(entry.setting))
        {
        }
        PitchGateSetting setting;
        juce::Label label;
        ValueSlider slider;
    };

    std::vector<std::unique_ptr<Control>> controls_;
    std::string said_;
};

// An audio effect (PLG-4).
class EffectCard final : public Card {
public:
    EffectCard(ChainView& owner, const ChainModel::Target& target,
               const ChainModel::EffectView& effect)
        : Card(owner, target), device_(effect.id), built_in_(effect.built_in)
    {
        add_presets_button(presets_);
        add_button(remove_, "Takes this effect out of the chain");
        remove_.onClick = [this] { done(model().remove_effect(target_, device_)); };
        add_button(parameters_, "Lists the effect's parameters, to search and change them");
        parameters_.onClick = [this] {
            if (crashed_) {
                done(model().reload_plugin(target_, device_));
            } else {
                show_parameters(device_, plugin_);
            }
        };
        add_button(editor_, "Opens the effect's own window");
        editor_.onClick = [this] { show_editor(device_); };
        add_outputs_button(outputs_);
        outputs_.onClick = [this] { show_outputs(outputs_, device_); };
        add_button(power_,
                   "Switches the effect off: it then passes the audio through and is not run",
                   "Power");
        power_.onClick = [this] { done(model().set_device_enabled(target_, device_, !enabled_)); };
        add_button(states_.change, "Goes from one of the device's two states to the other",
                   "State A or B");
        states_.change.onClick = [this] { done(model().switch_state(target_, device_)); };
        add_button(states_.copy, "Makes the other state the same as this one",
                   "Copy to the other state");
        states_.copy.onClick = [this] { done(model().copy_to_other_state(target_, device_)); };
        add_button(earlier_, "Moves the effect earlier in the chain", "Move earlier");
        earlier_.onClick = [this] { done(model().move_effect(target_, device_, position_ - 1)); };
        add_button(later_, "Moves the effect later in the chain", "Move later");
        later_.onClick = [this] { done(model().move_effect(target_, device_, position_ + 1)); };
        // An effect of Evenflow's own has its settings on the card beside this one.
        parameters_.setVisible(!built_in_);
        editor_.setVisible(!built_in_);
    }

    engine::DeviceId device() const override { return device_; }
    int width() const override
    {
        return (built_in_ ? built_in_effect_width : effect_width) + StateButtons::width + gap;
    }

    void update(const ChainModel::View& view) override
    {
        const auto found = std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        if (found != view.effects.end()) {
            enabled_ = found->enabled;
            position_ = static_cast<std::size_t>(found - view.effects.begin());
            power_.setButtonText(enabled_ ? "On" : "Off");
            set_caption("Effect: " + juce::String(found->status.text) + (enabled_ ? "" : " (off)"),
                        needs_attention(found->status));
            plugin_ = found->status.text;
            crashed_ = found->status.state == InstrumentStatus::State::crashed;
            show_parameters_or_reload(parameters_, found->status);
            show_outputs_button(outputs_, found->outputs);
            states_.show(found->in_b, true);
            editor_.setEnabled(runs(found->status));
            earlier_.setEnabled(position_ > 0);
            later_.setEnabled(position_ + 1 < view.effects.size());
        }
    }

    void resized() override
    {
        auto row = second_row();
        power_.setBounds(row.removeFromLeft(power_width));
        row.removeFromLeft(gap);
        states_.place(row.removeFromLeft(StateButtons::width));
        row.removeFromLeft(gap);
        earlier_.setBounds(row.removeFromLeft(move_width));
        later_.setBounds(row.removeFromLeft(move_width));
        remove_.setBounds(row.removeFromRight(80));
        row.removeFromRight(gap);
        editor_.setBounds(row.removeFromRight(editor_width));
        row.removeFromRight(gap);
        parameters_.setBounds(row.removeFromRight(parameters_width));
        place_outputs_button(outputs_);
        place_presets_button(presets_, built_in_ ? 0 : outputs_width + gap);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withTrimmedRight(presets_width + gap
                                            + (built_in_ ? 0 : outputs_width + gap));
    }

private:
    juce::TextButton outputs_{"Outputs..."};
    engine::DeviceId device_;
    bool built_in_;
    juce::TextButton remove_{"Remove"};
    juce::TextButton parameters_{"Parameters..."};
    juce::TextButton editor_{"Editor"};
    juce::TextButton power_{"On"};
    StateButtons states_;
    juce::TextButton presets_{"Presets"};
    juce::TextButton earlier_{"<"};
    juce::TextButton later_{">"};
    bool enabled_ = true;
    std::size_t position_ = 0;
    bool crashed_ = false;
    std::string plugin_;
};

// The compressor's graph (CMP-7): its gain curve and threshold, the current
// input, a meter of the current reduction, and the last seconds of reduction.
class CompressorGraphCard final : public Card {
public:
    CompressorGraphCard(ChainView& owner, const ChainModel::Target& target,
                        engine::DeviceId device)
        : Card(owner, target), device_(device)
    {
    }

    int width() const override { return 320; }

    void update(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        if (found == view.effects.end()) {
            return;
        }
        const auto setting = [&](std::size_t index) {
            return index < found->settings.size() ? found->settings[index].value : 0.0;
        };
        threshold_ = setting(engine::CompressorSetting::threshold);
        ratio_ = setting(engine::CompressorSetting::ratio);
        limit_ = setting(engine::CompressorSetting::limit) >= 0.5;
        knee_ = setting(engine::CompressorSetting::knee);
        if (found->compressor) {
            readings_ = *found->compressor;
        }
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        Card::paint(g);
        auto area = getLocalBounds().reduced(4);
        auto plot = area.removeFromLeft(170);
        area.removeFromLeft(6);
        auto meter = area.removeFromLeft(16);
        area.removeFromLeft(6);
        auto history = area;
        g.setColour(parts::to_juce(look::well));
        g.fillRect(plot);
        g.fillRect(meter);
        g.fillRect(history);

        // The static curve over -60..0 dB in and out.
        const double effective_ratio =
            limit_ ? std::numeric_limits<double>::infinity() : ratio_;
        const auto x_of = [&plot](double db) {
            return static_cast<float>(plot.getX()
                                      + std::clamp((db + 60.0) / 60.0, 0.0, 1.0)
                                            * plot.getWidth());
        };
        const auto y_of = [&plot](double db) {
            return static_cast<float>(plot.getY()
                                      + (1.0 - std::clamp((db + 60.0) / 60.0, 0.0, 1.0))
                                            * plot.getHeight());
        };
        g.setColour(parts::to_juce(look::line));
        for (const double db : {-40.0, -20.0}) {
            g.drawVerticalLine(static_cast<int>(x_of(db)), static_cast<float>(plot.getY()),
                               static_cast<float>(plot.getBottom()));
            g.drawHorizontalLine(static_cast<int>(y_of(db)), static_cast<float>(plot.getX()),
                                 static_cast<float>(plot.getRight()));
        }
        juce::Path curve;
        for (int step = 0; step <= 60; ++step) {
            const double input = -60.0 + static_cast<double>(step);
            const double output =
                input + engine::compressor_gain_reduction_db(input, threshold_,
                                                             effective_ratio, knee_);
            const float x = x_of(input);
            const float y = y_of(output);
            if (step == 0) {
                curve.startNewSubPath(x, y);
            } else {
                curve.lineTo(x, y);
            }
        }
        g.setColour(parts::to_juce(look::muted));
        g.strokePath(curve, juce::PathStrokeType(1.5f));
        g.setColour(parts::to_juce(look::ink));
        g.drawVerticalLine(static_cast<int>(x_of(threshold_)), static_cast<float>(plot.getY()),
                           static_cast<float>(plot.getBottom()));

        // The current input level, on the curve.
        if (std::isfinite(readings_.input_db)) {
            const double input = std::clamp(readings_.input_db, -60.0, 0.0);
            const double output =
                input + engine::compressor_gain_reduction_db(input, threshold_,
                                                             effective_ratio, knee_);
            g.setColour(parts::to_juce(look::warning));
            g.fillEllipse(x_of(input) - 3.0f, y_of(output) - 3.0f, 6.0f, 6.0f);
            g.drawVerticalLine(static_cast<int>(x_of(input)), static_cast<float>(plot.getY()),
                               static_cast<float>(plot.getBottom()));
        }

        // How much the sound is turned down now.
        const double shown_reduction = std::max(0.0, readings_.reduction_db);
        const double meter_part = std::clamp(shown_reduction / 24.0, 0.0, 1.0);
        if (meter_part > 0.0) {
            const int height =
                static_cast<int>(std::lround(meter_part * meter.getHeight()));
            g.setColour(parts::to_juce(look::warning));
            g.fillRect(meter.getX(), meter.getBottom() - height, meter.getWidth(), height);
        }
        g.setColour(parts::to_juce(look::line));
        g.drawRect(meter);

        // The last seconds of reduction, oldest on the left.
        if (!readings_.history.empty()) {
            juce::Path trace;
            const int count = static_cast<int>(readings_.history.size());
            for (int n = 0; n < count; ++n) {
                const double db = std::max(0.0, readings_.history[static_cast<std::size_t>(n)]);
                const float x = static_cast<float>(history.getX())
                                + static_cast<float>(history.getWidth())
                                      * static_cast<float>(n)
                                      / static_cast<float>(std::max(1, count - 1));
                const float y = static_cast<float>(history.getY())
                                + (1.0f - static_cast<float>(std::clamp(db / 24.0, 0.0, 1.0)))
                                      * static_cast<float>(history.getHeight());
                if (n == 0) {
                    trace.startNewSubPath(x, y);
                } else {
                    trace.lineTo(x, y);
                }
            }
            g.setColour(parts::to_juce(look::warning));
            g.strokePath(trace, juce::PathStrokeType(1.2f));
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        auto area = getLocalBounds().reduced(4);
        auto plot = area.removeFromLeft(170);
        area.removeFromLeft(6);
        auto meter = area.removeFromLeft(16);
        area.removeFromLeft(6);
        auto history = area;
        const juce::String input =
            std::isfinite(readings_.input_db)
                ? juce::String(readings_.input_db, 1) + " dB"
                : juce::String("-inf dB");
        const double shown = readings_.reduction_db < 0.05 ? 0.0 : readings_.reduction_db;
        const juce::String reduction =
            shown <= 0.0 ? juce::String("0.0 dB") : juce::String(-shown, 1) + " dB";
        return {{.role = "text",
                 .name = "Input",
                 .value = input,
                 .bounds = plot},
                {.role = "meter",
                 .name = "Reduction",
                 .value = reduction,
                 .bounds = meter},
                {.role = "text",
                 .name = "History",
                 .value = juce::String(static_cast<int>(readings_.history.size())) + " readings",
                 .bounds = history}};
    }

private:
    engine::DeviceId device_;
    double threshold_ = -20.0;
    double ratio_ = 4.0;
    bool limit_ = false;
    double knee_ = 6.0;
    ChainModel::CompressorReadingsView readings_;
};

// The parametric EQ's picture (PEQ-7): each band's curve and their sum over the
// spectrum of what goes in or comes out. A band's handle is dragged: frequency
// across, gain up; the wheel over it, or a drag with Ctrl held, sets its Q. Listen
// plays just what the chosen band works on while it is held (PEQ-8).
class ParametricEqGraphCard final : public Card {
public:
    ParametricEqGraphCard(ChainView& owner, const ChainModel::Target& target,
                          engine::DeviceId device)
        : Card(owner, target), device_(device)
    {
        add_button(listen_, "Plays just what the chosen band works on, while held", "Listen");
        listen_.onStateChange = [this] { follow_listen(); };
        add_button(spectrum_, "Shows the spectrum of the sound before or after the EQ",
                   "Spectrum");
        spectrum_.onClick = [this] {
            done(model().show_spectrum_of(target_, device_,
                                          picture_.spectrum_of == engine::EffectSignal::output
                                              ? engine::EffectSignal::input
                                              : engine::EffectSignal::output));
        };
    }

    ~ParametricEqGraphCard() override
    {
        if (listening_) {
            (void)model().listen_to_band(target_, device_, std::nullopt);
        }
    }

    ParametricEqGraphCard(const ParametricEqGraphCard&) = delete;
    ParametricEqGraphCard& operator=(const ParametricEqGraphCard&) = delete;

    int width() const override { return 440; }
    int height() const override { return 3 * row_height + 10; }

    void update(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        if (found == view.effects.end() || !found->parametric_eq) {
            return;
        }
        settings_ = found->settings;
        picture_ = *found->parametric_eq;
        spectrum_.setButtonText(picture_.spectrum_of == engine::EffectSignal::output ? "After"
                                                                                    : "Before");
        listen_.setButtonText("Listen " + juce::String(selected_ + 1));
        repaint();
    }

    void resized() override
    {
        auto buttons = buttons_area();
        listen_.setBounds(buttons.removeFromTop(row_height));
        spectrum_.setBounds(buttons.removeFromBottom(row_height));
    }

    void paint(juce::Graphics& g) override
    {
        Card::paint(g);
        const auto plot = plot_area();
        g.setColour(parts::to_juce(look::well));
        g.fillRect(plot);

        // Grid: decades across, 6 dB steps up.
        g.setColour(parts::to_juce(look::line));
        for (const double hz : {100.0, 1000.0, 10000.0}) {
            g.drawVerticalLine(static_cast<int>(x_of(hz)), static_cast<float>(plot.getY()),
                               static_cast<float>(plot.getBottom()));
        }
        for (const double db : {-12.0, -6.0, 6.0, 12.0}) {
            g.drawHorizontalLine(static_cast<int>(y_of(db)), static_cast<float>(plot.getX()),
                                 static_cast<float>(plot.getRight()));
        }
        g.setColour(parts::to_juce(look::line));
        g.drawHorizontalLine(static_cast<int>(y_of(0.0)), static_cast<float>(plot.getX()),
                             static_cast<float>(plot.getRight()));

        // The spectrum, filled from the bottom.
        if (picture_.spectrum.size() == picture_.frequencies.size()
            && !picture_.frequencies.empty()) {
            juce::Path area;
            area.startNewSubPath(static_cast<float>(plot.getX()),
                                 static_cast<float>(plot.getBottom()));
            for (std::size_t n = 0; n < picture_.frequencies.size(); ++n) {
                area.lineTo(x_of(picture_.frequencies[n]), spectrum_y_of(picture_.spectrum[n]));
            }
            area.lineTo(static_cast<float>(plot.getRight()), static_cast<float>(plot.getBottom()));
            area.closeSubPath();
            g.setColour(parts::to_juce(look::muted).withAlpha(0.35f));
            g.fillPath(area);
        }

        // Each band that is on, then their sum.
        for (std::size_t band = 0; band < picture_.bands.size(); ++band) {
            if (!band_on(band)) {
                continue;
            }
            g.setColour(colour_of(band).withAlpha(band == selected_ ? 0.9f : 0.5f));
            g.strokePath(curve(picture_.bands[band]), juce::PathStrokeType(1.0f));
        }
        g.setColour(parts::to_juce(look::ink));
        g.strokePath(curve(picture_.sum), juce::PathStrokeType(1.6f));

        // The handles, numbered; a band that is off is hollow.
        g.setFont(parts::font(look::smallest_text));
        for (std::size_t band = 0; band < engine::ParametricEqSetting::band_count; ++band) {
            const auto box = handle_bounds(band).toFloat();
            const juce::Colour colour = colour_of(band);
            if (band_on(band)) {
                g.setColour(colour);
                g.fillEllipse(box);
                g.setColour(parts::to_juce(look::ink_on_light));
            } else {
                g.setColour(colour);
                g.drawEllipse(box.reduced(0.5f), 1.0f);
            }
            g.drawText(juce::String(band + 1), box, juce::Justification::centred, false);
            if (band == selected_) {
                g.setColour(parts::to_juce(look::ink));
                g.drawEllipse(box.expanded(2.0f), 1.0f);
            }
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        for (std::size_t band = 0; band < engine::ParametricEqSetting::band_count; ++band) {
            parts.push_back({.role = "marker",
                             .name = "Band " + juce::String(band + 1),
                             .value = band_text(band),
                             .bounds = handle_bounds(band),
                             .colour = colour_of(band),
                             .selected = band == selected_,
                             .on = listening_ && band == listened_});
        }
        parts.push_back({.role = "text",
                         .name = "Spectrum level",
                         .value = loudest_text(),
                         .bounds = plot_area()});
        return parts;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragged_ = nearest_band(event.getPosition(), 10);
        wheel_gesture_ = {};
        if (!dragged_) {
            return;
        }
        selected_ = *dragged_;
        gesture_ = Gesture::start();
        pressed_q_ = setting(*dragged_, engine::ParametricEqSetting::q);
        const juce::Point<float> place{
            x_of(setting(*dragged_, engine::ParametricEqSetting::frequency)),
            y_of(setting(*dragged_, engine::ParametricEqSetting::gain))};
        drag_.start(event, place);
        pressed_y_ = place.y;
        listen_.setButtonText("Listen " + juce::String(selected_ + 1));
        repaint();
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!dragged_) {
            return;
        }
        using Setting = engine::ParametricEqSetting;
        const std::size_t band = *dragged_;
        const juce::Point<float> place = drag_.move(event);
        double frequency = hz_of(place.x);
        double gain = db_of(place.y);
        double q = setting(band, Setting::q);
        if (event.mods.isCommandDown()) {
            // Ctrl held: up narrows the band, down widens it; where it is stays.
            frequency = setting(band, Setting::frequency);
            gain = setting(band, Setting::gain);
            q = pressed_q_ * std::pow(2.0, static_cast<double>(pressed_y_ - place.y) / 24.0);
        }
        done(model().set_band(target_, device_, band, frequency, gain, q, gesture_));
    }

    void mouseUp(const juce::MouseEvent&) override { dragged_.reset(); }

    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override
    {
        const auto band = nearest_band(event.getPosition(), 14);
        if (!band || event.mods.isShiftDown() || wheel.deltaY == 0.0f) {
            Component::mouseWheelMove(event, wheel);
            return;
        }
        using Setting = engine::ParametricEqSetting;
        if (*band != selected_ || !wheel_gesture_) {
            wheel_gesture_ = Gesture::start();
        }
        selected_ = *band;
        const double q = setting(*band, Setting::q)
                         * std::pow(2.0, static_cast<double>(wheel.deltaY) * 2.5);
        done(model().set_band(target_, device_, *band, setting(*band, Setting::frequency),
                              setting(*band, Setting::gain), q, wheel_gesture_));
    }

    void mouseExit(const juce::MouseEvent&) override { wheel_gesture_ = {}; }

private:
    static constexpr double top_db = 18.0;
    static constexpr double spectrum_bottom_db = -90.0;
    static constexpr int buttons_width = 72;

    [[nodiscard]] juce::Rectangle<int> buttons_area() const
    {
        return getLocalBounds().reduced(4).removeFromLeft(buttons_width);
    }
    [[nodiscard]] juce::Rectangle<int> plot_area() const
    {
        return getLocalBounds().reduced(4).withTrimmedLeft(buttons_width + 4);
    }

    [[nodiscard]] float x_of(double hz) const
    {
        const auto plot = plot_area();
        const double part = std::clamp(std::log(hz / 20.0) / std::log(1000.0), 0.0, 1.0);
        return static_cast<float>(plot.getX() + part * plot.getWidth());
    }
    [[nodiscard]] double hz_of(float x) const
    {
        const auto plot = plot_area();
        const double part =
            std::clamp(static_cast<double>(x - static_cast<float>(plot.getX()))
                           / std::max(1, plot.getWidth()),
                       0.0, 1.0);
        return 20.0 * std::pow(1000.0, part);
    }
    [[nodiscard]] float y_of(double db) const
    {
        const auto plot = plot_area();
        const double part = std::clamp((db + top_db) / (2.0 * top_db), 0.0, 1.0);
        return static_cast<float>(plot.getY() + (1.0 - part) * plot.getHeight());
    }
    [[nodiscard]] double db_of(float y) const
    {
        const auto plot = plot_area();
        const double part =
            1.0 - static_cast<double>(y - static_cast<float>(plot.getY()))
                      / std::max(1, plot.getHeight());
        return std::clamp(part, 0.0, 1.0) * 2.0 * top_db - top_db;
    }
    [[nodiscard]] float spectrum_y_of(double db) const
    {
        const auto plot = plot_area();
        const double part = std::clamp((db - spectrum_bottom_db) / -spectrum_bottom_db, 0.0, 1.0);
        return static_cast<float>(plot.getY() + (1.0 - part) * plot.getHeight());
    }

    [[nodiscard]] juce::Path curve(const std::vector<double>& levels) const
    {
        juce::Path path;
        for (std::size_t n = 0; n < levels.size() && n < picture_.frequencies.size(); ++n) {
            const float x = x_of(picture_.frequencies[n]);
            const float y = y_of(levels[n]);
            if (n == 0) {
                path.startNewSubPath(x, y);
            } else {
                path.lineTo(x, y);
            }
        }
        return path;
    }

    [[nodiscard]] double setting(std::size_t band, engine::ParametricEqSetting::Field field) const
    {
        const std::size_t index = engine::ParametricEqSetting::band(band, field);
        return index < settings_.size() ? settings_[index].value : 0.0;
    }
    [[nodiscard]] bool band_on(std::size_t band) const
    {
        return setting(band, engine::ParametricEqSetting::on) >= 0.5;
    }
    [[nodiscard]] bool has_gain(std::size_t band) const
    {
        const auto type =
            static_cast<std::size_t>(std::lround(setting(band, engine::ParametricEqSetting::type)));
        return type == engine::ParametricEqTypes::bell
               || type == engine::ParametricEqTypes::low_shelf
               || type == engine::ParametricEqTypes::high_shelf;
    }

    // A handle sits at the band's frequency and gain; one without gain on 0 dB.
    [[nodiscard]] juce::Rectangle<int> handle_bounds(std::size_t band) const
    {
        using Setting = engine::ParametricEqSetting;
        const float x = x_of(setting(band, Setting::frequency));
        const float y = y_of(has_gain(band) ? setting(band, Setting::gain) : 0.0);
        constexpr int size = 12;
        return {static_cast<int>(std::lround(x)) - size / 2,
                static_cast<int>(std::lround(y)) - size / 2, size, size};
    }

    [[nodiscard]] std::optional<std::size_t> nearest_band(juce::Point<int> at, int reach) const
    {
        std::optional<std::size_t> nearest;
        int best = reach * reach;
        // The last drawn is on top, so it is found first.
        for (std::size_t band = engine::ParametricEqSetting::band_count; band-- > 0;) {
            const juce::Point<int> centre = handle_bounds(band).getCentre();
            const int distance = centre.getDistanceSquaredFrom(at);
            if (distance <= best && (!nearest || distance < best)) {
                best = distance;
                nearest = band;
            }
        }
        return nearest;
    }

    [[nodiscard]] juce::String shown(std::size_t band, engine::ParametricEqSetting::Field field) const
    {
        const std::size_t index = engine::ParametricEqSetting::band(band, field);
        if (index >= settings_.size()) {
            return {};
        }
        return juce::String(
            ControlModel(settings_[index].control).display(settings_[index].value));
    }

    [[nodiscard]] juce::String band_text(std::size_t band) const
    {
        using Setting = engine::ParametricEqSetting;
        juce::String text = shown(band, Setting::frequency);
        if (has_gain(band)) {
            text << ", " << shown(band, Setting::gain);
        }
        text << ", Q " << shown(band, Setting::q);
        if (!band_on(band)) {
            text << " (off)";
        }
        return text;
    }

    // Where the spectrum is loudest, as a test reads it.
    [[nodiscard]] juce::String loudest_text() const
    {
        if (picture_.spectrum.empty()) {
            return "Silent";
        }
        const auto loudest = std::ranges::max_element(picture_.spectrum);
        if (*loudest <= spectrum_bottom_db) {
            return "Silent";
        }
        const auto at = static_cast<std::size_t>(loudest - picture_.spectrum.begin());
        const double hz = picture_.frequencies.at(at);
        return juce::String(std::lround(*loudest)) + " dB at "
               + (hz >= 1000.0 ? juce::String(hz / 1000.0, 1) + " kHz"
                               : juce::String(std::lround(hz)) + " Hz");
    }

    [[nodiscard]] static juce::Colour colour_of(std::size_t band)
    {
        static const std::array<juce::Colour, engine::ParametricEqSetting::band_count> colours{
            parts::to_juce(look::rgb(0xe06c75)), parts::to_juce(look::rgb(0xe5a050)), parts::to_juce(look::rgb(0xe5c07b)),
            parts::to_juce(look::rgb(0x98c379)), parts::to_juce(look::rgb(0x56b6c2)), parts::to_juce(look::rgb(0x61afef)),
            parts::to_juce(look::rgb(0xa98ae0)), parts::to_juce(look::rgb(0xd479c4))};
        return colours.at(band % colours.size());
    }

    // Held, Listen plays the chosen band; let go, all of the sound again.
    void follow_listen()
    {
        const bool down = listen_.isDown();
        if (down == listening_) {
            return;
        }
        listening_ = down;
        listened_ = selected_;
        done(model().listen_to_band(target_, device_,
                                    down ? std::optional<std::size_t>(selected_) : std::nullopt));
    }

    engine::DeviceId device_;
    std::vector<ChainModel::EffectSettingView> settings_;
    ChainModel::ParametricEqPictureView picture_;
    juce::TextButton listen_{"Listen"};
    juce::TextButton spectrum_{"After"};
    std::size_t selected_ = 0;
    std::optional<std::size_t> dragged_;
    Gesture gesture_;
    Gesture wheel_gesture_;
    double pressed_q_ = 0.71;
    float pressed_y_ = 0.0f;
    FineDrag drag_;
    bool listening_ = false;
    std::size_t listened_ = 0;
};

std::unique_ptr<Card> make_effect_graph(ChainView& owner, const ChainModel::Target& target,
                                        const ChainModel::EffectView& effect)
{
    switch (effect.kind) {
    case engine::EffectKind::utility:
    case engine::EffectKind::eq:
    case engine::EffectKind::delay:
    case engine::EffectKind::filter:
    case engine::EffectKind::reverb:
        return {};
    case engine::EffectKind::parametric_eq:
        return std::make_unique<ParametricEqGraphCard>(owner, target, effect.id);
    case engine::EffectKind::compressor:
        return std::make_unique<CompressorGraphCard>(owner, target, effect.id);
    }
    return {};
}

// The settings of an effect that comes with Evenflow (FX-8), in rows: a
// slider, a switch or a list for each, made from the effect's table.
class EffectSettingsCard final : public Card {
public:
    EffectSettingsCard(ChainView& owner, const ChainModel::Target& target,
                       const ChainModel::EffectView& effect)
        : Card(owner, target), device_(effect.id)
    {
        for (std::size_t n = 0; n < effect.settings.size(); ++n) {
            controls_.push_back(std::make_unique<Control>());
            set_up(*controls_.back(), n, effect.settings[n]);
        }
        place(effect.settings);
    }

    int width() const override
    {
        return columns_ * (effect_setting_width + gap) - gap + 2 * 6;
    }

    int height() const override { return rows() * row_height + 10; }

    void update(const ChainModel::View& view) override
    {
        const auto found = std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        if (found == view.effects.end()) {
            return;
        }
        for (std::size_t n = 0; n < controls_.size() && n < found->settings.size(); ++n) {
            show(*controls_[n], found->settings[n]);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(6, 3);
        for (std::size_t n = 0; n < controls_.size(); ++n) {
            controls_[n]->area = {area.getX() + cells_[n].column * (effect_setting_width + gap),
                                  area.getY() + cells_[n].row * row_height, effect_setting_width,
                                  row_height};
            lay_out(*controls_[n]);
        }
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override { return {}; }

private:
    using Setting = ChainModel::EffectSettingView;

    struct Control {
        juce::Rectangle<int> area;
        juce::Label label;
        // The one the setting's type calls for.
        std::unique_ptr<ValueSlider> slider;
        std::unique_ptr<juce::ToggleButton> toggle;
        std::unique_ptr<ChoiceBox> list;
        ModulatedControl modulated;

        [[nodiscard]] juce::Component& part() const
        {
            return slider   ? static_cast<juce::Component&>(*slider)
                   : toggle ? static_cast<juce::Component&>(*toggle)
                            : static_cast<juce::Component&>(*list);
        }
    };

    struct Cell {
        int row = 0;
        int column = 0;
    };

    [[nodiscard]] int rows() const { return controls_.size() > 6 ? 3 : 2; }

    // Fills the rows in the settings' order, in as few columns as hold them all
    // with each group of settings in one row.
    void place(const std::vector<Setting>& settings)
    {
        std::vector<int> groups;
        for (const Setting& setting : settings) {
            if (groups.empty() || setting.starts_group) {
                groups.push_back(0);
            }
            ++groups.back();
        }
        if (groups.size() == 1) { // none are grouped: each stands alone
            groups.assign(settings.size(), 1);
        }
        const int count = static_cast<int>(settings.size());
        columns_ = (count + rows() - 1) / rows();
        while (!fits(groups)) {
            ++columns_;
        }
    }

    // Places the groups in the columns there are; false when the rows run out.
    bool fits(const std::vector<int>& groups)
    {
        cells_.clear();
        Cell next;
        for (const int size : groups) {
            if (next.column > 0 && next.column + size > columns_) {
                ++next.row;
                next.column = 0;
            }
            if (next.row >= rows() || size > columns_) {
                return false;
            }
            for (int n = 0; n < size; ++n) {
                cells_.push_back(next);
                ++next.column;
            }
        }
        return true;
    }

    void set_up(Control& control, std::size_t setting, const Setting& shown)
    {
        const juce::String name(shown.name);
        control.label.setText(name, juce::dontSendNotification);
        control.label.setInterceptsMouseClicks(false, false);
        addAndMakeVisible(control.label);
        switch (shown.type) {
        case Setting::Type::flag:
            control.toggle = std::make_unique<juce::ToggleButton>();
            control.toggle->onClick = [this, &control, setting] {
                set(setting, control.toggle->getToggleState() ? 1.0 : 0.0, {});
            };
            break;
        case Setting::Type::list:
            control.list = std::make_unique<ChoiceBox>();
            for (std::size_t n = 0; n < shown.choices.size(); ++n) {
                control.list->addItem(juce::String(shown.choices[n]), static_cast<int>(n) + 1);
            }
            control.list->on_choice = [this, &control, setting] {
                set(setting, control.list->getSelectedId() - 1, {});
            };
            break;
        case Setting::Type::number:
        case Setting::Type::decibels:
            control.slider = std::make_unique<ValueSlider>(shown.control);
            control.slider->setSliderStyle(juce::Slider::LinearHorizontal);
            control.slider->setTextBoxStyle(juce::Slider::TextBoxRight, false, 70, row_height);
            control.slider->setTooltip(name + "; double-click for the default");
            control.slider->onValueChange = [this, &control, setting] {
                set(setting, control.slider->getValue(), control.slider->gesture());
            };
            break;
        }
        control.part().setTitle(name);
        keep_focus_away(control.part());
        addAndMakeVisible(control.part());

        control.modulated.now.setTitle(name + " now");
        addChildComponent(control.modulated.now);

        // Over the control while a Source is picked to map (MOD-10).
        add_button(control.modulated.map, "Modulates this setting with the Source picked",
                   "Map " + name);
        control.modulated.map.onClick = [this, setting] {
            done(modulation().click_effect_setting(device_, setting));
        };
        control.modulated.map.setVisible(false);
    }

    void set(std::size_t setting, double value, Gesture gesture)
    {
        const std::string message =
            model().set_effect_setting(target_, device_, setting, value, gesture);
        if (message != said_) {
            said_ = message;
            done(message);
        }
    }

    void show(Control& control, const Setting& shown)
    {
        const bool mappable = modulation().mapping() && shown.modulatable;
        const NowText text = [&](double value) { return text_of(control, shown, value); };
        bool moved = false;
        if (control.slider) {
            control.slider->follow(shown.value);
            moved = control.modulated.show(*control.slider, shown.modulation, text, mappable);
        } else {
            if (control.toggle) {
                control.toggle->setToggleState(shown.value >= 0.5, juce::dontSendNotification);
            } else {
                control.list->follow(static_cast<int>(shown.value) + 1);
            }
            moved = control.modulated.show(control.part(), shown.modulation, text, mappable);
        }
        if (moved) {
            lay_out(control); // the label takes its room from the control
        }
    }

    // What the setting's value is now, in words.
    static juce::String text_of(Control& control, const Setting& shown, double value)
    {
        if (control.slider) {
            return control.slider->getTextFromValue(value);
        }
        if (control.toggle) {
            return value >= 0.5 ? "On" : "Off";
        }
        const auto choice = static_cast<std::size_t>(std::max(value, 0.0));
        return choice < shown.choices.size() ? juce::String(shown.choices[choice])
                                             : juce::String();
    }

    static void lay_out(Control& control)
    {
        auto cell = control.area;
        control.label.setBounds(cell.removeFromLeft(effect_setting_label_width));
        control.modulated.map.setBounds(cell);
        if (control.modulated.now.isVisible()) {
            control.modulated.now.setBounds(cell.removeFromRight(effect_setting_now_width));
        }
        control.part().setBounds(cell);
    }

    engine::DeviceId device_;
    std::vector<std::unique_ptr<Control>> controls_;
    std::vector<Cell> cells_; // where each control is
    int columns_ = 1;
    std::string said_;
};

// A CV level device (CV-20): the CV output and the level in volts (UI-21).
class CvCard final : public Card {
public:
    CvCard(ChainView& owner, const ChainModel::Target& target,
           const ChainModel::CvDeviceView& device)
        : Card(owner, target), device_(device.id), level_(device.control)
    {
        modulated_.now.setTitle("Level now");
        addChildComponent(modulated_.now);
        add_output_button(output_, "this device sends its level to",
                          [chain = &model(), target,
                           id = device.id](const std::optional<std::string>& output) {
                              return chain->set_cv_output(target, id, output);
                          });
        add_button(remove_, "Takes this device off the track", "Remove");
        remove_.onClick = [this] { done(model().remove_cv_level_device(target_, device_)); };

        level_.setTitle("Level");
        level_.setSliderStyle(juce::Slider::LinearHorizontal);
        level_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, row_height);
        keep_focus_away(level_);
        level_.setTooltip("The level in volts across the output's span; double-click for 0 V");
        level_.onValueChange = [this] {
            const std::string message =
                model().set_cv_level(target_, device_, level_.getValue(), level_.gesture());
            if (message != said_) {
                said_ = message;
                done(message);
            }
        };
        addAndMakeVisible(level_);

        // Over the slider while a Source is picked to map (MOD-10).
        add_button(modulated_.map, "Modulates this level with the Source picked", "Map level");
        modulated_.map.onClick = [this] { done(modulation().click_cv_level(device_)); };
        modulated_.map.setVisible(false);
    }

    engine::DeviceId device() const override { return device_; }
    int width() const override { return cv_width; }

    void update(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.cv_devices, device_, &ChainModel::CvDeviceView::id);
        if (found == view.cv_devices.end()) {
            return;
        }
        set_caption("CV level", found->clipping);
        output_.update(found->output, view.cv_outputs);
        level_.follow(found->level_volts);
        // MOD-6: the mark, and the value moving.
        if (modulated_.show(level_, found->modulation,
                            [this](double volts) { return level_.getTextFromValue(volts); },
                            modulation().mapping())) {
            resized(); // the label takes its room from the output's button
        }
    }

    void resized() override
    {
        auto top = first_row();
        remove_.setBounds(top.removeFromRight(row_height));
        top.removeFromRight(gap);
        top.removeFromLeft(62); // the caption
        if (modulated_.now.isVisible()) {
            modulated_.now.setBounds(top.removeFromRight(70));
        }
        output_.setBounds(top);
        level_.setBounds(second_row());
        modulated_.map.setBounds(second_row());
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withWidth(60);
    }

private:
    engine::DeviceId device_;
    CvOutputButton output_;
    juce::TextButton remove_{"x"};
    ValueSlider level_;
    ModulatedControl modulated_;
    std::string said_;
};

// What a plugin listens to besides the sound it plays (SIDE-1..5): beside the plugin's
// own card.
class SidechainCard final : public Card {
public:
    SidechainCard(ChainView& owner, const ChainModel::Target& target, engine::DeviceId device)
        : Card(owner, target), device_(device), gain_(ChainModel::sidechain_gain_control())
    {
        add_button(source_, "The track this device listens to", "Source");
        source_.onClick = [this] {
            const auto choose = [chain = &model(), target = target_,
                                 device = device_](std::optional<engine::TrackId> source) {
                return chain->set_sidechain_source(target, device, source);
            };
            show_names(source_, {}, std::nullopt, "None: only what it plays",
                       [choose](const std::optional<std::string>&) { return choose({}); },
                       {.tracks = model().sidechain_tracks(),
                        .current = current_,
                        .chosen = choose});
        };
        add_button(listen_, "Plays what this device listens to in place of its output");
        listen_.onClick = [this] {
            done(model().listen_to_sidechain(target_, device_, !listen_.getToggleState()));
        };

        tap_.setTitle("Tap point");
        tap_.setTooltip("Where the audio is taken from that track");
        tap_.offer(tap_names(), 1);
        tap_.on_choice = [this] {
            done(model().set_sidechain_tap(target_, device_, tap_of(tap_.getSelectedId())));
        };
        keep_focus_away(tap_);
        addAndMakeVisible(tap_);

        gain_.setTitle("Gain");
        gain_.setSliderStyle(juce::Slider::LinearHorizontal);
        gain_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, row_height);
        gain_.setTooltip("How loud this device hears that track; double-click for 0 dB");
        gain_.onValueChange = [this] {
            done(model().set_sidechain_gain(target_, device_, gain_.getValue(),
                                            gain_.gesture()));
        };
        keep_focus_away(gain_);
        addAndMakeVisible(gain_);
    }

    int width() const override { return sidechain_width; }

    void update(const ChainModel::View& view) override
    {
        const auto found = std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        const ChainModel::SidechainView& sidechain =
            found != view.effects.end() ? found->sidechain : view.instrument_sidechain;
        set_caption(sidechain.late ? "Sidechain: 1 block late" : "Sidechain", sidechain.late);
        current_ = sidechain.source;
        source_.setButtonText(current_ ? utf8(sidechain.track) : juce::String("No source"));
        tap_.follow(tap_item(sidechain.tap));
        gain_.follow(sidechain.gain);
        listen_.setToggleState(sidechain.listening, juce::dontSendNotification);
        listen_.setEnabled(current_.has_value());
        tap_.setEnabled(current_.has_value());
        gain_.setEnabled(current_.has_value());
    }

    void resized() override
    {
        auto top = first_row().withTrimmedLeft(sidechain_caption_width + gap);
        listen_.setBounds(top.removeFromRight(listen_width));
        top.removeFromRight(gap);
        source_.setBounds(top);
        auto row = second_row();
        tap_.setBounds(row.removeFromLeft(sidechain_tap_width));
        row.removeFromLeft(gap);
        gain_.setBounds(row);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withWidth(sidechain_caption_width);
    }

private:
    engine::DeviceId device_;
    std::optional<engine::TrackId> current_;
    juce::TextButton source_{"No source"};
    juce::TextButton listen_{"Listen"};
    ChoiceBox tap_;
    ValueSlider gain_;
};

// A clock output device (CV-30, CV-31): the CV output, the rate, and the pulse
// width as a share of the period or a fixed time.
class ClockCard final : public Card {
public:
    ClockCard(ChainView& owner, const ChainModel::Target& target,
              const ChainModel::ClockView& device)
        : Card(owner, target), device_(device.id), width_(device.width_control)
    {
        add_output_button(output_, "this device sends its clock pulses to",
                          [chain = &model(), target,
                           id = device.id](const std::optional<std::string>& output) {
                              return chain->set_clock_output(target, id,
                                                             &engine::ClockDevice::output, output);
                          });
        add_button(remove_, "Takes this device off the track", "Remove");
        remove_.onClick = [this] { done(model().remove_clock_device(target_, device_)); };

        for (const std::uint8_t rate : engine::ClockDevice::rates) {
            rate_.addItem(juce::String(rate) + " PPQ", rate);
        }
        rate_.setTitle("Rate");
        rate_.setTooltip("Pulses per quarter note");
        keep_focus_away(rate_);
        rate_.on_choice = [this] {
            if (!updating_) {
                done(model().set_clock_rate(target_, device_, rate_.getSelectedId()));
            }
        };
        addAndMakeVisible(rate_);

        mode_.setTitle("Pulse width unit");
        mode_.addItem("%", 1);
        mode_.addItem("ms", 2);
        mode_.setTooltip("Pulse width as a share of the pulse period, or as a fixed time");
        keep_focus_away(mode_);
        mode_.on_choice = [this] {
            if (!updating_) {
                done(model().set_clock_width_mode(target_, device_,
                                                  mode_.getSelectedId() == 2
                                                      ? engine::ClockWidthMode::milliseconds
                                                      : engine::ClockWidthMode::percent));
            }
        };
        addAndMakeVisible(mode_);

        width_.setTitle("Pulse width");
        width_.setSliderStyle(juce::Slider::LinearHorizontal);
        width_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, row_height);
        keep_focus_away(width_);
        width_.setTooltip("The pulse width; double-click for the default");
        width_.onValueChange = [this] {
            if (updating_) {
                return;
            }
            const std::string message =
                model().set_clock_width(target_, device_, width_.getValue(), width_.gesture());
            if (message != said_) {
                said_ = message;
                done(message);
            }
        };
        addAndMakeVisible(width_);
    }

    engine::DeviceId device() const override { return device_; }
    int width() const override { return clock_width; }

    void update(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.clock_devices, device_, &ChainModel::ClockView::id);
        if (found == view.clock_devices.end()) {
            return;
        }
        set_caption("Clock", found->clipping);
        output_.update(found->output, view.cv_outputs);
        updating_ = true;
        rate_.follow(found->pulses_per_quarter);
        const bool percent = found->width_mode == engine::ClockWidthMode::percent;
        mode_.follow(percent ? 1 : 2);
        if (width_.model().spec().unit != found->width_control.unit) {
            width_.set_spec(found->width_control);
        }
        const double value = percent ? found->width_percent : found->width_ms;
        width_.follow(value);
        updating_ = false;
    }

    void resized() override
    {
        auto top = first_row();
        remove_.setBounds(top.removeFromRight(row_height));
        top.removeFromRight(gap);
        top.removeFromLeft(62); // the caption
        output_.setBounds(top);
        auto bottom = second_row();
        rate_.setBounds(bottom.removeFromLeft(90));
        bottom.removeFromLeft(gap);
        mode_.setBounds(bottom.removeFromLeft(56));
        bottom.removeFromLeft(gap);
        width_.setBounds(bottom);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withWidth(60);
    }

private:
    engine::DeviceId device_;
    CvOutputButton output_;
    juce::TextButton remove_{"x"};
    ChoiceBox rate_;
    ChoiceBox mode_;
    ValueSlider width_;
    std::string said_;
    bool updating_ = false;
};

// The optional reset and run outputs of a clock output device (CV-32), beside its
// ClockCard.
class ClockResetRunCard final : public Card {
public:
    ClockResetRunCard(ChainView& owner, const ChainModel::Target& target, engine::DeviceId device)
        : Card(owner, target), device_(device), width_(ChainModel::clock_reset_width_control())
    {
        set_up(reset_, &engine::ClockDevice::reset_output,
               "a pulse is sent to when the transport starts, and when the song position is moved "
               "while playing");
        set_up(run_, &engine::ClockDevice::run_output, "that is high while the transport runs");

        width_.setTitle("Reset width");
        width_.setSliderStyle(juce::Slider::LinearHorizontal);
        width_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 80, row_height);
        keep_focus_away(width_);
        width_.setTooltip("The width of the reset pulse; double-click for the default");
        width_.onValueChange = [this] {
            const std::string message =
                model().set_clock_reset_width(target_, device_, width_.getValue(),
                                              width_.gesture());
            if (message != said_) {
                said_ = message;
                done(message);
            }
        };
        addAndMakeVisible(width_);
    }

    int width() const override { return clock_reset_run_width; }

    void update(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.clock_devices, device_, &ChainModel::ClockView::id);
        if (found == view.clock_devices.end()) {
            return;
        }
        set_caption("Clock: reset and run", found->reset_or_run_clipping);
        reset_.update(found->reset, view.cv_outputs);
        run_.update(found->run, view.cv_outputs);
        width_.follow(found->reset_width_ms);
    }

    void resized() override
    {
        width_.setBounds(first_row().withTrimmedLeft(caption_width + gap));
        auto row = second_row();
        reset_.setBounds(row.removeFromLeft((row.getWidth() - gap) / 2));
        row.removeFromLeft(gap);
        run_.setBounds(row);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withWidth(caption_width);
    }

private:
    static constexpr int caption_width = 130;

    void set_up(CvOutputButton& button, ChainModel::ClockOutput which, const juce::String& what)
    {
        add_output_button(button, what,
                          [chain = &model(), target = target_, device = device_,
                           which](const std::optional<std::string>& output) {
                              return chain->set_clock_output(target, device, which, output);
                          });
    }

    engine::DeviceId device_;
    CvOutputButton reset_{"Reset"};
    CvOutputButton run_{"Run"};
    ValueSlider width_;
    std::string said_;
};

} // namespace

// A Stack in the chain shown (STK-1, UI-32): switched, moved and removed as an effect
// is, opened to show its Layers, and unstacked (STK-2). An Instrument Stack is replaced
// where an Effect Stack is moved.
class StackCard final : public Card {
public:
    StackCard(ChainView& owner, const ChainModel::Target& target,
              const ChainModel::EffectView& stack, bool instrument)
        : Card(owner, target), device_(stack.id), layers_(stack.layers), instrument_(instrument)
    {
        add_button(power_,
                   instrument ? "Switches the Stack off: it then plays nothing"
                              : "Switches the Stack off: it then passes the audio through",
                   "Power");
        power_.onClick = [this] { done(model().set_device_enabled(target_, device_, !enabled_)); };
        add_presets_button(presets_);
        add_button(earlier_, "Moves the Stack earlier in the chain", "Move earlier");
        earlier_.onClick = [this] { done(model().move_effect(target_, device_, position_ - 1)); };
        add_button(later_, "Moves the Stack later in the chain", "Move later");
        later_.onClick = [this] { done(model().move_effect(target_, device_, position_ + 1)); };
        add_button(open_, "Shows the Stack's Layers, and the chain of the first");
        open_.onClick = [this] {
            if (!layers_.empty()) {
                model().show_layer(layers_.front());
                done({});
            }
        };
        add_button(remove_, "Takes the Stack, with its Layers, out of the chain");
        remove_.onClick = [this] {
            done(instrument_ ? model().remove_instrument_stack(target_)
                             : model().remove_effect(target_, device_));
        };
        add_button(unstack_, "Puts what a Stack with one Layer holds back into the chain");
        unstack_.onClick = [this] { done(model().unstack(target_, device_)); };
        add_button(duplicate_, "Puts a copy of the Stack after it, with the mappings inside it");
        duplicate_.onClick = [this] { done(model().duplicate_stack(target_, device_)); };
        duplicate_.setVisible(!instrument);
        add_button(pick_, "Picks another Instrument in place of this Stack", "Choose");
        pick_.onClick = [this] { show_instruments(pick_); };
        pick_.setVisible(instrument);
        earlier_.setVisible(!instrument);
        later_.setVisible(!instrument);
    }

    int width() const override { return stack_width + (instrument_ ? 0 : 80 + gap); }
    engine::DeviceId device() const override { return device_; }

    void update(const ChainModel::View& view) override
    {
        const auto among = std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        const ChainModel::EffectView* const found =
            among != view.effects.end() ? &*among
            : view.instrument_stack     ? &*view.instrument_stack
                                        : nullptr;
        if (found == nullptr || found->id != device_) {
            return;
        }
        enabled_ = found->enabled;
        layers_ = found->layers;
        position_ = static_cast<std::size_t>(among - view.effects.begin());
        power_.setButtonText(enabled_ ? "On" : "Off");
        const std::size_t count = layers_.size();
        set_caption("Stack: " + juce::String(found->status.text) + " ("
                        + juce::String(static_cast<int>(count))
                        + (count == 1 ? " Layer)" : " Layers)") + (enabled_ ? "" : " (off)"),
                    false);
        open_.setEnabled(count > 0);
        unstack_.setEnabled(count == 1);
        earlier_.setEnabled(position_ > 0);
        later_.setEnabled(position_ + 1 < view.effects.size());
    }

    void resized() override
    {
        place_presets_button(presets_, 0);
        auto row = second_row();
        power_.setBounds(row.removeFromLeft(power_width));
        row.removeFromLeft(gap);
        pick_.setBounds(row.withWidth(100));
        earlier_.setBounds(row.removeFromLeft(move_width));
        later_.setBounds(row.removeFromLeft(move_width));
        remove_.setBounds(row.removeFromRight(80));
        row.removeFromRight(gap);
        unstack_.setBounds(row.removeFromRight(80));
        row.removeFromRight(gap);
        if (!instrument_) {
            duplicate_.setBounds(row.removeFromRight(80));
        }
        row.removeFromRight(gap);
        open_.setBounds(row.removeFromRight(70));
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withTrimmedRight(presets_width + gap);
    }

private:
    juce::TextButton presets_{"Presets"};
    engine::DeviceId device_;
    std::vector<engine::LayerId> layers_;
    bool instrument_;
    juce::TextButton pick_{"Replace..."};
    juce::TextButton unstack_{"Unstack"};
    juce::TextButton duplicate_{"Duplicate"};
    juce::TextButton power_{"On"};
    juce::TextButton earlier_{"<"};
    juce::TextButton later_{">"};
    juce::TextButton open_{"Open"};
    juce::TextButton remove_{"Remove"};
    bool enabled_ = true;
    std::size_t position_ = 0;
};

// Where the chain shown is, when it is a Layer's (UI-32): the track, then each Stack
// and Layer on the way in, a way back out, and a Layer to add beside this one. And the
// Stack's Layer Selector (STK-22).
class PathCard final : public Card {
public:
    PathCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(out_, "Shows the chain that holds this Stack");
        out_.onClick = [this] {
            model().show_layer(outer_);
            done({});
        };
        add_button(add_layer_, "Adds an empty Layer to this Stack, beside the others");
        add_layer_.onClick = [this] { done(model().add_layer(target_, stack_)); };
        add_button(add_macro_, "Adds a Macro to this Stack; they are listed with the Modulators");
        add_macro_.onClick = [this] { done(modulation().add_macro(stack_)); };
        add_button(spread_, "Spread selector zones: gives each Layer an equal part of the range, in order");
        spread_.onClick = [this] { done(model().spread_selector_zones(target_, stack_)); };

        selector_.setTitle("Layer Selector");
        selector_.setSliderStyle(juce::Slider::LinearHorizontal);
        selector_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 40, row_height);
        selector_.setRange(0.0, engine::StackDevice::max_selector, 1.0);
        keep_focus_away(selector_);
        selector_.setTooltip("Plays the Layers whose selector zone this is in; double-click for 0");
        selector_.onValueChange = [this] {
            done(model().set_layer_selector(target_, stack_, selector_.getValue(),
                                            selector_.gesture()));
        };
        addAndMakeVisible(selector_);
        modulated_.now.setTitle("Layer Selector now");
        addChildComponent(modulated_.now);
        add_button(modulated_.map, "Modulates the Layer Selector with the Source picked",
                   "Map Layer Selector");
        modulated_.map.onClick = [this] { done(modulation().click_layer_selector(stack_)); };
        modulated_.map.setVisible(false);
    }

    int width() const override { return path_width; }

    void paint(juce::Graphics& g) override
    {
        Card::paint(g);
        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::muted));
        g.drawText("Selector", selector_label_, juce::Justification::centredRight, true);
    }

    void update(const ChainModel::View& view) override
    {
        if (view.path.size() < 2 || !view.stack) {
            return;
        }
        outer_ = view.path[view.path.size() - 2].layer;
        stack_ = view.stack->id;
        juce::String text = "In: ";
        for (std::size_t n = 0; n < view.path.size(); ++n) {
            text += (n == 0 ? "" : " > ") + utf8(view.path[n].name);
        }
        set_caption(text, false);
        selector_.follow(view.stack->selector);
        // MOD-6: the mark, and the value moving.
        if (modulated_.show(selector_, view.stack->selector_modulation,
                            [this](double value) { return selector_.getTextFromValue(value); },
                            modulation().mapping())) {
            resized(); // the label takes its room from the slider
        }
    }

    void resized() override
    {
        auto row = second_row();
        out_.setBounds(row.removeFromLeft(60));
        add_layer_.setBounds(row.removeFromRight(70));
        row.removeFromRight(gap);
        add_macro_.setBounds(row.removeFromRight(72));
        row.removeFromRight(gap);
        spread_.setBounds(row.removeFromRight(100));
        row.removeFromRight(gap);
        selector_label_ = row.removeFromLeft(62);
        row.removeFromLeft(gap);
        modulated_.map.setBounds(row);
        if (modulated_.now.isVisible()) {
            modulated_.now.setBounds(row.removeFromRight(40));
        }
        selector_.setBounds(row);
    }

private:
    juce::TextButton out_{"Out"};
    juce::TextButton add_layer_{"+ Layer"};
    juce::TextButton add_macro_{"+ Macro"};
    juce::TextButton spread_{"Spread zones"};
    ValueSlider selector_{ChainModel::selector_control()};
    ModulatedControl modulated_;
    juce::Rectangle<int> selector_label_;
    engine::LayerId outer_{};
    engine::DeviceId stack_{};
};

// One Layer of the Stack shown (STK-5, STK-10, STK-11): its name and colour, its
// strip and meter, and a button to show its chain.
class LayerCard final : public Card {
public:
    LayerCard(ChainView& owner, const ChainModel::Target& target, engine::LayerId layer)
        : Card(owner, target), layer_(layer), volume_(MixerModel::volume_control()),
          pan_(MixerModel::pan_control())
    {
        name_.setTitle("Layer name");
        name_.setTooltip("The Layer's name; Return keeps it");
        name_.onReturnKey = [this] {
            const std::string message =
                model().rename_layer(target_, layer_, name_.getText().toStdString());
            name_.unfocusAllComponents();
            done(message);
        };
        name_.onEscapeKey = [this] {
            name_.setText(utf8(shown_name_), juce::dontSendNotification);
            name_.unfocusAllComponents();
        };
        name_.onFocusLost = [this] {
            name_.setText(utf8(shown_name_), juce::dontSendNotification);
        };
        addAndMakeVisible(name_);
        add_button(show_, "Shows this Layer's chain", "Show");
        show_.onClick = [this] {
            model().show_layer(layer_);
            done({});
        };
        show_.setClickingTogglesState(false);
        add_button(more_, "Duplicates, moves, colours or removes this Layer", "Layer menu");
        more_.onClick = [this] { show_menu(); };
        add_button(mute_, "Silences this Layer", "Mute");
        mute_.onClick = [this] { done(model().set_layer_mute(target_, layer_, !mute_on_)); };
        add_button(solo_, "Hears this Layer, and the other soloed ones, alone in its Stack",
                   "Solo");
        solo_.onClick = [this] { done(model().set_layer_solo(target_, layer_, !solo_on_)); };

        volume_.setTitle("Layer volume");
        pan_.setTitle("Layer pan");
        for (ValueSlider* slider : {&volume_, &pan_}) {
            slider->setSliderStyle(juce::Slider::LinearHorizontal);
            slider->setTextBoxStyle(juce::Slider::TextBoxRight, false, 58, row_height);
            slider->setScrollWheelEnabled(false);
            keep_focus_away(*slider);
            addAndMakeVisible(*slider);
        }
        volume_.setTooltip("The Layer's volume (double-click for 0 dB)");
        pan_.setTooltip("Where the Layer sits between left and right (double-click to centre)");
        volume_.onValueChange = [this] {
            say(model().set_layer_volume(target_, layer_,
                                         MixerModel::volume_from_control(volume_.getValue()),
                                         volume_.gesture()));
        };
        pan_.onValueChange = [this] {
            say(model().set_layer_pan(target_, layer_,
                                      MixerModel::pan_from_control(pan_.getValue()),
                                      pan_.gesture()));
        };
        meter_.setTitle("Layer level");
        addAndMakeVisible(meter_);
        meter_.on_clear_clip = [this] {
            meter_model_.reset_clip();
            meter_.show(meter_model_.view());
        };

        // Over the controls while a Source is picked to map (MOD-10).
        for (ModulatedControl* control : {&volume_modulation_, &pan_modulation_}) {
            addChildComponent(control->now);
            add_button(control->map, "Modulates this with the Source picked");
            control->map.setVisible(false);
        }
        volume_modulation_.map.setTitle("Map Layer volume");
        pan_modulation_.map.setTitle("Map Layer pan");
        volume_modulation_.now.setTitle("Layer volume now");
        pan_modulation_.now.setTitle("Layer pan now");
        volume_modulation_.map.onClick = [this] {
            done(modulation().click_layer_setting(layer_, engine::LayerSetting::volume));
        };
        pan_modulation_.map.onClick = [this] {
            done(modulation().click_layer_setting(layer_, engine::LayerSetting::pan));
        };
        add_button(map_mute_, "Modulates this Layer's mute with the Source picked");
        map_mute_.onClick = [this] {
            done(modulation().click_layer_setting(layer_, engine::LayerSetting::mute));
        };
        map_mute_.setVisible(false);
        mute_now_.setTitle("Layer mute now");
        addChildComponent(mute_now_);
        last_reading_ = juce::Time::getMillisecondCounterHiRes();
    }

    int width() const override { return layer_width; }

    void update(const ChainModel::View& view) override
    {
        if (!view.stack) {
            return;
        }
        const auto& layers = view.stack->layers;
        const auto found = std::ranges::find(layers, layer_, &ChainModel::LayerView::id);
        if (found == layers.end()) {
            return;
        }
        position_ = static_cast<std::size_t>(found - layers.begin());
        count_ = layers.size();
        shown_name_ = found->name;
        if (!name_.hasKeyboardFocus(true)) {
            name_.setText(utf8(found->name), juce::dontSendNotification);
        }
        if (colour_ != found->colour) {
            colour_ = found->colour;
            repaint();
        }
        show_.setToggleState(found->shown, juce::dontSendNotification);
        show_.setButtonText(found->shown ? "Shown" : "Show");
        mute_on_ = found->mute;
        solo_on_ = found->solo;
        mute_.setToggleState(mute_on_, juce::dontSendNotification);
        solo_.setToggleState(solo_on_, juce::dontSendNotification);
        volume_.follow(MixerModel::control_from_volume(found->volume_db));
        pan_.follow(MixerModel::control_from_pan(found->pan));

        const bool mapping = modulation().mapping();
        bool moved = volume_modulation_.show(
            volume_, found->volume_modulation,
            [this](double db) { return volume_.getTextFromValue(MixerModel::control_from_volume(db)); },
            mapping);
        moved = pan_modulation_.show(
                    pan_, found->pan_modulation,
                    [this](double pan) { return pan_.getTextFromValue(MixerModel::control_from_pan(pan)); },
                    mapping)
                || moved;
        map_mute_.setVisible(mapping);
        moved = show_modulation(mute_, mute_now_, found->mute_modulation, [](double on) {
                    return juce::String(on >= 0.5 ? "muted" : "heard");
                }) || moved;
        if (moved) {
            resized();
        }

        const double now = juce::Time::getMillisecondCounterHiRes();
        meter_model_.update(model().layer_level(layer_), (now - last_reading_) / 1000.0);
        last_reading_ = now;
        meter_.show(meter_model_.view());
    }

    void paint(juce::Graphics& g) override
    {
        Card::paint(g);
        if (colour_) {
            g.setColour(juce::Colour(colour_->red, colour_->green, colour_->blue));
            g.fillRect(stripe());
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        if (!colour_) {
            return {};
        }
        return {{.role = "marker",
                 .name = "Colour",
                 .value = {},
                 .bounds = stripe(),
                 .colour = juce::Colour(colour_->red, colour_->green, colour_->blue)}};
    }

    void resized() override
    {
        auto top = first_row();
        solo_.setBounds(top.removeFromRight(row_height));
        mute_.setBounds(top.removeFromRight(row_height));
        map_mute_.setBounds(mute_.getBounds().getUnion(solo_.getBounds()));
        top.removeFromRight(gap);
        more_.setBounds(top.removeFromRight(row_height + 6));
        top.removeFromRight(gap);
        if (mute_now_.isVisible()) {
            mute_now_.setBounds(top.removeFromRight(50));
        }
        show_.setBounds(top.removeFromRight(56));
        top.removeFromRight(gap);
        name_.setBounds(top);

        auto bottom = second_row();
        meter_.setBounds(bottom.removeFromRight(70).reduced(0, 4));
        bottom.removeFromRight(gap);
        auto volume = bottom.removeFromLeft((bottom.getWidth() - gap) / 2);
        bottom.removeFromLeft(gap);
        place(volume_, volume_modulation_, volume);
        place(pan_, pan_modulation_, bottom);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override { return {}; }

private:
    [[nodiscard]] juce::Rectangle<int> stripe() const
    {
        return getLocalBounds().removeFromLeft(4).reduced(0, 4);
    }

    static void place(ValueSlider& slider, ModulatedControl& modulated, juce::Rectangle<int> area)
    {
        modulated.map.setBounds(area);
        if (modulated.now.isVisible()) {
            modulated.now.setBounds(area.removeFromRight(50));
        }
        slider.setBounds(area);
    }

    void say(const std::string& message)
    {
        if (message != said_) {
            said_ = message;
            done(message);
        }
    }

    void show_menu()
    {
        juce::Component::SafePointer<LayerCard> self(this);
        const auto act = [self](auto&& edit) {
            return [self, edit = std::forward<decltype(edit)>(edit)] {
                if (self != nullptr) {
                    self->done(edit(*self));
                }
            };
        };
        juce::PopupMenu menu;
        menu.addItem("Duplicate", act([](LayerCard& card) {
                         return card.model().duplicate_layer(card.target_, card.layer_);
                     }));
        menu.addItem("Copy", act([](LayerCard& card) {
                         auto* const view = card.findParentComponentOfClass<ChainView>();
                         return view != nullptr && view->on_copy_layer
                                    ? view->on_copy_layer(card.layer_)
                                    : std::string();
                     }));
        menu.addItem("Move earlier", position_ > 0, false, act([](LayerCard& card) {
                         return card.model().move_layer(card.target_, card.layer_,
                                                        card.position_ - 1);
                     }));
        menu.addItem("Move later", position_ + 1 < count_, false, act([](LayerCard& card) {
                         return card.model().move_layer(card.target_, card.layer_,
                                                        card.position_ + 1);
                     }));
        juce::PopupMenu colours;
        colours.addItem("Default", true, !colour_.has_value(), act([](LayerCard& card) {
                            return card.model().set_layer_colour(card.target_, card.layer_,
                                                                 std::nullopt);
                        }));
        for (const NamedColour& named : colour_choices()) {
            juce::PopupMenu::Item item(juce::String(named.name));
            item.setColour(juce::Colour(named.colour.red, named.colour.green, named.colour.blue))
                .setTicked(colour_ == named.colour)
                .setAction(act([colour = named.colour](LayerCard& card) {
                    return card.model().set_layer_colour(card.target_, card.layer_, colour);
                }));
            colours.addItem(item);
        }
        menu.addSubMenu("Colour", colours);
        menu.addSeparator();
        menu.addItem("Remove", act([](LayerCard& card) {
                         return card.model().remove_layer(card.target_, card.layer_);
                     }));
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&more_));
    }

    engine::LayerId layer_;
    juce::TextEditor name_;
    juce::TextButton show_{"Show"};
    juce::TextButton more_{"..."};
    juce::TextButton mute_{"M"};
    juce::TextButton solo_{"S"};
    ValueSlider volume_;
    ValueSlider pan_;
    MeterBar meter_;
    MeterModel meter_model_;
    double last_reading_ = 0.0;
    ModulatedControl volume_modulation_;
    ModulatedControl pan_modulation_;
    juce::TextButton map_mute_{"Map mute"};
    juce::Label mute_now_;
    std::optional<engine::Colour> colour_;
    std::string shown_name_;
    std::string said_;
    std::size_t position_ = 0;
    std::size_t count_ = 0;
    bool mute_on_ = false;
    bool solo_on_ = false;
};

// The zones of notes that a Layer of an Instrument Stack plays (STK-20, STK-21, UI-33): one
// at a time, over a keyboard or a ruler of velocities. Its ends are dragged along the lower
// half and its fades along the upper, or typed under it.
class LayerZonesCard final : public Card {
public:
    LayerZonesCard(ChainView& owner, const ChainModel::Target& target, engine::LayerId layer)
        : Card(owner, target), layer_(layer)
    {
        add_button(kind_button_, "Shows the Layer's zone of keys, of velocities or of the "
                                 "Layer Selector", "Zone");
        kind_button_.onClick = [this] {
            show_kind(kind_ == ZoneKind::keys         ? ZoneKind::velocities
                      : kind_ == ZoneKind::velocities ? ZoneKind::selector
                                                      : ZoneKind::keys);
        };
        const std::array<const char*, 4> tooltips{
            "The lowest that the Layer plays (double-click for all)",
            "The highest that the Layer plays (double-click for all)",
            "How far above the lowest notes reach their own velocity, and sound its own level",
            "How far below the highest notes start to lose their velocity, and sound its level"};
        for (std::size_t n = 0; n < sliders_.size(); ++n) {
            ValueSlider& slider = sliders_[n];
            slider.setSliderStyle(juce::Slider::IncDecButtons);
            slider.setIncDecButtonsMode(juce::Slider::incDecButtonsDraggable_Vertical);
            slider.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 38, row_height);
            slider.setScrollWheelEnabled(false);
            slider.setTitle(names[n]);
            slider.setTooltip(tooltips[n]);
            keep_focus_away(slider);
            slider.onDragStart = [this] { pressed_zone_ = zone(); };
            slider.onValueChange = [this, n] {
                const Gesture gesture = sliders_[n].gesture();
                set(gesture == Gesture{} ? zone() : pressed_zone_, parts[n],
                    sliders_[n].getValue(), gesture);
            };
            addAndMakeVisible(slider);
        }
        show_kind(ZoneKind::keys);
    }

    int width() const override { return zones_width; }

    void update(const ChainModel::View& view) override
    {
        if (!view.stack) {
            return;
        }
        const auto& layers = view.stack->layers;
        const auto found = std::ranges::find(layers, layer_, &ChainModel::LayerView::id);
        if (found == layers.end()) {
            return;
        }
        // The Layers of an Effect Stack take no notes: they have the selector's zone alone.
        kind_button_.setEnabled(view.stack->has_note_zones);
        if (!view.stack->has_note_zones && kind_ != ZoneKind::selector) {
            show_kind(ZoneKind::selector);
        }
        const ControlModulation& moved = view.stack->selector_modulation;
        const double selector = moved.now.value_or(view.stack->selector);
        if (layer_view_.zones != found->zones || layer_view_.selector_zone != found->selector_zone
            || selector != selector_) {
            layer_view_ = *found;
            selector_ = selector;
            repaint();
        }
        follow();
    }

    void resized() override
    {
        auto top = first_row();
        kind_button_.setBounds(top.removeFromLeft(button_width));
        auto bottom = second_row();
        const int each = bottom.getWidth() / static_cast<int>(sliders_.size());
        for (ValueSlider& slider : sliders_) {
            slider.setBounds(bottom.removeFromLeft(each).withTrimmedLeft(label_width));
        }
    }

    void paint(juce::Graphics& g) override
    {
        Card::paint(g);
        paint_ruler(g);

        // The zone, as high as the part of the velocity that it passes on.
        const auto area = strip_area().toFloat();
        juce::Path shape;
        shape.startNewSubPath(x_of(ZonePart::low), area.getBottom());
        const float rise = x_of(ZonePart::fade_low);
        const float fall = x_of(ZonePart::fade_high);
        if (rise <= fall) {
            shape.lineTo(rise, area.getY());
            shape.lineTo(fall, area.getY());
        } else {
            // They cross, and what each leaves is taken together.
            constexpr int steps = 24;
            const float from = x_of(ZonePart::low);
            const float to = x_of(ZonePart::high);
            for (int step = 1; step < steps; ++step) {
                const float x = from + (to - from) * static_cast<float>(step) / steps;
                const float up = std::min(1.0f, (x - from) / std::max(1.0f, rise - from));
                const float down = std::min(1.0f, (to - x) / std::max(1.0f, to - fall));
                shape.lineTo(x, area.getBottom() - up * down * area.getHeight());
            }
        }
        shape.lineTo(x_of(ZonePart::high), area.getBottom());
        shape.closeSubPath();
        g.setColour(parts::to_juce(look::meter).withAlpha(0.45f));
        g.fillPath(shape);
        g.setColour(parts::to_juce(look::meter));
        g.strokePath(shape, juce::PathStrokeType(1.0f));
        for (const ZonePart part : parts) {
            g.setColour(dragged_ == part ? parts::to_juce(look::warning) : parts::to_juce(look::meter));
            g.fillRect(handle_bounds(part).withSizeKeepingCentre(3, strip_area().getHeight() / 2));
        }

        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::muted));
        for (std::size_t n = 0; n < sliders_.size(); ++n) {
            const auto beside = sliders_[n].getBounds();
            g.drawText(names[n], beside.withWidth(label_width - 4).withX(beside.getX() - label_width),
                       juce::Justification::centredRight, true);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> drawn;
        for (std::size_t n = 0; n < parts.size(); ++n) {
            drawn.push_back({.role = "marker",
                             .name = juce::String(names[n]) + " handle",
                             .value = sliders_[n].model().display(
                                 ChainModel::zone_value(zone(), parts[n])),
                             .bounds = handle_bounds(parts[n]),
                             .colour = parts::to_juce(look::meter),
                             .on = dragged_ == parts[n]});
        }
        return drawn;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragged_ = handle_at(event.getPosition());
        if (dragged_) {
            gesture_ = Gesture::start();
            pressed_zone_ = zone();
            pressed_x_ = x_of(*dragged_);
            repaint();
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!dragged_) {
            return;
        }
        const float x = pressed_x_ + static_cast<float>(event.getDistanceFromDragStartX());
        const auto area = strip_area().toFloat();
        // The line between two values that is nearest: a value lies above the one it begins
        // at, and below the one it ends at.
        const double line = lowest() + std::round(static_cast<double>((x - area.getX()) / step()));
        double value = 0.0;
        switch (*dragged_) {
        case ZonePart::low:
            value = line;
            break;
        case ZonePart::high:
            value = line - 1.0;
            break;
        case ZonePart::fade_low:
            value = line - pressed_zone_.low;
            break;
        case ZonePart::fade_high:
            value = pressed_zone_.high + 1.0 - line;
            break;
        }
        set(pressed_zone_, *dragged_, value, gesture_);
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        dragged_.reset();
        repaint();
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override { return {}; }

private:
    static constexpr std::array<ZonePart, 4> parts{ZonePart::low, ZonePart::high,
                                                   ZonePart::fade_low, ZonePart::fade_high};
    static constexpr std::array<const char*, 4> names{"Lowest", "Highest", "Fade in", "Fade out"};
    static constexpr int button_width = 72;
    static constexpr int label_width = 52;
    static constexpr int handle_width = 10;

    [[nodiscard]] const engine::NoteZone& zone() const
    {
        return ChainModel::zone_of(layer_view_, kind_);
    }

    void show_kind(ZoneKind kind)
    {
        kind_ = kind;
        kind_button_.setButtonText(kind == ZoneKind::keys         ? "Keys"
                                   : kind == ZoneKind::velocities ? "Velocity"
                                                                  : "Selector");
        for (std::size_t n = 0; n < sliders_.size(); ++n) {
            const ControlSpec control = ChainModel::zone_control(kind, parts[n]);
            sliders_[n].set_spec(control);
            sliders_[n].setRange(control.min, control.max, 1.0);
        }
        follow();
        repaint();
    }

    void follow()
    {
        for (std::size_t n = 0; n < sliders_.size(); ++n) {
            sliders_[n].follow(ChainModel::zone_value(zone(), parts[n]));
        }
    }

    // Moves a part of `from`, the zone when the drag began, so that fades cut on the way
    // come back.
    void set(const engine::NoteZone& from, ZonePart part, double value, Gesture gesture)
    {
        done(model().set_layer_zone(target_, layer_, kind_,
                                    ChainModel::with_zone_part(from, kind_, part, value),
                                    gesture));
    }

    [[nodiscard]] juce::Rectangle<int> strip_area() const
    {
        return first_row().withTrimmedLeft(button_width + gap + handle_width / 2)
            .withTrimmedRight(handle_width / 2);
    }
    [[nodiscard]] double lowest() const
    {
        return kind_ == ZoneKind::velocities ? engine::NoteZones::lowest_velocity : 0.0;
    }
    // How wide one value is.
    [[nodiscard]] float step() const
    {
        return static_cast<float>(strip_area().getWidth())
               / static_cast<float>(engine::MidiNote::max_pitch + 1 - lowest());
    }
    // Where `value` begins.
    [[nodiscard]] float x_of_value(double value) const
    {
        return static_cast<float>(strip_area().getX())
               + static_cast<float>(value - lowest()) * step();
    }
    [[nodiscard]] float x_of(ZonePart part) const
    {
        switch (part) {
        case ZonePart::low:
            return x_of_value(zone().low);
        case ZonePart::high:
            return x_of_value(zone().high + 1);
        case ZonePart::fade_low:
            return x_of_value(zone().low + zone().fade_low);
        case ZonePart::fade_high:
            return x_of_value(zone().high + 1 - zone().fade_high);
        }
        return 0.0f;
    }

    // The fades are taken by the upper half of the strip, the ends by the lower.
    [[nodiscard]] juce::Rectangle<int> handle_bounds(ZonePart part) const
    {
        auto half = strip_area();
        half = part == ZonePart::low || part == ZonePart::high
                   ? half.removeFromBottom(half.getHeight() / 2)
                   : half.removeFromTop(half.getHeight() / 2);
        return half.withWidth(handle_width)
            .withX(static_cast<int>(std::lround(x_of(part))) - handle_width / 2);
    }

    [[nodiscard]] std::optional<ZonePart> handle_at(juce::Point<int> at) const
    {
        const bool upper = at.y < strip_area().getCentreY();
        const ZonePart left = upper ? ZonePart::fade_low : ZonePart::low;
        const ZonePart right = upper ? ZonePart::fade_high : ZonePart::high;
        const float to_left = std::abs(static_cast<float>(at.x) - x_of(left));
        const float to_right = std::abs(static_cast<float>(at.x) - x_of(right));
        constexpr float reach = handle_width;
        if (!strip_area().expanded(handle_width / 2, 0).contains(at)
            || std::min(to_left, to_right) > reach) {
            return std::nullopt;
        }
        return to_left <= to_right ? left : right;
    }

    // A keyboard, or lines at every 16 velocities or values of the selector, and where that
    // is.
    void paint_ruler(juce::Graphics& g) const
    {
        const auto area = strip_area().toFloat();
        if (kind_ != ZoneKind::keys) {
            g.setColour(parts::to_juce(look::well));
            g.fillRect(area);
            g.setColour(parts::to_juce(look::line));
            for (int value = 16; value <= engine::MidiNote::max_pitch; value += 16) {
                g.fillRect(x_of_value(value), area.getY(), 1.0f, area.getHeight());
            }
            if (kind_ == ZoneKind::selector) {
                g.setColour(parts::to_juce(look::ink));
                g.fillRect(x_of_value(selector_), area.getY(), std::max(2.0f, step()),
                           area.getHeight());
            }
            return;
        }
        g.setColour(parts::to_juce(look::muted).withAlpha(0.8f));
        g.fillRect(area);
        for (int key = 0; key <= engine::MidiNote::max_pitch; ++key) {
            const int in_octave = key % 12;
            const float x = x_of_value(key);
            if (in_octave == 0) {
                g.setColour(parts::to_juce(look::muted));
                g.fillRect(x, area.getY(), 1.0f, area.getHeight());
            } else if (in_octave == 1 || in_octave == 3 || in_octave == 6 || in_octave == 8
                       || in_octave == 10) {
                g.setColour(parts::to_juce(look::well));
                g.fillRect(x, area.getY(), step(), area.getHeight() * 0.6f);
            }
        }
    }

    engine::LayerId layer_;
    ChainModel::LayerView layer_view_;
    double selector_ = 0.0;
    ZoneKind kind_ = ZoneKind::keys;
    juce::TextButton kind_button_{"Keys"};
    std::array<ValueSlider, 4> sliders_{ValueSlider{ControlSpec{}}, ValueSlider{ControlSpec{}},
                                        ValueSlider{ControlSpec{}}, ValueSlider{ControlSpec{}}};
    std::optional<ZonePart> dragged_;
    Gesture gesture_;
    engine::NoteZone pressed_zone_;
    float pressed_x_ = 0.0f;
};

// The cards side by side, as wide as they need, in a viewport.
class ChainView::Strip final : public juce::Component, public PaintsParts {
public:
    void rebuild(ChainView& owner, const ChainModel::View& view)
    {
        cards_.clear();
        removeAllChildren();
        if (view.shown) {
            if (!view.path.empty() && view.stack) {
                add<PathCard>("Path", owner, view.target);
                for (std::size_t n = 0; n < view.stack->layers.size(); ++n) {
                    add<LayerCard>(numbered("Layer", n), owner, view.target,
                                   view.stack->layers[n].id);
                    // The zones of the Layer shown only: its chain is to stay in sight.
                    if (view.stack->layers[n].shown) {
                        add<LayerZonesCard>(numbered("Layer", n) + " zones", owner, view.target,
                                            view.stack->layers[n].id);
                    }
                }
            }
            if (view.midi_input.shown) {
                add<MidiInCard>("MIDI in", owner, view.target);
            }
            if (view.instrument_stack) {
                add<StackCard>("Instrument", owner, view.target, *view.instrument_stack, true);
            } else if (view.takes_instrument) {
                add<InstrumentCard>("Instrument", owner, view.target);
                if (view.instrument_sidechain.shown) {
                    add<SidechainCard>("Instrument sidechain", owner, view.target,
                                       view.instrument_device);
                }
            }
            if (view.midi_output.shown) {
                add<MidiOutCard>("MIDI out", owner, view.target);
            }
            if (view.pitch_gate) {
                add<PitchGateVoicesCard>("Pitch and gate", owner, view.target);
                for (std::size_t voice = 0; voice < view.pitch_gate->voices.size(); ++voice) {
                    add<PitchGateOutputsCard>(numbered("Voice", voice), owner, view.target, voice);
                }
                using Entry = PitchGateSettingsCard::Entry;
                add<PitchGateSettingsCard>(
                    "Pitch settings", owner, view.target,
                    std::vector<Entry>{
                        {PitchGateSetting::reference_note, "Ref note",
                         "The MIDI note that sends 0 V"},
                        {PitchGateSetting::transpose, "Transpose",
                         "Moves the pitch by semitones, up to 48 either way"},
                        {PitchGateSetting::fine_tune, "Fine tune",
                         "Moves the pitch by cents, up to 100 either way"},
                        {PitchGateSetting::bend_range, "Bend range",
                         "How far pitch bend moves the pitch, in semitones either way"}});
                add<PitchGateSettingsCard>(
                    "Gate settings", owner, view.target,
                    std::vector<Entry>{
                        {PitchGateSetting::gate_volts, "Gate level",
                         "The voltage of the gate while a note is held, 1 to 10 V"},
                        {PitchGateSetting::velocity_max_volts, "Vel max",
                         "The voltage velocity 127 sends; velocity 1 sends 0 V"},
                        {PitchGateSetting::retrigger_ms, "Retrigger",
                         "How long the gate drops when a note follows another; 0 turns it off"}});
            }
            for (std::size_t n = 0; n < view.effects.size(); ++n) {
                const auto title = numbered("Effect", n);
                if (view.effects[n].stack) {
                    add<StackCard>(title, owner, view.target, view.effects[n], false);
                    continue;
                }
                add<EffectCard>(title, owner, view.target, view.effects[n]);
                if (view.effects[n].sidechain.shown) {
                    add<SidechainCard>(title + " sidechain", owner, view.target,
                                       view.effects[n].id);
                }
                if (view.effects[n].built_in) {
                    if (auto graph =
                            make_effect_graph(owner, view.target, view.effects[n])) {
                        add_card(juce::String(view.effects[n].status.text) + " graph",
                                 std::move(graph));
                    }
                    add<EffectSettingsCard>(title + " settings", owner, view.target,
                                            view.effects[n]);
                }
            }
            for (std::size_t n = 0; n < view.cv_devices.size(); ++n) {
                add<CvCard>(numbered("CV level", n), owner, view.target, view.cv_devices[n]);
            }
            for (std::size_t n = 0; n < view.clock_devices.size(); ++n) {
                const auto title = numbered("Clock", n);
                const ChainModel::ClockView& device = view.clock_devices[n];
                add<ClockCard>(title, owner, view.target, device);
                add<ClockResetRunCard>(title + " reset and run", owner, view.target, device.id);
            }
        }
        for (auto& card : cards_) {
            addAndMakeVisible(*card);
        }
        update(view);
        layout(getParentWidth(), getHeight());
    }

    void update(const ChainModel::View& view)
    {
        for (auto& card : cards_) {
            card->update(view);
            card->show_selected(view.selected);
        }
    }

    // Lays the cards out and sizes the strip to hold them, or `at_least` wide.
    // At least as large as the room there is, so that the wheel scrolls it from anywhere
    // in the tab: a viewport lets the mouse through where it has nothing.
    void layout(int at_least, int at_least_high)
    {
        int x = 1;
        int tallest = card_height;
        for (std::size_t n = 0; n < cards_.size(); ++n) {
            Card& card = *cards_[n];
            const int card_w = card.width();
            card.setBounds(x, 1, card_w, card.height());
            tallest = std::max(tallest, card.height());
            x += card_w + (n + 1 < cards_.size() ? gap : 0);
        }
        empty_ = cards_.empty();
        setSize(std::max(at_least, x), std::max(at_least_high, tallest + 2));
    }

    // Where a device's cards are: the one with this title, and those that say more
    // after it. Empty if there is none.
    [[nodiscard]] juce::Rectangle<int> bounds_of(const juce::String& title) const
    {
        juce::Rectangle<int> bounds;
        for (const auto& card : cards_) {
            if (title.isNotEmpty()
                && (card->getTitle() == title || card->getTitle().startsWith(title + " "))) {
                bounds = bounds.getUnion(card->getBounds());
            }
        }
        return bounds;
    }

    void paint(juce::Graphics& g) override
    {
        if (empty_) {
            g.setFont(parts::font(look::smallest_text));
            g.setColour(parts::to_juce(look::muted));
            g.drawText(hint_, getLocalBounds().withHeight(card_height).reduced(8, 0), juce::Justification::centredLeft,
                       true);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        if (!empty_ || hint_.isEmpty()) {
            return {};
        }
        return {{.role = "text", .name = "Hint", .value = hint_, .bounds = getLocalBounds()}};
    }

    void set_hint(const juce::String& hint)
    {
        if (hint != hint_) {
            hint_ = hint;
            repaint();
        }
    }

private:
    template <class Kind, class... Arguments>
    void add(const juce::String& title, Arguments&&... arguments)
    {
        add_card(title, std::make_unique<Kind>(std::forward<Arguments>(arguments)...));
    }

    void add_card(const juce::String& title, std::unique_ptr<Card> card)
    {
        card->setTitle(title);
        cards_.push_back(std::move(card));
    }

    std::vector<std::unique_ptr<Card>> cards_;
    juce::String hint_;
    bool empty_ = true;
};

// ---- The view ----------------------------------------------------------------

ChainView::ChainView(ChainModel& model, ModulationModel& modulation, PluginEditorsModel& editors, PresetsModel& presets,
                     const PluginCatalog& catalog, juce::KeyListener& keys)
    : model_(model),
      modulation_(modulation),
      editors_(editors),
      presets_(presets),
      catalog_(catalog),
      keys_(keys),
      parameters_(modulation.parameter_source()),
      strip_(std::make_unique<Strip>())
{
    setWantsKeyboardFocus(true);
    viewport_.setViewedComponent(strip_.get(), false);
    viewport_.setScrollBarsShown(false, true);
    viewport_.setScrollBarThickness(8);
    keep_focus_away(viewport_);
    addAndMakeVisible(viewport_);

    // The chain shown lags the selection by up to a refresh: a track clicked just
    // before must still get what is added. These buttons outlive a rebuild.
    add_effect_.onClick = [this] {
        refresh();
        show_effects(add_effect_);
    };
    add_cv_.setTooltip("Adds a device that sends a voltage to a CV output");
    add_cv_.onClick = [this] {
        refresh();
        if (view_.shown && view_.takes_cv_devices) {
            done(model_.add_cv_level_device(view_.target));
        }
    };
    add_clock_.setTooltip("Adds a device that sends clock pulses to a CV output");
    add_clock_.onClick = [this] {
        refresh();
        if (view_.shown && view_.takes_cv_devices) {
            done(model_.add_clock_device(view_.target));
        }
    };
    stack_these_.setTooltip("Turns the devices selected into a Stack with one Layer: click a "
                            "device, then Shift-click another, to select them");
    stack_these_.onClick = [this] {
        refresh();
        if (view_.shown) {
            done(model_.stack_selected(view_.target));
        }
    };
    for (auto* button : {&add_effect_, &stack_these_, &add_cv_, &add_clock_}) {
        keep_focus_away(*button);
        addAndMakeVisible(*button);
    }
    refresh();
    startTimerHz(refreshes_per_second);
}

void ChainView::go_to(engine::DeviceId device)
{
    model_.go_to(device);
    refresh();
    const auto show = [this, device](const auto& devices, const char* title) {
        const auto at = std::ranges::find_if(
            devices, [device](const auto& each) { return each.id == device; });
        if (at != devices.end()) {
            show_card(numbered(title, static_cast<std::size_t>(at - devices.begin())));
        }
    };
    show(view_.effects, "Effect");
    show(view_.cv_devices, "CV level");
    show(view_.clock_devices, "Clock");
    if (view_.instrument_device == device || (view_.pitch_gate && view_.pitch_gate->id == device)
        || (view_.instrument_stack && view_.instrument_stack->id == device)) {
        viewport_.setViewPosition(0, 0); // it stands first
    }
}

void ChainView::duplicate_selected()
{
    refresh();
    if (view_.shown) {
        done(model_.duplicate_selected(view_.target));
    }
}

ChainView::~ChainView()
{
    stopTimer();
    cancelPendingUpdate();
}

void ChainView::timerCallback()
{
    refresh();
    if (parameter_window_ != nullptr && parameter_window_->isVisible()) {
        parameter_window_->page().follow();
    }
}

void ChainView::handleAsyncUpdate()
{
    refresh();
}

void ChainView::done(std::string message)
{
    message_ = std::move(message);
    repaint();
    // The cards follow once the click that made the edit is over: an edit can
    // remove the card the click was on.
    triggerAsyncUpdate();
}

void ChainView::refresh()
{
    ChainModel::View view = model_.view();
    juce::String added;
    if (view.shown != view_.shown || view.target != view_.target) {
        message_.clear(); // what was said was about another chain
    } else {
        added = added_card(view_, view);
    }
    view_ = std::move(view);
    add_effect_.setEnabled(view_.shown && view_.takes_effects);
    add_effect_.setTooltip(view_.shown && !view_.takes_effects
                               ? "Audio effects follow the Instrument: choose one first"
                               : "Adds an audio effect at the end of this chain");
    stack_these_.setEnabled(!view_.selected.empty());
    add_cv_.setEnabled(view_.takes_cv_devices);
    add_clock_.setEnabled(view_.takes_cv_devices);
    strip_->set_hint(!view_.shown            ? ""
                     : view_.takes_cv_devices ? "No devices yet. Add an audio effect, a CV level "
                                                "device or a clock."
                                              : "No effects yet. Those added here process all "
                                                "the tracks together.");
    const std::string structure = structure_of(view_);
    if (structure != structure_) {
        structure_ = structure;
        strip_->rebuild(*this, view_);
        show_card(added);
    } else {
        strip_->update(view_);
    }
    repaint();
}

void ChainView::show_card(const juce::String& title)
{
    const auto card = strip_->bounds_of(title);
    if (card.isEmpty()) {
        return;
    }
    viewport_.setViewPosition(grid_layout::scroll_to_reveal(viewport_.getViewPositionX(),
                                                            viewport_.getMaximumVisibleWidth(),
                                                            card.getX(), card.getRight()),
                              0);
}

void ChainView::resized()
{
    auto area = getLocalBounds();
    area.removeFromLeft(left_width);
    auto add = area.removeFromRight(add_width);
    auto first = juce::Rectangle<int>(add.getX() + gap, 4, add_width - 2 * gap, row_height);
    add_effect_.setBounds(first.removeFromLeft((first.getWidth() - gap) / 2));
    first.removeFromLeft(gap);
    stack_these_.setBounds(first);
    // The two CV devices share the second row.
    auto second = juce::Rectangle<int>(add.getX() + gap, 4 + row_height + gap + 1,
                                       add_width - 2 * gap, row_height);
    add_cv_.setBounds(second.removeFromLeft((second.getWidth() - gap) / 2));
    second.removeFromLeft(gap);
    add_clock_.setBounds(second);
    viewport_.setBounds(area);
    strip_->layout(viewport_.getMaximumVisibleWidth(), viewport_.getMaximumVisibleHeight());
}

void ChainView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::bar));
    auto area = getLocalBounds().reduced(8, 4).withWidth(left_width - 12);
    g.setColour(parts::to_juce(look::muted));
    if (!view_.shown) {
        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::muted));
        g.drawFittedText(select_hint, area, juce::Justification::topLeft, 3);
        return;
    }
    g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    g.drawText(juce::String(view_.track_name), area.removeFromTop(row_height),
               juce::Justification::centredLeft, true);
    g.setFont(parts::font(look::smallest_text));
    if (!message_.empty()) {
        g.setColour(parts::to_juce(look::warning));
        g.drawFittedText(juce::String(message_), area, juce::Justification::topLeft, 3, 1.0f);
    } else {
        g.setColour(parts::to_juce(look::muted));
        g.drawText(view_.is_midi            ? "MIDI Track"
                   : view_.is_group         ? "Group"
                   : view_.is_return        ? "Return"
                   : view_.takes_cv_devices ? "Audio Track"
                                            : "All the tracks together",
                   area,
                   juce::Justification::topLeft, true);
    }
}

std::vector<PaintedPart> ChainView::painted_parts() const
{
    auto area = getLocalBounds().reduced(8, 4).withWidth(left_width - 12);
    if (!view_.shown) {
        return {{.role = "text",
                 .name = "Hint",
                 .value = select_hint,
                 .bounds = area}};
    }
    std::vector<PaintedPart> parts;
    parts.push_back({.role = "text",
                     .name = "Track",
                     .value = juce::String(view_.track_name),
                     .bounds = area.removeFromTop(row_height)});
    if (!message_.empty()) {
        parts.push_back({.role = "text",
                         .name = "Message",
                         .value = juce::String(message_),
                         .bounds = area});
    }
    return parts;
}

// ---- Menus -------------------------------------------------------------------

void ChainView::show_plugins(juce::Component& under, const ChainModel::Target& target,
                             const std::vector<PluginChoice>& plugins,
                             const std::vector<PluginGroup>& groups, const std::string& current_id,
                             Chosen chosen, const std::function<void(juce::PopupMenu&)>& first)
{
    juce::Component::SafePointer<ChainView> self(this);
    const auto item = [&](juce::PopupMenu& menu, const PluginChoice& choice) {
        const bool current = !current_id.empty() && choice.id == current_id;
        // A plugin may be installed in both formats, under one name.
        const bool clap = choice.format == engine::PluginFormat::clap;
        menu.addItem(juce::String::fromUTF8(choice.name.c_str()) + (clap ? " (CLAP)" : " (VST3)"),
                     true, current, [self, target, choice, chosen] {
                         if (self != nullptr) {
                             self->done(chosen(target, choice));
                         }
                     });
    };

    juce::PopupMenu menu;
    if (first) {
        first(menu);
    }
    if (!catalog_.scanned()) {
        menu.addItem("Looking for plugins...", false, false, [] {});
    } else if (plugins.empty()) {
        menu.addItem("No plugins of this kind found", false, false, [] {});
    } else if (plugins.size() <= flat_menu_limit) {
        for (const PluginChoice& choice : plugins) {
            item(menu, choice);
        }
    } else {
        for (const PluginGroup& group : groups) {
            juce::PopupMenu vendor;
            for (const PluginChoice& choice : group.plugins) {
                item(vendor, choice);
            }
            menu.addSubMenu(juce::String(group.vendor), vendor);
        }
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

void ChainView::show_instruments(juce::Component& under)
{
    if (!view_.shown || !view_.takes_instrument) {
        return;
    }
    // An Instrument Stack (STK-1) and the pitch and gate device (CV-10) are Instruments
    // too, so they are offered first, ahead of the plugins.
    juce::Component::SafePointer<ChainView> self(this);
    const auto device = [self, target = view_.target,
                         chosen = view_.pitch_gate.has_value(),
                         stacked = view_.instrument_stack.has_value()](juce::PopupMenu& menu) {
        add_preset_menu(menu, *self, self->presets_, target, true,
                        [self](const std::string& message) { self->done(message); });
        menu.addItem("Instrument Stack", true, stacked, [self, target] {
            if (self != nullptr) {
                self->done(self->model_.add_instrument_stack(target));
            }
        });
        menu.addItem("Pitch and gate device (CV)", true, chosen, [self, target] {
            if (self != nullptr) {
                self->done(self->model_.choose_pitch_gate_device(target));
            }
        });
        menu.addSeparator();
    };
    show_plugins(under, view_.target, catalog_.instruments(), catalog_.instrument_groups(),
                 view_.instrument ? view_.instrument_id : std::string{},
                 [model = &model_](const ChainModel::Target& target, const PluginChoice& choice) {
                     return model->choose_instrument(target, choice);
                 },
                 device);
}

void ChainView::show_parameters(engine::DeviceId device, const std::string& title)
{
    try {
        if (parameter_window_ == nullptr) {
            parameter_window_ =
                std::make_unique<ParameterWindow>("Parameters", *this, keys_, parameters_);
        }
        const std::string track = view_.shown ? view_.track_name + ": " : std::string{};
        parameters_.open(device, track + title);
        parameter_window_->setName(juce::String(track + title));
        parameter_window_->page().update();
        parameter_window_->bring_forward();
    } catch (const std::exception& problem) {
        juce::Logger::writeToLog(juce::String("Parameters: ") + problem.what());
    }
}

void ChainView::show_outputs(juce::Component& under, const ChainModel::Target& target,
                             engine::DeviceId device)
{
    // A track can have taken one since the cards were last brought up to date.
    const ChainModel::OutputsView outputs = model_.outputs_of(device);
    juce::PopupMenu menu;
    // The first one, which goes on through the track, is not counted.
    menu.addItem(outputs.untaken == 0
                     ? juce::String("Each further output has a track")
                     : juce::String(outputs.untaken) + " of " + juce::String(outputs.count)
                           + " further outputs not heard",
                 false, false, [] {});
    juce::Component::SafePointer<ChainView> self(this);
    menu.addItem("Add tracks for outputs",
                 outputs.untaken > 0 && target.track != engine::main_track, false,
                 [self, target, device] {
                     if (self != nullptr) {
                         self->done(self->model_.add_output_tracks(target, device));
                     }
                 });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

void ChainView::show_effects(juce::Component& under)
{
    if (!view_.shown || !view_.takes_effects) {
        return;
    }
    // The effects that come with Evenflow (FX-1), ahead of the plugins.
    juce::Component::SafePointer<ChainView> self(this);
    const auto own = [self, target = view_.target](juce::PopupMenu& menu) {
        add_preset_menu(menu, *self, self->presets_, target, false,
                        [self](const std::string& message) { self->done(message); });
        // A Stack of chains side by side (STK-1), first.
        menu.addItem("Effect Stack", [self, target] {
            if (self != nullptr) {
                self->done(self->model_.add_effect_stack(target));
            }
        });
        for (const engine::EffectType& type : engine::effect_types()) {
            menu.addItem(juce::String(std::string(type.name)), [self, target, kind = type.kind] {
                if (self != nullptr) {
                    self->done(self->model_.add_effect(target, kind));
                }
            });
        }
        menu.addSeparator();
    };
    show_plugins(under, view_.target, catalog_.effects(), catalog_.effect_groups(), {},
                 [model = &model_](const ChainModel::Target& target, const PluginChoice& choice) {
                     return model->add_effect(target, choice);
                 },
                 own);
}

void ChainView::show_names(juce::Component& under, const std::vector<std::string>& names,
                           const std::optional<std::string>& current, const juce::String& none,
                           PickName chosen, const TrackItems& tracks)
{
    juce::Component::SafePointer<ChainView> self(this);
    const auto pick = [self, chosen](std::optional<std::string> name) {
        return [self, chosen, name = std::move(name)] {
            if (self != nullptr) {
                self->done(chosen(name));
            }
        };
    };
    juce::PopupMenu menu;
    if (none.isNotEmpty()) {
        menu.addItem(none, true, !current.has_value() && !tracks.current, pick(std::nullopt));
    }
    if (names.empty() && tracks.tracks.empty()) {
        menu.addItem("Nothing to choose from", false, false, [] {});
    }
    for (const std::string& name : names) {
        menu.addItem(juce::String(name), true, current == name, pick(name));
    }
    if (!tracks.tracks.empty()) {
        menu.addSectionHeader("Tracks");
    }
    for (const TrackChoice& track : tracks.tracks) {
        menu.addItem(with_loop(utf8(track.name), track.loop), track.loop.empty(),
                     tracks.current == track.id, [self, chosen = tracks.chosen, id = track.id] {
                         if (self != nullptr) {
                             self->done(chosen(id));
                         }
                     });
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

} // namespace evenflow::app
