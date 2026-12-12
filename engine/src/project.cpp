// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/project.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/file_tempo.hpp>
#include <evenflow/engine/media.hpp>
#include <evenflow/engine/midi_file.hpp>

#include "path_text.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace evenflow::engine {
namespace {

// The track with this id in `tracks`, const or not.
template <typename Tracks>
auto& find_track(Tracks& tracks, TrackId id)
{
    for (auto& track : tracks) {
        if (track.id == id) {
            return track;
        }
    }
    throw std::out_of_range("Project: no such track");
}

// Moves the element at `from` to position `to` (clamped to the last).
template <typename Items>
void move_within(Items& items, std::size_t from, std::size_t to)
{
    to = std::min(to, items.size() - 1);
    if (from < to) {
        std::rotate(items.begin() + static_cast<std::ptrdiff_t>(from),
                    items.begin() + static_cast<std::ptrdiff_t>(from) + 1,
                    items.begin() + static_cast<std::ptrdiff_t>(to) + 1);
    } else if (to < from) {
        std::rotate(items.begin() + static_cast<std::ptrdiff_t>(to),
                    items.begin() + static_cast<std::ptrdiff_t>(from),
                    items.begin() + static_cast<std::ptrdiff_t>(from) + 1);
    }
}

// The slot's clip; throws if it is empty.
AudioClip& filled(Slot& slot)
{
    if (!slot.clip) {
        throw std::invalid_argument("Project: the Slot holds no clip");
    }
    return *slot.clip;
}

void require_audio_track(const Track& track)
{
    if (!accepts_audio_clips(track.kind)) {
        throw IncompatibleSlot("Project: an audio clip cannot go on a MIDI Track");
    }
}

void require_midi_track(const Track& track)
{
    if (!accepts_midi_clips(track.kind)) {
        throw IncompatibleSlot("Project: a MIDI clip cannot go on an Audio Track");
    }
}

// A volume the Project accepts: at most +6 dB (MIX-1), and not NaN.
double checked_volume(double volume_db)
{
    if (std::isnan(volume_db)) {
        throw std::invalid_argument("Project: a volume is a number of decibels");
    }
    return std::min(volume_db, MixerStrip::max_volume_db);
}

} // namespace

Project::Project(std::filesystem::path folder, std::size_t scene_count, MediaServices services)
    : folder_(std::move(folder)), services_(std::move(services))
{
    for (std::size_t n = 0; n < scene_count; ++n) {
        scenes_.push_back(Scene{.id = SceneId{new_id()}, .name = {}, .colour = std::nullopt});
    }
}

const Track& Project::track(TrackId id) const
{
    return find_track(tracks_, id);
}

void Project::set_time_signature(TimeSignature signature)
{
    if (!signature.valid()) {
        throw std::invalid_argument("Project: a time signature is 1 to 99 over 1, 2, 4, 8 or 16");
    }
    time_signature_ = signature;
}

void Project::set_track_volume(TrackId track, double volume_db)
{
    auto& strip = find_track(tracks_, track).mixer;
    strip.volume_db = checked_volume(volume_db);
}

void Project::set_track_pan(TrackId track, double pan)
{
    if (std::isnan(pan)) {
        throw std::invalid_argument("Project: a pan is a number from -1 to +1");
    }
    find_track(tracks_, track).mixer.pan =
        std::clamp(pan, MixerStrip::min_pan, MixerStrip::max_pan);
}

void Project::set_track_mute(TrackId track, bool mute)
{
    find_track(tracks_, track).mixer.mute = mute;
}

void Project::set_track_solo(TrackId track, bool solo, bool exclusive)
{
    // Looked up first, so an unknown track changes nothing.
    Track& target = find_track(tracks_, track);
    if (solo && exclusive) {
        for (Track& other : tracks_) {
            other.mixer.solo = false;
        }
    }
    target.mixer.solo = solo;
}

bool Project::any_solo() const noexcept
{
    return std::any_of(tracks_.begin(), tracks_.end(),
                       [](const Track& track) { return track.mixer.solo; });
}

void Project::set_main_volume(double volume_db)
{
    main_volume_db_ = checked_volume(volume_db);
}

void Project::take_mixer_from(const Project& other) noexcept
{
    for (Track& track : tracks_) {
        for (const Track& source : other.tracks_) {
            if (source.id == track.id) {
                track.mixer = source.mixer;
                break;
            }
        }
    }
    main_volume_db_ = other.main_volume_db_;
}

TrackId Project::add_audio_track(std::string name)
{
    return add_track(TrackKind::audio, std::move(name));
}

TrackId Project::add_midi_track(std::string name)
{
    return add_track(TrackKind::midi, std::move(name));
}

TrackId Project::add_track(TrackKind kind, std::string name)
{
    const TrackId id{new_id()};
    tracks_.push_back(Track{.id = id,
                            .kind = kind,
                            .name = std::move(name),
                            .colour = std::nullopt,
                            .slots = std::vector<Slot>(scenes_.size()),
                            .mixer = {},
                            .cv_level_devices = {},
                            .clock_devices = {},
                            .instrument = std::nullopt,
                            .pitch_gate = std::nullopt,
                            .plugin_effects = {},
                            .midi_output = std::nullopt,
                            .modulators = {}});
    return id;
}

AudioClip Project::copy_of(const AudioClip& clip)
{
    AudioClip copy = clip;
    copy.id = ClipId{new_id()};
    return copy;
}

MidiClip Project::copy_of(const MidiClip& clip)
{
    MidiClip copy = clip;
    copy.id = ClipId{new_id()};
    return copy;
}

void Project::remove_track(TrackId track)
{
    const auto& found = find_track(tracks_, track);
    // Its Modulators' Amounts and those that reach it go with it (MOD-12).
    std::erase_if(amounts_, [&found](const ModulationAmount& amount) {
        const auto* volume = std::get_if<TrackVolumeDestination>(&amount.destination);
        return (volume != nullptr && volume->track == found.id)
               || std::ranges::any_of(found.modulators, [&amount](const Lfo& lfo) {
                      return lfo.id == amount.source;
                  });
    });
    tracks_.erase(tracks_.begin() + (&found - tracks_.data()));
}

TrackId Project::duplicate_track(TrackId track)
{
    // Copied first: adding to tracks_ may move the original.
    Track copy = find_track(tracks_, track);
    copy.id = TrackId{new_id()};
    copy.name += " copy";
    // Solo is exclusive (MIX-4): the copy is not soloed alongside the original.
    copy.mixer.solo = false;
    for (Slot& slot : copy.slots) {
        if (slot.clip) {
            slot.clip = copy_of(*slot.clip);
        }
        if (slot.midi_clip) {
            slot.midi_clip = copy_of(*slot.midi_clip);
        }
    }
    for (CvLevelDevice& device : copy.cv_level_devices) {
        device.id = DeviceId{new_id()};
    }
    for (ClockDevice& device : copy.clock_devices) {
        device.id = DeviceId{new_id()};
    }
    if (copy.instrument) {
        copy.instrument->id = DeviceId{new_id()};
    }
    if (copy.pitch_gate) {
        copy.pitch_gate->id = DeviceId{new_id()};
    }
    for (PluginDevice& effect : copy.plugin_effects) {
        effect.id = DeviceId{new_id()};
    }
    // The copy's LFOs drive the copy as the original's drive the original.
    std::vector<ModulationAmount> amounts;
    for (Lfo& lfo : copy.modulators) {
        const ModulatorId original = lfo.id;
        lfo.id = ModulatorId{new_id()};
        for (const ModulationAmount& amount : amounts_) {
            if (amount.source != original) {
                continue;
            }
            ModulationAmount copied = amount;
            copied.id = AmountId{new_id()};
            copied.source = lfo.id;
            if (auto* volume = std::get_if<TrackVolumeDestination>(&copied.destination);
                volume != nullptr && volume->track == track) {
                volume->track = copy.id;
            }
            amounts.push_back(copied);
        }
    }
    amounts_.insert(amounts_.end(), amounts.begin(), amounts.end());
    const TrackId id = copy.id;
    const auto position = &find_track(tracks_, track) - tracks_.data();
    tracks_.insert(tracks_.begin() + position + 1, std::move(copy));
    return id;
}

