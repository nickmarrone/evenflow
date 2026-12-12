// SPDX-License-Identifier: AGPL-3.0-or-later

#include "chain_view.hpp"

#include "value_slider.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 5;
constexpr int left_width = 168;
constexpr int add_width = 190;
constexpr int row_height = 24;
constexpr int parameters_width = 100;
constexpr int gap = 6;
constexpr int power_width = 48;
constexpr int move_width = 28;
constexpr int instrument_width = 410;
constexpr int midi_out_width = 220;
constexpr int effect_width = 360;
constexpr int cv_width = 300;
constexpr int clock_width = 420;
constexpr int pitch_gate_outputs_width = 420;
constexpr int setting_label_width = 62;
constexpr int setting_width = 214;

juce::String text_of(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
}

// Space plays and stops from wherever the user last clicked, so a click on a
// button does not make the button take the space bar.
void keep_focus_away(juce::Component& component)
{
    component.setWantsKeyboardFocus(false);
    component.setMouseClickGrabsKeyboardFocus(false);
}

bool needs_attention(const InstrumentStatus& status)
{
    using State = InstrumentStatus::State;
    return status.state == State::not_found || status.state == State::no_host
           || status.state == State::not_loaded;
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
        key += " p" + std::to_string(static_cast<std::uint64_t>(view.pitch_gate->id));
    }
    for (const auto& effect : view.effects) {
        key += " e" + std::to_string(static_cast<std::uint64_t>(effect.id));
    }
    for (const auto& device : view.cv_devices) {
        key += " c" + std::to_string(static_cast<std::uint64_t>(device.id)) + "/"
               + std::to_string(device.span_volts);
    }
    for (const auto& device : view.clock_devices) {
        key += " k" + std::to_string(static_cast<std::uint64_t>(device.id));
    }
    return key;
}

} // namespace

// ---- The cards ---------------------------------------------------------------

// One device in the row: a rounded panel with a line of text above its controls.
class ChainView::Card : public juce::Component {
public:
    Card(ChainView& owner, const ChainModel::Target& target) : owner_(owner), target_(target) {}

    void paint(juce::Graphics& g) override
    {
        const auto background =
            getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId);
        g.setColour(background.brighter(0.12f));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 4.0f);
        g.setColour(background.brighter(0.3f));
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 4.0f, 1.0f);
        g.setFont(juce::FontOptions(13.0f));
        g.setColour(warning_ ? juce::Colours::orange : juce::Colours::lightgrey);
        g.drawText(caption_, caption_area(), juce::Justification::centredLeft, true);
    }

    [[nodiscard]] virtual int width() const = 0;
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

    void set_caption(const juce::String& caption, bool warning)
    {
        if (caption != caption_ || warning != warning_) {
            caption_ = caption;
            warning_ = warning;
            repaint();
        }
    }

    void add_button(juce::TextButton& button, const juce::String& tooltip)
    {
        button.setTooltip(tooltip);
        keep_focus_away(button);
        addAndMakeVisible(button);
    }

    // What the card can do through the view that holds it.
    [[nodiscard]] ChainModel& model() const { return owner_.model_; }
    void done(std::string message) { owner_.done(std::move(message)); }
    void show_instruments(juce::Component& under) { owner_.show_instruments(under); }
    void show_parameters(engine::DeviceId device, const std::string& title)
    {
        owner_.show_parameters(device, title);
    }
    void show_names(juce::Component& under, const std::vector<std::string>& names,
                    const std::optional<std::string>& current, const juce::String& none,
                    std::function<std::string(const std::optional<std::string>&)> chosen)
    {
        owner_.show_names(under, names, current, none, std::move(chosen));
    }

    ChainView& owner_;
    // The track the card was made for: an edit from it is for that track, found by
    // id when it is made, whatever is selected by then.
    ChainModel::Target target_;

private:
    juce::String caption_;
    bool warning_ = false;
};

