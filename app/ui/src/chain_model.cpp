// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/chain_model.hpp>

#include <evenflow/app/hardware_cables.hpp>
#include <evenflow/app/held_back_text.hpp>

#include <evenflow/app/plugin_outputs.hpp>

#include <evenflow/app/control_modulation.hpp>

#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/spectrum.hpp>
#include <evenflow/engine/parametric_eq_curve.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <iterator>
#include <span>
#include <utility>

namespace evenflow::app {

namespace {

const char* const track_gone = "That track is no longer in the Project.";
const char* const could_not = "That could not be done to this track.";

const char* const effect_gone = "That effect is no longer in the chain.";
const char* const layer_gone = "That Layer is no longer in the chain.";
const char* const stack_gone = "That Stack is no longer in the chain.";
const char* const one_instrument =
    "A chain has one Instrument: it is copied with its track or Layer.";

// A Stack and the Layer of it on the way to a chain.
using PathPart = std::pair<const engine::StackDevice*, const engine::Layer*>;

// The Stacks and Layers from `devices` down to the Layer `wanted`, outermost
// first; false if it is not there.
bool path_to(const std::vector<engine::Device>& devices, engine::LayerId wanted,
             std::vector<PathPart>& path)
{
    for (const engine::Device& device : devices) {
        const auto* const stack = std::get_if<engine::StackDevice>(&device);
        if (stack == nullptr) {
            continue;
        }
        for (const engine::Layer& layer : stack->layers) {
            path.emplace_back(stack, &layer);
            if (layer.id == wanted || path_to(layer.devices, wanted, path)) {
                return true;
            }
            path.pop_back();
        }
    }
    return false;
}

std::vector<PathPart> path_in(const engine::Track& track, engine::LayerId wanted)
{
    std::vector<PathPart> path;
    if (wanted != engine::LayerId{}) {
        (void)path_to(track.devices, wanted, path);
    }
    return path;
}
// Why a track takes no audio effect; empty if it does.
std::string effects_refused(const engine::Track& track)
{
    if (track.has_sound()) {
        return {};
    }
    return track.pitch_gate() != nullptr
               ? "The pitch and gate device makes no audio for an effect to change."
               : "Audio effects follow the Instrument: give this MIDI Track one first.";
}

// The same for a built-in one, which may be a MIDI effect: `takes_notes` is then why it can be
// none, or empty.
std::string effect_refused(const engine::Track& track, engine::EffectKind kind,
                           const std::string& takes_notes)
{
    return engine::effect_type(kind).notes ? takes_notes : effects_refused(track);
}

const char* const no_pitch_gate = "That track has no pitch and gate device.";

std::string quoted(const std::string& name)
{
    return "\"" + name + "\"";
}

} // namespace

DevicePorts device_ports_of(const AudioSettings& settings)
{
    DevicePorts ports;
    for (const engine::CvOutput& output : settings.cv_outputs()) {
        CvOutputChoice& choice = ports.cv.emplace_back(output.name, output.span_volts);
        for (const engine::PitchTable& table : output.pitch_tables) {
            choice.pitch_tables.push_back(table.name);
        }
    }
    ports.midi_outputs = settings.midi_outputs;
    ports.midi_inputs = settings.midi_inputs;
    return ports;
}

double ChainModel::PitchGateView::value(PitchGateSetting setting) const noexcept
{
    switch (setting) {
    case PitchGateSetting::reference_note:
        return reference_note;
    case PitchGateSetting::transpose:
        return transpose;
    case PitchGateSetting::fine_tune:
        return fine_tune_cents;
    case PitchGateSetting::bend_range:
        return bend_range;
    case PitchGateSetting::gate_volts:
        return gate_volts;
    case PitchGateSetting::retrigger_ms:
        return retrigger_ms;
    case PitchGateSetting::velocity_max_volts:
        return velocity_max_volts;
    }
    return 0.0;
}

ChainModel::ChainModel(ProjectSession& session, engine::Engine& engine,
                       const PluginCatalog& catalog, PortsSource ports)
    : session_(session),
      engine_(engine),
      catalog_(catalog),
      ports_(std::move(ports))
{
}

const engine::Track* ChainModel::find(const Target& target) const
{
    if (target.project != session_.generation()) {
        return nullptr;
    }
    if (target.track == engine::main_track) {
        return &session_.project().main();
    }
    const auto& tracks = session_.project().tracks();
    const auto found = std::ranges::find(tracks, target.track, &engine::Track::id);
    return found == tracks.end() ? nullptr : &*found;
}

DevicePorts ChainModel::ports() const
{
    return ports_ ? ports_() : DevicePorts{};
}

InstrumentStatus ChainModel::status_of(const engine::PluginDevice& device,
                                       const std::vector<engine::DeviceId>& missing,
                                       const std::vector<engine::DeviceId>& loading,
                                       const std::vector<engine::DeviceId>& crashed) const
{
    InstrumentStatus status = catalog_.status_of(device);
    // It did play, whatever the catalogue says of it by now (PLG-12).
    if (std::ranges::count(crashed, device.id) > 0) {
        status.state = InstrumentStatus::State::crashed;
        status.text = device.name + " (crashed: silent until reloaded)";
        return status;
    }
    if (status.state == InstrumentStatus::State::ready && !engine_.prepared()) {
        status.state = InstrumentStatus::State::no_audio;
        status.text += " (not loaded: there is no audio device)";
        return status;
    }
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

namespace {

// The names of the pitch tables of the output called `output`.
std::vector<std::string> tables_of(const DevicePorts& available,
                                   const std::optional<std::string>& output)
{
    const auto there = output ? std::ranges::find(available.cv, *output, &CvOutputChoice::name)
                              : available.cv.end();
    return there != available.cv.end() ? there->pitch_tables : std::vector<std::string>();
}

} // namespace

ChainModel::CvOutputView ChainModel::output_among(const DevicePorts& available,
                                                  const std::optional<std::string>& name)
{
    CvOutputView output{.name = name};
    if (name) {
        const auto there = std::ranges::find(available.cv, *name, &CvOutputChoice::name);
        output.found = there != available.cv.end();
        if (output.found) {
            output.span_volts = there->span_volts;
        }
    }
    return output;
}

ChainModel::DynamicsReadings
ChainModel::poll_dynamics(const engine::EffectDevice& effect) const
{
    double input_db = -std::numeric_limits<double>::infinity();
    double reduction_db = 0.0;
    if (const auto reading = engine_.effect_readings(effect.id)) {
        input_db = reading->input_db;
        reduction_db = reading->reduction_db;
    }
    const auto found = std::ranges::find(reading_histories_, effect.id, &ReadingHistory::id);
    ReadingHistory& history =
        found != reading_histories_.end()
            ? *found
            : reading_histories_.emplace_back(ReadingHistory{.id = effect.id});
    history.values[history.next] = reduction_db;
    history.next = (history.next + 1) % dynamics_history_length;
    DynamicsReadings view{.input_db = input_db, .reduction_db = reduction_db};
    view.history.resize(dynamics_history_length);
    for (std::size_t n = 0; n < dynamics_history_length; ++n) {
        view.history[n] = history.values[(history.next + n) % dynamics_history_length];
    }
    return view;
}

std::vector<engine::PluginOutput> ChainModel::untaken_outputs(engine::DeviceId device) const
{
    const std::size_t count = engine_.plugins().outputs(device).size();
    std::vector<engine::PluginOutput> untaken;
    for (std::uint32_t number = 1; number <= count; ++number) {
        const engine::PluginOutput output{device, number};
        if (std::ranges::none_of(session_.project().tracks(), [&output](const engine::Track& t) {
                return t.audio_input.output == output;
            })) {
            untaken.push_back(output);
        }
    }
    return untaken;
}

ChainModel::OutputsView ChainModel::outputs_of(engine::DeviceId device) const
{
    OutputsView view;
    for (const std::string& name : engine_.plugins().outputs(device)) {
        const engine::PluginOutput output{device, static_cast<std::uint32_t>(++view.count)};
        const auto& tracks = session_.project().tracks();
        const auto taker = std::ranges::find_if(tracks, [&output](const engine::Track& track) {
            return track.audio_input.output == output;
        });
        view.untaken += taker == tracks.end() ? 1U : 0U;
        view.each.push_back({.name = name, .track = taker != tracks.end() ? taker->name : ""});
    }
    return view;
}

ChainModel::SidechainView ChainModel::sidechain_of(const engine::PluginDevice& device) const
{
    return sidechain_of(device.id, device.sidechain,
                        device.sidechain.source || engine_.plugins().takes_sidechain(device.id));
}

ChainModel::SidechainView ChainModel::sidechain_of(engine::DeviceId device,
                                                   const engine::Sidechain& sidechain,
                                                   bool shown) const
{
    SidechainView view{.shown = shown,
                       .source = sidechain.source,
                       .tap = sidechain.tap,
                       .gain = MixerModel::control_from_volume(sidechain.gain_db)};
    if (sidechain.source) {
        view.track = session_.project().track(*sidechain.source).name;
        view.listening = engine_.sidechain_listened_to() == device;
        view.late = engine_.sidechain_is_late(device);
    }
    return view;
}

ChainModel::EffectView ChainModel::view_of(const engine::EffectDevice& effect) const
{
    const engine::EffectType& type = engine::effect_type(effect.effect);
    EffectView view{.id = effect.id,
                    .status = {InstrumentStatus::State::ready, std::string(type.name)},
                    .enabled = effect.enabled,
                    .built_in = true,
                    .kind = effect.effect};
    if (type.sidechain) {
        view.sidechain = sidechain_of(effect.id, effect.sidechain, true);
    }
    view.settings = settings_of(effect);
    if (type.hardware) {
        view.hardware = hardware_of(effect);
        if (!view.hardware->missing.empty()) {
            view.status.state = InstrumentStatus::State::not_found;
            view.status.text += " (" + view.hardware->missing + ")";
        }
    }
    if (shows_dynamics(effect.effect) || shows_level(effect.effect)) {
        view.dynamics = poll_dynamics(effect);
    }
    if (effect.effect == engine::EffectKind::parametric_eq) {
        view.parametric_eq = picture_of_parametric_eq(effect);
    }
    if (type.notes) {
        view.notes = engine_.midi_effect_notes(effect.id).value_or(MidiNotesView{});
    }
    return view;
}

std::vector<std::size_t>
ChainModel::settings_shown(engine::EffectKind kind, const std::vector<EffectSettingView>& settings)
{
    using Kind = engine::EffectKind;
    const auto value = [&settings](std::size_t setting) { return settings[setting].value; };
    const auto on = [&value](std::size_t setting) { return value(setting) >= 0.5; };
    // The settings of a scale, from `first` on, which the pitches of the user's own end.
    const auto of_scale = [&](std::size_t n, std::size_t first) {
        using S = engine::EffectScaleSetting;
        return n < first + S::own
               || value(first + S::name) >= static_cast<double>(engine::named_scales().size());
    };
    const auto shows = [&](std::size_t n) {
        switch (kind) {
        case Kind::note_length: {
            using S = engine::NoteLengthSetting;
            const auto unit = static_cast<std::size_t>(value(S::unit));
            return n == S::unit || n == S::at_release || n == S::note + unit;
        }
        case Kind::arpeggiator: {
            using S = engine::ArpeggiatorSetting;
            return n < S::first_step && n != (on(S::unit) ? S::note : S::milliseconds)
                   && (n != S::steps || on(S::pattern));
        }
        case Kind::chord: {
            using S = engine::ChordSetting;
            if (n >= S::scale) {
                return on(S::in_scale) && of_scale(n, S::scale);
            }
            if (n < S::first_note) {
                return true;
            }
            // The notes there are, and the switch of one more.
            const std::size_t note = (n - S::first_note) / S::note_values;
            const bool is_switch = (n - S::first_note) % S::note_values == S::note_on;
            return on(S::of_note(note, S::note_on))
                   || (is_switch && (note == 0 || on(S::of_note(note - 1, S::note_on))));
        }
        case Kind::scale: return n < engine::ScaleSetting::scale || of_scale(n, engine::ScaleSetting::scale);
        case Kind::random: {
            using S = engine::NoteRandomSetting;
            return n < S::scale || (on(S::in_scale) && of_scale(n, S::scale));
        }
        case Kind::velocity: {
            using S = engine::VelocitySetting;
            return n == S::mode || (n == S::value) == on(S::mode);
        }
        case Kind::classic_filter:
            return engine::classic_filter_has(
                static_cast<std::size_t>(value(engine::ClassicFilterSetting::character)), n);
        default: return true;
        }
    };
    std::vector<std::size_t> all;
    for (std::size_t n = 0; n < settings.size(); ++n) {
        if (shows(n)) {
            all.push_back(n);
        }
    }
    return all;
}

std::vector<ChainModel::EffectSettingView>
ChainModel::settings_of(const engine::EffectDevice& effect) const
{
    const engine::EffectType& type = engine::effect_type(effect.effect);
    std::vector<EffectSettingView> settings;
    for (std::size_t n = 0; n < type.settings.size(); ++n) {
        const engine::EffectSetting& setting = type.settings[n];
        const engine::EffectSettingDestination destination{effect.id, n};
        EffectSettingView shown{.name = std::string(setting.name),
                                .type = setting.type,
                                .control = effect_setting_control(setting),
                                .choices = {},
                                .value = control_from_effect_setting(setting, effect.values[n]),
                                .modulatable = setting.modulated,
                                .modulation =
                                    control_modulation(session_.project(), engine_, destination)
                                        .in_units([&setting](double value) {
                                            return control_from_effect_setting(setting, value);
                                        }),
                                .starts_group = setting.starts_group};
        for (const engine::EffectSettingChoice& choice : setting.choices) {
            shown.choices.emplace_back(choice.name);
        }
        shown.value = shown.modulation.shown(shown.value);
        if (type.hardware && setting.key == "time" && engine_.device_rate() > 0) {
            shown.control.per_sample = 1000.0 / engine_.device_rate(); // HWD-8
        }
        settings.push_back(std::move(shown));
    }
    return settings;
}

ChainModel::HardwareView ChainModel::hardware_of(const engine::Device& device) const
{
    HardwareThere there = hardware_there(engine_);
    HardwareView view{.id = engine::id_of(device), .missing = missing_cables(device, there)};
    if (const auto* const effect = std::get_if<engine::EffectDevice>(&device)) {
        view.sends_midi = engine::effect_type(effect->effect).instrument;
        view.sends_sound = !view.sends_midi;
        view.output = effect->cables.output;
        view.shared = shared_cables(session_.project(), engine_, *effect);
        view.midi_port = effect->cables.midi_port;
        view.channel = effect->cables.channel;
        view.input = effect->cables.input;
        view.settings = settings_of(*effect);
    } else if (const auto* const gates = std::get_if<engine::PitchGateDevice>(&device)) {
        view.input = gates->audio_input;
        view.settings = settings_of(engine::audio_input_of(*gates));
    }
    if (const engine::Outboard* const outboard =
            engine::outboard_of(device, engine_.connections().outboards, engine_.connections().cv_outputs,
                                engine_.connections().hardware_outputs)) {
        view.outboard = outboard->name;
    }
    view.measures = measured_ && measured_->second == view.id;
    view.midi_ports = std::move(there.midi_ports);
    const auto input = std::ranges::find(engine_.connections().hardware_inputs,
                                         view.input.value_or(""),
                                         &engine::HardwareInput::name);
    if (input != engine_.connections().hardware_inputs.end() && engine_.device_rate() > 0) {
        view.trip_ms = 1000.0 * static_cast<double>(input->trip_frames)
                       / static_cast<double>(engine_.device_rate());
    }
    view.inputs = std::move(there.inputs);
    view.outputs = std::move(there.outputs);
    view.output_users = output_users(session_.project(), engine_, view.id);
    return view;
}

ChainModel::ParametricEqPictureView
ChainModel::picture_of_parametric_eq(const engine::EffectDevice& effect) const
{
    ParametricEqPictureView picture{.frequencies = picture_frequencies(eq_picture_points)};
    const std::span<const double> values = effect.values;
    picture.bands.resize(engine::ParametricEqSetting::band_count);
    for (std::size_t band = 0; band < picture.bands.size(); ++band) {
        for (const double hz : picture.frequencies) {
            picture.bands[band].push_back(engine::parametric_eq_band_db(values, band, hz));
        }
    }
    for (const double hz : picture.frequencies) {
        picture.sum.push_back(engine::parametric_eq_db(values, hz));
    }
    if (band_device_ == effect.id) {
        picture.listening = band_listened_;
    }

    // The spectrum: read again when new sound has come, and falling away while
    // none does, so it neither flickers nor stays when the sound stops.
    const auto found = std::ranges::find(spectra_, effect.id, &ShownSpectrum::id);
    ShownSpectrum& shown = found != spectra_.end()
                               ? *found
                               : spectra_.emplace_back(ShownSpectrum{.id = effect.id});
    std::vector<double> heard(eq_picture_points, spectrum_floor_db);
    std::vector<float> sound(eq_spectrum_frames);
    if (const auto read = engine_.effect_sound(effect.id, shown.of, sound);
        read && read->written != shown.written && read->sample_rate > 0.0) {
        heard = spectrum_db(sound, read->sample_rate, picture.frequencies);
        shown.written = read->written;
    }
    if (shown.levels.size() != heard.size()) {
        shown.levels = std::move(heard);
    } else {
        for (std::size_t n = 0; n < heard.size(); ++n) {
            shown.levels[n] = std::max(
                {heard[n], shown.levels[n] - eq_spectrum_fall_db, spectrum_floor_db});
        }
    }
    picture.spectrum_of = shown.of;
    picture.spectrum = shown.levels;
    return picture;
}

ChainModel::View ChainModel::view() const
{
    View view;
    const GridModel::Selection selection = session_.grid().selection();
    using Kind = GridModel::Selection::Kind;
    const bool main = selection.kind == Kind::main;
    if (!main && selection.kind != Kind::track && selection.kind != Kind::clip
        && selection.kind != Kind::empty_slot) {
        return view;
    }
    const auto& tracks = session_.project().tracks();
    if (!main && selection.track >= tracks.size()) {
        return view;
    }
    const engine::Track& track = main ? session_.project().main() : tracks[selection.track];
    const DevicePorts available = ports();
    const std::vector<engine::DeviceId> missing = engine_.plugins().missing();
    const std::vector<engine::DeviceId> loading = engine_.plugins().loading_devices();
    const std::vector<engine::DeviceId> crashed = engine_.plugins().crashed();
    const bool midi = track.kind == engine::TrackKind::midi;
    // The Layer shown, if it is in this track; its chain takes the track's place.
    const std::vector<PathPart> path = path_in(track, shown_layer_);
    const engine::Layer* const layer = path.empty() ? nullptr : path.back().second;
    const std::vector<engine::Device>& chain = layer == nullptr ? track.devices : layer->devices;

    view.shown = true;
    view.target = {session_.generation(), track.id, layer == nullptr ? engine::LayerId{} : layer->id};
    if (layer != nullptr) {
        view.path.push_back({.name = track.name, .layer = {}});
        for (const auto& [stack, step] : path) {
            view.path.push_back({.name = stack->name + ": " + step->name,
                                 .layer = step->id,
                                 .stack = stack->name,
                                 .layer_name = step->name});
        }
        const engine::StackDevice& stack = *path.back().first;
        StackView shown{.id = stack.id,
                        .name = stack.name,
                        .layers = {},
                        .has_note_zones = stack.role == engine::StackRole::instrument,
                        .selector = stack.selector,
                        .selector_modulation =
                            control_modulation(session_.project(), engine_,
                                               engine::LayerSelectorDestination{stack.id})};
        for (const engine::Layer& each : stack.layers) {
            const auto modulation = [&](engine::LayerSetting setting) {
                return control_modulation(session_.project(), engine_,
                                          engine::LayerSettingDestination{each.id, setting});
            };
            shown.layers.push_back({.id = each.id,
                                    .name = each.name,
                                    .colour = each.colour,
                                    .volume_db = each.strip.volume_db,
                                    .pan = each.strip.pan,
                                    .mute = each.strip.mute,
                                    .solo = each.strip.solo,
                                    .shown = each.id == layer->id,
                                    .zones = each.zones,
                                    .selector_zone = each.selector,
                                    .volume_modulation = modulation(engine::LayerSetting::volume),
                                    .pan_modulation = modulation(engine::LayerSetting::pan),
                                    .mute_modulation = modulation(engine::LayerSetting::mute)});
        }
        view.stack = std::move(shown);
    }
    view.track_name = track.name;
    view.is_group = track.kind == engine::TrackKind::group;
    view.is_return = track.kind == engine::TrackKind::return_track;
    view.is_midi = midi;
    view.takes_instrument = instrument_refused(track, view.target.layer).empty();
    const engine::Device* const in_position = instrument_of(track, view.target.layer);
    if (const auto* const instrument = std::get_if<engine::PluginDevice>(in_position)) {
        view.instrument = status_of(*instrument, missing, loading, crashed);
        view.instrument_enabled = instrument->enabled;
        view.instrument_in_b = instrument->in_b;
        view.instrument_id = instrument->plugin_id;
        view.instrument_device = instrument->id;
        view.instrument_outputs = outputs_of(instrument->id);
        view.instrument_sidechain = sidechain_of(*instrument);
    }

    if (const auto* const hardware = std::get_if<engine::EffectDevice>(in_position)) {
        view.hardware = hardware_of(*in_position);
        std::string name(engine::effect_type(hardware->effect).name);
        view.instrument =
            view.hardware->missing.empty()
                ? InstrumentStatus{InstrumentStatus::State::ready, std::move(name)}
                : InstrumentStatus{InstrumentStatus::State::not_found,
                                   name + " (" + view.hardware->missing + ")"};
        view.instrument_enabled = hardware->enabled;
        view.instrument_in_b = hardware->in_b;
        view.instrument_device = hardware->id;
    }

    view.cv_outputs = available.cv;
    const auto output_of = [&available](const std::optional<std::string>& name) {
        return output_among(available, name);
    };
    if (const auto* const pitch_gate = std::get_if<engine::PitchGateDevice>(in_position)) {
        const engine::PitchGateDevice& device = *pitch_gate;
        PitchGateView shown;
        shown.id = device.id;
        for (std::size_t n = 0; n < device.voices.size(); ++n) {
            const engine::PitchGateVoiceOutputs& voice = device.voices[n];
            shown.voices.push_back(
                {.pitch = output_of(voice.pitch),
                 .gate = output_of(voice.gate),
                 .velocity = output_of(voice.velocity),
                 .pressure = output_of(voice.pressure),
                 .slide = output_of(voice.slide),
                 .pitch_modulation = control_modulation(
                     session_.project(), engine_, engine::VoicePitchDestination{device.id, n})});
            PitchGateVoiceView& made = shown.voices.back();
            made.table = voice.pitch_table;
            made.tables = tables_of(available, voice.pitch);
            made.table_found =
                !voice.pitch_table
                || std::ranges::find(made.tables, *voice.pitch_table) != made.tables.end();
        }
        shown.allocation = device.allocation;
        shown.reference_note = device.reference_note;
        shown.transpose = device.transpose;
        shown.fine_tune_cents = device.fine_tune_cents;
        shown.bend_range = device.bend_range;
        shown.gate_volts = device.gate_volts;
        shown.retrigger_ms = device.retrigger_ms;
        shown.velocity_max_volts = device.velocity_max_volts;
        view.pitch_gate = std::move(shown);
        view.hardware = hardware_of(*in_position);
    }

    view.midi_input.shown = midi && layer == nullptr;
    view.midi_input.source = track.midi_input;
    view.midi_input.port_found =
        !track.midi_input.port
        || std::ranges::find(available.midi_inputs, *track.midi_input.port)
               != available.midi_inputs.end();
    view.midi_input_ports = available.midi_inputs;
    view.midi_input.waits = held_back_text(engine_, session_.project(), track.id);
    view.midi_input.as_heard = track.placed_as_heard;
    if (track.midi_input.track) {
        view.midi_input.track = session_.project().track(*track.midi_input.track).name;
    }

    view.midi_output.shown = midi && layer == nullptr;
    view.midi_output.in_use = midi && !engine::instrument_position_taken(track.devices);
    view.midi_output.target = track.midi_output;
    view.midi_output.port_found =
        !track.midi_output || track.midi_output->track
        || std::ranges::find(available.midi_outputs, track.midi_output->port)
               != available.midi_outputs.end();
    view.midi_output_ports = available.midi_outputs;
    if (track.midi_output && track.midi_output->track) {
        view.midi_output.track = session_.project().track(*track.midi_output->track).name;
    }

    view.takes_effects = track.has_sound() || layer != nullptr;
    for (const engine::Device& device : chain) {
        if (view.hardware && &device == in_position) {
            continue; // it is the Instrument
        }
        if (const auto* const own = std::get_if<engine::EffectDevice>(&device)) {
            view.effects.push_back(view_of(*own));
            view.effects.back().in_b = own->in_b;
            view.midi_effects += engine::is_midi_effect(device) ? 1U : 0U;
        } else if (const auto* const stack = std::get_if<engine::StackDevice>(&device)) {
            EffectView shown{.id = stack->id,
                             .status = {.state = InstrumentStatus::State::ready,
                                        .text = stack->name},
                             .enabled = stack->enabled};
            shown.stack = true;
            for (const engine::Layer& each : stack->layers) {
                shown.layers.push_back(each.id);
            }
            if (&device == in_position) {
                view.instrument_stack = std::move(shown);
            } else {
                view.effects.push_back(std::move(shown));
            }
        } else if (engine::is_audio_effect(device)) {
            const auto& plugin = std::get<engine::PluginDevice>(device);
            view.effects.push_back({.id = plugin.id,
                                    .status = status_of(plugin, missing, loading, crashed),
                                    .enabled = plugin.enabled,
                                    .outputs = outputs_of(plugin.id),
                                    .sidechain = sidechain_of(plugin),
                                    .in_b = plugin.in_b});
        }
    }

    view.selected = selected_in(chain);
    view.takes_cv_devices = !main;
    for (const engine::Device& each : chain) {
        const auto* const level = std::get_if<engine::CvLevelDevice>(&each);
        if (level == nullptr) {
            continue;
        }
        const engine::CvLevelDevice& device = *level;
        CvDeviceView shown;
        shown.id = device.id;
        shown.level_volts = device.level_volts;
        shown.plays_sound = device.plays_sound;
        shown.output = output_of(device.output);
        shown.modulation = control_modulation(session_.project(), engine_,
                                              engine::CvLevelDestination{device.id});
        // While it is driven, its own level plays no part.
        shown.clipping =
            (!shown.modulation.driven && std::abs(shown.level_volts) > shown.output.span_volts)
            || engine_.cv_level_clipping(device.id);
        shown.control = cv_level_control(shown.output.span_volts);
        view.cv_devices.push_back(std::move(shown));
    }
    for (const engine::Device& each : chain) {
        const auto* const clock = std::get_if<engine::ClockDevice>(&each);
        if (clock == nullptr) {
            continue;
        }
        const engine::ClockDevice& device = *clock;
        ClockView shown;
        shown.id = device.id;
        shown.pulses_per_quarter = device.pulses_per_quarter;
        shown.width_mode = device.width_mode;
        shown.width_percent = device.width_percent;
        shown.width_ms = device.width_ms;
        shown.output = output_of(device.output);
        shown.clipping = engine::ClockDevice::high_volts > shown.output.span_volts;
        shown.width_control = clock_width_control(device.width_mode);
        shown.reset = output_of(device.reset_output);
        shown.run = output_of(device.run_output);
        shown.reset_width_ms = device.reset_width_ms;
        shown.reset_or_run_clipping =
            engine::ClockDevice::high_volts
            > std::min(shown.reset.span_volts, shown.run.span_volts);
        view.clock_devices.push_back(std::move(shown));
    }
    return view;
}

const std::vector<engine::Device>& ChainModel::chain_of(const engine::Track& track,
                                                        engine::LayerId layer)
{
    const engine::Layer* const shown =
        layer != engine::LayerId{} ? engine::find_layer(track.devices, layer) : nullptr;
    return shown != nullptr ? shown->devices : track.devices;
}

const engine::Device* ChainModel::instrument_of(const engine::Track& track, engine::LayerId layer)
{
    return engine::instrument_in(chain_of(track, layer));
}

std::string ChainModel::instrument_refused(const engine::Track& track, engine::LayerId layer)
{
    if (track.kind != engine::TrackKind::midi) {
        return "Only a MIDI Track has an Instrument.";
    }
    const std::vector<PathPart> path = path_in(track, layer);
    return path.empty() || path.back().first->role == engine::StackRole::instrument
               ? std::string{}
               : "An Effect Stack holds no Instrument.";
}

std::string ChainModel::midi_effects_refused(const engine::Track& track, engine::LayerId layer)
{
    return instrument_refused(track, layer).empty()
               ? std::string{}
               : "MIDI effects stand before an Instrument: on a MIDI Track, or in a Layer of its "
                 "Instrument Stack.";
}

template <class Make>
std::string ChainModel::edit(const Target& target, EditName name, Make&& make, Gesture gesture,
                             Delivery delivery)
{
    const engine::Track* track = find(target);
    if (track == nullptr) {
        return track_gone;
    }
    if (target.layer != engine::LayerId{} && path_in(*track, target.layer).empty()) {
        return layer_gone;
    }
    try {
        return session_.editor().edit(
            std::move(name), [&]() -> std::string { return make(*track); }, gesture, delivery);
    } catch (const std::exception&) {
        // What the Project refuses is refused here first; this is for what was
        // missed, so that it is a message and not the end of the app.
        return could_not;
    }
}

template <class Kind, class Change>
std::string ChainModel::change_device(const Target& target, engine::DeviceId device,
                                      EditName name, Change&& change, const char* gone,
                                      Gesture gesture, Delivery delivery)
{
    return edit(
        target, std::move(name),
        [&](const engine::Track& track) -> std::string {
            const Kind* const now = track.device<Kind>(device);
            if (now == nullptr) {
                return gone;
            }
            Kind changed = *now;
            if (std::string refused = change(changed); !refused.empty()) {
                return refused;
            }
            if (changed != *now) {
                session_.project().change_device<Kind>(
                    target.track, device, [&](Kind& kept) { kept = std::move(changed); });
            }
            return {};
        },
        gesture, delivery);
}

template <class Kind>
std::string ChainModel::remove_device(const Target& target, engine::DeviceId device,
                                      EditName name, const char* gone)
{
    return edit(target, std::move(name), [&](const engine::Track& track) -> std::string {
        if (track.device<Kind>(device) == nullptr) {
            return gone;
        }
        session_.project().remove_device(target.track, device);
        return {};
    });
}

std::string ChainModel::send_to(std::optional<std::string>& output,
                                const std::optional<std::string>& chosen) const
{
    if (chosen) {
        const DevicePorts available = ports();
        if (std::ranges::find(available.cv, *chosen, &CvOutputChoice::name)
            == available.cv.end()) {
            return quoted(*chosen) + " is not a Hardware CV out of the audio device.";
        }
    }
    output = chosen;
    return {};
}

std::optional<std::string> ChainModel::cv_output(std::size_t index) const
{
    const DevicePorts available = ports();
    return index < available.cv.size() ? std::optional(available.cv[index].name) : std::nullopt;
}

// ---- Instrument ---------------------------------------------------------------

std::string ChainModel::choose_instrument(const Target& target, const InstrumentChoice& choice)
{
    return edit(target, "Choose Instrument", [&](const engine::Track& track) -> std::string {
        const engine::PluginInfo* plugin = catalog_.find(choice.format, choice.id);
        if (plugin == nullptr) {
            return quoted(choice.name) + " is no longer installed.";
        }
        const auto* const now =
            std::get_if<engine::PluginDevice>(instrument_of(track, target.layer));
        if (now != nullptr && now->format == choice.format && now->plugin_id == choice.id) {
            return {}; // already there: nothing to load again
        }
        if (std::string refused = instrument_refused(track, target.layer); !refused.empty()) {
            return refused;
        }
        if (!engine::is_instrument(*plugin)) {
            return quoted(choice.name) + " is not an instrument.";
        }
        (void)add_to_chain(target, engine::PluginDevice{.role = engine::PluginRole::instrument,
                                                        .format = plugin->format,
                                                        .plugin_id = plugin->id,
                                                        .name = plugin->name});
        return {};
    });
}

std::string ChainModel::remove_instrument(const Target& target)
{
    return edit(target, "Remove Instrument", [&](const engine::Track& track) -> std::string {
        const engine::Device* const now = instrument_of(track, target.layer);
        if (std::get_if<engine::PluginDevice>(now) != nullptr
            || std::get_if<engine::EffectDevice>(now) != nullptr) {
            session_.project().remove_device(target.track, engine::id_of(*now));
        }
        return {};
    });
}

// ---- Hardware Devices -----------------------------------------------------------

std::string ChainModel::choose_hardware_instrument(const Target& target)
{
    return edit(target, "Choose Hardware Instrument",
                [&](const engine::Track& track) -> std::string {
        if (std::string refused = instrument_refused(track, target.layer); !refused.empty()) {
            return refused;
        }
        if (std::get_if<engine::EffectDevice>(instrument_of(track, target.layer)) != nullptr) {
            return {}; // already there
        }
        auto device = engine::EffectDevice::of(engine::EffectKind::hardware_instrument);
        if (!engine_.connections().midi_outputs.empty()) {
            device.cables.midi_port = engine_.connections().midi_outputs.front().name;
        }
        (void)add_to_chain(target, std::move(device));
        return {};
    });
}

std::string ChainModel::set_hardware_port(const Target& target, engine::DeviceId device,
                                          const std::optional<std::string>& port)
{
    return change_device<engine::EffectDevice>(
        target, device, played("Change MIDI Port"),
        [&](engine::EffectDevice& changed) -> std::string {
            changed.cables.midi_port = port;
            return {};
        },
        device_gone);
}

std::string ChainModel::set_hardware_channel(const Target& target, engine::DeviceId device,
                                             int channel)
{
    return change_device<engine::EffectDevice>(
        target, device, played("Change MIDI Channel"),
        [&](engine::EffectDevice& changed) -> std::string {
            if (channel < 1 || channel > 16) {
                return "A MIDI channel is from 1 to 16.";
            }
            changed.cables.channel = static_cast<std::uint8_t>(channel);
            return {};
        },
        device_gone);
}

std::string ChainModel::set_hardware_input(const Target& target, engine::DeviceId device,
                                           const std::optional<std::string>& input)
{
    const EditName name = played("Change Audio Input");
    const engine::Track* const track = find(target);
    if (track != nullptr && track->device<engine::PitchGateDevice>(device) != nullptr) {
        return change_device<engine::PitchGateDevice>(
            target, device, name,
            [&](engine::PitchGateDevice& changed) -> std::string {
                changed.audio_input = input;
                return {};
            },
            device_gone);
    }
    return change_device<engine::EffectDevice>(
        target, device, name,
        [&](engine::EffectDevice& changed) -> std::string {
            changed.cables.input = input;
            return {};
        },
        device_gone);
}

std::string ChainModel::set_hardware_output(const Target& target, engine::DeviceId device,
                                            const std::optional<std::string>& output)
{
    if (output) {
        const std::vector<engine::HardwareOutput>& outputs = engine_.connections().hardware_outputs;
        const auto found = std::ranges::find(outputs, *output, &engine::HardwareOutput::name);
        if (found == outputs.end()) {
            return quoted(*output) + " is not there.";
        }
        const std::string user = output_users(session_.project(), engine_, device)
            [static_cast<std::size_t>(found - outputs.begin())];
        if (!user.empty()) {
            return quoted(*output) + " is used by " + user + ". The gear would hear both.";
        }
    }
    return change_device<engine::EffectDevice>(
        target, device, played("Change Audio Output"),
        [&](engine::EffectDevice& changed) -> std::string {
            changed.cables.output = output;
            return {};
        },
        device_gone);
}

engine::GearLevels ChainModel::gear_levels(engine::DeviceId device)
{
    return engine_.gear_levels(device);
}

std::string ChainModel::measure_time(const Target& target, engine::DeviceId device)
{
    const engine::Track* const track = find(target);
    const engine::Device* const found = track != nullptr ? track->device(device) : nullptr;
    if (found == nullptr) {
        return device_gone;
    }
    const HardwareView cables = hardware_of(*found);
    if (!cables.missing.empty()) {
        return "It cannot be measured: " + cables.missing + ".";
    }
    if (!cables.input || (cables.sends_midi && !cables.midi_port)
        || (cables.sends_sound && !cables.output)) {
        return "Choose where it sends to and where its sound comes in first.";
    }
    if (cables.outboard) {
        return "The time of the Outboard \"" + *cables.outboard + "\" is used for it.";
    }
    if (engine_.transport().state().playing) {
        return "Stop the transport to measure.";
    }
    const bool begun = cables.sends_sound
                           ? engine_.begin_click_test(*cables.output, *cables.input)
                           : engine_.begin_answer_test(target.track, *cables.input);
    if (!begun) {
        return "It cannot be measured now.";
    }
    measured_.emplace(target, device);
    return {};
}

std::optional<std::string> ChainModel::poll_measured()
{
    using State = engine::AnswerTest::State;
    if (!measured_ || engine_.answer_test().state() == State::running) {
        return std::nullopt;
    }
    const auto [target, device] = *measured_;
    measured_.reset();
    if (engine_.answer_test().state() != State::done) {
        return "Measuring was stopped. Nothing is changed.";
    }
    const std::optional<std::uint32_t> frames = engine_.answer_test().frames();
    if (!frames) {
        return "Nothing came back within a second, or it was too soft to tell from the noise. "
               "Nothing is changed.";
    }
    const engine::Track* const track = find(target);
    const engine::Device* const found = track != nullptr ? track->device(device) : nullptr;
    const HardwareView cables = found != nullptr ? hardware_of(*found) : HardwareView{};
    const auto input = std::ranges::find(engine_.connections().hardware_inputs,
                                         cables.input.value_or(""),
                                         &engine::HardwareInput::name);
    if (input == engine_.connections().hardware_inputs.end() || engine_.device_rate() == 0) {
        return device_gone;
    }
    const std::size_t which = cables.sends_sound ? engine::HardwareEffectSetting::time
                                                 : engine::HardwareInstrumentSetting::time;
    const engine::EffectSetting& time =
        engine::effect_type(cables.sends_sound ? engine::EffectKind::hardware_effect
                                               : engine::EffectKind::hardware_instrument)
            .settings[which];
    const double ms = 1000.0
                      * static_cast<double>(std::int64_t{*frames} - input->trip_frames)
                      / static_cast<double>(engine_.device_rate());
    if (ms < time.min || ms > time.max) {
        return "The gear took " + std::to_string(std::lround(ms))
               + " ms, which is more than Time can be. Nothing is changed.";
    }
    std::string refused = set_effect_setting(target, device, which, ms);
    if (!refused.empty()) {
        return refused;
    }
    std::array<char, 48> told{};
    (void)std::snprintf(told.data(), told.size(), "The gear takes %.1f ms.", ms);
    return told.data();
}

// ---- Pitch and gate device ----------------------------------------------------

ControlSpec ChainModel::pitch_gate_control(PitchGateSetting setting)
{
    using Device = engine::PitchGateDevice;
    switch (setting) {
    case PitchGateSetting::reference_note:
        return {.min = 0.0,
                .max = Device::max_reference_note,
                .default_value = Device::default_reference_note,
                .unit = {},
                .decimals = 0,
                .notes = true};
    case PitchGateSetting::transpose:
        return {.min = -Device::max_transpose,
                .max = Device::max_transpose,
                .default_value = 0.0,
                .unit = "st",
                .decimals = 0};
    case PitchGateSetting::fine_tune:
        return {.min = -Device::max_fine_tune_cents,
                .max = Device::max_fine_tune_cents,
                .default_value = 0.0,
                .unit = "ct",
                .decimals = 1};
    case PitchGateSetting::bend_range:
        return {.min = 0.0,
                .max = Device::max_bend_range,
                .default_value = Device::default_bend_range,
                .unit = "st",
                .decimals = 1};
    case PitchGateSetting::gate_volts:
        return {.min = Device::min_gate_volts,
                .max = Device::max_gate_volts,
                .default_value = Device::default_gate_volts,
                .unit = "V",
                .decimals = 2};
    case PitchGateSetting::retrigger_ms:
        return {.min = 0.0,
                .max = Device::max_retrigger_ms,
                .default_value = Device::default_retrigger_ms,
                .unit = "ms",
                .decimals = 1};
    case PitchGateSetting::velocity_max_volts:
        return {.min = Device::min_velocity_max_volts,
                .max = Device::max_velocity_max_volts,
                .default_value = Device::default_velocity_max_volts,
                .unit = "V",
                .decimals = 2};
    }
    return {};
}

std::string ChainModel::choose_pitch_gate_device(const Target& target)
{
    return edit(target, "Choose Pitch and Gate Device",
                [&](const engine::Track& track) -> std::string {
        if (std::string refused = instrument_refused(track, target.layer); !refused.empty()) {
            return refused;
        }
        if (std::get_if<engine::PitchGateDevice>(instrument_of(track, target.layer)) != nullptr) {
            return {}; // already there
        }
        // A first device is worth hearing at once: pitch and gate on the first
        // two CV outputs.
        engine::PitchGateDevice device;
        device.voices.front().pitch = cv_output(0);
        device.voices.front().gate = cv_output(1);
        (void)add_to_chain(target, std::move(device));
        return {};
    });
}

std::string ChainModel::remove_pitch_gate_device(const Target& target)
{
    return edit(target, "Remove Pitch and Gate Device",
                [&](const engine::Track& track) -> std::string {
        const engine::Device* const now = instrument_of(track, target.layer);
        if (std::get_if<engine::PitchGateDevice>(now) != nullptr) {
            session_.project().remove_device(target.track, engine::id_of(*now));
        }
        return {};
    });
}

namespace {
const char* name_of(PitchGateSetting setting)
{
    switch (setting) {
    case PitchGateSetting::reference_note:
        return "Change Reference Note";
    case PitchGateSetting::transpose:
        return "Change Transpose";
    case PitchGateSetting::fine_tune:
        return "Change Fine Tune";
    case PitchGateSetting::bend_range:
        return "Change Bend Range";
    case PitchGateSetting::gate_volts:
        return "Change Gate Level";
    case PitchGateSetting::retrigger_ms:
        return "Change Retrigger Gap";
    case PitchGateSetting::velocity_max_volts:
        return "Change Velocity Maximum";
    }
    return "Change Pitch and Gate Device";
}
} // namespace

engine::DeviceId ChainModel::pitch_gate_of(const Target& target) const
{
    const std::optional<engine::PitchGateDevice> device = pitch_gate(target);
    return device ? device->id : engine::DeviceId{};
}

std::string ChainModel::set_pitch_gate_output(const Target& target, std::size_t voice,
                                              PitchGateOutput which,
                                              const std::optional<std::string>& output)
{
    return change_device<engine::PitchGateDevice>(
        target, pitch_gate_of(target), played("Change Pitch Gate Output"),
        [&](engine::PitchGateDevice& device) -> std::string {
            if (voice >= device.voices.size()) {
                return "That device has no voice " + std::to_string(voice + 1) + ".";
            }
            return send_to(device.voices[voice].*which, output);
        },
        no_pitch_gate);
}

std::string ChainModel::set_pitch_tables(const Target& target,
                                         const std::vector<VoiceTable>& tables)
{
    return change_device<engine::PitchGateDevice>(
        target, pitch_gate_of(target), played("Change Pitch Table"),
        [&](engine::PitchGateDevice& device) -> std::string {
            for (const auto& [voice, table] : tables) {
                if (voice >= device.voices.size()) {
                    return "That device has no voice " + std::to_string(voice + 1) + ".";
                }
                const auto there = tables_of(ports(), device.voices[voice].pitch);
                if (table && std::ranges::find(there, *table) == there.end()) {
                    return "That output has no pitch table " + quoted(*table) + ".";
                }
                device.voices[voice].pitch_table = table;
            }
            return {};
        },
        no_pitch_gate);
}

std::string ChainModel::follow_pitch_table(const std::string& output, const std::string& from,
                                           const std::string& to)
{
    engine::Project& project = session_.project();
    return session_.editor().edit(played("Rename Pitch Table"), [&]() -> std::string {
        for (const engine::Track& track : project.tracks()) {
            std::vector<engine::PitchGateDevice> changed;
            engine::for_each_device(track.devices, [&](const engine::Device& each) {
                const auto* const device = std::get_if<engine::PitchGateDevice>(&each);
                if (device == nullptr) {
                    return;
                }
                engine::PitchGateDevice renamed = *device;
                for (engine::PitchGateVoiceOutputs& voice : renamed.voices) {
                    if (voice.pitch == output && voice.pitch_table == from) {
                        voice.pitch_table = to;
                    }
                }
                if (renamed != *device) {
                    changed.push_back(std::move(renamed));
                }
            });
            for (engine::PitchGateDevice& device : changed) {
                const engine::DeviceId id = device.id;
                project.change_device<engine::PitchGateDevice>(
                    track.id, id, [&](engine::PitchGateDevice& kept) { kept = std::move(device); });
            }
        }
        return {};
    });
}

std::optional<engine::PitchGateDevice> ChainModel::pitch_gate(const Target& target) const
{
    const engine::Track* const track = find(target);
    const auto* const device =
        track != nullptr
            ? std::get_if<engine::PitchGateDevice>(instrument_of(*track, target.layer))
            : nullptr;
    return device != nullptr ? std::optional(*device) : std::nullopt;
}

std::string ChainModel::set_pitch_gate_voices(const Target& target, std::size_t count)
{
    return change_device<engine::PitchGateDevice>(
        target, pitch_gate_of(target), played("Change Voices"),
        [&](engine::PitchGateDevice& device) -> std::string {
            if (count < 1 || count > engine::PitchGateDevice::max_voices) {
                return "A pitch and gate device has 1 to "
                       + std::to_string(engine::PitchGateDevice::max_voices) + " voices.";
            }
            device.voices.resize(count);
            return {};
        },
        no_pitch_gate);
}

std::string ChainModel::set_voice_allocation(const Target& target,
                                             engine::VoiceAllocation allocation)
{
    return change_device<engine::PitchGateDevice>(
        target, pitch_gate_of(target), played("Change Voice Allocation"),
        [&](engine::PitchGateDevice& device) {
            device.allocation = allocation;
            return std::string{};
        },
        no_pitch_gate);
}

std::string ChainModel::set_pitch_gate_setting(const Target& target, PitchGateSetting setting,
                                               double value, Gesture gesture)
{
    return change_device<engine::PitchGateDevice>(
        target, pitch_gate_of(target), played(name_of(setting)),
        [&](engine::PitchGateDevice& device) -> std::string {
            if (!std::isfinite(value)) {
                return "That is not a number.";
            }
            // As the slider holds it: within the range, and whole where it
            // counts whole numbers.
            const ControlSpec spec = pitch_gate_control(setting);
            value = std::clamp(value, spec.min, spec.max);
            if (spec.decimals == 0) {
                value = std::round(value);
            }
            switch (setting) {
            case PitchGateSetting::reference_note:
                device.reference_note = static_cast<std::uint8_t>(value);
                break;
            case PitchGateSetting::transpose:
                device.transpose = static_cast<int>(value);
                break;
            case PitchGateSetting::fine_tune:
                device.fine_tune_cents = value;
                break;
            case PitchGateSetting::bend_range:
                device.bend_range = value;
                break;
            case PitchGateSetting::gate_volts:
                device.gate_volts = value;
                break;
            case PitchGateSetting::retrigger_ms:
                device.retrigger_ms = value;
                break;
            case PitchGateSetting::velocity_max_volts:
                device.velocity_max_volts = value;
                break;
            }
            return {};
        },
        no_pitch_gate, gesture, Delivery::every(level_interval));
}

// ---- Audio effects ------------------------------------------------------------

std::string ChainModel::add_effect(const Target& target, const EffectChoice& choice)
{
    return edit(target, "Add Effect", [&](const engine::Track& track) -> std::string {
        const engine::PluginInfo* plugin = catalog_.find(choice.format, choice.id);
        if (plugin == nullptr) {
            return quoted(choice.name) + " is no longer installed.";
        }
        if (!engine::is_audio_effect(*plugin)) {
            return quoted(choice.name) + " is not an audio effect.";
        }
        if (std::string refused = effects_refused(track); !refused.empty()) {
            return refused;
        }
        (void)add_to_chain(target, engine::PluginDevice{.role = engine::PluginRole::effect,
                                                        .format = plugin->format,
                                                        .plugin_id = plugin->id,
                                                        .name = plugin->name});
        return {};
    });
}

std::string ChainModel::add_effect(const Target& target, engine::EffectKind kind)
{
    return edit(target, "Add Effect", [&](const engine::Track& track) -> std::string {
        if (std::string refused =
                effect_refused(track, kind, midi_effects_refused(track, target.layer));
            !refused.empty()) {
            return refused;
        }
        (void)add_to_chain(
            target, engine::EffectDevice::of(kind, track.kind == engine::TrackKind::return_track));
        return {};
    });
}

std::string ChainModel::set_effect_setting(const Target& target, engine::DeviceId device,
                                           std::size_t setting, double value, Gesture gesture)
{
    const engine::EffectSettingDestination destination{device, setting};
    const engine::EffectSetting* const changed = session_.project().effect_setting(destination);
    if (changed == nullptr) {
        return effect_gone;
    }
    if (!std::isnan(value)
        && take_over(session_.project(), engine_, destination,
                     effect_setting_from_control(*changed, value))) {
        return {};
    }
    // The audio input of a pitch and gate device (HWD-2).
    const engine::Track* const track = find(target);
    if (track != nullptr && track->device<engine::PitchGateDevice>(device) != nullptr) {
        const bool gain = setting == engine::HardwareInstrumentSetting::gain;
        return change_device<engine::PitchGateDevice>(
            target, device, played("Change " + std::string(changed->name)),
            [&](engine::PitchGateDevice& gates) -> std::string {
                if (std::isnan(value)) {
                    return "That is not a value.";
                }
                (gain ? gates.input_gain_db : gates.input_time_ms) =
                    effect_setting_from_control(*changed, value);
                return {};
            },
            effect_gone, gesture, Delivery::every(level_interval));
    }
    return change_device<engine::EffectDevice>(
        target, device, played("Change " + std::string(changed->name)),
        [&](engine::EffectDevice& effect) -> std::string {
            if (std::isnan(value)) {
                return "That is not a value.";
            }
            effect.values[setting] = effect_setting_from_control(*changed, value);
            return {};
        },
        effect_gone, gesture);
}

std::string ChainModel::set_band(const Target& target, engine::DeviceId device,
                                 std::size_t band, std::optional<double> frequency,
                                 std::optional<double> gain, std::optional<double> q,
                                 Gesture gesture)
{
    using Setting = engine::ParametricEqSetting;
    if (band >= Setting::band_count) {
        return "That EQ has no such band.";
    }
    const engine::Track* const track = find(target);
    const auto* const effect =
        track != nullptr ? track->device<engine::EffectDevice>(device) : nullptr;
    if (effect == nullptr || effect->effect != engine::EffectKind::parametric_eq) {
        return effect_gone;
    }
    return change_device<engine::EffectDevice>(
        target, device, played("Change Band " + std::to_string(band + 1)),
        [&](engine::EffectDevice& changed) -> std::string {
            if (std::isnan(frequency.value_or(0.0)) || std::isnan(gain.value_or(0.0))
                || std::isnan(q.value_or(0.0))) {
                return "That is not a value.";
            }
            const std::span<const engine::EffectSetting> settings =
                engine::effect_type(engine::EffectKind::parametric_eq).settings;
            const auto type = static_cast<std::size_t>(
                std::lround(changed.values[Setting::band(band, Setting::type)]));
            const bool has_gain = type == engine::ParametricEqTypes::bell
                                  || type == engine::ParametricEqTypes::low_shelf
                                  || type == engine::ParametricEqTypes::high_shelf;
            const auto set = [&](Setting::Field field, double value) {
                const std::size_t index = Setting::band(band, field);
                const engine::EffectSetting& setting = settings[index];
                const double wanted = std::clamp(value, setting.min, setting.max);
                if (!take_over(session_.project(), engine_,
                               engine::EffectSettingDestination{device, index}, wanted)) {
                    changed.values[index] = wanted;
                }
            };
            // What drives whether it is on goes on doing so.
            const engine::EffectSettingDestination on{device, Setting::band(band, Setting::on)};
            if (!session_.project().amounts_to(on).range) {
                changed.values[on.setting] = 1.0;
            }
            if (frequency) {
                set(Setting::frequency, *frequency);
            }
            if (gain && has_gain) {
                set(Setting::gain, *gain);
            }
            if (q) {
                set(Setting::q, *q);
            }
            return {};
        },
        effect_gone, gesture);
}

std::string ChainModel::show_spectrum_of(const Target& target, engine::DeviceId device,
                                         engine::EffectSignal where)
{
    const engine::Track* const track = find(target);
    const auto* const effect =
        track != nullptr ? track->device<engine::EffectDevice>(device) : nullptr;
    if (effect == nullptr || effect->effect != engine::EffectKind::parametric_eq) {
        return effect_gone;
    }
    const auto found = std::ranges::find(spectra_, device, &ShownSpectrum::id);
    ShownSpectrum& shown =
        found != spectra_.end() ? *found : spectra_.emplace_back(ShownSpectrum{.id = device});
    if (shown.of != where) {
        shown = ShownSpectrum{.id = device, .of = where};
    }
    return {};
}

std::string ChainModel::listen_to_band(const Target& target, engine::DeviceId device,
                                       std::optional<std::size_t> band)
{
    const engine::Track* const track = find(target);
    const auto* const effect =
        track != nullptr ? track->device<engine::EffectDevice>(device) : nullptr;
    if (effect == nullptr || effect->effect != engine::EffectKind::parametric_eq) {
        return effect_gone;
    }
    if (band && *band >= engine::ParametricEqSetting::band_count) {
        return "That EQ has no such band.";
    }
    if (band || band_device_ == device) {
        engine_.listen_to_band(device, band);
        band_device_ = band ? device : engine::DeviceId{};
        band_listened_ = band;
    }
    return {};
}

ControlSpec ChainModel::effect_setting_control(const engine::EffectSetting& setting)
{
    using Type = engine::EffectSetting::Type;
    const bool level = setting.type == Type::decibels;
    ControlSpec spec{.min = level ? MixerModel::volume_floor_db : setting.min,
                     .max = setting.max,
                     .default_value = control_from_effect_setting(setting, setting.initial),
                     .unit = std::string(setting.share ? "%" : setting.unit),
                     .decimals = setting.share ? 0 : setting.decimals,
                     .min_text = level ? "-inf" : "",
                     .share = setting.share};
    switch (setting.curve) {
    case engine::EffectSetting::Curve::linear: break;
    case engine::EffectSetting::Curve::logarithmic:
        spec.curve = ControlSpec::Curve::logarithmic;
        break;
    case engine::EffectSetting::Curve::cubic:
        spec.curve = ControlSpec::Curve::cubic;
        break;
    case engine::EffectSetting::Curve::centred_cubic:
        spec.curve = ControlSpec::Curve::centred_cubic;
        break;
    }
    return spec;
}

double ChainModel::control_from_effect_setting(const engine::EffectSetting& setting,
                                               double value) noexcept
{
    return setting.type == engine::EffectSetting::Type::decibels
               ? MixerModel::control_from_volume(value)
               : value;
}

double ChainModel::effect_setting_from_control(const engine::EffectSetting& setting,
                                               double value) noexcept
{
    using Type = engine::EffectSetting::Type;
    if (setting.type == Type::decibels) {
        return MixerModel::volume_from_control(std::min(value, setting.max));
    }
    const double held = std::clamp(value, setting.min, setting.max);
    return setting.type == Type::number ? held : std::round(held);
}

std::string ChainModel::remove_effect(const Target& target, engine::DeviceId device)
{
    return edit(target, "Remove Effect", [&](const engine::Track& track) -> std::string {
        const engine::Device* const effect = track.device(device);
        if (effect == nullptr
            || !(engine::is_audio_effect(*effect) || engine::is_midi_effect(*effect))) {
            return effect_gone;
        }
        session_.project().remove_device(target.track, device);
        return {};
    });
}

std::string ChainModel::move_effect(const Target& target, engine::DeviceId device,
                                    std::size_t index)
{
    return edit(target, "Move Effect", [&](const engine::Track& track) -> std::string {
        const std::vector<PathPart> path = path_in(track, target.layer);
        const std::vector<engine::Device>& chain =
            path.empty() ? track.devices : path.back().second->devices;
        std::vector<engine::DeviceId> effects;
        for (const engine::Device& one : chain) {
            if (engine::is_audio_effect(one) || engine::is_midi_effect(one)) {
                effects.push_back(engine::id_of(one));
            }
        }
        if (std::ranges::find(effects, device) == effects.end()) {
            return effect_gone;
        }
        const engine::DeviceId there = effects[std::min(index, effects.size() - 1)];
        if (there == device) {
            return {}; // where it is
        }
        // The other kinds of Device may stand between the effects: it takes the
        // place in the chain of the effect that is there now.
        const auto place = std::ranges::find(chain, there, engine::id_of);
        session_.project().move_device(target.track, device,
                                       static_cast<std::size_t>(place - chain.begin()));
        return {};
    });
}

// ---- Stacks --------------------------------------------------------------------

engine::DeviceId ChainModel::add_to_chain(const Target& target, engine::Device device,
                                          bool as_given)
{
    engine::Project& project = session_.project();
    const std::optional<engine::Preset> preset =
        !as_given && default_preset_ && engine::has_presets(device)
            ? default_preset_(engine::preset_kind(device))
            : std::nullopt;
    const engine::DeviceId id = target.layer == engine::LayerId{}
                                    ? project.add_device(target.track, std::move(device))
                                    : project.add_device_to_layer(target.layer, std::move(device));
    if (preset) {
        try {
            start_with_preset(project, engine_.plugins(), id, *preset);
        } catch (const std::invalid_argument&) {
            // Such as a Stack with something that does not go here: a plain one, then.
        }
    }
    return id;
}

void ChainModel::show_first_layer(engine::TrackId track, engine::DeviceId stack)
{
    engine::Project& project = session_.project();
    const auto& layers = project.track_with(stack)->device<engine::StackDevice>(stack)->layers;
    // One made from the default has its Layers.
    shown_layer_ = layers.empty() ? project.add_layer(track, stack) : layers.front().id;
}

std::string ChainModel::add_preset(const Target& target, const engine::Preset& preset)
{
    return edit(target, "Add From Preset", [&](const engine::Track&) -> std::string {
        const std::string refused = put_copies(
            target, preset.content, {std::get<engine::DeviceId>(preset.what)}, std::nullopt,
            states_in(preset));
        return refused.empty() ? refused : "That preset does not go in this chain.";
    });
}

std::string ChainModel::add_built_in_preset(const Target& target, engine::EffectKind kind,
                                            const engine::BuiltInPreset& preset)
{
    return edit(target, "Add From Preset", [&](const engine::Track& track) -> std::string {
        if (std::string refused =
                effect_refused(track, kind, midi_effects_refused(track, target.layer));
            !refused.empty()) {
            return refused;
        }
        engine::EffectDevice effect =
            engine::EffectDevice::of(kind, track.kind == engine::TrackKind::return_track);
        effect.values = engine::settings_of(kind, preset, effect.values);
        (void)add_to_chain(target, std::move(effect), true);
        return {};
    });
}

std::string ChainModel::add_effect_stack(const Target& target)
{
    return edit(target, "Add Effect Stack", [&](const engine::Track& track) -> std::string {
        if (std::string refused = effects_refused(track); !refused.empty()) {
            return refused;
        }
        const engine::DeviceId stack = add_to_chain(target, engine::StackDevice::of(engine::StackRole::effect));
        show_first_layer(target.track, stack);
        return {};
    });
}

std::string ChainModel::add_instrument_stack(const Target& target)
{
    return edit(target, "Add Instrument Stack", [&](const engine::Track& track) -> std::string {
        if (std::string refused = instrument_refused(track, target.layer); !refused.empty()) {
            return refused;
        }
        const engine::DeviceId stack =
            add_to_chain(target, engine::StackDevice::of(engine::StackRole::instrument));
        show_first_layer(target.track, stack);
        return {};
    });
}

std::string ChainModel::remove_instrument_stack(const Target& target)
{
    return edit(target, "Remove Instrument Stack", [&](const engine::Track& track) -> std::string {
        const engine::Device* const now = instrument_of(track, target.layer);
        if (std::get_if<engine::StackDevice>(now) != nullptr) {
            session_.project().remove_device(target.track, engine::id_of(*now));
        }
        return {};
    });
}

void ChainModel::go_to(engine::DeviceId device)
{
    shown_layer_ = {};
    const engine::Project& project = session_.project();
    const engine::Track* const track = project.track_with(device);
    if (track != nullptr) {
        engine::for_each_layer(track->devices, [&](const engine::StackDevice&,
                                                   const engine::Layer& layer) {
            if (std::ranges::find(layer.devices, device, engine::id_of) != layer.devices.end()) {
                shown_layer_ = layer.id;
            }
        });
    }
    selected_from_ = selected_to_ = device;
}

void ChainModel::select_device(engine::DeviceId device, bool extend)
{
    if (extend && selected_from_ != engine::DeviceId{}) {
        selected_to_ = device;
        return;
    }
    const bool only_one = selected_from_ == device && selected_to_ == device;
    selected_from_ = selected_to_ = only_one ? engine::DeviceId{} : device;
}

std::vector<engine::DeviceId>
ChainModel::selected_in(const std::vector<engine::Device>& chain) const
{
    const auto place = [&chain](engine::DeviceId device) {
        return std::ranges::find(chain, device, engine::id_of) - chain.begin();
    };
    const auto [first, last] = std::minmax({place(selected_from_), place(selected_to_)});
    std::vector<engine::DeviceId> devices;
    if (static_cast<std::size_t>(last) < chain.size()) {
        for (auto at = first; at <= last; ++at) {
            devices.push_back(engine::id_of(chain[static_cast<std::size_t>(at)]));
        }
    }
    return devices;
}

std::string ChainModel::stack_selected(const Target& target)
{
    return edit(target, "Stack Devices", [&](const engine::Track& track) -> std::string {
        const std::vector<engine::DeviceId> devices = selected_in(chain_of(track, target.layer));
        if (devices.empty()) {
            return "Select the devices to stack first: click one, then Shift-click another.";
        }
        const engine::DeviceId stack =
            session_.project().stack_devices(target.track, devices.front(), devices.back());
        selected_from_ = selected_to_ = stack;
        return {};
    });
}

std::string ChainModel::duplicate_stack(const Target& target, engine::DeviceId stack)
{
    return edit(target, "Duplicate Stack", [&](const engine::Track& track) -> std::string {
        const auto* const found = track.device<engine::StackDevice>(stack);
        if (found == nullptr) {
            return stack_gone;
        }
        if (found->role != engine::StackRole::effect) {
            return one_instrument;
        }
        return put_copies(target, session_.project(), {stack}, stack,
                          states_now(engine_.plugins()));
    });
}

std::string ChainModel::duplicate_selected(const Target& target)
{
    return edit(target, "Duplicate Devices", [&](const engine::Track& track) -> std::string {
        const std::vector<engine::DeviceId> devices = selected_in(chain_of(track, target.layer));
        if (devices.empty()) {
            return "Select the devices to duplicate first: click one, then Shift-click another.";
        }
        if (std::ranges::any_of(devices, [&track](engine::DeviceId device) {
                return engine::takes_instrument_position(*track.device(device));
            })) {
            return one_instrument;
        }
        return put_copies(target, session_.project(), devices, devices.back(),
                          states_now(engine_.plugins()));
    });
}

std::string ChainModel::remove_selected(const Target& target)
{
    const engine::Track* const now = find(target);
    const bool several = now != nullptr && selected_in(chain_of(*now, target.layer)).size() > 1;
    return edit(target, several ? "Remove Devices" : "Remove Device",
                [&](const engine::Track& track) -> std::string {
                    const std::vector<engine::DeviceId> devices =
                        selected_in(chain_of(track, target.layer));
                    if (devices.empty()) {
                        return "Select the devices to delete first: click one, then Shift-click "
                               "another.";
                    }
                    for (const engine::DeviceId device : devices) {
                        session_.project().remove_device(target.track, device);
                    }
                    return {};
                });
}

std::string ChainModel::paste_devices(const Target& target, const engine::Project& from,
                                      const std::vector<engine::DeviceId>& devices,
                                      const PluginStateOf& state_of)
{
    return edit(target, devices.size() > 1 ? "Paste Devices" : "Paste Device",
                [&](const engine::Track& track) -> std::string {
                    const auto selected = selected_in(chain_of(track, target.layer));
                    return put_copies(target, from, devices,
                                      selected.empty() ? std::nullopt
                                                       : std::optional(selected.back()),
                                      state_of);
                });
}

std::string ChainModel::put_copies(const Target& target, const engine::Project& from,
                                   const std::vector<engine::DeviceId>& devices,
                                   std::optional<engine::DeviceId> after,
                                   const PluginStateOf& state_of)
{
    engine::Project& project = session_.project();
    const auto layer =
        target.layer != engine::LayerId{} ? std::optional(target.layer) : std::nullopt;
    std::vector<engine::DeviceId> copies;
    try {
        copies = project.paste_devices(from, devices, target.track, layer, after);
    } catch (const std::invalid_argument&) {
        return "What was copied does not go in this chain.";
    }
    for (std::size_t n = 0; n < copies.size(); ++n) {
        start_copies(engine_.plugins(), {*from.track_with(devices[n])->device(devices[n])},
                     {*project.track_with(copies[n])->device(copies[n])}, state_of);
    }
    selected_from_ = copies.front();
    selected_to_ = copies.back();
    return {};
}

std::string ChainModel::paste_layer(const Target& target, const engine::Project& from,
                                    engine::LayerId layer, const PluginStateOf& state_of)
{
    return edit(target, "Paste Layer", [&](const engine::Track& track) -> std::string {
        const auto path = path_in(track, target.layer);
        if (path.empty()) {
            return "Open the Stack to paste the Layer into first.";
        }
        engine::Project& project = session_.project();
        engine::LayerId copy{};
        try {
            copy = project.paste_layer(from, layer, path.back().first->id, target.layer);
        } catch (const std::invalid_argument&) {
            return "That Layer does not go in this Stack.";
        }
        start_copies(engine_.plugins(), from.layer(layer)->devices, project.layer(copy)->devices,
                     state_of);
        shown_layer_ = copy;
        return {};
    });
}

std::string ChainModel::unstack(const Target& target, engine::DeviceId stack)
{
    return edit(target, "Unstack", [&](const engine::Track& track) -> std::string {
        const auto* const found = track.device<engine::StackDevice>(stack);
        if (found == nullptr) {
            return stack_gone;
        }
        if (found->layers.size() != 1) {
            return "Only a Stack with one Layer can be unstacked.";
        }
        session_.project().unstack(target.track, stack);
        return {};
    });
}

std::string ChainModel::add_layer(const Target& target, engine::DeviceId stack)
{
    return edit(target, "Add Layer", [&](const engine::Track& track) -> std::string {
        if (track.device<engine::StackDevice>(stack) == nullptr) {
            return stack_gone;
        }
        shown_layer_ = session_.project().add_layer(target.track, stack);
        return {};
    });
}

std::string ChainModel::remove_layer(const Target& target, engine::LayerId layer)
{
    return edit(target, "Remove Layer", [&](const engine::Track& track) -> std::string {
        const std::vector<PathPart> path = path_in(track, layer);
        if (path.empty()) {
            return layer_gone;
        }
        // What is shown next, if it was this Layer or one inside it: a Layer beside
        // it, or else the chain that holds its Stack.
        if (const std::vector<PathPart> shown = path_in(track, shown_layer_);
            shown.size() >= path.size() && shown[path.size() - 1].second->id == layer) {
            const auto& layers = path.back().first->layers;
            const auto at = std::ranges::find(layers, layer, &engine::Layer::id);
            shown_layer_ = std::next(at) != layers.end() ? std::next(at)->id
                           : at != layers.begin()       ? std::prev(at)->id
                           : path.size() > 1            ? path[path.size() - 2].second->id
                                                        : engine::LayerId{};
        }
        session_.project().remove_layer(layer);
        return {};
    });
}

std::string ChainModel::duplicate_layer(const Target& target, engine::LayerId layer)
{
    return edit(target, "Duplicate Layer", [&](const engine::Track& track) -> std::string {
        if (path_in(track, layer).empty()) {
            return layer_gone;
        }
        engine::Project& project = session_.project();
        shown_layer_ = project.duplicate_layer(layer);
        start_copies(engine_.plugins(), project.layer(layer)->devices,
                     project.layer(shown_layer_)->devices, states_now(engine_.plugins()));
        return {};
    });
}

std::string ChainModel::move_layer(const Target& target, engine::LayerId layer, std::size_t index)
{
    return edit(target, "Move Layer", [&](const engine::Track& track) -> std::string {
        if (path_in(track, layer).empty()) {
            return layer_gone;
        }
        session_.project().move_layer(layer, index);
        return {};
    });
}

// ---- Names, and other chains ----------------------------------------------------

std::string ChainModel::own_name(engine::DeviceId device) const
{
    const engine::Track* const track = session_.project().track_with(device);
    return track != nullptr ? engine::own_name_of(*track->device(device)) : std::string();
}

std::string ChainModel::rename_device(const Target& target, engine::DeviceId device,
                                      const std::string& name)
{
    return edit(target, "Rename Device", [&](const engine::Track& track) -> std::string {
        if (track.device(device) == nullptr) {
            return device_gone;
        }
        const auto first = name.find_first_not_of(" \t");
        session_.project().rename_device(
            device, first == std::string::npos
                        ? std::string()
                        : name.substr(first, name.find_last_not_of(" \t") - first + 1));
        return {};
    });
}

std::string ChainModel::move_refused(engine::DeviceId device, const Target& to) const
{
    const engine::Track* const from = session_.project().track_with(device);
    const engine::Track* const track = find(to);
    if (from == nullptr) {
        return device_gone;
    }
    if (track == nullptr) {
        return track_gone;
    }
    const engine::Device& moved = *from->device(device);
    if (to.layer != engine::LayerId{}) {
        const std::vector<PathPart> path = path_in(*track, to.layer);
        if (path.empty()) {
            return layer_gone;
        }
        if (std::ranges::any_of(path, [device](const PathPart& part) {
                return part.first->id == device;
            })) {
            return "A Stack does not go into itself.";
        }
    }
    if (std::ranges::count(chain_of(*track, to.layer), device, engine::id_of) > 0) {
        return "It is in that chain already.";
    }
    if (engine::takes_instrument_position(moved)) {
        return instrument_refused(*track, to.layer);
    }
    if (engine::is_midi_effect(moved)) {
        return midi_effects_refused(*track, to.layer);
    }
    if (engine::is_audio_effect(moved)) {
        return to.layer != engine::LayerId{} ? std::string() : effects_refused(*track);
    }
    return track->kind == engine::TrackKind::audio || track->kind == engine::TrackKind::midi
               ? std::string()
               : "A device that sends CV goes on an Audio or a MIDI Track.";
}

std::string ChainModel::move_device(engine::DeviceId device, const Target& to)
{
    return edit(to, "Move Device", [&](const engine::Track&) -> std::string {
        if (std::string refused = move_refused(device, to); !refused.empty()) {
            return refused;
        }
        session_.project().move_device_to(
            device, to.track,
            to.layer != engine::LayerId{} ? std::optional(to.layer) : std::nullopt, std::nullopt);
        return {};
    });
}

std::vector<ChainModel::Elsewhere> ChainModel::elsewhere_for(engine::DeviceId device) const
{
    std::vector<Elsewhere> all;
    const auto offer = [&](const engine::Track& track, engine::LayerId layer, std::string name) {
        const Target to{.project = session_.generation(), .track = track.id, .layer = layer};
        if (move_refused(device, to).empty()) {
            all.push_back({to, std::move(name)});
        }
    };
    const auto look = [&](const engine::Track& track, const std::string& name) {
        offer(track, {}, name);
        engine::for_each_device(track.devices, [&](const engine::Device& each) {
            if (const auto* const stack = std::get_if<engine::StackDevice>(&each)) {
                for (const engine::Layer& layer : stack->layers) {
                    offer(track, layer.id, name + ", " + stack->name + ": " + layer.name);
                }
            }
        });
    };
    for (const engine::Track& track : session_.project().tracks()) {
        look(track, track.name);
    }
    look(session_.project().main(), "Main");
    return all;
}

std::string ChainModel::rename_layer(const Target& target, engine::LayerId layer,
                                     const std::string& name)
{
    return edit(target, "Rename Layer", [&](const engine::Track& track) -> std::string {
        if (path_in(track, layer).empty()) {
            return layer_gone;
        }
        if (name.find_first_not_of(" \t") == std::string::npos) {
            return "A Layer needs a name.";
        }
        session_.project().rename_layer(layer, name);
        return {};
    });
}

std::string ChainModel::set_layer_colour(const Target& target, engine::LayerId layer,
                                         std::optional<engine::Colour> colour)
{
    return edit(target, "Colour Layer", [&](const engine::Track& track) -> std::string {
        if (path_in(track, layer).empty()) {
            return layer_gone;
        }
        session_.project().set_layer_colour(layer, colour);
        return {};
    });
}

template <class Change>
std::string ChainModel::change_layer_strip(const Target& target, engine::LayerId layer,
                                           EditName name, Change&& change, Gesture gesture)
{
    return edit(
        target, std::move(name),
        [&](const engine::Track& track) -> std::string {
            const std::vector<PathPart> path = path_in(track, layer);
            if (path.empty()) {
                return layer_gone;
            }
            engine::MixerStrip strip = path.back().second->strip;
            change(strip);
            if (strip != path.back().second->strip) {
                session_.project().set_layer_strip(layer, strip);
            }
            return {};
        },
        gesture);
}

std::string ChainModel::set_layer_volume(const Target& target, engine::LayerId layer, double db,
                                         Gesture gesture)
{
    if (std::isnan(db)) {
        return "That is not a value.";
    }
    if (take_over(session_.project(), engine_,
                  engine::LayerSettingDestination{layer, engine::LayerSetting::volume},
                  std::min(db, engine::MixerStrip::max_volume_db))) {
        return {};
    }
    return change_layer_strip(
        target, layer, played("Change Layer Volume"),
        [db](engine::MixerStrip& strip) {
            strip.volume_db = std::min(db, engine::MixerStrip::max_volume_db);
        },
        gesture);
}

std::string ChainModel::set_layer_pan(const Target& target, engine::LayerId layer, double pan,
                                      Gesture gesture)
{
    if (std::isnan(pan)) {
        return "That is not a value.";
    }
    if (take_over(session_.project(), engine_,
                  engine::LayerSettingDestination{layer, engine::LayerSetting::pan},
                  std::clamp(pan, engine::MixerStrip::min_pan, engine::MixerStrip::max_pan))) {
        return {};
    }
    return change_layer_strip(
        target, layer, played("Change Layer Pan"),
        [pan](engine::MixerStrip& strip) {
            strip.pan = std::clamp(pan, engine::MixerStrip::min_pan, engine::MixerStrip::max_pan);
        },
        gesture);
}

std::string ChainModel::set_layer_mute(const Target& target, engine::LayerId layer, bool mute)
{
    if (take_over(session_.project(), engine_,
                  engine::LayerSettingDestination{layer, engine::LayerSetting::mute},
                  mute ? 1.0 : 0.0)) {
        return {};
    }
    return change_layer_strip(target, layer, played(mute ? "Mute Layer" : "Unmute Layer"),
                              [mute](engine::MixerStrip& strip) { strip.mute = mute; });
}

std::string ChainModel::set_layer_solo(const Target& target, engine::LayerId layer, bool solo)
{
    return change_layer_strip(target, layer, played(solo ? "Solo Layer" : "Unsolo Layer"),
                              [solo](engine::MixerStrip& strip) { strip.solo = solo; });
}

ControlSpec ChainModel::selector_control()
{
    return {.min = 0.0,
            .max = engine::StackDevice::max_selector,
            .default_value = 0.0,
            .unit = {},
            .decimals = 0};
}

std::string ChainModel::set_layer_selector(const Target& target, engine::DeviceId stack,
                                           double value, Gesture gesture)
{
    if (!std::isnan(value)
        && take_over(session_.project(), engine_, engine::LayerSelectorDestination{stack},
                     std::round(std::clamp(
                         value, 0.0, static_cast<double>(engine::StackDevice::max_selector))))) {
        return {};
    }
    return change_device<engine::StackDevice>(
        target, stack, played("Change Layer Selector"),
        [&](engine::StackDevice& changed) -> std::string {
            if (std::isnan(value)) {
                return "That is not a value.";
            }
            constexpr double highest = engine::StackDevice::max_selector;
            changed.selector = static_cast<int>(std::lround(std::clamp(value, 0.0, highest)));
            return {};
        },
        device_gone, gesture);
}

std::string ChainModel::spread_selector_zones(const Target& target, engine::DeviceId stack)
{
    return edit(target, "Spread Selector Zones", [&](const engine::Track& track) -> std::string {
        if (track.device<engine::StackDevice>(stack) == nullptr) {
            return device_gone;
        }
        session_.project().spread_selector_zones(target.track, stack);
        return {};
    });
}

std::vector<engine::DeviceId> ChainModel::open_stacks() const
{
    const engine::Project& project = session_.project();
    const engine::Track* const track = project.track_with(shown_layer_);
    std::vector<engine::DeviceId> stacks;
    if (track != nullptr) {
        for (const auto& [stack, layer] : path_in(*track, shown_layer_)) {
            stacks.push_back(stack->id);
        }
    }
    return stacks;
}

namespace {

double lowest_of(ZoneKind kind) noexcept
{
    return kind == ZoneKind::velocities ? engine::NoteZones::lowest_velocity : 0.0;
}

} // namespace

ControlSpec ChainModel::zone_control(ZoneKind kind, ZonePart part)
{
    const double lowest = lowest_of(kind);
    constexpr double highest = engine::MidiNote::max_pitch;
    if (part == ZonePart::fade_low || part == ZonePart::fade_high) {
        return {.min = 0.0,
                .max = highest - lowest,
                .default_value = 0.0,
                .unit = {},
                .decimals = 0};
    }
    return {.min = lowest,
            .max = highest,
            .default_value = part == ZonePart::low ? lowest : highest,
            .unit = {},
            .decimals = 0,
            .notes = kind == ZoneKind::keys};
}

const engine::NoteZone& ChainModel::zone_of(const LayerView& layer, ZoneKind kind) noexcept
{
    switch (kind) {
    case ZoneKind::keys:
        return layer.zones.keys;
    case ZoneKind::velocities:
        return layer.zones.velocities;
    case ZoneKind::selector:
        break;
    }
    return layer.selector_zone;
}

double ChainModel::zone_value(const engine::NoteZone& zone, ZonePart part) noexcept
{
    switch (part) {
    case ZonePart::low:
        return zone.low;
    case ZonePart::high:
        return zone.high;
    case ZonePart::fade_low:
        return zone.fade_low;
    case ZonePart::fade_high:
        return zone.fade_high;
    }
    return 0.0;
}

engine::NoteZone ChainModel::with_zone_part(engine::NoteZone zone, ZoneKind kind, ZonePart part,
                                            double value) noexcept
{
    if (std::isnan(value)) {
        return zone;
    }
    const auto within = [value](double from, double to) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(value, from, to)));
    };
    const double length = zone.high - zone.low;
    switch (part) {
    case ZonePart::low:
        zone.low = within(lowest_of(kind), zone.high);
        break;
    case ZonePart::high:
        zone.high = within(zone.low, engine::MidiNote::max_pitch);
        break;
    case ZonePart::fade_low:
        zone.fade_low = within(0.0, length);
        break;
    case ZonePart::fade_high:
        zone.fade_high = within(0.0, length);
        break;
    }
    const auto room = static_cast<std::uint8_t>(zone.high - zone.low);
    zone.fade_low = std::min(zone.fade_low, room);
    zone.fade_high = std::min(zone.fade_high, room);
    return zone;
}