// ---- Modulation ---------------------------------------------------------------

namespace {

double checked_strength(double strength)
{
    if (!(strength >= ModulationAmount::min_strength && strength <= ModulationAmount::max_strength)) {
        throw std::invalid_argument("Project: an Amount's strength is from -100 % to +100 %");
    }
    return strength;
}

} // namespace

ModulatorId Project::add_lfo(TrackId track)
{
    Track& target = find_track(tracks_, track);
    const ModulatorId id{new_id()};
    target.modulators.push_back(Lfo{.id = id});
    return id;
}

namespace {

// The LFO with this id in `tracks`, const or not.
template <typename Tracks>
auto& find_lfo(Tracks& tracks, ModulatorId id)
{
    for (auto& track : tracks) {
        for (auto& lfo : track.modulators) {
            if (lfo.id == id) {
                return lfo;
            }
        }
    }
    throw std::out_of_range("Project: no such LFO");
}

} // namespace

Lfo& Project::lfo_in(ModulatorId lfo)
{
    return find_lfo(tracks_, lfo);
}

const Lfo& Project::lfo(ModulatorId lfo) const
{
    return find_lfo(tracks_, lfo);
}

TrackId Project::lfo_track(ModulatorId lfo) const
{
    for (const Track& track : tracks_) {
        if (std::ranges::any_of(track.modulators, [lfo](const Lfo& found) { return found.id == lfo; })) {
            return track.id;
        }
    }
    throw std::out_of_range("Project: no such LFO");
}

void Project::remove_lfo(ModulatorId lfo)
{
    Track& track = find_track(tracks_, lfo_track(lfo));
    std::erase_if(track.modulators, [lfo](const Lfo& found) { return found.id == lfo; });
    std::erase_if(amounts_, [lfo](const ModulationAmount& amount) { return amount.source == lfo; });
}

void Project::set_lfo_rate(ModulatorId lfo, double rate_hz)
{
    Lfo& target = lfo_in(lfo);
    if (!(rate_hz >= Lfo::min_rate_hz && rate_hz <= Lfo::max_rate_hz)) {
        throw std::invalid_argument("Project: an LFO's rate is from 0.01 to 400 Hz");
    }
    target.rate_hz = rate_hz;
}

ModulationAmount& Project::amount(AmountId amount)
{
    for (ModulationAmount& found : amounts_) {
        if (found.id == amount) {
            return found;
        }
    }
    throw std::out_of_range("Project: no such Amount");
}

AmountId Project::add_offset(ModulatorId source, ModulationDestination destination, double strength)
{
    const TrackId home = lfo_track(source);
    const auto& volume = std::get<TrackVolumeDestination>(destination);
    (void)find_track(tracks_, volume.track);
    if (volume.track != home) {
        throw std::invalid_argument("Project: an LFO drives Destinations on its own track");
    }
    const AmountId id{new_id()};
    amounts_.push_back(ModulationAmount{.id = id,
                                        .source = source,
                                        .destination = destination,
                                        .mode = ModulationMode::offset,
                                        .strength = checked_strength(strength)});
    return id;
}

void Project::set_amount_strength(AmountId amount, double strength)
{
    ModulationAmount& target = this->amount(amount);
    target.strength = checked_strength(strength);
}

void Project::remove_amount(AmountId amount)
{
    const ModulationAmount& target = this->amount(amount);
    amounts_.erase(amounts_.begin() + (&target - amounts_.data()));
}

CvLevelDevice& Project::cv_level_device(TrackId track, DeviceId device)
{
    for (CvLevelDevice& found : find_track(tracks_, track).cv_level_devices) {
        if (found.id == device) {
            return found;
        }
    }
    throw std::out_of_range("Project: no such device");
}

DeviceId Project::add_cv_level_device(TrackId track, std::optional<std::string> output,
                                      double level_volts)
{
    Track& target = find_track(tracks_, track);
    if (!std::isfinite(level_volts) || (output && output->empty())) {
        throw std::invalid_argument("Project: a CV level is a finite number of volts");
    }
    const DeviceId id{new_id()};
    target.cv_level_devices.push_back(
        CvLevelDevice{.id = id, .output = std::move(output), .level_volts = level_volts});
    return id;
}

void Project::remove_cv_level_device(TrackId track, DeviceId device)
{
    CvLevelDevice& found = cv_level_device(track, device);
    auto& devices = find_track(tracks_, track).cv_level_devices;
    devices.erase(devices.begin() + (&found - devices.data()));
}

void Project::set_cv_level_output(TrackId track, DeviceId device,
                                  std::optional<std::string> output)
{
    CvLevelDevice& found = cv_level_device(track, device);
    if (output && output->empty()) {
        throw std::invalid_argument("Project: a CV output has a name");
    }
    found.output = std::move(output);
}

void Project::set_cv_level(TrackId track, DeviceId device, double level_volts)
{
    CvLevelDevice& found = cv_level_device(track, device);
    if (!std::isfinite(level_volts)) {
        throw std::invalid_argument("Project: a CV level is a finite number of volts");
    }
    found.level_volts = level_volts;
}

ClockDevice& Project::clock_device(TrackId track, DeviceId device)
{
    for (ClockDevice& found : find_track(tracks_, track).clock_devices) {
        if (found.id == device) {
            return found;
        }
    }
    throw std::out_of_range("Project: no such device");
}

DeviceId Project::add_clock_device(TrackId track, std::optional<std::string> output)
{
    Track& target = find_track(tracks_, track);
    if (output && output->empty()) {
        throw std::invalid_argument("Project: a CV output has a name");
    }
    const DeviceId id{new_id()};
    target.clock_devices.push_back(ClockDevice{.id = id, .output = std::move(output)});
    return id;
}

void Project::remove_clock_device(TrackId track, DeviceId device)
{
    ClockDevice& found = clock_device(track, device);
    auto& devices = find_track(tracks_, track).clock_devices;
    devices.erase(devices.begin() + (&found - devices.data()));
}

void Project::set_clock_output(TrackId track, DeviceId device, std::optional<std::string> output)
{
    ClockDevice& found = clock_device(track, device);
    if (output && output->empty()) {
        throw std::invalid_argument("Project: a CV output has a name");
    }
    found.output = std::move(output);
}

void Project::set_clock_rate(TrackId track, DeviceId device, int pulses_per_quarter)
{
    ClockDevice& found = clock_device(track, device);
    if (!ClockDevice::is_rate(pulses_per_quarter)) {
        throw std::invalid_argument("Project: a clock rate is 1, 2, 4, 8, 12, 24 or 48 per quarter note");
    }
    found.pulses_per_quarter = static_cast<std::uint8_t>(pulses_per_quarter);
}

void Project::set_clock_width_mode(TrackId track, DeviceId device, ClockWidthMode mode)
{
    clock_device(track, device).width_mode = mode;
}

void Project::set_clock_width_percent(TrackId track, DeviceId device, double percent)
{
    ClockDevice& found = clock_device(track, device);
    if (!(percent >= ClockDevice::min_width_percent && percent <= ClockDevice::max_width_percent)) {
        throw std::invalid_argument("Project: a pulse width is 1 to 99 per cent of the period");
    }
    found.width_percent = percent;
}