namespace {

using Card = ChainView::Card;

// A MIDI Track's Instrument (TRK-1, PLG-4).
class InstrumentCard final : public Card {
public:
    InstrumentCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(pick_, "Picks the Instrument this MIDI Track plays through");
        pick_.onClick = [this] { show_instruments(pick_); };
        add_button(remove_, "Takes the Instrument off this MIDI Track");
        remove_.onClick = [this] {
            done(pitch_gate_ ? model().remove_pitch_gate_device(target_)
                             : model().remove_instrument(target_));
        };
        add_button(parameters_, "Lists the Instrument's parameters, to search and change them");
        parameters_.onClick = [this] { show_parameters(device_, plugin_); };
        add_button(power_, "Switches the Instrument off: it then plays nothing and is not run");
        power_.onClick = [this] { done(model().set_device_enabled(target_, device_, !enabled_)); };
    }

    int width() const override { return instrument_width; }

    void update(const ChainModel::View& view) override
    {
        pitch_gate_ = view.pitch_gate.has_value();
        enabled_ = view.instrument_enabled;
        power_.setButtonText(enabled_ ? "On" : "Off");
        power_.setEnabled(view.instrument.has_value());
        if (pitch_gate_) {
            // The device makes CV, not sound: it has no parameters to list and
            // nothing to switch off.
            set_caption("Instrument: pitch and gate device (CV)", false);
            pick_.setButtonText("Replace...");
            remove_.setEnabled(true);
            device_ = view.pitch_gate->id;
            plugin_.clear();
            parameters_.setEnabled(false);
            return;
        }
        if (view.instrument) {
            set_caption("Instrument: " + text_of(view.instrument->text)
                            + (enabled_ ? "" : " (off)"),
                        needs_attention(*view.instrument));
        } else {
            set_caption("Instrument: none", false);
        }
        pick_.setButtonText(view.instrument ? "Replace..." : "Choose...");
        remove_.setEnabled(view.instrument.has_value());
        device_ = view.instrument_device;
        plugin_ = view.instrument ? view.instrument->text : std::string{};
        parameters_.setEnabled(view.instrument.has_value() && !needs_attention(*view.instrument)
                               && view.instrument->state != InstrumentStatus::State::loading);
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
    }

private:
    juce::TextButton pick_{"Choose..."};
    juce::TextButton remove_{"Remove"};
    juce::TextButton parameters_{"Parameters..."};
    juce::TextButton power_{"On"};
    engine::DeviceId device_{};
    bool enabled_ = true;
    bool pitch_gate_ = false;
    std::string plugin_;
};

// Where a MIDI Track with no Instrument sends its notes (TRK-12).
class MidiOutCard final : public Card {
public:
    MidiOutCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(port_, "The MIDI output port this track's notes are sent to");
        port_.onClick = [this] {
            show_names(port_, ports_, current_port_, "None: send nowhere",
                       [chain = &model(), target = target_](const std::optional<std::string>& port) {
                           return chain->set_midi_port(target, port);
                       });
        };
        add_button(channel_, "The MIDI channel, 1 to 16");
        channel_.onClick = [this] {
            std::vector<std::string> channels;
            for (int channel = 1; channel <= 16; ++channel) {
                channels.push_back(std::to_string(channel));
            }
            show_names(channel_, channels, std::to_string(current_channel_), {},
                       [chain = &model(), target = target_](const std::optional<std::string>& channel) {
                           return channel ? chain->set_midi_channel(
                                                target, text_of(*channel).getIntValue())
                                          : std::string{};
                       });
        };
    }

    int width() const override { return midi_out_width; }

    void update(const ChainModel::View& view) override
    {
        const auto& output = view.midi_output;
        ports_ = view.midi_ports;
        current_port_ = output.target ? std::optional<std::string>(output.target->port)
                                      : std::nullopt;
        current_channel_ = output.target ? output.target->channel : 1;
        const bool missing = output.target && !output.port_found;
        set_caption(output.in_use ? "MIDI out" : "MIDI out: the Instrument plays",
                    missing);
        port_.setButtonText(!output.target ? juce::String("No port")
                            : missing      ? text_of(output.target->port) + " (missing)"
                                           : text_of(output.target->port));
        channel_.setButtonText("Ch " + juce::String(current_channel_));
        port_.setEnabled(output.in_use);
        channel_.setEnabled(output.in_use && output.target.has_value());
    }

    void resized() override
    {
        auto row = second_row();
        channel_.setBounds(row.removeFromRight(64));
        row.removeFromRight(gap);
        port_.setBounds(row);
    }

private:
    juce::TextButton port_{"No port"};
    juce::TextButton channel_{"Ch 1"};
    std::vector<std::string> ports_;
    std::optional<std::string> current_port_;
    int current_channel_ = 1;
};