std::string ChainModel::set_layer_zone(const Target& target, engine::LayerId layer, ZoneKind kind,
                                       const engine::NoteZone& zone, Gesture gesture)
{
    return edit(
        target,
        kind == ZoneKind::keys         ? "Change Key Zone"
        : kind == ZoneKind::velocities ? "Change Velocity Zone"
                                       : "Change Selector Zone",
        [&](const engine::Track& track) -> std::string {
            const std::vector<PathPart> path = path_in(track, layer);
            if (path.empty()) {
                return layer_gone;
            }
            if (kind == ZoneKind::selector) {
                if (!zone.valid(0)) {
                    return "That is not a zone.";
                }
                if (zone != path.back().second->selector) {
                    session_.project().set_layer_selector_zone(layer, zone);
                }
                return {};
            }
            if (path.back().first->role != engine::StackRole::instrument) {
                return "The Layers of an Effect Stack take no notes.";
            }
            engine::NoteZones zones = path.back().second->zones;
            (kind == ZoneKind::keys ? zones.keys : zones.velocities) = zone;
            if (!zones.valid()) {
                return "That is not a zone.";
            }
            if (zones != path.back().second->zones) {
                session_.project().set_layer_zones(layer, zones);
            }
            return {};
        },
        gesture);
}

const EffectPicture& ChainModel::picture_of(const Target& target, engine::DeviceId device) const
{
    static const EffectPicture none;
    const engine::Track* const track = find(target);
    const auto* const effect =
        track != nullptr ? track->device<engine::EffectDevice>(device) : nullptr;
    if (effect == nullptr) {
        pictures_.erase(device);
        return none;
    }
    const engine::Tempo tempo = session_.project().tempo();
    ShownPicture& shown = pictures_[device];
    if (shown.values != effect->values || shown.tempo != tempo) {
        shown = {.values = effect->values,
                 .tempo = tempo,
                 .picture = effect_picture(effect->effect, effect->values, tempo)};
    }
    return shown.picture;
}