void Project::set_clock_width_ms(TrackId track, DeviceId device, double milliseconds)
{
    ClockDevice& found = clock_device(track, device);
    if (!(milliseconds >= ClockDevice::min_width_ms && milliseconds <= ClockDevice::max_width_ms)) {
        throw std::invalid_argument("Project: a pulse width is 0.1 to 1000 milliseconds");
    }
    found.width_ms = milliseconds;
}

DeviceId Project::set_instrument(TrackId track, const PluginInfo& plugin)
{
    Track& target = find_track(tracks_, track);
    if (target.kind != TrackKind::midi) {
        throw std::invalid_argument("Project: only a MIDI Track has an Instrument");
    }
    if (!is_instrument(plugin)) {
        throw std::invalid_argument("Project: only an instrument goes in the Instrument position");
    }
    const DeviceId id{new_id()};
    target.instrument =
        PluginDevice{.id = id, .format = plugin.format, .plugin_id = plugin.id, .name = plugin.name};
    // The Instrument position holds one or the other (CV-10).
    target.pitch_gate.reset();
    return id;
}

void Project::remove_instrument(TrackId track)
{
    find_track(tracks_, track).instrument.reset();
}

namespace {

// The track's pitch and gate device; throws if it has none.
PitchGateDevice& pitch_gate_of(Track& track)
{
    if (!track.pitch_gate) {
        throw std::out_of_range("Project: no such device");
    }
    return *track.pitch_gate;
}

[[noreturn]] void out_of_range_value(const char* what)
{
    throw std::invalid_argument(std::string("Project: ") + what);
}

} // namespace

DeviceId Project::set_pitch_gate_device(TrackId track)
{
    Track& target = find_track(tracks_, track);
    if (target.kind != TrackKind::midi) {
        throw std::invalid_argument("Project: only a MIDI Track has an Instrument");
    }
    const DeviceId id{new_id()};
    target.pitch_gate = PitchGateDevice{.id = id};
    target.instrument.reset();
    return id;
}

void Project::remove_pitch_gate_device(TrackId track)
{
    find_track(tracks_, track).pitch_gate.reset();
}

void Project::set_pitch_gate_output(TrackId track, std::size_t voice, PitchGateOutput which,
                                    std::optional<std::string> output)
{
    PitchGateDevice& device = pitch_gate_of(find_track(tracks_, track));
    if (voice >= device.voices.size()) {
        throw std::out_of_range("Project: no such voice");
    }
    if (output && output->empty()) {
        throw std::invalid_argument("Project: a CV output has a name");
    }
    PitchGateVoiceOutputs& outputs = device.voices[voice];
    (which == PitchGateOutput::pitch  ? outputs.pitch
     : which == PitchGateOutput::gate ? outputs.gate
                                      : outputs.velocity) = std::move(output);
}

void Project::set_pitch_gate_reference_note(TrackId track, int note)
{
    PitchGateDevice& device = pitch_gate_of(find_track(tracks_, track));
    if (note < 0 || note > PitchGateDevice::max_reference_note) {
        out_of_range_value("the reference note is a MIDI note, 0 to 127");
    }
    device.reference_note = static_cast<std::uint8_t>(note);
}

void Project::set_pitch_gate_transpose(TrackId track, int semitones)
{
    PitchGateDevice& device = pitch_gate_of(find_track(tracks_, track));
    if (semitones < -PitchGateDevice::max_transpose || semitones > PitchGateDevice::max_transpose) {
        out_of_range_value("transpose is within 48 semitones");
    }
    device.transpose = semitones;
}

void Project::set_pitch_gate_fine_tune(TrackId track, double cents)
{
    PitchGateDevice& device = pitch_gate_of(find_track(tracks_, track));
    if (!(std::abs(cents) <= PitchGateDevice::max_fine_tune_cents)) {
        out_of_range_value("fine tune is within 100 cents");
    }
    device.fine_tune_cents = cents;
}

void Project::set_pitch_gate_bend_range(TrackId track, double semitones)
{
    PitchGateDevice& device = pitch_gate_of(find_track(tracks_, track));
    if (!(semitones >= 0.0 && semitones <= PitchGateDevice::max_bend_range)) {
        out_of_range_value("the pitch bend range is from 0 to 48 semitones");
    }
    device.bend_range = semitones;
}

void Project::set_pitch_gate_gate_volts(TrackId track, double volts)
{
    PitchGateDevice& device = pitch_gate_of(find_track(tracks_, track));
    if (!(volts >= PitchGateDevice::min_gate_volts && volts <= PitchGateDevice::max_gate_volts)) {
        out_of_range_value("the gate level is from 1 to 10 V");
    }
    device.gate_volts = volts;
}

void Project::set_pitch_gate_retrigger(TrackId track, double milliseconds)
{
    PitchGateDevice& device = pitch_gate_of(find_track(tracks_, track));
    if (!(milliseconds >= 0.0 && milliseconds <= PitchGateDevice::max_retrigger_ms)) {
        out_of_range_value("the retrigger gap is from 0 to 100 ms");
    }
    device.retrigger_ms = milliseconds;
}

void Project::set_pitch_gate_velocity_max(TrackId track, double volts)
{
    PitchGateDevice& device = pitch_gate_of(find_track(tracks_, track));
    if (!(volts >= PitchGateDevice::min_velocity_max_volts
          && volts <= PitchGateDevice::max_velocity_max_volts)) {
        out_of_range_value("the velocity's maximum is from 0.1 to 10 V");
    }
    device.velocity_max_volts = volts;
}

DeviceId Project::add_plugin_effect(TrackId track, const PluginInfo& plugin)
{
    Track& target = find_track(tracks_, track);
    if (!is_audio_effect(plugin)) {
        throw std::invalid_argument("Project: only an audio effect goes in a track's effects");
    }
    const DeviceId id{new_id()};
    target.plugin_effects.push_back(
        PluginDevice{.id = id, .format = plugin.format, .plugin_id = plugin.id, .name = plugin.name});
    return id;
}

void Project::remove_plugin_effect(TrackId track, DeviceId device)
{
    auto& effects = find_track(tracks_, track).plugin_effects;
    const auto found = std::find_if(effects.begin(), effects.end(),
                                    [device](const PluginDevice& effect) { return effect.id == device; });
    if (found == effects.end()) {
        throw std::out_of_range("Project: no such device");
    }
    effects.erase(found);
}

void Project::move_plugin_effect(TrackId track, DeviceId device, std::size_t index)
{
    auto& effects = find_track(tracks_, track).plugin_effects;
    const auto found = std::find_if(effects.begin(), effects.end(),
                                    [device](const PluginDevice& effect) { return effect.id == device; });
    if (found == effects.end()) {
        throw std::out_of_range("Project: no such device");
    }
    const auto from = static_cast<std::size_t>(found - effects.begin());
    const std::size_t to = std::min(index, effects.size() - 1);
    if (from < to) {
        std::rotate(found, found + 1, effects.begin() + static_cast<std::ptrdiff_t>(to) + 1);
    } else if (to < from) {
        std::rotate(effects.begin() + static_cast<std::ptrdiff_t>(to), found, found + 1);
    }
}

void Project::set_plugin_enabled(TrackId track, DeviceId device, bool enabled)
{
    Track& target = find_track(tracks_, track);
    if (target.instrument && target.instrument->id == device) {
        target.instrument->enabled = enabled;
        return;
    }
    const auto found = std::find_if(target.plugin_effects.begin(), target.plugin_effects.end(),
                                    [device](const PluginDevice& effect) { return effect.id == device; });
    if (found == target.plugin_effects.end()) {
        throw std::out_of_range("Project: no such device");
    }
    found->enabled = enabled;
}