// Where the pitch and gate device sends its pitch, gate and velocity (CV-10): a
// CV output each, or nowhere.
class PitchGateOutputsCard final : public Card {
public:
    PitchGateOutputsCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        set_up(pitch_, engine::PitchGateOutput::pitch,
               "The CV output the pitch (1 V per octave) is sent to");
        set_up(gate_, engine::PitchGateOutput::gate,
               "The CV output the gate is sent to: high while a note is held");
        set_up(velocity_, engine::PitchGateOutput::velocity,
               "The CV output the velocity is sent to; none sends no velocity");
    }

    int width() const override { return pitch_gate_outputs_width; }

    void update(const ChainModel::View& view) override
    {
        if (!view.pitch_gate) {
            return;
        }
        outputs_ = view.cv_outputs;
        show(pitch_, "Pitch", view.pitch_gate->pitch, current_[0]);
        show(gate_, "Gate", view.pitch_gate->gate, current_[1]);
        show(velocity_, "Velocity", view.pitch_gate->velocity, current_[2]);
        set_caption("Pitch and gate: CV outputs",
                    !view.pitch_gate->pitch.found || !view.pitch_gate->gate.found
                        || !view.pitch_gate->velocity.found);
    }

    void resized() override
    {
        auto row = second_row();
        const int each = (row.getWidth() - 2 * gap) / 3;
        pitch_.setBounds(row.removeFromLeft(each));
        row.removeFromLeft(gap);
        gate_.setBounds(row.removeFromLeft(each));
        row.removeFromLeft(gap);
        velocity_.setBounds(row);
    }

private:
    void set_up(juce::TextButton& button, engine::PitchGateOutput which, const juce::String& tip)
    {
        add_button(button, tip + "; mark outputs as CV in the audio settings");
        button.onClick = [this, &button, which] {
            std::vector<std::string> names;
            for (const CvOutputChoice& output : outputs_) {
                names.push_back(output.name);
            }
            const auto index = static_cast<std::size_t>(which);
            show_names(button, names, current_[index], "None: send nothing",
                       [chain = &model(), target = target_,
                        which](const std::optional<std::string>& output) {
                           return chain->set_pitch_gate_output(target, which, output);
                       });
        };
    }

    void show(juce::TextButton& button, const juce::String& what,
              const ChainModel::PitchGateOutputView& output, std::optional<std::string>& current)
    {
        current = output.name;
        button.setButtonText(what + ": "
                             + (!output.name     ? juce::String("none")
                                : !output.found ? text_of(*output.name) + " (missing)"
                                                : text_of(*output.name)));
        button.setColour(juce::TextButton::textColourOffId,
                         output.found ? getLookAndFeel().findColour(
                                            juce::TextButton::textColourOffId)
                                      : juce::Colours::orange);
    }

    juce::TextButton pitch_{"Pitch: none"};
    juce::TextButton gate_{"Gate: none"};
    juce::TextButton velocity_{"Velocity: none"};
    std::vector<CvOutputChoice> outputs_;
    std::array<std::optional<std::string>, 3> current_;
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
            // Follows the Project unless the user is moving it.
            if (!control->slider.isMouseButtonDown()
                && std::abs(control->slider.getValue() - value) > 1e-9) {
                control->slider.setValue(value, juce::dontSendNotification);
            }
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
    EffectCard(ChainView& owner, const ChainModel::Target& target, engine::DeviceId device)
        : Card(owner, target), device_(device)
    {
        add_button(remove_, "Takes this effect off the track");
        remove_.onClick = [this] { done(model().remove_effect(target_, device_)); };
        add_button(parameters_, "Lists the effect's parameters, to search and change them");
        parameters_.onClick = [this] { show_parameters(device_, plugin_); };
        add_button(power_, "Switches the effect off: it then passes the audio through and is not run");
        power_.onClick = [this] { done(model().set_device_enabled(target_, device_, !enabled_)); };
        add_button(earlier_, "Moves the effect earlier in the chain");
        earlier_.onClick = [this] { done(model().move_effect(target_, device_, position_ - 1)); };
        add_button(later_, "Moves the effect later in the chain");
        later_.onClick = [this] { done(model().move_effect(target_, device_, position_ + 1)); };
    }

    int width() const override { return effect_width; }

    void update(const ChainModel::View& view) override
    {
        const auto found = std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        if (found != view.effects.end()) {
            enabled_ = found->enabled;
            position_ = static_cast<std::size_t>(found - view.effects.begin());
            power_.setButtonText(enabled_ ? "On" : "Off");
            set_caption("Effect: " + text_of(found->status.text) + (enabled_ ? "" : " (off)"),
                        needs_attention(found->status));
            plugin_ = found->status.text;
            parameters_.setEnabled(!needs_attention(found->status)
                                   && found->status.state != InstrumentStatus::State::loading);
            earlier_.setEnabled(position_ > 0);
            later_.setEnabled(position_ + 1 < view.effects.size());
        }
    }

    void resized() override
    {
        auto row = second_row();
        power_.setBounds(row.removeFromLeft(power_width));
        row.removeFromLeft(gap);
        earlier_.setBounds(row.removeFromLeft(move_width));
        later_.setBounds(row.removeFromLeft(move_width));
        remove_.setBounds(row.removeFromRight(80));
        row.removeFromRight(gap);
        parameters_.setBounds(row.removeFromRight(parameters_width));
    }