engine::LevelReading ChainModel::device_level(engine::DeviceId device) const
{
    return engine_.device_level(device);
}

engine::LevelReading ChainModel::layer_level(engine::LayerId layer) const
{
    return engine_.layer_level(layer);
}

std::string ChainModel::set_device_enabled(const Target& target, engine::DeviceId device,
                                           bool enabled)
{
    const auto switch_it = [enabled](auto& changed) -> std::string {
        changed.enabled = enabled;
        return {};
    };
    const EditName name = played(enabled ? "Switch Device On" : "Switch Device Off");
    const engine::Track* const track = find(target);
    if (track != nullptr && track->device<engine::EffectDevice>(device) != nullptr) {
        return change_device<engine::EffectDevice>(target, device, name, switch_it);
    }
    if (track != nullptr && track->device<engine::StackDevice>(device) != nullptr) {
        return change_device<engine::StackDevice>(target, device, name, switch_it);
    }
    return change_device<engine::PluginDevice>(target, device, name, switch_it);
}

std::string ChainModel::switch_state(const Target& target, engine::DeviceId device)
{
    const engine::Track* const track = find(target);
    if (track != nullptr && track->device<engine::EffectDevice>(device) != nullptr) {
        return change_device<engine::EffectDevice>(
            target, device, played("Switch A/B"),
            [](engine::EffectDevice& effect) -> std::string {
                effect.switch_state();
                return {};
            },
            effect_gone);
    }
    return change_device<engine::PluginDevice>(target, device, played("Switch A/B"),
                                               [](engine::PluginDevice& plugin) -> std::string {
                                                   plugin.in_b = !plugin.in_b;
                                                   return {};
                                               });
}