void Project::rename_track(TrackId track, std::string name)
{
    find_track(tracks_, track).name = std::move(name);
}

void Project::set_track_colour(TrackId track, std::optional<Colour> colour)
{
    find_track(tracks_, track).colour = colour;
}

void Project::move_track(TrackId track, std::size_t index)
{
    move_within(tracks_, static_cast<std::size_t>(&find_track(tracks_, track) - tracks_.data()),
                index);
}

Scene& Project::scene_at(std::size_t scene)
{
    if (scene >= scenes_.size()) {
        throw std::out_of_range("Project: no such Scene");
    }
    return scenes_[scene];
}

SceneId Project::add_scene(std::string name, std::size_t index)
{
    index = std::min(index, scenes_.size());
    const SceneId id{new_id()};
    scenes_.insert(scenes_.begin() + static_cast<std::ptrdiff_t>(index),
                   Scene{.id = id, .name = std::move(name), .colour = std::nullopt});
    for (Track& track : tracks_) {
        track.slots.insert(track.slots.begin() + static_cast<std::ptrdiff_t>(index), Slot{});
    }
    return id;
}

void Project::remove_scene(std::size_t scene)
{
    (void)scene_at(scene);
    scenes_.erase(scenes_.begin() + static_cast<std::ptrdiff_t>(scene));
    for (Track& track : tracks_) {
        track.slots.erase(track.slots.begin() + static_cast<std::ptrdiff_t>(scene));
    }
}

SceneId Project::duplicate_scene(std::size_t scene)
{
    Scene copy = scene_at(scene);
    copy.id = SceneId{new_id()};
    const SceneId id = copy.id;
    scenes_.insert(scenes_.begin() + static_cast<std::ptrdiff_t>(scene) + 1, std::move(copy));
    for (Track& track : tracks_) {
        Slot slot = track.slots[scene];
        if (slot.clip) {
            slot.clip = copy_of(*slot.clip);
        }
        if (slot.midi_clip) {
            slot.midi_clip = copy_of(*slot.midi_clip);
        }
        track.slots.insert(track.slots.begin() + static_cast<std::ptrdiff_t>(scene) + 1,
                           std::move(slot));
    }
    return id;
}

void Project::rename_scene(std::size_t scene, std::string name)
{
    scene_at(scene).name = std::move(name);
}

void Project::set_scene_colour(std::size_t scene, std::optional<Colour> colour)
{
    scene_at(scene).colour = colour;
}

void Project::move_scene(std::size_t scene, std::size_t index)
{
    (void)scene_at(scene);
    move_within(scenes_, scene, index);
    for (Track& track : tracks_) {
        move_within(track.slots, scene, index);
    }
}

void Project::move_clip(TrackId from_track, std::size_t from_scene, TrackId to_track,
                        std::size_t to_scene)
{
    Slot& from = slot(from_track, from_scene);
    Slot& to = slot(to_track, to_scene);
    if (from.empty()) {
        throw std::invalid_argument("Project: the Slot holds no clip");
    }
    if (from.clip) {
        require_audio_track(find_track(tracks_, to_track));
    } else {
        require_midi_track(find_track(tracks_, to_track));
    }
    if (&from != &to) {
        to.clip = std::move(from.clip);
        to.midi_clip = std::move(from.midi_clip);
        from.clip.reset();
        from.midi_clip.reset();
    }
}

const AudioClip& Project::copy_clip(TrackId from_track, std::size_t from_scene, TrackId to_track,
                                    std::size_t to_scene)
{
    const AudioClip& source = filled(slot(from_track, from_scene));
    Slot& to = slot(to_track, to_scene);
    require_audio_track(find_track(tracks_, to_track));
    AudioClip copy = copy_of(source);
    to.clip = std::move(copy);
    return *to.clip;
}

const MidiClip& Project::copy_midi_clip(TrackId from_track, std::size_t from_scene,
                                        TrackId to_track, std::size_t to_scene)
{
    const MidiClip& source = midi_clip_in(from_track, from_scene);
    Slot& to = slot(to_track, to_scene);
    require_midi_track(find_track(tracks_, to_track));
    MidiClip copy = copy_of(source);
    to.midi_clip = std::move(copy);
    return *to.midi_clip;
}

std::optional<std::size_t> Project::duplicate_clip(TrackId track, std::size_t scene)
{
    Slot& source = slot(track, scene);
    if (source.empty()) {
        throw std::invalid_argument("Project: the Slot holds no clip");
    }
    auto& slots = find_track(tracks_, track).slots;
    for (std::size_t below = scene + 1; below < slots.size(); ++below) {
        if (slots[below].empty()) {
            // `slots` does not move, so `source` is still good.
            if (source.clip) {
                slots[below].clip = copy_of(*source.clip);
            } else {
                slots[below].midi_clip = copy_of(*source.midi_clip);
            }
            return below;
        }
    }
    return std::nullopt;
}

Tick AudioClip::region_end_tick() const
{
    if (end_tick) {
        return *end_tick;
    }
    if (!audio || anchors.empty()) {
        return start_tick;
    }
    const AnchorMap map(anchors, 1.0, frames_per_tick(audio->sample_rate(), source_tempo));
    return static_cast<Tick>(std::llround(map.tick_at(static_cast<double>(audio->frames()))));
}

double AudioClip::pitch_scale() const
{
    if (transpose == 0 && detune_cents == 0.0) {
        return 1.0;
    }
    return std::exp2((static_cast<double>(transpose) + detune_cents / 100.0) / 12.0);
}