private:
    engine::DeviceId device_;
    juce::TextButton remove_{"Remove"};
    juce::TextButton parameters_{"Parameters..."};
    juce::TextButton power_{"On"};
    juce::TextButton earlier_{"<"};
    juce::TextButton later_{">"};
    bool enabled_ = true;
    std::size_t position_ = 0;
    std::string plugin_;
};

// A CV level device (CV-20): the CV output and the level in volts (UI-21).
class CvCard final : public Card {
public:
    CvCard(ChainView& owner, const ChainModel::Target& target,
           const ChainModel::CvDeviceView& device)
        : Card(owner, target), device_(device.id), level_(device.control)
    {
        add_button(output_, "The CV output this device sends its level to; mark outputs as CV in "
                            "the audio settings");
        output_.onClick = [this] {
            std::vector<std::string> names;
            for (const CvOutputChoice& output : outputs_) {
                names.push_back(output.name);
            }
            show_names(output_, names, current_output_, "None: send nothing",
                       [chain = &model(), target = target_,
                        device = device_](const std::optional<std::string>& output) {
                           return chain->set_cv_output(target, device, output);
                       });
        };
        add_button(remove_, "Takes this device off the track");
        remove_.onClick = [this] { done(model().remove_cv_level_device(target_, device_)); };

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
    }

    int width() const override { return cv_width; }

    void update(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.cv_devices, device_, &ChainModel::CvDeviceView::id);
        if (found == view.cv_devices.end()) {
            return;
        }
        outputs_ = view.cv_outputs;
        current_output_ = found->output;
        set_caption("CV level", found->clipping);
        output_.setButtonText(!found->output       ? juce::String("No output")
                              : !found->output_found ? text_of(*found->output) + " (missing)"
                                                     : text_of(*found->output));
        output_.setColour(juce::TextButton::textColourOffId,
                          found->output_found ? getLookAndFeel().findColour(
                                                    juce::TextButton::textColourOffId)
                                              : juce::Colours::orange);
        // Follows the Project unless the user is moving it.
        if (!level_.isMouseButtonDown() && std::abs(level_.getValue() - found->level_volts) > 1e-9) {
            level_.setValue(found->level_volts, juce::dontSendNotification);
        }
    }

    void resized() override
    {
        auto top = first_row();
        remove_.setBounds(top.removeFromRight(row_height));
        top.removeFromRight(gap);
        top.removeFromLeft(62); // the caption
        output_.setBounds(top);
        level_.setBounds(second_row());
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withWidth(60);
    }

private:
    engine::DeviceId device_;
    juce::TextButton output_{"No output"};
    juce::TextButton remove_{"x"};
    ValueSlider level_;
    std::vector<CvOutputChoice> outputs_;
    std::optional<std::string> current_output_;
    std::string said_;
};

