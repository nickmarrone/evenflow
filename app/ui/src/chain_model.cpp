// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/chain_model.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace evenflow::app {

namespace {

const char* const track_gone = "That track is no longer in the Project.";
const char* const could_not = "That could not be done to this track.";

template <class Devices>
const auto* device_in(const Devices& devices, engine::DeviceId id)
{
    const auto found = std::ranges::find(devices, id, &Devices::value_type::id);
    return found == devices.end() ? nullptr : &*found;
}

std::string quoted(const std::string& name)
{
    return "\"" + name + "\"";
}

} // namespace

DeviceOutputs device_outputs_of(const AudioSettings& settings)
{
    DeviceOutputs outputs;
    for (const engine::CvOutput& output : settings.cv_outputs()) {
        outputs.cv.push_back({output.name, output.span_volts});
    }
    outputs.midi_ports = settings.midi_outputs;
    return outputs;
}

ChainModel::ChainModel(ProjectSession& session, engine::Engine& engine,
                       const PluginCatalog& catalog, OutputsSource outputs, Clock clock)
    : session_(session),
      engine_(engine),
      catalog_(catalog),
      outputs_(std::move(outputs)),
      clock_(std::move(clock))
{
}

const engine::Track* ChainModel::find(const Target& target) const
{
    if (target.project != session_.generation()) {
        return nullptr;
    }
    const auto& tracks = session_.project().tracks();
    const auto found = std::ranges::find(tracks, target.track, &engine::Track::id);
    return found == tracks.end() ? nullptr : &*found;
}

DeviceOutputs ChainModel::outputs() const
{
    return outputs_ ? outputs_() : DeviceOutputs{};
}

InstrumentStatus ChainModel::status_of(const engine::PluginDevice& device,
                                       const std::vector<engine::DeviceId>& missing,
                                       const std::vector<engine::DeviceId>& loading) const
{
    InstrumentStatus status = catalog_.status_of(device);
    // Installed, and still loading in the background (PLG-13).
    if (status.state == InstrumentStatus::State::ready
        && std::ranges::count(loading, device.id) > 0) {
        status.state = InstrumentStatus::State::loading;
        status.text += " (loading...)";
        return status;
    }
    // Installed, but the engine could not load it (PLG-50).
    if (status.state == InstrumentStatus::State::ready
        && std::ranges::count(missing, device.id) > 0) {
        status.state = InstrumentStatus::State::not_loaded;
        status.text += " (cannot play: it would not load)";
    }
    return status;
}

ChainModel::View ChainModel::view() const
{
    View view;
    const GridModel::Selection selection = session_.grid().selection();
    using Kind = GridModel::Selection::Kind;
    if (selection.kind != Kind::track && selection.kind != Kind::clip
        && selection.kind != Kind::empty_slot) {
        return view;
    }
    const auto& tracks = session_.project().tracks();
    if (selection.track >= tracks.size()) {
        return view;
    }
    const engine::Track& track = tracks[selection.track];
    const DeviceOutputs available = outputs();
    const std::vector<engine::DeviceId> missing = engine_.missing_plugins();
    const std::vector<engine::DeviceId> loading = engine_.loading_plugins();
    const bool midi = track.kind == engine::TrackKind::midi;

    view.shown = true;
    view.target = {session_.generation(), track.id};
    view.track_name = track.name;
    view.takes_instrument = midi;
    if (track.instrument) {
        view.instrument = status_of(*track.instrument, missing, loading);
        view.instrument_enabled = track.instrument->enabled;
        view.instrument_id = track.instrument->plugin_id;
        view.instrument_device = track.instrument->id;
    }

    view.midi_output.shown = midi;
    view.midi_output.in_use = midi && !track.instrument;
    view.midi_output.target = track.midi_output;
    view.midi_output.port_found =
        !track.midi_output
        || std::ranges::find(available.midi_ports, track.midi_output->port)
               != available.midi_ports.end();
    view.midi_ports = available.midi_ports;

    view.takes_effects = !midi || track.instrument.has_value();
    for (const engine::PluginDevice& effect : track.plugin_effects) {
        view.effects.push_back({effect.id, status_of(effect, missing, loading), effect.enabled});
    }

    view.cv_outputs = available.cv;
    for (const engine::CvLevelDevice& device : track.cv_level_devices) {
        CvDeviceView shown;
        shown.id = device.id;
        shown.output = device.output;
        shown.level_volts = device.level_volts;
        if (device.output) {
            const auto output = std::ranges::find(available.cv, *device.output,
                                                  &CvOutputChoice::name);
            shown.output_found = output != available.cv.end();
            if (shown.output_found) {
                shown.span_volts = output->span_volts;
            }
        }
        shown.clipping = std::abs(shown.level_volts) > shown.span_volts;
        shown.control = cv_level_control(shown.span_volts);
        view.cv_devices.push_back(std::move(shown));
    }
    return view;
}