std::string ChainModel::copy_to_other_state(const Target& target, engine::DeviceId device)
{
    const engine::Track* const track = find(target);
    if (track != nullptr && track->device<engine::PluginDevice>(device) != nullptr) {
        return session_.editor().copy_plugin_state(device)
                   ? std::string{}
                   : "That plugin gives no state to copy.";
    }
    return change_device<engine::EffectDevice>(
        target, device, "Copy to the Other State",
        [](engine::EffectDevice& effect) -> std::string {
            effect.copy_to_other();
            return {};
        },
        effect_gone);
}

std::string ChainModel::add_output_tracks(const Target& target, engine::DeviceId device)
{
    return edit(target, "Add Tracks for Outputs", [&](const engine::Track& track) -> std::string {
        if (track.device<engine::PluginDevice>(device) == nullptr) {
            return device_gone;
        }
        if (track.id == engine::main_track) {
            return "Main cannot give a plugin's outputs to tracks: they would come back to it.";
        }
        const std::vector<engine::PluginOutput> untaken = untaken_outputs(device);
        if (untaken.empty()) {
            return "Each further output of that plugin has a track already.";
        }
        engine::Project& project = session_.project();
        const engine::TrackId from = track.id;
        const std::optional<engine::TrackId> group = track.group;
        const std::vector<std::string> names = engine_.plugins().outputs(device);
        // The next track in the same Group, or in none; a Return is after them all.
        std::optional<engine::TrackId> before;
        const auto& tracks = project.tracks();
        const auto at = std::ranges::find(tracks, from, &engine::Track::id);
        const std::size_t next =
            project.track_end(static_cast<std::size_t>(at - tracks.begin()));
        if (next < tracks.size() && tracks[next].group == group
            && tracks[next].kind != engine::TrackKind::return_track) {
            before = tracks[next].id;
        }
        std::vector<engine::TrackId> added;
        for (const engine::PluginOutput& output : untaken) {
            added.push_back(project.add_audio_track(output_name(names, output.number)));
        }
        project.place_tracks(added, group, before);
        for (std::size_t n = 0; n < added.size(); ++n) {
            project.set_track_input(added[n], from, untaken[n]);
        }
        return {};
    });
}