// A clock output device (CV-30, CV-31): the CV output, the rate, and the pulse
// width as a share of the period or a fixed time.
class ClockCard final : public Card {
public:
    ClockCard(ChainView& owner, const ChainModel::Target& target,
              const ChainModel::ClockView& device)
        : Card(owner, target), device_(device.id), width_(device.width_control)
    {
        add_button(output_, "The CV output this device sends its clock pulses to; mark outputs as "
                            "CV in the audio settings");
        output_.onClick = [this] {
            std::vector<std::string> names;
            for (const CvOutputChoice& output : outputs_) {
                names.push_back(output.name);
            }
            show_names(output_, names, current_output_, "None: send nothing",
                       [chain = &model(), target = target_,
                        device = device_](const std::optional<std::string>& output) {
                           return chain->set_clock_output(target, device, output);
                       });
        };
        add_button(remove_, "Takes this device off the track");
        remove_.onClick = [this] { done(model().remove_clock_device(target_, device_)); };

        for (const std::uint8_t rate : engine::ClockDevice::rates) {
            rate_.addItem(juce::String(rate) + " PPQ", rate);
        }
        rate_.setTooltip("Pulses per quarter note");
        keep_focus_away(rate_);
        rate_.onChange = [this] {
            if (!updating_) {
                done(model().set_clock_rate(target_, device_, rate_.getSelectedId()));
            }
        };
        addAndMakeVisible(rate_);

        mode_.addItem("%", 1);
        mode_.addItem("ms", 2);
        mode_.setTooltip("Pulse width as a share of the pulse period, or as a fixed time");
        keep_focus_away(mode_);
        mode_.onChange = [this] {
            if (!updating_) {
                done(model().set_clock_width_mode(target_, device_,
                                                  mode_.getSelectedId() == 2
                                                      ? engine::ClockWidthMode::milliseconds
                                                      : engine::ClockWidthMode::percent));
            }
        };
        addAndMakeVisible(mode_);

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

    int width() const override { return clock_width; }

    void update(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.clock_devices, device_, &ChainModel::ClockView::id);
        if (found == view.clock_devices.end()) {
            return;
        }
        outputs_ = view.cv_outputs;
        current_output_ = found->output;
        set_caption("Clock", found->clipping);
        output_.setButtonText(!found->output       ? juce::String("No output")
                              : !found->output_found ? text_of(*found->output) + " (missing)"
                                                     : text_of(*found->output));
        output_.setColour(juce::TextButton::textColourOffId,
                          found->output_found ? getLookAndFeel().findColour(
                                                    juce::TextButton::textColourOffId)
                                              : juce::Colours::orange);
        updating_ = true;
        rate_.setSelectedId(found->pulses_per_quarter, juce::dontSendNotification);
        const bool percent = found->width_mode == engine::ClockWidthMode::percent;
        mode_.setSelectedId(percent ? 1 : 2, juce::dontSendNotification);
        const ControlSpec& spec = found->width_control;
        if (width_.getMinimum() != spec.min || width_.getMaximum() != spec.max) {
            width_.setRange(spec.min, spec.max, spec.decimals == 0 ? 1.0 : 0.1);
            width_.setTextValueSuffix(percent ? " %" : " ms");
        }
        const double value = percent ? found->width_percent : found->width_ms;
        // Follows the Project unless the user is moving it.
        if (!width_.isMouseButtonDown() && std::abs(width_.getValue() - value) > 1e-9) {
            width_.setValue(value, juce::dontSendNotification);
        }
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
    juce::TextButton output_{"No output"};
    juce::TextButton remove_{"x"};
    juce::ComboBox rate_;
    juce::ComboBox mode_;
    ValueSlider width_;
    std::vector<CvOutputChoice> outputs_;
    std::optional<std::string> current_output_;
    std::string said_;
    bool updating_ = false;
};

} // namespace