namespace {

// A media reference in words for the user, with '/' between names on every
// platform, as the document writes it.
std::string reference_text(const std::filesystem::path& file)
{
    const std::u8string text = file.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

} // namespace

std::optional<std::string> media_mismatch(const AudioClip& clip,
                                          const std::shared_ptr<const AudioData>& audio)
{
    const std::string quoted = "\"" + reference_text(clip.file) + "\"";
    const std::size_t frames = audio->frames();
    const std::size_t end = clip.end.value_or(frames);
    if (end > frames || clip.start >= end) {
        return "the clip \"" + clip.name + "\" plays a part of " + quoted +
               " that is not in the file";
    }
    if (!clip.anchors.empty() && !valid_anchors(clip.anchors, frames)) {
        return "the clip \"" + clip.name + "\" has Anchors outside " + quoted;
    }
    if (clip.stretch) {
        AudioClip trial = clip;
        trial.audio = audio;
        if (trial.start_tick >= trial.region_end_tick()) {
            return "the clip \"" + clip.name + "\" has a start after its end in " + quoted;
        }
    }
    return std::nullopt;
}

Tempo AudioClip::implied_tempo() const
{
    if (!audio || anchors.size() < 2) {
        return source_tempo;
    }
    const double frames = static_cast<double>(anchors.back().sample - anchors.front().sample);
    const double ticks = static_cast<double>(anchors.back().tick - anchors.front().tick);
    const double bpm = 60.0 * static_cast<double>(audio->sample_rate()) * ticks
                       / (static_cast<double>(ticks_per_quarter_note) * frames);
    return Tempo::from_bpm(bpm);
}

void Project::fit(AudioClip& clip, const FileTempo& metadata) const
{
    if (clip.audio) {
        if (auto fitted = fit_anchors_from_metadata(clip.audio->frames(), clip.audio->sample_rate(),
                                                    metadata)) {
            clip.anchors = std::move(fitted->anchors);
            clip.source_tempo = fitted->source_tempo;
            return;
        }
    }
    FittedAnchors fitted = fit_anchors(clip.audio ? clip.audio->frames() : 0,
                                       clip.audio ? clip.audio->sample_rate() : 1, tempo_,
                                       time_signature_);
    clip.anchors = std::move(fitted.anchors);
    clip.source_tempo = fitted.source_tempo;
}

const AudioClip& Project::import_audio_clip(TrackId track, std::size_t scene,
                                            const std::filesystem::path& file, bool fit_to_tempo,
                                            MediaStorage storage)
{
    Slot& target = slot(track, scene);
    require_audio_track(find_track(tracks_, track));
    // The tempo the file states, if it is to be fitted (AUD-20).
    const FileTempo tempo_metadata = fit_to_tempo ? read_file_tempo(file) : FileTempo{};
    // Read first, so a file that is not audio is never copied in.
    if (!services_.cache) {
        services_.cache = std::make_shared<DecodeCache>(DecodeCache::default_folder());
    }
    auto audio = std::make_shared<const AudioData>(services_.cache->load(file));
    std::filesystem::path stored = storage == MediaStorage::reference
                                       ? reference_in_place(file)
                                       : copy_into_project(file, folder_);
    std::shared_ptr<const WaveformOverview> overview;
    if (const AudioClip* shared = loaded(stored)) {
        audio = shared->audio;
        overview = shared->overview;
    } else {
        overview = start_overview(stored.is_absolute() ? stored : folder_ / stored, audio);
    }
    AudioClip clip;
    clip.id = ClipId{new_id()};
    clip.name = utf8(file.stem());
    clip.file = std::move(stored);
    clip.audio = std::move(audio);
    clip.overview = std::move(overview);
    target.clip = std::move(clip);
    if (fit_to_tempo) {
        target.clip->stretch = true;
        target.clip->loop = true;
        fit(*target.clip, tempo_metadata);
    }
    return *target.clip;
}

std::size_t Project::collect_media()
{
    // Every copy is made before any clip changes. A clip that is offline is
    // left as it is (AUD-50): its file may not be there to copy.
    std::map<std::filesystem::path, std::filesystem::path> collected;
    for (const auto& track : tracks_) {
        for (const auto& slot : track.slots) {
            if (slot.clip && !slot.clip->offline() && slot.clip->file.is_absolute()
                && !collected.contains(slot.clip->file)) {
                collected.emplace(slot.clip->file, copy_into_project(slot.clip->file, folder_));
            }
        }
    }
    std::size_t changed = 0;
    for (auto& track : tracks_) {
        for (auto& slot : track.slots) {
            if (slot.clip && !slot.clip->offline() && slot.clip->file.is_absolute()) {
                slot.clip->file = collected.at(slot.clip->file);
                ++changed;
            }
        }
    }
    return changed;
}

namespace {

// Whether two media references name the same file as written.
bool same_reference(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return a == b || a.lexically_normal() == b.lexically_normal();
}

// `file` relative to `folder` if it lies inside it, once links are resolved;
// empty otherwise.
std::filesystem::path inside(const std::filesystem::path& file, const std::filesystem::path& folder)
{
    std::error_code ignored;
    const auto where = std::filesystem::weakly_canonical(file, ignored);
    const auto root = std::filesystem::weakly_canonical(folder, ignored);
    if (ignored || where.empty() || root.empty()) {
        return {};
    }
    auto relative = where.lexically_relative(root);
    if (relative.empty() || *relative.begin() == ".." || relative.is_absolute()) {
        return {};
    }
    return relative;
}

} // namespace

std::vector<OfflineMedia> Project::offline_media() const
{
    std::vector<OfflineMedia> found;
    for (const auto& track : tracks_) {
        for (const auto& slot : track.slots) {
            if (!slot.clip || !slot.clip->offline()) {
                continue;
            }
            const AudioClip& clip = *slot.clip;
            auto same = std::ranges::find_if(found, [&](const OfflineMedia& media) {
                return same_reference(media.file, clip.file);
            });
            if (same == found.end()) {
                found.push_back(OfflineMedia{
                    .file = clip.file,
                    .fault = clip.fault.value_or(MediaFault{
                        .kind = MediaFault::Kind::missing,
                        .message = "\"" + reference_text(clip.file) + "\" is missing"}),
                    .clips = {}});
                same = found.end() - 1;
            }
            same->clips.push_back(clip.id);
        }
    }
    return found;
}

std::size_t Project::relink_media(const std::filesystem::path& missing,
                                  const std::filesystem::path& file, MediaStorage storage)
{
    std::vector<AudioClip*> clips;
    for (auto& track : tracks_) {
        for (auto& slot : track.slots) {
            if (slot.clip && slot.clip->offline() && same_reference(slot.clip->file, missing)) {
                clips.push_back(&*slot.clip);
            }
        }
    }
    if (clips.empty()) {
        throw std::invalid_argument("Project: no clip is offline for that file");
    }
    // Read first, so a file that is not audio is never copied in, and nothing
    // changes if it will not do.
    if (!services_.cache) {
        services_.cache = std::make_shared<DecodeCache>(DecodeCache::default_folder());
    }
    auto audio = std::make_shared<const AudioData>(services_.cache->load(file));
    for (const AudioClip* clip : clips) {
        if (auto reason = media_mismatch(*clip, audio)) {
            throw std::invalid_argument("That file will not do: " + *reason);
        }
    }
    // A file already in the Project folder stays where it is.
    std::filesystem::path stored = inside(file, folder_);
    if (stored.empty()) {
        stored = storage == MediaStorage::reference ? reference_in_place(file)
                                                    : copy_into_project(file, folder_);
    }
    std::shared_ptr<const WaveformOverview> overview;
    // Shared with a clip that has the file loaded, unless the file has changed
    // since and what that clip holds does not fit these.
    const AudioClip* shared = loaded(stored);
    if (shared != nullptr && std::ranges::none_of(clips, [&](const AudioClip* clip) {
            return media_mismatch(*clip, shared->audio).has_value();
        })) {
        audio = shared->audio;
        overview = shared->overview;
    } else {
        overview = start_overview(stored.is_absolute() ? stored : folder_ / stored, audio);
    }
    for (AudioClip* clip : clips) {
        clip->file = stored;
        clip->audio = audio;
        clip->overview = overview;
        clip->fault.reset();
    }
    return clips.size();
}

AudioClip& Project::clip_in(TrackId track, std::size_t scene)
{
    auto& clip = slot(track, scene).clip;
    if (!clip) {
        throw std::invalid_argument("Project: the Slot holds no clip");
    }
    return *clip;
}

void Project::set_clip_launch_quantization(TrackId track, std::size_t scene,
                                           std::optional<LaunchQuantization> quantization)
{
    clip_in(track, scene).launch_quantization = quantization;
}

void Project::set_clip_region(TrackId track, std::size_t scene, std::size_t start,
                              std::optional<std::size_t> end)
{
    AudioClip& clip = clip_in(track, scene);
    if (clip.offline()) {
        throw std::invalid_argument("Project: an offline clip has no file to play a part of");
    }
    const std::size_t frames = clip.audio->frames();
    if (end.value_or(frames) > frames || start >= end.value_or(frames)) {
        throw std::invalid_argument(
            "Project: a clip's start must be before its end, and its end within the file");
    }
    clip.start = start;
    clip.end = end;
}

void Project::set_clip_stretch(TrackId track, std::size_t scene, bool stretch)
{
    AudioClip& clip = clip_in(track, scene);
    if (stretch && clip.anchors.empty()) {
        if (clip.offline()) {
            // Fitting needs the file's length (AUD-50).
            throw std::invalid_argument("Project: an offline clip has no file to fit to the tempo");
        }
        fit(clip, {});
    }
    clip.stretch = stretch;
    if (!stretch) {
        clip.loop = false; // only a stretched clip loops (AUD-12)
    }
}

void Project::set_clip_stretch_mode(TrackId track, std::size_t scene, StretchMode mode)
{
    clip_in(track, scene).stretch_mode = mode;
}

void Project::set_clip_transpose(TrackId track, std::size_t scene, int semitones)
{
    AudioClip& clip = clip_in(track, scene);
    if (semitones < -AudioClip::max_transpose || semitones > AudioClip::max_transpose) {
        throw std::invalid_argument("Project: a clip is transposed by at most 48 semitones");
    }
    if (semitones != 0 && !(clip.stretch && clip.stretch_mode == StretchMode::high_quality)) {
        throw std::invalid_argument("Project: only a stretched clip in High quality can be "
                                    "transposed");
    }
    clip.transpose = semitones;
}

void Project::set_clip_detune_cents(TrackId track, std::size_t scene, double cents)
{
    AudioClip& clip = clip_in(track, scene);
    // NaN fails both tests.
    if (!(cents >= -AudioClip::max_detune_cents && cents <= AudioClip::max_detune_cents)) {
        throw std::invalid_argument("Project: a clip is detuned by at most 50 cents");
    }
    if (cents != 0.0 && !(clip.stretch && clip.stretch_mode == StretchMode::high_quality)) {
        throw std::invalid_argument("Project: only a stretched clip in High quality can be "
                                    "detuned");
    }
    clip.detune_cents = cents;
}

void Project::set_clip_preserve_formants(TrackId track, std::size_t scene, bool preserve)
{
    clip_in(track, scene).preserve_formants = preserve;
}

void Project::set_clip_anchors(TrackId track, std::size_t scene, std::vector<Anchor> anchors)
{
    AudioClip& clip = clip_in(track, scene);
    if (clip.offline()) {
        // Anchors are frames of the file (AUD-50): none can be checked.
        throw std::invalid_argument("Project: an offline clip has no file to place Anchors in");
    }
    if (!valid_anchors(anchors, clip.audio->frames())) {
        throw std::invalid_argument(
            "Project: Anchors need at least one, with frames and ticks that increase, in the file");
    }
    clip.anchors = std::move(anchors);
}

void Project::set_clip_source_tempo(TrackId track, std::size_t scene, Tempo tempo)
{
    clip_in(track, scene).source_tempo = tempo;
}

void Project::set_clip_tick_region(TrackId track, std::size_t scene, Tick start,
                                   std::optional<Tick> end)
{
    AudioClip& clip = clip_in(track, scene);
    if (start < 0 || (!end && clip.anchors.empty())) {
        throw std::invalid_argument("Project: a clip's start is a tick from 0, and without an "
                                    "end the clip needs Anchors");
    }
    AudioClip trial = clip;
    trial.end_tick = end;
    if (start >= trial.region_end_tick()) {
        throw std::invalid_argument("Project: a clip's start must be before its end");
    }
    clip.start_tick = start;
    clip.end_tick = end;
}

void Project::set_clip_loop(TrackId track, std::size_t scene, bool loop,
                            std::optional<Tick> loop_start, std::optional<Tick> loop_length)
{
    AudioClip& clip = clip_in(track, scene);
    if (loop) {
        if (!clip.stretch) {
            throw std::invalid_argument("Project: only a stretched clip can loop");
        }
        const Tick start = loop_start.value_or(clip.start_tick);
        if (start < 0 || loop_length.value_or(clip.region_end_tick() - start) <= 0) {
            throw std::invalid_argument("Project: a loop starts at tick 0 or later and lasts "
                                        "longer than nothing");
        }
    }
    clip.loop = loop;
    clip.loop_start = loop_start;
    clip.loop_length = loop_length;
}

void Project::set_clip_gain_db(TrackId track, std::size_t scene, double gain_db)
{
    AudioClip& clip = clip_in(track, scene);
    // NaN fails the first test; -infinity (silence) is allowed.
    if (!(gain_db <= AudioClip::max_gain_db)) {
        throw std::invalid_argument("Project: a clip's gain is at most +24 dB");
    }
    clip.gain_db = gain_db;
}

void Project::set_clip_declick(TrackId track, std::size_t scene, bool declick)
{
    clip_in(track, scene).declick = declick;
}

void Project::set_clip_active(TrackId track, std::size_t scene, bool active)
{
    clip_in(track, scene).active = active;
}

void Project::set_clip_name(TrackId track, std::size_t scene, std::string name)
{
    clip_in(track, scene).name = std::move(name);
}

void Project::set_clip_colour(TrackId track, std::size_t scene, std::optional<Colour> colour)
{
    clip_in(track, scene).colour = colour;
}

void Project::set_clip_time_signature(TrackId track, std::size_t scene,
                                      std::optional<TimeSignature> signature)
{
    if (signature && !signature->valid()) {
        throw std::invalid_argument("Project: a time signature is 1 to 99 over 1, 2, 4, 8 or 16");
    }
    clip_in(track, scene).time_signature = signature;
}

void Project::remove_clip(TrackId track, std::size_t scene)
{
    Slot& target = slot(track, scene);
    target.clip.reset();
    target.midi_clip.reset();
}

// ---- MIDI output and MIDI clips ---------------------------------------------

void Project::set_track_midi_output(TrackId track, std::optional<MidiOutputTarget> output)
{
    Track& target = find_track(tracks_, track);
    if (!accepts_midi_clips(target.kind)) {
        throw IncompatibleSlot("Project: only a MIDI Track has a MIDI output");
    }
    if (output && (output->port.empty() || output->channel < MidiOutputTarget::min_channel
                   || output->channel > MidiOutputTarget::max_channel)) {
        throw std::invalid_argument(
            "Project: a MIDI output is a named port and a channel from 1 to 16");
    }
    target.midi_output = std::move(output);
}

MidiClip& Project::midi_clip_in(TrackId track, std::size_t scene)
{
    Slot& target = slot(track, scene);
    require_midi_track(find_track(tracks_, track));
    if (!target.midi_clip) {
        throw std::invalid_argument("Project: the Slot holds no MIDI clip");
    }
    return *target.midi_clip;
}

const MidiClip& Project::create_midi_clip(TrackId track, std::size_t scene)
{
    Slot& target = slot(track, scene);
    require_midi_track(find_track(tracks_, track));
    MidiClip clip;
    clip.id = ClipId{new_id()};
    clip.name = "MIDI clip";
    clip.length = time_signature_.ticks_per_bar();
    target.clip.reset();
    target.midi_clip = std::move(clip);
    return *target.midi_clip;
}

std::vector<ClipId> Project::import_midi_file(TrackId track, std::size_t scene,
                                              const std::filesystem::path& file)
{
    (void)slot(track, scene);
    require_midi_track(find_track(tracks_, track));
    // Read first, so a file that is not a MIDI file changes nothing. The
    // notes are copied out of it; nothing of the file is kept (MID-2).
    std::vector<MidiFileTrack> parts = read_midi_file(file);
    if (parts.empty()) {
        throw MidiFileError("the file \"" + utf8(file) + "\" holds no notes");
    }
    // A track of the file for each Slot, so Scenes are added to fit them.
    while (find_track(tracks_, track).slots.size() < scene + parts.size()) {
        (void)add_scene();
    }
    const Tick bar = time_signature_.ticks_per_bar();
    std::vector<ClipId> ids;
    for (std::size_t n = 0; n < parts.size(); ++n) {
        MidiClip clip;
        clip.id = ClipId{new_id()};
        clip.name = !parts[n].name.empty() ? std::move(parts[n].name)
                    : parts.size() > 1     ? utf8(file.stem()) + " " + std::to_string(n + 1)
                                           : utf8(file.stem());
        Tick last = 0;
        for (const MidiNote& note : parts[n].notes) {
            last = std::max(last, note.end());
        }
        clip.length = std::max<Tick>(1, (last + bar - 1) / bar) * bar;
        clip.notes = std::move(parts[n].notes);
        ids.push_back(clip.id);
        Slot& target = slot(track, scene + n);
        target.clip.reset();
        target.midi_clip = std::move(clip);
    }
    return ids;
}

void Project::add_midi_note(TrackId track, std::size_t scene, const MidiNote& note)
{
    add_note(midi_clip_in(track, scene).notes, note);
}

void Project::place_midi_notes(TrackId track, std::size_t scene,
                               std::span<const NotePlacement> placements, bool copy)
{
    place_notes(midi_clip_in(track, scene).notes, placements, copy);
}

void Project::remove_midi_notes(TrackId track, std::size_t scene,
                                std::span<const std::size_t> indices)
{
    MidiClip& clip = midi_clip_in(track, scene);
    std::vector<bool> doomed(clip.notes.size(), false);
    for (const std::size_t index : indices) {
        if (index >= doomed.size()) {
            throw std::out_of_range("Project: no such note");
        }
        if (doomed[index]) {
            throw std::invalid_argument("Project: a note is removed once");
        }
        doomed[index] = true;
    }
    std::size_t position = 0;
    std::erase_if(clip.notes, [&](const MidiNote&) { return doomed[position++]; });
}

void Project::remove_midi_note(TrackId track, std::size_t scene, std::size_t index)
{
    MidiClip& clip = midi_clip_in(track, scene);
    if (index >= clip.notes.size()) {
        throw std::out_of_range("Project: no such note");
    }
    clip.notes.erase(clip.notes.begin() + static_cast<std::ptrdiff_t>(index));
}

void Project::set_midi_clip_length(TrackId track, std::size_t scene, Tick length)
{
    MidiClip& clip = midi_clip_in(track, scene);
    if (length <= 0 || length < clip.end.value_or(0) || clip.start >= length) {
        throw std::invalid_argument(
            "Project: a clip's length is above 0 and reaches past its region's start and end");
    }
    clip.length = length;
}

void Project::set_midi_clip_region(TrackId track, std::size_t scene, Tick start,
                                   std::optional<Tick> end)
{
    MidiClip& clip = midi_clip_in(track, scene);
    if (start < 0 || end.value_or(clip.length) > clip.length || start >= end.value_or(clip.length)) {
        throw std::invalid_argument(
            "Project: a clip's start must be before its end, and its end within the clip");
    }
    clip.start = start;
    clip.end = end;
}

void Project::set_midi_clip_loop(TrackId track, std::size_t scene, bool loop,
                                 std::optional<Tick> loop_start, std::optional<Tick> loop_length)
{
    MidiClip& clip = midi_clip_in(track, scene);
    const Tick begin = loop_start.value_or(clip.start);
    if (begin < 0 || loop_length.value_or(clip.region_end() - begin) <= 0) {
        throw std::invalid_argument(
            "Project: a loop starts at tick 0 or later and lasts longer than nothing");
    }
    clip.loop = loop;
    clip.loop_start = loop_start;
    clip.loop_length = loop_length;
}

void Project::set_midi_clip_active(TrackId track, std::size_t scene, bool active)
{
    midi_clip_in(track, scene).active = active;
}

void Project::set_midi_clip_name(TrackId track, std::size_t scene, std::string name)
{
    midi_clip_in(track, scene).name = std::move(name);
}

void Project::set_midi_clip_colour(TrackId track, std::size_t scene, std::optional<Colour> colour)
{
    midi_clip_in(track, scene).colour = colour;
}

void Project::set_midi_clip_time_signature(TrackId track, std::size_t scene,
                                           std::optional<TimeSignature> signature)
{
    if (signature && !signature->valid()) {
        throw std::invalid_argument("Project: a time signature is 1 to 99 over 1, 2, 4, 8 or 16");
    }
    midi_clip_in(track, scene).time_signature = signature;
}

void Project::set_midi_clip_launch_quantization(TrackId track, std::size_t scene,
                                                std::optional<LaunchQuantization> quantization)
{
    midi_clip_in(track, scene).launch_quantization = quantization;
}

Slot& Project::slot(TrackId track, std::size_t scene)
{
    auto& slots = find_track(tracks_, track).slots;
    if (scene >= slots.size()) {
        throw std::out_of_range("Project: no such Scene");
    }
    return slots[scene];
}

const AudioClip* Project::loaded(const std::filesystem::path& file) const
{
    for (const auto& track : tracks_) {
        for (const auto& slot : track.slots) {
            if (slot.clip && slot.clip->audio && slot.clip->file == file) {
                return &*slot.clip;
            }
        }
    }
    return nullptr;
}

void Project::load_media(AudioClip& clip)
{
    if (const AudioClip* shared = loaded(clip.file)) {
        clip.audio = shared->audio;
        clip.overview = shared->overview;
        return;
    }
    if (!services_.cache) {
        services_.cache = std::make_shared<DecodeCache>(DecodeCache::default_folder());
    }
    // An absolute path (a file referenced in place, PRJ-4) replaces the
    // folder.
    const std::filesystem::path file = folder_ / clip.file;
    auto audio = std::make_shared<const AudioData>(services_.cache->load(file));
    clip.overview = start_overview(file, audio);
    clip.audio = std::move(audio);
}

std::shared_ptr<const WaveformOverview>
Project::start_overview(const std::filesystem::path& stored, const std::shared_ptr<const AudioData>& audio)
{
    if (!services_.worker) {
        services_.worker = std::make_shared<BackgroundWorker>();
    }
    auto overview = std::make_shared<WaveformOverview>(audio->channel_count(), audio->frames());
    // The task holds what it needs, so it is safe whatever happens to the
    // Project meanwhile; it reads the copy in the Project folder's media
    // folder, never the original.
    services_.worker->post([cache = services_.cache, overview, weak = std::weak_ptr<const AudioData>(audio),
                            stored] {
        // The task does not keep the audio alive: a clip removed before the
        // task starts is simply skipped.
        try {
            const std::string hash = DecodeCache::content_hash(stored);
            if (cache->load_overview(hash, *overview)) {
                return;
            }
            if (const auto strong = weak.lock()) {
                overview->compute(*strong);
            }
            cache->store_overview(hash, *overview);
        } catch (const std::exception&) {
            // The hash could not be made: compute without the cache.
            if (const auto strong = weak.lock()) {
                overview->compute(*strong);
            }
        }
    });
    return overview;
}

// ---- Undo (PRJ-30) ----------------------------------------------------------

namespace {

// A copy of the track without its Slots. The binding names every member of a
// Track, so it stops compiling when Track gains one: none can be left out of a
// snapshot by mistake.
Track head_of(const Track& track)
{
    const auto& [id, kind, name, colour, slots, mixer, cv_level_devices, clock_devices, instrument,
                 pitch_gate,
                 plugin_effects, midi_output, modulators] = track;
    (void)slots;
    return Track{.id = id,
                 .kind = kind,
                 .name = name,
                 .colour = colour,
                 .slots = {},
                 .mixer = mixer,
                 .cv_level_devices = cv_level_devices,
                 .clock_devices = clock_devices,
                 .instrument = instrument,
                 .pitch_gate = pitch_gate,
                 .plugin_effects = plugin_effects,
                 .midi_output = midi_output,
                 .modulators = modulators};
}

// The id of the clip in the Slot, if it holds one.
std::optional<ClipId> clip_in_slot(const Slot& slot) noexcept
{
    if (slot.clip) {
        return slot.clip->id;
    }
    if (slot.midi_clip) {
        return slot.midi_clip->id;
    }
    return std::nullopt;
}

// The element of `items` that `matches`, trying position `hint` first; null if
// none does.
template <typename Items, typename Matches>
const typename Items::value_type* find_from(const Items& items, std::size_t hint, Matches matches)
{
    if (hint < items.size() && matches(items[hint])) {
        return &items[hint];
    }
    for (const auto& item : items) {
        if (matches(item)) {
            return &item;
        }
    }
    return nullptr;
}

} // namespace

std::uint64_t Project::new_id() noexcept
{
    const std::uint64_t id = std::max(next_id_, unmade_id_);
    next_id_ = id + 1;
    unmade_id_ = id + 1;
    return id;
}

ProjectSnapshot Project::snapshot(const ProjectSnapshot* previous) const
{
    using Part = ProjectSnapshot::TrackPart;
    using SharedSlot = std::shared_ptr<const Slot>;

    ProjectSnapshot shot;
    shot.scenes_ = scenes_;
    shot.tempo_ = tempo_;
    shot.time_signature_ = time_signature_;
    shot.launch_quantization_ = launch_quantization_;
    shot.main_volume_db_ = main_volume_db_;
    shot.amounts_ = amounts_;
    shot.next_id_ = next_id_;

    // Every empty Slot is the same one, the previous snapshot's if it has one.
    SharedSlot empty;
    if (previous != nullptr) {
        for (const auto& part : previous->tracks_) {
            const auto* found = find_from(part->slots, 0,
                                          [](const SharedSlot& slot) { return slot->empty(); });
            if (found != nullptr) {
                empty = *found;
                break;
            }
        }
    }

    shot.tracks_.reserve(tracks_.size());
    for (std::size_t t = 0; t < tracks_.size(); ++t) {
        const Track& track = tracks_[t];
        const std::shared_ptr<const Part>* before = nullptr;
        if (previous != nullptr) {
            before = find_from(previous->tracks_, t, [&track](const std::shared_ptr<const Part>& part) {
                return part->head.id == track.id;
            });
        }
        Part part{.head = head_of(track), .slots = {}};
        part.slots.reserve(track.slots.size());
        bool same = before != nullptr && (*before)->head == part.head
                    && (*before)->slots.size() == track.slots.size();
        for (std::size_t s = 0; s < track.slots.size(); ++s) {
            const Slot& slot = track.slots[s];
            SharedSlot kept;
            if (slot.empty()) {
                if (!empty) {
                    empty = std::make_shared<const Slot>();
                }
                kept = empty;
            } else if (before != nullptr) {
                const std::optional<ClipId> clip = clip_in_slot(slot);
                const auto* found = find_from((*before)->slots, s, [&clip](const SharedSlot& old) {
                    return clip_in_slot(*old) == clip;
                });
                if (found != nullptr && **found == slot) {
                    kept = *found;
                }
            }
            if (!kept) {
                kept = std::make_shared<const Slot>(slot);
            }
            same = same && kept == (*before)->slots[s];
            part.slots.push_back(std::move(kept));
        }
        shot.tracks_.push_back(same ? *before : std::make_shared<const Part>(std::move(part)));
    }
    return shot;
}

void Project::restore(const ProjectSnapshot& snapshot)
{
    std::vector<Track> tracks;
    tracks.reserve(snapshot.tracks_.size());
    for (const auto& part : snapshot.tracks_) {
        Track track = part->head;
        track.slots.reserve(part->slots.size());
        for (const auto& slot : part->slots) {
            track.slots.push_back(*slot);
        }
        tracks.push_back(std::move(track));
    }
    tracks_ = std::move(tracks);
    scenes_ = snapshot.scenes_;
    tempo_ = snapshot.tempo_;
    time_signature_ = snapshot.time_signature_;
    launch_quantization_ = snapshot.launch_quantization_;
    main_volume_db_ = snapshot.main_volume_db_;
    amounts_ = snapshot.amounts_;
    unmade_id_ = std::max(unmade_id_, next_id_);
    next_id_ = snapshot.next_id_;
}

bool operator==(const ProjectSnapshot& a, const ProjectSnapshot& b)
{
    if (a.scenes_ != b.scenes_ || a.tempo_ != b.tempo_ || a.time_signature_ != b.time_signature_
        || a.launch_quantization_ != b.launch_quantization_
        || a.main_volume_db_ != b.main_volume_db_ || a.amounts_ != b.amounts_
        || a.next_id_ != b.next_id_ || a.tracks_.size() != b.tracks_.size()) {
        return false;
    }
    for (std::size_t t = 0; t < a.tracks_.size(); ++t) {
        const auto& x = a.tracks_[t];
        const auto& y = b.tracks_[t];
        if (x == y) {
            continue;
        }
        if (!(x->head == y->head) || x->slots.size() != y->slots.size()) {
            return false;
        }
        for (std::size_t s = 0; s < x->slots.size(); ++s) {
            if (x->slots[s] != y->slots[s] && !(*x->slots[s] == *y->slots[s])) {
                return false;
            }
        }
    }
    return true;
}

namespace {

std::size_t bytes_of(const std::string& text) noexcept
{
    return text.capacity() + 1;
}

std::size_t bytes_of(const Track& head) noexcept
{
    std::size_t bytes = sizeof(Track) + bytes_of(head.name);
    bytes += head.cv_level_devices.capacity() * sizeof(CvLevelDevice);
    bytes += head.clock_devices.capacity() * sizeof(ClockDevice);
    bytes += head.plugin_effects.capacity() * sizeof(PluginDevice);
    if (head.pitch_gate) {
        bytes += head.pitch_gate->voices.capacity() * sizeof(PitchGateVoiceOutputs);
        for (const PitchGateVoiceOutputs& voice : head.pitch_gate->voices) {
            for (const auto* output : {&voice.pitch, &voice.gate, &voice.velocity}) {
                bytes += output->has_value() ? bytes_of(**output) : 0;
            }
        }
    }
    bytes += head.modulators.capacity() * sizeof(Lfo);
    return bytes;
}

std::size_t bytes_of(const Slot& slot) noexcept
{
    std::size_t bytes = sizeof(Slot);
    if (slot.clip) {
        bytes += bytes_of(slot.clip->name) + slot.clip->file.native().capacity()
                 + slot.clip->anchors.capacity() * sizeof(Anchor);
    }
    if (slot.midi_clip) {
        bytes += bytes_of(slot.midi_clip->name)
                 + slot.midi_clip->notes.capacity() * sizeof(MidiNote);
    }
    return bytes;
}

} // namespace

std::size_t ProjectSnapshot::bytes_beyond(const ProjectSnapshot& other) const
{
    std::size_t bytes = sizeof(ProjectSnapshot) + scenes_.capacity() * sizeof(Scene)
                        + tracks_.capacity() * sizeof(tracks_.front())
                        + amounts_.capacity() * sizeof(ModulationAmount);
    for (const Scene& scene : scenes_) {
        bytes += bytes_of(scene.name);
    }
    const auto shares_part = [&other](const std::shared_ptr<const TrackPart>& part) {
        return std::ranges::find(other.tracks_, part) != other.tracks_.end();
    };
    const auto shares_slot = [&other](const std::shared_ptr<const Slot>& slot) {
        return std::ranges::any_of(other.tracks_, [&slot](const auto& part) {
            return std::ranges::find(part->slots, slot) != part->slots.end();
        });
    };
    std::vector<const Slot*> counted;
    for (const auto& part : tracks_) {
        if (shares_part(part)) {
            continue;
        }
        bytes += sizeof(TrackPart) + bytes_of(part->head)
                 + part->slots.capacity() * sizeof(part->slots.front());
        for (const auto& slot : part->slots) {
            if (std::ranges::find(counted, slot.get()) != counted.end() || shares_slot(slot)) {
                continue;
            }
            counted.push_back(slot.get());
            bytes += bytes_of(*slot);
        }
    }
    return bytes;
}

} // namespace evenflow::engine