// ---- Sidechains ----------------------------------------------------------------

std::string ChainModel::set_sidechain_source(const Target& target, engine::DeviceId device,
                                             std::optional<engine::TrackId> source)
{
    const std::string refused = change_sidechain(
        target, device, played("Change Sidechain Track"),
        [&](engine::Sidechain& sidechain) -> std::string {
            if (source
                && std::ranges::find(session_.project().tracks(), *source, &engine::Track::id)
                       == session_.project().tracks().end()) {
                return track_gone;
            }
            sidechain.source = source;
            return {};
        });
    if (refused.empty() && !source && engine_.sidechain_listened_to() == device) {
        engine_.listen_to_sidechain({}); // not again by itself when it has a source
    }
    return refused;
}

template <class Change>
std::string ChainModel::change_sidechain(const Target& target, engine::DeviceId device,
                                         EditName name, Change&& change, Gesture gesture,
                                         Delivery delivery)
{
    const engine::Track* const track = find(target);
    if (track != nullptr && track->device<engine::EffectDevice>(device) != nullptr) {
        return change_device<engine::EffectDevice>(
            target, device, std::move(name),
            [&](engine::EffectDevice& effect) -> std::string {
                if (!engine::effect_type(effect.effect).sidechain) {
                    return "That device listens to nothing but its input.";
                }
                return change(effect.sidechain);
            },
            device_gone, gesture, delivery);
    }
    return change_device<engine::PluginDevice>(
        target, device, std::move(name),
        [&](engine::PluginDevice& plugin) -> std::string { return change(plugin.sidechain); },
        device_gone, gesture, delivery);
}