// The cards side by side, as wide as they need, in a viewport.
class ChainView::Strip final : public juce::Component {
public:
    void rebuild(ChainView& owner, const ChainModel::View& view)
    {
        cards_.clear();
        removeAllChildren();
        if (view.shown) {
            if (view.takes_instrument) {
                cards_.push_back(std::make_unique<InstrumentCard>(owner, view.target));
                cards_.push_back(std::make_unique<MidiOutCard>(owner, view.target));
            }
            if (view.pitch_gate) {
                cards_.push_back(std::make_unique<PitchGateOutputsCard>(owner, view.target));
                using Entry = PitchGateSettingsCard::Entry;
                cards_.push_back(std::make_unique<PitchGateSettingsCard>(
                    owner, view.target,
                    std::vector<Entry>{
                        {PitchGateSetting::reference_note, "Ref note",
                         "The MIDI note that sends 0 V"},
                        {PitchGateSetting::transpose, "Transpose",
                         "Moves the pitch by semitones, up to 48 either way"},
                        {PitchGateSetting::fine_tune, "Fine tune",
                         "Moves the pitch by cents, up to 100 either way"},
                        {PitchGateSetting::bend_range, "Bend range",
                         "How far pitch bend moves the pitch, in semitones either way"}}));
                cards_.push_back(std::make_unique<PitchGateSettingsCard>(
                    owner, view.target,
                    std::vector<Entry>{
                        {PitchGateSetting::gate_volts, "Gate level",
                         "The voltage of the gate while a note is held, 1 to 10 V"},
                        {PitchGateSetting::velocity_max_volts, "Vel max",
                         "The voltage velocity 127 sends; velocity 1 sends 0 V"},
                        {PitchGateSetting::retrigger_ms, "Retrigger",
                         "How long the gate drops when a note follows another; 0 turns it off"}}));
            }
            for (const auto& effect : view.effects) {
                cards_.push_back(std::make_unique<EffectCard>(owner, view.target, effect.id));
            }
            for (const auto& device : view.cv_devices) {
                cards_.push_back(std::make_unique<CvCard>(owner, view.target, device));
            }
            for (const auto& device : view.clock_devices) {
                cards_.push_back(std::make_unique<ClockCard>(owner, view.target, device));
            }
        }
        for (auto& card : cards_) {
            addAndMakeVisible(*card);
        }
        update(view);
        layout(getParentWidth());
    }

    void update(const ChainModel::View& view)
    {
        for (auto& card : cards_) {
            card->update(view);
        }
    }

    // Lays the cards out and sizes the strip to hold them, or `at_least` wide.
    void layout(int at_least)
    {
        int x = 1;
        for (auto& card : cards_) {
            card->setBounds(x, 1, card->width(), card_height);
            x += card->width() + gap;
        }
        empty_ = cards_.empty();
        setSize(std::max(at_least, x), card_height + 2);
    }

    void paint(juce::Graphics& g) override
    {
        if (empty_) {
            g.setFont(juce::FontOptions(13.0f));
            g.setColour(juce::Colours::grey);
            g.drawText(hint_, getLocalBounds().reduced(8, 0), juce::Justification::centredLeft,
                       true);
        }
    }

    void set_hint(const juce::String& hint)
    {
        if (hint != hint_) {
            hint_ = hint;
            repaint();
        }
    }

private:
    std::vector<std::unique_ptr<Card>> cards_;
    juce::String hint_;
    bool empty_ = true;
};

// ---- The view ----------------------------------------------------------------

ChainView::ChainView(ChainModel& model, const PluginCatalog& catalog)
    : model_(model),
      catalog_(catalog),
      parameters_(model.parameter_source()),
      strip_(std::make_unique<Strip>())
{
    viewport_.setViewedComponent(strip_.get(), false);
    viewport_.setScrollBarsShown(false, true);
    viewport_.setScrollBarThickness(8);
    viewport_.setWantsKeyboardFocus(false);
    viewport_.setMouseClickGrabsKeyboardFocus(false);
    addAndMakeVisible(viewport_);

    add_effect_.setTooltip("Adds an audio effect at the end of this track's chain");
    add_effect_.onClick = [this] { show_effects(add_effect_); };
    add_cv_.setTooltip("Adds a device that sends a voltage to a CV output");
    add_cv_.onClick = [this] {
        if (view_.shown) {
            done(model_.add_cv_level_device(view_.target));
        }
    };
    add_clock_.setTooltip("Adds a device that sends clock pulses to a CV output");
    add_clock_.onClick = [this] {
        if (view_.shown) {
            done(model_.add_clock_device(view_.target));
        }
    };
    for (auto* button : {&add_effect_, &add_cv_, &add_clock_}) {
        keep_focus_away(*button);
        addAndMakeVisible(*button);
    }
    refresh();
    startTimerHz(refreshes_per_second);
}

ChainView::~ChainView()
{
    stopTimer();
    cancelPendingUpdate();
}