void ChainModel::hand_over()
{
    held_back_ = false;
    handed_over_ = clock_();
    engine_.update(session_.project());
}

void ChainModel::poll()
{
    if (!held_back_ || !handed_over_ || clock_() - *handed_over_ < level_interval) {
        return;
    }
    try {
        hand_over();
    } catch (const std::exception&) {
        held_back_ = false; // the next edit hands over the Project again
    }
}

template <class Make>
std::string ChainModel::edit(const Target& target, std::string name, Make&& make)
{
    const engine::Track* track = find(target);
    if (track == nullptr) {
        return track_gone;
    }
    try {
        bool changed = true;
        std::string message = make(*track, changed);
        if (message.empty() && changed) {
            hand_over();
            session_.history().record(std::move(name));
        }
        return message;
    } catch (const std::exception&) {
        // What the Project refuses is refused here first; this is for what was
        // missed, so that it is a message and not the end of the app.
        return could_not;
    }
}

// ---- Instrument ---------------------------------------------------------------

std::string ChainModel::choose_instrument(const Target& target, const InstrumentChoice& choice)
{
    return edit(target, "Choose Instrument", [&](const engine::Track& track, bool& changed) -> std::string {
        const engine::PluginInfo* plugin = catalog_.find(choice.format, choice.id);
        if (plugin == nullptr) {
            return quoted(choice.name) + " is no longer installed.";
        }
        if (track.instrument && track.instrument->format == choice.format
            && track.instrument->plugin_id == choice.id) {
            changed = false; // already there: nothing to load again
            return {};
        }
        if (track.kind != engine::TrackKind::midi) {
            return "Only a MIDI Track has an Instrument.";
        }
        if (!engine::is_instrument(*plugin)) {
            return quoted(choice.name) + " is not an instrument.";
        }
        (void)session_.project().set_instrument(target.track, *plugin);
        return {};
    });
}

std::string ChainModel::remove_instrument(const Target& target)
{
    return edit(target, "Remove Instrument", [&](const engine::Track& track, bool& changed) -> std::string {
        if (!track.instrument) {
            changed = false;
            return {};
        }
        session_.project().remove_instrument(target.track);
        return {};
    });
}

// ---- Audio effects ------------------------------------------------------------

std::string ChainModel::add_effect(const Target& target, const EffectChoice& choice)
{
    return edit(target, "Add Effect", [&](const engine::Track& track, bool&) -> std::string {
        const engine::PluginInfo* plugin = catalog_.find(choice.format, choice.id);
        if (plugin == nullptr) {
            return quoted(choice.name) + " is no longer installed.";
        }
        if (!engine::is_audio_effect(*plugin)) {
            return quoted(choice.name) + " is not an audio effect.";
        }
        if (track.kind == engine::TrackKind::midi && !track.instrument) {
            return "Audio effects follow the Instrument: give this MIDI Track one first.";
        }
        (void)session_.project().add_plugin_effect(target.track, *plugin);
        return {};
    });
}

std::string ChainModel::remove_effect(const Target& target, engine::DeviceId device)
{
    return edit(target, "Remove Effect", [&](const engine::Track& track, bool&) -> std::string {
        if (device_in(track.plugin_effects, device) == nullptr) {
            return "That effect is no longer on the track.";
        }
        session_.project().remove_plugin_effect(target.track, device);
        return {};
    });
}

std::string ChainModel::move_effect(const Target& target, engine::DeviceId device,
                                    std::size_t index)
{
    return edit(target, "Move Effect", [&](const engine::Track& track, bool& changed) -> std::string {
        const auto found = std::ranges::find(track.plugin_effects, device, &engine::PluginDevice::id);
        if (found == track.plugin_effects.end()) {
            return "That effect is no longer on the track.";
        }
        const auto from = static_cast<std::size_t>(found - track.plugin_effects.begin());
        if (std::min(index, track.plugin_effects.size() - 1) == from) {
            changed = false; // where it is
            return {};
        }
        session_.project().move_plugin_effect(target.track, device, index);
        return {};
    });
}

std::string ChainModel::set_device_enabled(const Target& target, engine::DeviceId device,
                                           bool enabled)
{
    return edit(target, enabled ? "Switch Device On" : "Switch Device Off",
                [&](const engine::Track& track, bool& changed) -> std::string {
        const engine::PluginDevice* found = nullptr;
        if (track.instrument && track.instrument->id == device) {
            found = &*track.instrument;
        } else {
            found = device_in(track.plugin_effects, device);
        }
        if (found == nullptr) {
            return "That device is no longer on the track.";
        }
        if (found->enabled == enabled) {
            changed = false;
            return {};
        }
        session_.project().set_plugin_enabled(target.track, device, enabled);
        return {};
    });
}