std::vector<TrackChoice> ChainModel::sidechain_tracks() const
{
    std::vector<TrackChoice> choices;
    for (const engine::Track& track : session_.project().tracks()) {
        choices.push_back({.id = track.id, .name = track.name, .loop = {}});
    }
    return choices;
}

std::string ChainModel::set_sidechain_tap(const Target& target, engine::DeviceId device,
                                          engine::TapPoint tap)
{
    return change_sidechain(target, device, played("Change Sidechain Tap Point"),
                            [&](engine::Sidechain& sidechain) -> std::string {
                                sidechain.tap = tap;
                                return {};
                            });
}

ControlSpec ChainModel::sidechain_gain_control()
{
    ControlSpec control = MixerModel::volume_control();
    control.max = engine::Sidechain::max_gain_db;
    return control;
}

std::string ChainModel::set_sidechain_gain(const Target& target, engine::DeviceId device,
                                           double value, Gesture gesture)
{
    return change_sidechain(
        target, device, played("Change Sidechain Gain"),
        [&](engine::Sidechain& sidechain) -> std::string {
            if (std::isnan(value)) {
                return "That is not a value.";
            }
            sidechain.gain_db = MixerModel::volume_from_control(
                std::min(value, engine::Sidechain::max_gain_db));
            return {};
        },
        gesture);
}