void ChainView::timerCallback()
{
    model_.poll();
    refresh();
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
    if (view.shown != view_.shown || view.target != view_.target) {
        message_.clear(); // what was said was about another track
    }
    view_ = std::move(view);
    add_effect_.setEnabled(view_.shown && view_.takes_effects);
    add_effect_.setTooltip(view_.shown && !view_.takes_effects
                               ? "Audio effects follow the Instrument: choose one first"
                               : "Adds an audio effect at the end of this track's chain");
    add_cv_.setEnabled(view_.shown);
    add_clock_.setEnabled(view_.shown);
    strip_->set_hint(view_.shown ? "No devices yet. Add an audio effect, a CV level device or a clock."
                                 : "");
    const std::string structure = structure_of(view_);
    if (structure != structure_) {
        structure_ = structure;
        strip_->rebuild(*this, view_);
    } else {
        strip_->update(view_);
    }
    repaint();
}

void ChainView::resized()
{
    auto area = getLocalBounds();
    area.removeFromLeft(left_width);
    auto add = area.removeFromRight(add_width);
    add_effect_.setBounds(add.getX() + gap, 4, add_width - 2 * gap, row_height);
    // The two CV devices share the second row.
    auto second = juce::Rectangle<int>(add.getX() + gap, 4 + row_height + gap + 1,
                                       add_width - 2 * gap, row_height);
    add_cv_.setBounds(second.removeFromLeft((second.getWidth() - gap) / 2));
    second.removeFromLeft(gap);
    add_clock_.setBounds(second);
    viewport_.setBounds(area);
    strip_->layout(viewport_.getMaximumVisibleWidth());
}

void ChainView::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.15f));
    auto area = getLocalBounds().reduced(8, 4).withWidth(left_width - 12);
    g.setColour(juce::Colours::lightgrey);
    if (!view_.shown) {
        g.setFont(juce::FontOptions(13.0f));
        g.setColour(juce::Colours::grey);
        g.drawFittedText("Select a track to see its chain.", area, juce::Justification::topLeft, 3);
        return;
    }
    g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
    g.drawText(text_of(view_.track_name), area.removeFromTop(row_height),
               juce::Justification::centredLeft, true);
    g.setFont(juce::FontOptions(12.0f));
    if (!message_.empty()) {
        g.setColour(juce::Colours::orange);
        g.drawFittedText(text_of(message_), area, juce::Justification::topLeft, 3, 1.0f);
    } else {
        g.setColour(juce::Colours::grey);
        g.drawText(view_.takes_instrument ? "MIDI Track" : "Audio Track", area,
                   juce::Justification::topLeft, true);
    }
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
        menu.addItem(text_of(choice.name), true, current, [self, target, choice, chosen] {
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
            menu.addSubMenu(text_of(group.vendor), vendor);
        }
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

void ChainView::show_instruments(juce::Component& under)
{
    if (!view_.shown || !view_.takes_instrument) {
        return;
    }
    // The pitch and gate device (CV-10) is an Instrument too, so it is offered
    // first, ahead of the plugins.
    juce::Component::SafePointer<ChainView> self(this);
    const auto device = [self, target = view_.target,
                         chosen = view_.pitch_gate.has_value()](juce::PopupMenu& menu) {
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
            parameter_window_ = std::make_unique<ParameterWindow>(parameters_);
        }
        const std::string track = view_.shown ? view_.track_name + ": " : std::string{};
        parameter_window_->show_for(parameters_, device, track + title);
    } catch (const std::exception& problem) {
        juce::Logger::writeToLog(juce::String("Parameters: ") + problem.what());
    }
}

void ChainView::show_effects(juce::Component& under)
{
    if (!view_.shown || !view_.takes_effects) {
        return;
    }
    show_plugins(under, view_.target, catalog_.effects(), catalog_.effect_groups(), {},
                 [model = &model_](const ChainModel::Target& target, const PluginChoice& choice) {
                     return model->add_effect(target, choice);
                 });
}

void ChainView::show_names(juce::Component& under, const std::vector<std::string>& names,
                           const std::optional<std::string>& current, const juce::String& none,
                           std::function<std::string(const std::optional<std::string>&)> chosen)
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
        menu.addItem(none, true, !current.has_value(), pick(std::nullopt));
    }
    if (names.empty()) {
        menu.addItem("Nothing to choose from", false, false, [] {});
    }
    for (const std::string& name : names) {
        menu.addItem(text_of(name), true, current == name, pick(name));
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

} // namespace evenflow::app