// ---- CV level devices ---------------------------------------------------------

ControlSpec ChainModel::cv_level_control(double span_volts)
{
    return ControlSpec{.min = -span_volts,
                       .max = span_volts,
                       .default_value = 0.0,
                       .unit = "V",
                       .decimals = 2};
}

namespace {
const char* const device_gone = "That device is no longer on the track.";
}

std::string ChainModel::add_cv_level_device(const Target& target)
{
    return edit(target, "Add CV Level Device", [&](const engine::Track&, bool&) -> std::string {
        const DeviceOutputs available = outputs();
        std::optional<std::string> output;
        if (!available.cv.empty()) {
            output = available.cv.front().name;
        }
        (void)session_.project().add_cv_level_device(target.track, std::move(output), 0.0);
        return {};
    });
}

std::string ChainModel::remove_cv_level_device(const Target& target, engine::DeviceId device)
{
    return edit(target, "Remove CV Level Device", [&](const engine::Track& track, bool&) -> std::string {
        if (device_in(track.cv_level_devices, device) == nullptr) {
            return device_gone;
        }
        session_.project().remove_cv_level_device(target.track, device);
        return {};
    });
}

std::string ChainModel::set_cv_output(const Target& target, engine::DeviceId device,
                                      const std::optional<std::string>& output)
{
    return edit(target, "Change CV Output", [&](const engine::Track& track, bool& changed) -> std::string {
        const auto* found = device_in(track.cv_level_devices, device);
        if (found == nullptr) {
            return device_gone;
        }
        if (output) {
            const DeviceOutputs available = outputs();
            if (std::ranges::find(available.cv, *output, &CvOutputChoice::name)
                == available.cv.end()) {
                return quoted(*output) + " is not a CV output of the audio device.";
            }
        }
        if (found->output == output) {
            changed = false;
            return {};
        }
        session_.project().set_cv_level_output(target.track, device, output);
        return {};
    });
}

std::string ChainModel::set_cv_level(const Target& target, engine::DeviceId device, double volts,
                                     Gesture gesture)
{
    const engine::Track* track = find(target);
    if (track == nullptr) {
        return track_gone;
    }
    const auto* found = device_in(track->cv_level_devices, device);
    if (found == nullptr) {
        return device_gone;
    }
    if (!std::isfinite(volts)) {
        return "That is not a voltage.";
    }
    try {
        session_.project().set_cv_level(target.track, device, volts);
        if (handed_over_ && clock_() - *handed_over_ < level_interval) {
            held_back_ = true;
        } else {
            hand_over();
        }
        session_.history().record("Change CV Level", gesture);
    } catch (const std::exception&) {
        return could_not;
    }
    return {};
}

// ---- MIDI output --------------------------------------------------------------

std::string ChainModel::set_midi_port(const Target& target, const std::optional<std::string>& port)
{
    return edit(target, "Change MIDI Port", [&](const engine::Track& track, bool& changed) -> std::string {
        if (track.kind != engine::TrackKind::midi) {
            return "Only a MIDI Track has a MIDI output.";
        }
        if (!port) {
            changed = track.midi_output.has_value();
            if (changed) {
                session_.project().set_track_midi_output(target.track, std::nullopt);
            }
            return {};
        }
        const DeviceOutputs available = outputs();
        if (std::ranges::find(available.midi_ports, *port) == available.midi_ports.end()) {
            return quoted(*port) + " is not a MIDI output port of the audio device.";
        }
        if (track.midi_output && track.midi_output->port == *port) {
            changed = false;
            return {};
        }
        // The channel stays when the port changes.
        const std::uint8_t channel =
            track.midi_output ? track.midi_output->channel : engine::MidiOutputTarget::min_channel;
        session_.project().set_track_midi_output(target.track,
                                                 engine::MidiOutputTarget{*port, channel});
        return {};
    });
}

std::string ChainModel::set_midi_channel(const Target& target, int channel)
{
    return edit(target, "Change MIDI Channel", [&](const engine::Track& track, bool& changed) -> std::string {
        if (track.kind != engine::TrackKind::midi) {
            return "Only a MIDI Track has a MIDI output.";
        }
        if (!track.midi_output) {
            return "Choose a MIDI output port first.";
        }
        if (channel < engine::MidiOutputTarget::min_channel
            || channel > engine::MidiOutputTarget::max_channel) {
            return "A MIDI channel is from 1 to 16.";
        }
        if (track.midi_output->channel == channel) {
            changed = false;
            return {};
        }
        session_.project().set_track_midi_output(
            target.track,
            engine::MidiOutputTarget{track.midi_output->port, static_cast<std::uint8_t>(channel)});
        return {};
    });
}

} // namespace evenflow::app