std::string ChainModel::listen_to_sidechain(const Target& target, engine::DeviceId device,
                                            bool listen)
{
    const engine::Track* const track = find(target);
    const auto found = track != nullptr
                           ? std::ranges::find(track->devices, device, engine::id_of)
                           : std::vector<engine::Device>::const_iterator{};
    const engine::Sidechain* const sidechain =
        track != nullptr && found != track->devices.end() ? engine::sidechain_of(*found)
                                                          : nullptr;
    if (sidechain == nullptr) {
        return device_gone;
    }
    if (listen && !sidechain->source) {
        return "Choose what that device listens to first.";
    }
    if (listen || engine_.sidechain_listened_to() == device) {
        engine_.listen_to_sidechain(listen ? device : engine::DeviceId{});
    }
    return {};
}

std::string ChainModel::reload_plugin(const Target& target, engine::DeviceId device)
{
    const engine::Track* const track = find(target);
    if (track == nullptr || track->device<engine::PluginDevice>(device) == nullptr) {
        return device_gone;
    }
    // Not crashed any more: it was reloaded meanwhile, so there is nothing to do.
    (void)session_.reload_plugins({device});
    return {};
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

std::string ChainModel::add_cv_level_device(const Target& target)
{
    return edit(target, "Add CV Level Device", [&](const engine::Track&) -> std::string {
        (void)add_to_chain(target, engine::CvLevelDevice{.output = cv_output(0)});
        return {};
    });
}

std::string ChainModel::remove_cv_level_device(const Target& target, engine::DeviceId device)
{
    return remove_device<engine::CvLevelDevice>(target, device, "Remove CV Level Device");
}

std::string ChainModel::set_cv_output(const Target& target, engine::DeviceId device,
                                      const std::optional<std::string>& output)
{
    return change_device<engine::CvLevelDevice>(
        target, device, played("Change Hardware CV Out"),
        [&](engine::CvLevelDevice& level) { return send_to(level.output, output); });
}

std::string ChainModel::set_plays_sound(const Target& target, engine::DeviceId device, bool plays)
{
    return change_device<engine::CvLevelDevice>(
        target, device, plays ? "Play the Sound as a Voltage" : "Play the Sound into the Mix",
        [plays](engine::CvLevelDevice& level) {
            level.plays_sound = plays;
            return std::string();
        });
}

std::string ChainModel::set_cv_level(const Target& target, engine::DeviceId device, double volts,
                                     Gesture gesture)
{
    if (std::isfinite(volts)
        && take_over(session_.project(), engine_, engine::CvLevelDestination{device}, volts)) {
        return {};
    }
    return change_device<engine::CvLevelDevice>(
        target, device, played("Change CV Level"),
        [&](engine::CvLevelDevice& level) -> std::string {
            if (!std::isfinite(volts)) {
                return "That is not a voltage.";
            }
            level.level_volts = volts;
            return {};
        },
        device_gone, gesture, Delivery::every(level_interval));
}

// ---- Clock output devices -----------------------------------------------------

ControlSpec ChainModel::clock_width_control(engine::ClockWidthMode mode)
{
    if (mode == engine::ClockWidthMode::percent) {
        return ControlSpec{.min = engine::ClockDevice::min_width_percent,
                           .max = engine::ClockDevice::max_width_percent,
                           .default_value = engine::ClockDevice::default_width_percent,
                           .unit = "%",
                           .decimals = 0};
    }
    return ControlSpec{.min = engine::ClockDevice::min_width_ms,
                       .max = engine::ClockDevice::max_width_ms,
                       .default_value = engine::ClockDevice::default_width_ms,
                       .unit = "ms",
                       .decimals = 1};
}

std::string ChainModel::add_clock_device(const Target& target)
{
    return edit(target, "Add Clock Device", [&](const engine::Track&) -> std::string {
        (void)add_to_chain(target, engine::ClockDevice{.output = cv_output(0)});
        return {};
    });
}

std::string ChainModel::remove_clock_device(const Target& target, engine::DeviceId device)
{
    return remove_device<engine::ClockDevice>(target, device, "Remove Clock Device");
}

std::string ChainModel::set_clock_output(const Target& target, engine::DeviceId device,
                                         ClockOutput which,
                                         const std::optional<std::string>& output)
{
    return change_device<engine::ClockDevice>(
        target, device, played("Change Clock Output"),
        [&](engine::ClockDevice& clock) { return send_to(clock.*which, output); });
}

std::string ChainModel::set_clock_rate(const Target& target, engine::DeviceId device,
                                       int pulses_per_quarter)
{
    return change_device<engine::ClockDevice>(
        target, device, played("Change Clock Rate"), [&](engine::ClockDevice& clock) -> std::string {
            if (!engine::ClockDevice::is_rate(pulses_per_quarter)) {
                return "A clock rate is 1, 2, 4, 8, 12, 24 or 48 pulses per quarter note.";
            }
            clock.pulses_per_quarter = static_cast<std::uint8_t>(pulses_per_quarter);
            return {};
        });
}

std::string ChainModel::set_clock_width_mode(const Target& target, engine::DeviceId device,
                                             engine::ClockWidthMode mode)
{
    return change_device<engine::ClockDevice>(target, device, played("Change Clock Pulse Width Mode"),
                                              [&](engine::ClockDevice& clock) -> std::string {
                                                  clock.width_mode = mode;
                                                  return {};
                                              });
}

std::string ChainModel::set_clock_width(const Target& target, engine::DeviceId device,
                                        double value, Gesture gesture)
{
    return change_device<engine::ClockDevice>(
        target, device, played("Change Clock Pulse Width"),
        [&](engine::ClockDevice& clock) -> std::string {
            if (!std::isfinite(value)) {
                return "That is not a number.";
            }
            const ControlSpec spec = clock_width_control(clock.width_mode);
            value = std::clamp(value, spec.min, spec.max);
            if (clock.width_mode == engine::ClockWidthMode::percent) {
                clock.width_percent = std::round(value);
            } else {
                clock.width_ms = value;
            }
            return {};
        },
        device_gone, gesture, Delivery::every(level_interval));
}

ControlSpec ChainModel::clock_reset_width_control()
{
    ControlSpec spec = clock_width_control(engine::ClockWidthMode::milliseconds);
    spec.default_value = engine::ClockDevice::default_reset_width_ms;
    return spec;
}

std::string ChainModel::set_clock_reset_width(const Target& target, engine::DeviceId device,
                                              double value, Gesture gesture)
{
    return change_device<engine::ClockDevice>(
        target, device, played("Change Clock Reset Width"),
        [&](engine::ClockDevice& clock) -> std::string {
            if (!std::isfinite(value)) {
                return "That is not a number.";
            }
            const ControlSpec spec = clock_reset_width_control();
            clock.reset_width_ms = std::clamp(value, spec.min, spec.max);
            return {};
        },
        device_gone, gesture, Delivery::every(level_interval));
}

// ---- MIDI input ---------------------------------------------------------------

template <class Change>
std::string ChainModel::change_midi_input(const Target& target, EditName name, Change&& change)
{
    return edit(target, std::move(name), [&](const engine::Track& track) -> std::string {
        if (track.kind != engine::TrackKind::midi) {
            return "Only a MIDI Track has a MIDI input.";
        }
        engine::MidiInputSource input = track.midi_input;
        if (std::string refusal = change(input); !refusal.empty()) {
            return refusal;
        }
        if (input != track.midi_input) {
            session_.project().set_track_midi_input(target.track, std::move(input));
        }
        return {};
    });
}

std::string ChainModel::set_midi_input_port(const Target& target,
                                            const std::optional<std::string>& port)
{
    return change_midi_input(
        target, "Change MIDI Input Port", [&](engine::MidiInputSource& input) -> std::string {
            if (port) {
                const DevicePorts available = ports();
                if (std::ranges::find(available.midi_inputs, *port)
                    == available.midi_inputs.end()) {
                    return quoted(*port) + " is not a MIDI input port of the audio device.";
                }
            }
            input.port = port;
            input.track.reset();
            return {};
        });
}

std::string ChainModel::set_midi_input_channel(const Target& target, std::optional<int> channel)
{
    return change_midi_input(
        target, "Change MIDI Input Channel", [&](engine::MidiInputSource& input) -> std::string {
            if (!channel) {
                input.channel.reset();
                return {};
            }
            if (input.track) {
                return "The notes of another track are taken whatever their channel.";
            }
            if (*channel < engine::MidiInputSource::min_channel
                || *channel > engine::MidiInputSource::max_channel) {
                return "A MIDI channel is from 1 to 16.";
            }
            input.channel = static_cast<std::uint8_t>(*channel);
            return {};
        });
}

std::string ChainModel::set_midi_input_track(const Target& target, engine::TrackId from)
{
    return change_midi_input(
        target, "Change MIDI Input Track", [&](engine::MidiInputSource& input) -> std::string {
            const std::vector<TrackChoice> offered = midi_input_tracks(target);
            const auto choice = std::ranges::find(offered, from, &TrackChoice::id);
            if (choice == offered.end()) {
                return track_gone;
            }
            if (!choice->loop.empty()) {
                return "That would close a loop: " + choice->loop + ".";
            }
            input = {.monitor = input.monitor, .track = from};
            return {};
        });
}

std::vector<TrackChoice> ChainModel::midi_input_tracks(const Target& target) const
{
    std::vector<TrackChoice> choices;
    const engine::Track* to = find(target);
    if (to == nullptr || to->kind != engine::TrackKind::midi) {
        return choices;
    }
    const engine::Project& project = session_.project();
    for (const engine::Track& from : project.tracks()) {
        if (from.id != to->id && from.kind == engine::TrackKind::midi) {
            choices.push_back(
                {.id = from.id,
                 .name = from.name,
                 .loop = loop_text(project, project.loop_of_midi_input(to->id, from.id))});
        }
    }
    return choices;
}

std::string ChainModel::set_midi_input_before_effects(const Target& target, bool before)
{
    return change_midi_input(target, "Change MIDI Input Track",
                             [&](engine::MidiInputSource& input) -> std::string {
                                 if (!input.track) {
                                     return "Only another track's notes have MIDI effects.";
                                 }
                                 input.before_effects = before;
                                 return {};
                             });
}

std::string ChainModel::set_midi_monitor(const Target& target, engine::InputMonitor monitor)
{
    return change_midi_input(target, played("Change MIDI Monitor"),
                             [&](engine::MidiInputSource& input) -> std::string {
                                 input.monitor = monitor;
                                 return {};
                             });
}

std::string ChainModel::set_placed_as_heard(const Target& target, bool as_heard)
{
    return edit(target, "Place Recordings", [&](const engine::Track& track) -> std::string {
        session_.project().set_placed_as_heard(track.id, as_heard);
        return {};
    });
}

// ---- MIDI output --------------------------------------------------------------

std::string ChainModel::set_midi_port(const Target& target, const std::optional<std::string>& port)
{
    return edit(target, "Change MIDI Port", [&](const engine::Track& track) -> std::string {
        if (track.kind != engine::TrackKind::midi) {
            return "Only a MIDI Track has a MIDI output.";
        }
        if (!port) {
            session_.project().set_track_midi_output(target.track, std::nullopt);
            return {};
        }
        const DevicePorts available = ports();
        if (std::ranges::find(available.midi_outputs, *port) == available.midi_outputs.end()) {
            return quoted(*port) + " is not a MIDI output port of the audio device.";
        }
        if (track.midi_output && track.midi_output->port == *port) {
            return {};
        }
        // The channel and the zone stay when the port changes.
        const std::uint8_t channel =
            track.midi_output ? track.midi_output->channel : engine::MidiOutputTarget::min_channel;
        engine::MidiOutputTarget output{*port, channel};
        if (track.midi_output) {
            output.mpe = track.midi_output->mpe;
        }
        session_.project().set_track_midi_output(target.track, std::move(output));
        return {};
    });
}

std::string ChainModel::set_midi_output_track(const Target& target, engine::TrackId to)
{
    return edit(target, "Change MIDI Output Track", [&](const engine::Track& track) -> std::string {
        if (track.kind != engine::TrackKind::midi) {
            return "Only a MIDI Track has a MIDI output.";
        }
        const std::vector<TrackChoice> offered = midi_output_tracks(target);
        if (std::ranges::find(offered, to, &TrackChoice::id) == offered.end()) {
            return "That track has no Instrument to play.";
        }
        // The channel stays here too.
        const std::uint8_t channel =
            track.midi_output ? track.midi_output->channel : engine::MidiOutputTarget::min_channel;
        const auto output = engine::MidiOutputTarget::to_track(to, channel);
        if (track.midi_output != output) {
            session_.project().set_track_midi_output(target.track, output);
        }
        return {};
    });
}

std::vector<TrackChoice> ChainModel::midi_output_tracks(const Target& target) const
{
    std::vector<TrackChoice> choices;
    const engine::Track* from = find(target);
    if (from == nullptr || from->kind != engine::TrackKind::midi) {
        return choices;
    }
    for (const engine::Track& to : session_.project().tracks()) {
        const bool now = from->midi_output && from->midi_output->track == to.id;
        if (to.id != from->id && ((to.kind == engine::TrackKind::midi && to.has_sound()) || now)) {
            choices.push_back({.id = to.id, .name = to.name, .loop = {}});
        }
    }
    return choices;
}

std::string ChainModel::set_midi_output_mpe(const Target& target,
                                           std::optional<engine::MpeOutput> mpe)
{
    return edit(target, "Change MPE Output", [&](const engine::Track& track) -> std::string {
        if (!track.midi_output || track.midi_output->track) {
            return "MPE goes to a MIDI output port: choose one first.";
        }
        if (track.midi_output->mpe != mpe) {
            engine::MidiOutputTarget output = *track.midi_output;
            output.mpe = mpe;
            session_.project().set_track_midi_output(target.track, std::move(output));
        }
        return {};
    });
}

std::string ChainModel::set_midi_channel(const Target& target, int channel)
{
    return edit(target, "Change MIDI Channel", [&](const engine::Track& track) -> std::string {
        if (track.kind != engine::TrackKind::midi) {
            return "Only a MIDI Track has a MIDI output.";
        }
        if (!track.midi_output) {
            return "Choose a MIDI output first.";
        }
        if (channel < engine::MidiOutputTarget::min_channel
            || channel > engine::MidiOutputTarget::max_channel) {
            return "A MIDI channel is from 1 to 16.";
        }
        if (track.midi_output->channel == channel && !track.midi_output->mpe) {
            return {};
        }
        engine::MidiOutputTarget output = *track.midi_output;
        output.mpe.reset();
        output.channel = static_cast<std::uint8_t>(channel);
        session_.project().set_track_midi_output(target.track, std::move(output));
        return {};
    });
}

} // namespace evenflow::app
