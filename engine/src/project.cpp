// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_odds.hpp"
#include "track_routes.hpp"

#include <evenflow/engine/beats.hpp>
#include <evenflow/engine/reverse.hpp>
#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/takes.hpp>
#include <evenflow/engine/timeline_edit.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/automation_span.hpp>

#include <evenflow/engine/preset.hpp>
#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/file_tempo.hpp>
#include <evenflow/engine/media.hpp>
#include <evenflow/engine/midi_clip_transforms.hpp>
#include <evenflow/engine/midi_file.hpp>
#include <evenflow/engine/note_tools.hpp>


#include <algorithm>
#include <cmath>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <set>
#include <variant>
#include <vector>

namespace evenflow::engine {
namespace {

// The id of the clip in the Slot, if it holds one.
std::optional<ClipId> clip_in_slot(const Slot& slot) noexcept
{
    return slot.empty() ? std::nullopt : std::optional(slot.clip->id);
}

void check_next_action(const NextAction& action)
{
    if (!valid(action)) {
        throw std::invalid_argument("a Next Action's chance, times or length is out of range");
    }
}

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
    if (!slot.clip.audio()) {
        throw std::invalid_argument("Project: the Slot holds no clip");
    }
    return *slot.clip.audio();
}

void require_audio_track(const Track& track)
{
    if (!accepts_audio_clips(track.kind)) {
        throw IncompatibleSlot("Project: an audio clip goes on an Audio Track only");
    }
}

void require_midi_track(const Track& track)
{
    if (!accepts_midi_clips(track.kind)) {
        throw IncompatibleSlot("Project: a MIDI clip goes on a MIDI Track only");
    }
}

// A level the Project accepts: at most `most`, and not NaN.
double checked_level(double level_db, double most)
{
    if (std::isnan(level_db)) {
        throw std::invalid_argument("Project: a volume is a number of decibels");
    }
    return std::min(level_db, most);
}
// A volume: at most +6 dB (MIX-1).
double checked_volume(double volume_db)
{
    return checked_level(volume_db, MixerStrip::max_volume_db);
}

// An Audio Track, which may have an input (TRK-23); throws for another kind.
Track& with_input(std::vector<Track>& tracks, TrackId id)
{
    Track& found = find_track(tracks, id);
    if (found.kind != TrackKind::audio) {
        throw std::invalid_argument("Project: only an Audio Track has an input");
    }
    return found;
}

// Throws unless `other` is a MIDI Track and not `track` itself.
void require_other_midi_track(const std::vector<Track>& tracks, TrackId track, TrackId other)
{
    if (other == track || !accepts_midi_clips(find_track(tracks, other).kind)) {
        throw std::invalid_argument("Project: notes go from a MIDI Track to another one");
    }
}

// The Send of `track` to the Return `to`, const or not.
template <typename SomeTrack>
auto& find_send(SomeTrack& track, TrackId to)
{
    const auto found = std::ranges::find(track.sends, to, &Send::to);
    if (found == track.sends.end()) {
        throw std::out_of_range("Project: no such Return to send to");
    }
    return *found;
}

} // namespace

Project::Project(std::filesystem::path folder, std::size_t scene_count, MediaServices services)
    : folder_(std::move(folder)), services_(std::move(services))
{
    contents_.main.id = main_track;
    contents_.main.name = "Main";
    for (std::size_t n = 0; n < scene_count; ++n) {
        contents_.scenes.push_back(Scene{.id = SceneId{new_id()}, .name = {}, .colour = std::nullopt});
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
    std::vector<SignatureChange> changes = contents_.tempo_map.signatures();
    changes.front().signature = signature;
    contents_.tempo_map = TempoMap(contents_.tempo_map.tempos(), std::move(changes));
}

void Project::set_tempo(Tempo tempo)
{
    std::vector<TempoChange> changes = contents_.tempo_map.tempos();
    changes.front().tempo = tempo;
    contents_.tempo_map = TempoMap(std::move(changes), contents_.tempo_map.signatures());
}

void Project::set_tempo_changes(std::vector<TempoChange> changes)
{
    if (const auto refused = changes_refusal(changes)) {
        throw std::invalid_argument("Project: " + *refused);
    }
    changes.back().ramps = false; // to nothing
    contents_.tempo_map = TempoMap(std::move(changes), contents_.tempo_map.signatures());
}

void Project::set_signature_changes(std::vector<SignatureChange> changes)
{
    if (const auto refused = changes_refusal(changes)) {
        throw std::invalid_argument("Project: " + *refused);
    }
    contents_.tempo_map = TempoMap(contents_.tempo_map.tempos(), std::move(changes));
}

void Project::set_loop_range(const LoopRange& range)
{
    if (!range.valid()) {
        throw std::invalid_argument(
            "Project: the loop range is at least a 1/16 note long and starts at tick 0 or later");
    }
    contents_.loop_range = range;
}

namespace {

Place& find_place(std::vector<Place>& places, PlaceId id)
{
    const auto found = std::ranges::find(places, id, &Place::id);
    if (found == places.end()) {
        throw std::out_of_range("Project: no such place");
    }
    return *found;
}

} // namespace

const Place* Project::place(PlaceId id) const noexcept
{
    const auto found = std::ranges::find(contents_.places, id, &Place::id);
    return found == contents_.places.end() ? nullptr : &*found;
}

const Place* Project::place_at(Tick tick) const noexcept
{
    const auto found = std::ranges::find(contents_.places, tick, &Place::at);
    return found == contents_.places.end() ? nullptr : &*found;
}

PlaceId Project::add_place(Tick at, std::string name)
{
    if (at < 0 || place_at(at) != nullptr) {
        throw std::invalid_argument("Project: a place is at tick 0 or later, where there is none");
    }
    const PlaceId id{new_id()};
    contents_.places.insert(std::ranges::upper_bound(contents_.places, at, {}, &Place::at),
                   Place{.id = id, .at = at, .name = std::move(name)});
    return id;
}

void Project::move_place(PlaceId id, Tick to)
{
    Place& moved = find_place(contents_.places, id);
    const Place* const there = place_at(to);
    if (to < 0 || (there != nullptr && there != &moved)) {
        throw std::invalid_argument("Project: a place is at tick 0 or later, where there is none");
    }
    moved.at = to;
    std::ranges::sort(contents_.places, {}, &Place::at);
}

void Project::rename_place(PlaceId id, std::string name)
{
    find_place(contents_.places, id).name = std::move(name);
}

void Project::set_place_colour(PlaceId id, std::optional<Colour> colour)
{
    find_place(contents_.places, id).colour = colour;
}

void Project::set_place_stops(PlaceId id, bool stops) { find_place(contents_.places, id).stops = stops; }

void Project::remove_place(PlaceId id)
{
    (void)find_place(contents_.places, id);
    std::erase_if(contents_.places, [id](const Place& place) { return place.id == id; });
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

void Project::set_track_output(TrackId track, AudioOutput output)
{
    Track& target = find_track(tracks_, track);
    if (output.kind == AudioOutput::Kind::hardware && output.hardware.empty()) {
        throw std::invalid_argument("Project: a hardware output has a name");
    }
    if (output.kind != AudioOutput::Kind::hardware) {
        output.hardware.clear();
    }
    if (output.kind != AudioOutput::Kind::track) {
        output.track = {};
    } else if (output.track == track
               || find_track(tracks_, output.track).kind != TrackKind::audio) {
        throw std::invalid_argument("Project: an output to a track goes to another Audio Track");
    }
    if (!loop_of_output(track, output).empty()) {
        throw std::invalid_argument("Project: the track's sound would come back to it");
    }
    target.audio_output = std::move(output);
}

void Project::set_track_input(TrackId track, std::optional<TrackId> from, TapPoint tap)
{
    Track& target = with_input(tracks_, track);
    if (from && *from == track) {
        throw std::invalid_argument("Project: an input takes another track");
    }
    if (from && !loop_of_input(track, *from).empty()) {
        throw std::invalid_argument("Project: the track's sound would come back to it");
    }
    if (!target.audio_input.hardware.empty()) {
        target.audio_input.hardware.clear();
        target.audio_input.monitor = InputMonitor::on;
    }
    target.audio_input.main = false;
    target.audio_input.track = from;
    target.audio_input.tap = tap;
    target.audio_input.output.reset();
}

void Project::set_track_input(TrackId track, TrackId from, PluginOutput output)
{
    if (!std::holds_alternative<PluginDevice>(device(from, output.device))) {
        throw std::invalid_argument("Project: only a plugin has further outputs");
    }
    if (output.number == 0) {
        throw std::invalid_argument("Project: a plugin's first output goes through its own track");
    }
    set_track_input(track, from, with_input(tracks_, track).audio_input.tap);
    with_input(tracks_, track).audio_input.output = output;
}

void Project::set_hardware_input(TrackId track, std::string name)
{
    AudioInput& input = with_input(tracks_, track).audio_input;
    if (name.empty()) {
        throw std::invalid_argument("Project: a hardware input has a name");
    }
    input = {.track = std::nullopt,
             .tap = input.tap,
             .monitor = input.hardware.empty() ? InputMonitor::automatic : input.monitor,
             .output = std::nullopt,
             .hardware = std::move(name)};
}

void Project::set_main_input(TrackId track)
{
    AudioInput& input = with_input(tracks_, track).audio_input;
    input = {.tap = input.tap,
             .monitor = input.hardware.empty() ? input.monitor : InputMonitor::on,
             .main = true};
}

std::int64_t TrackDelay::frames(double sample_rate) const noexcept
{
    const double limit = max_ms * sample_rate / 1000.0;
    const double asked = unit == Unit::ms ? amount * sample_rate / 1000.0 : amount;
    return static_cast<std::int64_t>(std::llround(std::clamp(asked, -limit, limit)));
}

void Project::set_track_delay(TrackId track, TrackDelay delay)
{
    if (std::isnan(delay.amount)) {
        throw std::invalid_argument("Project: a delay is a number");
    }
    const double limit =
        delay.unit == TrackDelay::Unit::ms ? TrackDelay::max_ms : TrackDelay::max_samples;
    delay.amount = std::clamp(delay.amount, -limit, limit);
    if (delay.unit == TrackDelay::Unit::samples) {
        delay.amount = std::round(delay.amount);
    }
    find_track(tracks_, track).delay = delay;
}

void Project::set_track_tuning(TrackId track, std::optional<ChosenTuning> tuning)
{
    Track& target = find_track(tracks_, track);
    if (target.kind != TrackKind::midi) {
        throw std::invalid_argument("Project: only a MIDI Track has a tuning of its own");
    }
    target.tuning = std::move(tuning);
}

void Project::set_track_bend_range(TrackId track, std::optional<double> semitones)
{
    Track& target = find_track(tracks_, track);
    if (target.kind != TrackKind::midi || (semitones && std::isnan(*semitones))) {
        throw std::invalid_argument("Project: a MIDI Track is tuned by a bend of 1 to 96 semitones");
    }
    target.bend_range = semitones;
    if (semitones) {
        target.bend_range =
            std::clamp(*semitones, Track::least_bend_range, Track::most_bend_range);
    }
}

void Project::set_placed_as_heard(TrackId track, bool as_heard)
{
    Track& target = find_track(tracks_, track);
    if (target.kind != TrackKind::audio && target.kind != TrackKind::midi) {
        throw std::invalid_argument("Project: only Audio and MIDI Tracks are recorded");
    }
    target.placed_as_heard = as_heard;
}

void Project::set_input_monitor(TrackId track, InputMonitor monitor)
{
    with_input(tracks_, track).audio_input.monitor = monitor;
}

std::vector<TrackId> Project::loop_of_output(TrackId track, const AudioOutput& output) const
{
    const Track& from = find_track(tracks_, track);
    std::optional<TrackId> to;
    if (output.kind == AudioOutput::Kind::main_or_group) {
        to = from.group;
    } else if (output.kind == AudioOutput::Kind::track) {
        to = output.track;
    }
    std::vector<TrackId> loop = to ? way_between(*to, track) : std::vector<TrackId>{};
    if (!loop.empty()) {
        loop.insert(loop.begin(), track);
    }
    return loop;
}

std::vector<TrackId> Project::loop_of_input(TrackId track, TrackId from) const
{
    (void)find_track(tracks_, from);
    std::vector<TrackId> loop = way_between(track, from);
    if (!loop.empty()) {
        loop.insert(loop.begin(), from);
    }
    return loop;
}

std::vector<TrackId> Project::way_between(TrackId from, TrackId to,
                                          const std::vector<TrackId>& moved,
                                          std::optional<TrackId> into) const
{
    // Each track found, and where in this list the one it was found from is.
    std::vector<std::pair<TrackId, std::size_t>> found{{from, 0}};
    for (std::size_t n = 0; n < found.size(); ++n) {
        const Track& track = find_track(tracks_, found[n].first);
        const bool is_moved = std::ranges::find(moved, track.id) != moved.end();
        for (const TrackId next : sound_goes_to(tracks_, track, is_moved ? into : track.group)) {
            if (next == to) {
                std::vector<TrackId> way{found[n].first};
                for (std::size_t at = n; at != 0;) {
                    at = found[at].second;
                    way.push_back(found[at].first);
                }
                std::ranges::reverse(way);
                return way;
            }
            if (std::ranges::find(found, next, &std::pair<TrackId, std::size_t>::first)
                == found.end()) {
                found.emplace_back(next, n);
            }
        }
    }
    return {};
}

bool Project::has_loop() const
{
    // Takes away the tracks that nothing left goes into, as long as there are any: a
    // track left over is in a loop, or after one.
    std::vector<std::vector<std::size_t>> next(tracks_.size());
    std::vector<std::size_t> into(tracks_.size(), 0);
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        for (const TrackId to : sound_goes_to(tracks_, tracks_[n], tracks_[n].group)) {
            const std::size_t at = position_of(to);
            next[n].push_back(at);
            ++into[at];
        }
    }
    std::vector<std::size_t> loose;
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        if (into[n] == 0) {
            loose.push_back(n);
        }
    }
    std::size_t taken = 0;
    while (!loose.empty()) {
        const std::size_t n = loose.back();
        loose.pop_back();
        ++taken;
        for (const std::size_t at : next[n]) {
            if (--into[at] == 0) {
                loose.push_back(at);
            }
        }
    }
    return taken != tracks_.size();
}

bool Project::is_plugin_on(TrackId track, DeviceId device) const
{
    const Device* const found = find_device(devices_on(track), device);
    return found != nullptr && std::holds_alternative<PluginDevice>(*found);
}

void Project::make_whole()
{
    arrange_sends();
    drop_loose_routes();
    give_tags();
    drop_loose_amounts();
}

void Project::drop_loose_routes()
{
    const auto gone = [this](TrackId id) {
        return std::ranges::find(tracks_, id, &Track::id) == tracks_.end();
    };
    const auto drop = [&](Track& track) {
        for_each_route(track, [&](RouteKind, std::optional<TrackId>& chosen) {
            if (chosen && *chosen != main_track && gone(*chosen)) {
                chosen.reset(); // a follower listens to its own track again, or to Main (FOL-1)
            }
        });
    };
    drop(contents_.main);
    for (Modulator& modulator : contents_.modulators) {
        if (Follower* const follower = modulator.follower();
            follower != nullptr && follower->source && *follower->source != main_track
            && gone(*follower->source)) {
            follower->source.reset();
        }
    }
    for (Track& track : tracks_) {
        const bool sent_notes = track.midi_output && track.midi_output->track;
        drop(track);
        if (sent_notes && !track.midi_output->track) {
            track.midi_output.reset();
        }
        AudioInput& input = track.audio_input;
        if (input.output
            && (!input.track || !is_plugin_on(*input.track, input.output->device))) {
            input.track.reset();
            input.output.reset();
        }
    }
    // Back to Main or its Group, one at a time, unless its sound would come back to it
    // from there.
    for (Track& track : tracks_) {
        if (track.audio_output.kind == AudioOutput::Kind::track
            && gone(track.audio_output.track)) {
            track.audio_output = loop_of_output(track.id, {}).empty() ? AudioOutput{}
                                                                      : AudioOutput::sends_only();
        }
    }
}

void Project::set_solo_safe(TrackId track, bool solo_safe)
{
    Track& target = find_track(tracks_, track);
    if (target.kind != TrackKind::return_track) {
        throw std::invalid_argument("Project: only a Return can be solo safe");
    }
    target.mixer.solo_safe = solo_safe;
}

bool Project::any_solo() const noexcept
{
    return std::any_of(tracks_.begin(), tracks_.end(),
                       [](const Track& track) { return track.mixer.solo; });
}

const Send& Project::send(TrackId track, TrackId to) const
{
    return find_send(find_track(tracks_, track), to);
}

void Project::set_send_level(TrackId track, TrackId to, double level_db)
{
    find_send(find_track(tracks_, track), to).level_db =
        checked_level(level_db, Send::max_level_db);
}

void Project::set_send_pre_fader(TrackId track, TrackId to, bool pre_fader)
{
    find_send(find_track(tracks_, track), to).pre_fader = pre_fader;
}

void Project::set_main_volume(double volume_db)
{
    contents_.main.mixer.volume_db = checked_volume(volume_db);
}

void Project::set_crossfader(double position)
{
    if (std::isnan(position)) {
        throw std::invalid_argument("Project: the crossfader is at a number from -1 to +1");
    }
    contents_.crossfader.position = std::clamp(position, Crossfader::at_a, Crossfader::at_b);
}

const Groove* Project::groove(GrooveId id) const noexcept
{
    const auto found = std::ranges::find(contents_.grooves, id, &Groove::id);
    return found != contents_.grooves.end() ? &*found : nullptr;
}

GrooveId Project::add_groove(Groove groove)
{
    if (!groove.valid()) {
        throw std::invalid_argument("Project: a groove has steps that move at most half of one");
    }
    for (const Groove& there : contents_.grooves) {
        groove.id = there.id;
        if (groove == there) {
            return there.id;
        }
    }
    groove.id = GrooveId{new_id()};
    return contents_.grooves.emplace_back(std::move(groove)).id;
}

void Project::set_groove_amount(double amount)
{
    if (std::isnan(amount)) {
        throw std::invalid_argument("Project: the amount of groove is a number from 0 to 1.3");
    }
    contents_.groove_amount = std::clamp(amount, groove_least_amount, groove_most_amount);
}

void Project::set_crossfade_side(TrackId track, CrossfadeSide side)
{
    find_track(tracks_, track).mixer.side = side;
}

namespace {

// What a graph takes while it plays (RenderGraph::set_mixer()): strips, Sends, and the settings of
// effects, which move as a strip does, with the gains of sidechains.
void take_effects(std::vector<Device>& devices, const std::vector<Device>& others)
{
    // A Layer's strip moves as a track's does (STK-10).
    for_each_layer(devices, [&others](StackDevice&, Layer& layer) {
        if (const Layer* const its = find_layer(others, layer.id)) {
            layer.strip = its->strip;
        }
    });
    for_each_device(devices, [&others](Device& device) {
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            for (Macro& macro : stack->macros) {
                if (const Macro* const its = find_macro(others, macro.id)) {
                    macro.value = its->value;
                }
            }
        }
        const Device* const found = find_device(others, id_of(device));
        if (found == nullptr) {
            return;
        }
        if (auto* const plugin = std::get_if<PluginDevice>(&device)) {
            if (const auto* const its = std::get_if<PluginDevice>(found)) {
                plugin->sidechain.gain_db = its->sidechain.gain_db;
            }
            return;
        }
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            if (const auto* const its = std::get_if<StackDevice>(found)) {
                stack->selector = its->selector;
            }
            return;
        }
        if (auto* const gates = std::get_if<PitchGateDevice>(&device)) {
            if (const auto* const its = std::get_if<PitchGateDevice>(found)) {
                gates->input_gain_db = its->input_gain_db;
            }
            return;
        }
        auto* const effect = std::get_if<EffectDevice>(&device);
        const auto* const source = std::get_if<EffectDevice>(found);
        if (effect != nullptr && source != nullptr
            && source->values.size() == effect->values.size()) {
            std::ranges::copy(source->values, effect->values.begin());
            effect->sidechain.gain_db = source->sidechain.gain_db;
            // Of its two states only the one that it is in is heard (DEV-1).
            effect->other = source->other;
            effect->in_b = source->in_b;
        }
    });
}

void take_mixer(Track& track, const Track& source)
{
    track.mixer = source.mixer;
    take_effects(track.devices, source.devices);
    for (Send& send : track.sends) {
        const auto found = std::ranges::find(source.sends, send.to, &Send::to);
        if (found != source.sends.end()) {
            send = *found;
        }
    }
}

void take_mixer(ProjectContents& contents, const ProjectContents& source)
{
    contents.crossfader = source.crossfader;
    contents.groove_amount = source.groove_amount;
    contents.main.mixer = source.main.mixer;
    take_effects(contents.main.devices, source.main.devices);
}

} // namespace

void Project::take_mixer_from(const Project& other)
{
    take_mixer(contents_, other.contents_);
    for (Track& track : tracks_) {
        const auto source = std::ranges::find(other.tracks_, track.id, &Track::id);
        if (source != other.tracks_.end()) {
            take_mixer(track, *source);
        }
    }
}

TrackId Project::add_audio_track(std::string name)
{
    return add_track(TrackKind::audio, std::move(name));
}

TrackId Project::add_midi_track(std::string name)
{
    return add_track(TrackKind::midi, std::move(name));
}

TrackId Project::add_group(std::string name)
{
    return add_track(TrackKind::group, std::move(name));
}

TrackId Project::add_return(std::string name)
{
    return add_track(TrackKind::return_track, std::move(name));
}

std::size_t Project::first_return() const noexcept
{
    const auto found = std::ranges::find(tracks_, TrackKind::return_track, &Track::kind);
    return static_cast<std::size_t>(found - tracks_.begin());
}

void Project::arrange_sends()
{
    const std::size_t first = first_return();
    for (Track& track : tracks_) {
        std::vector<Send> sends;
        for (std::size_t n = first; n < tracks_.size(); ++n) {
            const TrackId to = tracks_[n].id;
            const auto found = std::ranges::find(track.sends, to, &Send::to);
            sends.push_back(found != track.sends.end() ? *found : Send{.to = to});
        }
        track.sends = std::move(sends);
    }
}

std::size_t Project::position_of(TrackId track) const
{
    return static_cast<std::size_t>(&find_track(tracks_, track) - tracks_.data());
}

std::size_t Project::track_end(std::size_t position) const
{
    // What a Group holds comes right after it, so it ends at the first track
    // that is in no Group from `position` on.
    std::size_t end = position + 1;
    while (end < tracks_.size() && tracks_[end].group
           && position_of(*tracks_[end].group) >= position) {
        ++end;
    }
    return end;
}

std::size_t Project::move_tracks(std::size_t from, std::size_t end, std::size_t to)
{
    const auto at = [this](std::size_t n) {
        return tracks_.begin() + static_cast<std::ptrdiff_t>(n);
    };
    if (to >= end) {
        std::rotate(at(from), at(end), at(to));
        return to - (end - from);
    }
    std::rotate(at(to), at(from), at(end));
    return to;
}

std::vector<TrackId> Project::outermost(const std::vector<TrackId>& tracks) const
{
    std::vector<std::size_t> positions;
    for (const TrackId track : tracks) {
        positions.push_back(position_of(track));
    }
    std::ranges::sort(positions);
    std::vector<TrackId> found;
    std::size_t end = 0;
    for (const std::size_t position : positions) {
        if (position >= end) {
            found.push_back(tracks_[position].id);
            end = track_end(position);
        }
    }
    return found;
}

void Project::place_tracks(const std::vector<TrackId>& tracks, std::optional<TrackId> group,
                           std::optional<TrackId> before)
{
    const std::vector<TrackId> moved = outermost(tracks);
    const auto is_return = [this](TrackId track) {
        return tracks_[position_of(track)].kind == TrackKind::return_track;
    };
    if ((group || (before && !is_return(*before))) && std::ranges::any_of(moved, is_return)) {
        throw std::invalid_argument("Project: the Returns stand after the tracks, in no Group");
    }
    if (group) {
        const std::size_t into = position_of(*group);
        if (tracks_[into].kind != TrackKind::group) {
            throw std::invalid_argument("Project: only a Group holds tracks");
        }
        for (const TrackId track : moved) {
            const std::size_t from = position_of(track);
            if (into >= from && into < track_end(from)) {
                throw std::invalid_argument("Project: a Group cannot be in itself");
            }
        }
    }
    if (before && tracks_[position_of(*before)].group != group) {
        throw std::invalid_argument("Project: the track to go before is in another Group");
    }
    // Into the Group, the sound of what moves must not come back to it (TRK-27).
    if (group && !way_between(*group, *group, moved, group).empty()) {
        throw std::invalid_argument("Project: the track's sound would come back to it");
    }
    // One that moves itself marks the place of the next that stays.
    while (before && std::ranges::find(moved, *before) != moved.end()) {
        const std::size_t next = track_end(position_of(*before));
        before = next < tracks_.size() && tracks_[next].group == group
                     ? std::optional(tracks_[next].id)
                     : std::nullopt;
    }
    for (const TrackId track : moved) {
        const std::size_t from = position_of(track);
        const std::size_t end = track_end(from);
        const std::size_t last = is_return(track) ? tracks_.size() : first_return();
        const std::size_t to = before  ? std::min(position_of(*before), last)
                               : group ? track_end(position_of(*group))
                                       : last;
        const std::size_t now = to == end ? from : move_tracks(from, end, to);
        tracks_[now].group = group;
    }
    make_whole();
}

TrackId Project::group_tracks(const std::vector<TrackId>& tracks, std::string name)
{
    const std::vector<TrackId> held = outermost(tracks);
    if (held.empty()) {
        throw std::invalid_argument("Project: no tracks to group");
    }
    if (position_of(held.back()) >= first_return()) {
        throw std::invalid_argument("Project: a Return is in no Group");
    }
    const TrackId first = held.front();
    // The new Group goes where the first is, so all goes there as if it were not.
    const std::optional<TrackId> around = tracks_[position_of(first)].group;
    if (around && !way_between(*around, *around, held, around).empty()) {
        throw std::invalid_argument("Project: the track's sound would come back to it");
    }
    const TrackId group = add_group(std::move(name));
    place_tracks({group}, tracks_[position_of(first)].group, first);
    place_tracks(held, group, std::nullopt);
    return group;
}

void Project::ungroup(TrackId group)
{
    const std::size_t position = position_of(group);
    if (tracks_[position].kind != TrackKind::group) {
        throw std::invalid_argument("Project: only a Group can be ungrouped");
    }
    const std::optional<TrackId> around = tracks_[position].group;
    for (Track& track : tracks_) {
        if (track.group == group) {
            track.group = around;
        }
    }
    tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(position));
    make_whole();
}

void Project::set_folded(TrackId group, bool folded)
{
    if (tracks_[position_of(group)].kind != TrackKind::group) {
        throw std::invalid_argument("Project: only a Group can be folded");
    }
    std::erase(folded_, group);
    if (folded) {
        folded_.push_back(group);
    }
}

bool Project::is_folded(TrackId group) const
{
    return std::ranges::find(folded_, group) != folded_.end();
}

std::vector<std::size_t> Project::shown_tracks() const
{
    std::vector<std::size_t> shown;
    for (std::size_t position = 0; position < tracks_.size();
         position = is_folded(tracks_[position].id) ? track_end(position) : position + 1) {
        shown.push_back(position);
    }
    return shown;
}

TrackId Project::add_track(TrackKind kind, std::string name)
{
    const TrackId id{new_id()};
    const std::size_t place =
        kind == TrackKind::return_track ? tracks_.size() : first_return();
    tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(place),
                   Track{.id = id,
                         .kind = kind,
                         .group = std::nullopt,
                         .name = std::move(name),
                         .colour = std::nullopt,
                         .slots = std::vector<Slot>(contents_.scenes.size()),
                         .mixer = {},
                         .devices = {},
                         .midi_output = std::nullopt,
                         .midi_input = {},
                         .modulators = {},
                         .sends = {},
                         .audio_output = {},
                         .audio_input = {},
                         .delay = {},
                         .placed_as_heard = false});
    make_whole();
    return id;
}

TrackId Project::add_track_for_bounce(TrackId of, std::string name, bool as_loud)
{
    const TrackId id = add_track(TrackKind::audio, std::move(name));
    Track made = std::move(tracks_[position_of(id)]);
    tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(position_of(id)));
    const std::size_t place = position_of(of);
    const Track& from = tracks_[place];
    made.group = from.group;
    made.colour = from.colour;
    made.audio_output = from.audio_output;
    if (as_loud) {
        made.mixer.volume_db = from.mixer.volume_db;
        made.mixer.pan = from.mixer.pan;
        made.sends = from.sends;
    } else {
        // What is taken after the strip has gone through a pan, and goes through one again.
        made.mixer.volume_db = gain_to_db(1.0 / pan_gains(made.mixer.pan).left);
    }
    tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(track_end(place)), std::move(made));
    make_whole();
    return id;
}

void Project::leave_out_bounced(TrackId id, bool effects_too)
{
    if (track(id).frozen) {
        unfreeze(id);
    }
    const std::vector<Device> devices = track(id).devices;
    for (const Device& device : devices) {
        if (effects_too || !is_audio_effect(device)) {
            remove_device(id, id_of(device));
        }
    }
    Track& left = tracks_[position_of(id)];
    if (left.kind == TrackKind::midi) {
        left.kind = TrackKind::audio;
        left.timeline.clear();
        left.takes.clear();
        for (Slot& slot : left.slots) {
            slot.clip = {};
        }
        left.midi_output.reset();
        left.midi_input = {};
        for (Track& other : tracks_) {
            if (other.midi_input.track == id) {
                other.midi_input.track.reset();
            }
            if (other.midi_output && other.midi_output->track == id) {
                other.midi_output.reset();
            }
        }
    }
    make_whole();
}

namespace {

// The track's Timeline and each row of its takes.
template <typename Body>
void for_each_row(Track& track, const Body& body)
{
    body(track.timeline);
    std::ranges::for_each(track.takes, body);
}

} // namespace

AudioClip Project::copy_of(const AudioClip& clip)
{
    AudioClip copy = clip;
    copy.id = ClipId{new_id()};
    return copy;
}

TimelineClip Project::copy_of(const TimelineClip& placed)
{
    TimelineClip copy = placed;
    copy.clip->id = ClipId{new_id()};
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
    const std::size_t from = position_of(track);
    leave_tracks(from, track_end(from));
    tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(from),
                  tracks_.begin() + static_cast<std::ptrdiff_t>(track_end(from)));
    make_whole();
}

namespace {

// What `original` was copied to, if it was.
template <typename Id>
std::optional<Id> copy_among(const std::vector<std::pair<Id, Id>>& copies, Id original)
{
    const auto found = std::ranges::find(copies, original, &std::pair<Id, Id>::first);
    return found == copies.end() ? std::nullopt : std::optional<Id>(found->second);
}

} // namespace

namespace {

// Every clip of the track, in its Slots, on its Timeline and in its takes.
template <typename Body>
void for_each_clip(Track& track, const Body& body)
{
    const auto of = [&body](auto& holder) {
        if (!holder.clip.empty()) {
            body(*holder.clip.operator->());
        }
    };
    std::ranges::for_each(track.slots, of);
    for_each_row(track, [&of](auto& row) { std::ranges::for_each(row, of); });
}

} // namespace

TrackId Project::duplicate_track(TrackId track)
{
    return paste_tracks(*this, {track}, track).front();
}

std::vector<TrackId> Project::paste_tracks(const Project& from, const std::vector<TrackId>& originals,
                                           std::optional<TrackId> after)
{
    const std::vector<TrackId> outermost = from.outermost(originals);
    const std::optional<std::size_t> after_position =
        after ? std::optional(position_of(*after)) : std::nullopt;
    const bool after_return =
        after_position && tracks_[*after_position].kind == TrackKind::return_track;
    const std::optional<TrackId> group =
        after_position ? tracks_[*after_position].group : std::nullopt;
    // Copied first: adding to tracks_ may move the originals.
    std::vector<Track> copies;
    for (const TrackId track : outermost) {
        const std::size_t first = from.position_of(track);
        copies.insert(copies.end(), from.tracks_.begin() + static_cast<std::ptrdiff_t>(first),
                      from.tracks_.begin() + static_cast<std::ptrdiff_t>(from.track_end(first)));
    }
    RenewedIds renewed;
    const auto& tracks = renewed.tracks;
    for (Track& copy : copies) {
        const TrackId original = copy.id;
        copy.id = TrackId{new_id()};
        renewed.tracks.emplace_back(original, copy.id);
        if (from.is_folded(original)) {
            folded_.push_back(copy.id);
        }
        // A Group comes before what it holds, so it has its copy by now.
        const bool is_outermost = std::ranges::find(outermost, original) != outermost.end();
        if (!is_outermost) {
            copy.group = copy_among(tracks, *copy.group);
        } else {
            copy.group = copy.kind == TrackKind::return_track ? std::nullopt : group;
            if (std::ranges::count(tracks_, copy.name, &Track::name) > 0) {
                copy.name += " copy";
            }
        }
        // There may be more Scenes now, or fewer.
        copy.slots.resize(contents_.scenes.size());
        // Solo is exclusive (MIX-4): the copy is not soloed alongside the original.
        copy.mixer.solo = false;
        if (&from != this) { // which may have grooves that are not here
            for_each_clip(copy, [this, &from](ClipBasics& clip) {
                if (!clip.groove) {
                    return;
                }
                const Groove* const its = from.groove(clip.groove->groove);
                if (its == nullptr) {
                    clip.groove.reset();
                } else {
                    clip.groove->groove = add_groove(*its);
                }
            });
        }
        for (Slot& slot : copy.slots) {
            if (!slot.empty()) {
                slot.clip->id = ClipId{new_id()};
            }
        }
        for_each_row(copy, [this](std::vector<TimelineClip>& row) {
            for (TimelineClip& placed : row) {
                placed = copy_of(placed);
            }
        });
        for (Device& device : copy.devices) {
            renew_ids(device, renewed);
        }
        renew_ids(copy.modulators, renewed);
    }
    // What they listen to is its own track's sound, or that of one copied with it *(proposed)*.
    // Their inputs and outputs are as the originals have them.
    for (Track& copy : copies) {
        for_each_route(copy, [&tracks](RouteKind kind, std::optional<TrackId>& chosen) {
            if (chosen && (kind == RouteKind::sidechain || kind == RouteKind::follower)) {
                chosen = copy_among(tracks, *chosen).value_or(*chosen);
            }
        });
    }
    copy_amounts(renewed, from, copies);
    std::vector<TrackId> ids;
    for (const TrackId track : outermost) {
        ids.push_back(*copy_among(tracks, track));
    }
    // The Returns stay after all the others.
    const auto returns = std::ranges::stable_partition(
        copies, [](const Track& copy) { return copy.kind != TrackKind::return_track; });
    const std::size_t place =
        after_position && !after_return ? track_end(*after_position) : first_return();
    std::size_t return_place = after_return ? *after_position + 1 : tracks_.size();
    return_place += static_cast<std::size_t>(returns.begin() - copies.begin());
    tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(place),
                   std::make_move_iterator(copies.begin()),
                   std::make_move_iterator(returns.begin()));
    tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(return_place),
                   std::make_move_iterator(returns.begin()),
                   std::make_move_iterator(returns.end()));
    // Already here, as what looks for loops follows the sends and routes.
    arrange_sends();
    drop_loose_routes();
    for (const auto& [original, copy] : tracks) {
        Track& track = find_track(tracks_, copy);
        if (track.audio_input.track && !loop_of_input(copy, *track.audio_input.track).empty()) {
            track.audio_input.track.reset();
            track.audio_input.output.reset();
        }
        if (track.audio_output.kind == AudioOutput::Kind::track
            && !loop_of_output(copy, track.audio_output).empty()) {
            track.audio_output = AudioOutput::sends_only();
        }
        if (track.midi_input.track && !loop_of_midi_input(copy, *track.midi_input.track).empty()) {
            track.midi_input.track.reset();
        }
    }
    make_whole();
    settle_gates(renewed, from);
    return ids;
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

namespace {
// Of the CV tab, in which a new Modulator comes after the others.
int last_row(const std::vector<Modulator>& modulators)
{
    int last = 0;
    for (const Modulator& modulator : modulators) {
        last = std::max(last, modulator.row);
    }
    return last;
}
} // namespace

std::vector<Modulator>& Project::modulators_of(const ModulatorOwner& owner)
{
    if (owner.stack) {
        Device* found = find_device(contents_.main.devices, *owner.stack);
        for (auto track = tracks_.begin(); found == nullptr && track != tracks_.end(); ++track) {
            found = find_device(track->devices, *owner.stack);
        }
        auto* const stack = found != nullptr ? std::get_if<StackDevice>(found) : nullptr;
        if (stack == nullptr) {
            throw std::out_of_range("Project: no such Stack");
        }
        return stack->modulators;
    }
    if (!owner.track) {
        return contents_.modulators;
    }
    return *owner.track == main_track ? contents_.main.modulators
                                      : find_track(tracks_, *owner.track).modulators;
}

std::vector<ModulatorId> Project::clip_modulation(TrackId track) const
{
    std::vector<ModulatorId> all;
    if (track != main_track) {
        for (const Modulator& modulator : this->track(track).modulators) {
            if (modulator.of_clips()) {
                all.push_back(modulator.id);
            }
        }
    }
    return all;
}

bool Project::can_add_clip_modulation(TrackId track) const noexcept
{
    const auto found = std::ranges::find(tracks_, track, &Track::id);
    return found != tracks_.end() && !sums_tracks(found->kind)
           && static_cast<std::size_t>(
                  std::ranges::count_if(found->modulators, &Modulator::of_clips))
                  < ClipModulation::most;
}

void Project::require_room(const ModulatorKind& kind, const ModulatorOwner& owner) const
{
    if (std::holds_alternative<ClipModulation>(kind)
        && (owner.stack || !owner.track || !can_add_clip_modulation(*owner.track))) {
        throw std::invalid_argument(
            "Project: Clip Modulation is on an Audio or MIDI Track, which has at most "
            + std::to_string(ClipModulation::most));
    }
}

ModulatorId Project::add_clip_modulation(TrackId track)
{
    return add_modulator(track, {.kind = ClipModulation{}});
}

ModulatorId Project::add_modulator(const ModulatorOwner& owner, Modulator modulator)
{
    std::vector<Modulator>& modulators = modulators_of(owner);
    require_room(modulator.kind, owner);
    modulator.name = "new";
    modulator.tag = 0;
    check_settings(modulator);
    modulator.id = ModulatorId{new_id()};
    modulator.name.clear(); // gets one with its tag
    modulator.row = last_row(modulators);
    modulators.push_back(std::move(modulator));
    const ModulatorId id = modulators.back().id;
    make_whole();
    set_gate(id, usual_gate(id));
    hear_usual_notes(id);
    return id;
}

void Project::hear_usual_notes(ModulatorId modulator)
{
    const std::optional<TrackId> on = modulator_track(modulator);
    // One that takes volts as well waits for a cable.
    if (has_notes_jacks(modulator) && on && has(NoteValueSource{.track = *on})) {
        (void)add_notes_cable(*on, modulator);
    }
}

bool Project::hears_notes(ModulatorId modulator) const noexcept
{
    return std::ranges::count(contents_.notes_cables, NotesInput{modulator}, &NotesCable::to) > 0;
}

ModulationSource Project::usual_gate(ModulatorId modulator) const
{
    const std::optional<TrackId> on = modulator_track(modulator);
    if (on && notes_start(this->modulator(modulator).kind)) {
        const NoteValueSource notes{.track = *on, .value = NoteValue::gate};
        if (has(notes)) {
            return notes;
        }
        if (has(LaunchSource{*on})) {
            return LaunchSource{*on};
        }
    }
    return TransportSource{};
}

void Project::settle_gates(const RenewedIds& renewed, const Project& from)
{
    for (const auto& [was, copy] : renewed.modulators) {
        if (find_modulator(copy) != nullptr && gates_into(copy).empty()
            && !from.gates_into(was).empty()) {
            set_gate(copy, usual_gate(copy));
        }
        if (find_modulator(copy) != nullptr && !hears_notes(copy) && from.hears_notes(was)) {
            hear_usual_notes(copy);
        }
    }
}

std::optional<ModulationDestination> Project::gate_of(ModulatorId modulator) const
{
    const auto setting = gate_setting(this->modulator(modulator).kind);
    return setting ? std::optional<ModulationDestination>(
                         ModulatorSettingDestination{modulator, *setting})
                   : std::nullopt;
}

bool Project::is_gate(const ModulationDestination& destination) const noexcept
{
    const auto* const to = std::get_if<ModulatorSettingDestination>(&destination);
    const Modulator* const modulator = to != nullptr ? find_modulator(to->modulator) : nullptr;
    return modulator != nullptr && gate_setting(modulator->kind) == to->setting;
}

std::vector<ModulationSource> Project::gates_into(ModulatorId modulator) const
{
    std::vector<ModulationSource> all;
    const auto gate = gate_of(modulator);
    for (const ModulationAmount& amount : contents_.amounts) {
        if (gate && amount.destination == *gate) {
            all.push_back(amount.source);
        }
    }
    return all;
}

void Project::set_gate(ModulatorId modulator, const std::optional<ModulationSource>& source)
{
    const auto gate = gate_of(modulator);
    if (!gate) {
        return;
    }
    if (source && !has(*source)) {
        throw std::out_of_range("Project: no such Modulation Source");
    }
    std::erase_if(contents_.amounts,
                  [&gate](const ModulationAmount& amount) { return amount.destination == *gate; });
    if (source) {
        add_offset(*source, *gate, 1.0);
    }
    drop_loose_amounts(); // those to the strengths of what was there
}

void Project::set_per_voice(ModulatorId modulator, bool per_voice)
{
    if (per_voice && !can_be_per_voice(modulator)) {
        throw std::invalid_argument("Project: only a Modulator of a MIDI Track is per voice");
    }
    if (const auto refused = per_voice ? per_voice_refusal(modulator) : std::nullopt) {
        throw std::invalid_argument("Project: " + *refused);
    }
    modulator_in(modulator).per_voice = per_voice;
    const std::vector<ModulationSource> gates = gates_into(modulator);
    const bool plain =
        gates.empty()
        || (gates.size() == 1 && std::holds_alternative<TransportSource>(gates.front()));
    if (per_voice && plain) {
        set_gate(modulator, NoteValueSource{.track = *modulator_track(modulator),
                                            .value = NoteValue::gate});
    }
}

void Project::give_tags()
{
    // Those of the Macros come after those of the kinds of Modulator.
    constexpr std::size_t macros = std::variant_size_v<ModulatorKind>;
    std::array<std::set<int>, macros + 1> taken;
    struct Without {
        std::size_t kind;
        int* tag;
        Modulator* modulator; // that it is of, or null
        bool projects;
    };
    std::vector<Without> without;
    const auto see = [&](std::size_t kind, int& tag, Modulator* modulator, bool projects) {
        if (tag < 1 || !taken[kind].insert(tag).second) {
            without.push_back({kind, &tag, modulator, projects});
        }
    };
    const auto see_modulators = [&see](std::vector<Modulator>& modulators, bool projects) {
        for (Modulator& modulator : modulators) {
            see(modulator.kind.index(), modulator.tag, &modulator, projects);
        }
    };
    see_modulators(contents_.modulators, true);
    const auto see_track = [&](Track& track) {
        for_each_modulators(track, [&](std::vector<Modulator>& modulators, const auto&) {
            see_modulators(modulators, false);
        });
        for_each_device(track.devices, [&](Device& device) {
            if (auto* const stack = std::get_if<StackDevice>(&device)) {
                for (Macro& macro : stack->macros) {
                    see(macros, macro.tag, nullptr, false);
                }
            }
        });
    };
    std::ranges::for_each(tracks_, see_track);
    see_track(contents_.main);
    for (const Without& each : without) {
        int free = 1;
        while (!taken[each.kind].insert(free).second) {
            ++free;
        }
        *each.tag = free;
        if (each.modulator != nullptr && each.modulator->name.empty()) {
            each.modulator->name =
                modulator_stem(each.modulator->kind, each.projects) + std::to_string(free);
        }
    }
}

std::string Project::tag_of(const ModulationSource& source) const
{
    if (const auto* const id = std::get_if<ModuleOutput>(&source)) {
        const Modulator* const modulator = find_modulator(id->module);
        return modulator == nullptr
                   ? std::string()
                   : modulator_letter(modulator->kind) + std::to_string(modulator->tag);
    }
    if (const auto* const id = std::get_if<MacroId>(&source)) {
        const Macro* const found = macro(*id);
        return found == nullptr ? std::string() : "M" + std::to_string(found->tag);
    }
    if (const auto* const note = std::get_if<NoteValueSource>(&source)) {
        return "N" + std::to_string(static_cast<int>(note->value) + 1);
    }
    if (std::holds_alternative<LaunchSource>(source)) {
        return "LA";
    }
    if (std::holds_alternative<TransportSource>(source)) {
        return "TR";
    }
    if (std::holds_alternative<OpenGateSource>(source)) {
        return "GT";
    }
    return "V" + std::to_string(std::get<VoiceSource>(source).voice + 1);
}

ModulatorId Project::add_module(ModulatorKind kind, ModulatorOwner owner)
{
    (void)modulators_of(owner); // throws if it is not there
    if (std::holds_alternative<ClipModulation>(kind)) {
        if (!owner.track || owner.stack) {
            throw std::invalid_argument("Project: only a track with clips has Clip Modulation");
        }
        return add_clip_modulation(*owner.track);
    }
    const Track* const track = owner.stack                                  ? track_with(*owner.stack)
                               : owner.track && *owner.track != main_track ? &this->track(*owner.track)
                                                                            : nullptr;
    const bool per_voice =
        notes_start(kind) && track != nullptr && track->kind == TrackKind::midi;
    return add_modulator(owner, {.kind = std::move(kind), .per_voice = per_voice});
}

ModulatorId Project::add_lfo(ModulatorOwner owner)
{
    return add_module(Lfo{.synced = true}, owner);
}

ModulatorId Project::add_envelope(ModulatorOwner owner) { return add_module(Envelope{}, owner); }

ModulatorId Project::add_follower(ModulatorOwner owner) { return add_module(Follower{}, owner); }

ModulatorId Project::add_step_sequencer(ModulatorOwner owner)
{
    return add_module(StepSequencer{}, owner);
}

ModulatorId Project::add_attenuverter(ModulatorOwner owner)
{
    return add_module(Attenuverter{}, owner);
}

ModulatorId Project::add_notes_to_cv(ModulatorOwner owner)
{
    return add_module(NotesToCv{}, owner);
}

ModulatorId Project::add_random(ModulatorOwner owner)
{
    return add_module(RandomModulator{}, owner);
}

namespace {

// The Modulator with this id among the Project's own, on Main or on one of `tracks`, or
// in a Stack there, const or not; null if none has it.
template <typename Modulators, typename OfTrack, typename Tracks>
auto find_modulator_in(Modulators& projects, OfTrack& main, Tracks& tracks, ModulatorId id)
    -> decltype(&projects.front())
{
    decltype(&projects.front()) found = nullptr;
    const auto look = [&found, id](auto& modulators, const auto&) {
        const auto match = std::ranges::find(modulators, id, &Modulator::id);
        if (match != modulators.end()) {
            found = &*match;
        }
    };
    look(projects, 0);
    if (found == nullptr) {
        for_each_modulators(main, look);
    }
    for (auto track = tracks.begin(); found == nullptr && track != tracks.end(); ++track) {
        for_each_modulators(*track, look);
    }
    return found;
}

} // namespace

const Modulator* Project::find_modulator(ModulatorId modulator) const noexcept
{
    return find_modulator_in(contents_.modulators, contents_.main, tracks_, modulator);
}

Modulator& Project::modulator_in(ModulatorId modulator)
{
    Modulator* const found = find_modulator_in(contents_.modulators, contents_.main, tracks_, modulator);
    if (found == nullptr) {
        throw std::out_of_range("Project: no such Modulator");
    }
    return *found;
}

const Modulator& Project::modulator(ModulatorId modulator) const
{
    const Modulator* const found = find_modulator(modulator);
    if (found == nullptr) {
        throw std::out_of_range("Project: no such Modulator");
    }
    return *found;
}

const Lfo& Project::lfo(ModulatorId lfo) const
{
    const Lfo* const found = modulator(lfo).lfo();
    if (found == nullptr) {
        throw std::out_of_range("Project: that Modulator is not an LFO");
    }
    return *found;
}

bool Project::can_be_per_voice(ModulatorId modulator) const noexcept
{
    const auto has_it = [modulator](const Track& track) {
        bool found = false;
        for_each_modulators(track, [&](const std::vector<Modulator>& modulators, const auto&) {
            found = found || std::ranges::any_of(modulators, [modulator](const Modulator& each) {
                return each.id == modulator && can_run_per_voice(each.kind);
            });
        });
        return found;
    };
    return std::ranges::any_of(tracks_, [&](const Track& track) {
        return track.kind == TrackKind::midi && has_it(track);
    });
}

bool Project::per_voice(ModulatorId modulator) const noexcept
{
    const Modulator* const found = find_modulator(modulator);
    return found != nullptr && found->per_voice && can_be_per_voice(modulator)
           && !per_voice_refusal(modulator);
}

std::optional<std::string> Project::per_voice_refusal(ModulatorId modulator) const
{
    // Back through all that it hears. What is in a loop is per voice if all of the loop can be.
    std::vector<ModulatorId> heard{modulator};
    for (std::size_t n = 0; n < heard.size(); ++n) {
        const Modulator* const at = find_modulator(heard[n]);
        if (n > 0
            && (at == nullptr || !at->per_voice || !can_be_per_voice(at->id)
                || modulator_track(at->id) != modulator_track(modulator))) {
            return at != nullptr ? at->name + " has one value for all notes, and is patched to it."
                                 : std::string("What is patched to it has one value for all notes.");
        }
        if (at == nullptr || hears_any_per_voice(at->kind)) {
            continue;
        }
        if (std::ranges::any_of(contents_.notes_cables, [at](const NotesCable& cable) {
                return cable.from == NotesSource{at->id} || cable.to == NotesInput{at->id};
            })) {
            return "A cable with notes is patched to " + at->name + ".";
        }
        for (const ModulationAmount& amount : contents_.amounts) {
            const auto* const to =
                std::get_if<ModulatorSettingDestination>(&amount.destination);
            if (to == nullptr || to->modulator != at->id) {
                continue;
            }
            if (const auto* const note = std::get_if<NoteValueSource>(&amount.source);
                note != nullptr && note->track != modulator_track(modulator)) {
                return "Notes of another track are patched to " + at->name + ".";
            }
            const auto* const from = std::get_if<ModuleOutput>(&amount.source);
            if (from != nullptr
                && std::ranges::find(heard, from->module) == heard.end()) {
                heard.push_back(from->module);
            }
        }
    }
    return std::nullopt;
}

void Project::hear_notes_of(TrackId to, TrackId from, RenewedIds& renewed) const
{
    const auto found = std::ranges::find(tracks_, to, &Track::id);
    if (found == tracks_.end() || sums_tracks(found->kind)) {
        return;
    }
    renewed.launches.emplace_back(from, to);
    if (found->kind == TrackKind::midi) {
        renewed.notes.emplace_back(from, to);
    }
}

ModulatorOwner Project::modulator_owner(ModulatorId modulator) const
{
    (void)this->modulator(modulator); // throws if it is not there
    ModulatorOwner owner;
    const auto look = [&owner, modulator](const Track& track, TrackId id) {
        for_each_modulators(track, [&](const std::vector<Modulator>& modulators,
                                       std::optional<DeviceId> stack) {
            if (std::ranges::count(modulators, modulator, &Modulator::id) > 0) {
                owner.track = id;
                owner.stack = stack;
            }
        });
    };
    look(contents_.main, main_track);
    for (const Track& track : tracks_) {
        look(track, track.id);
    }
    return owner;
}

std::optional<TrackId> Project::modulator_track(ModulatorId modulator) const
{
    return modulator_owner(modulator).track;
}

void Project::remove_modulator(ModulatorId modulator)
{
    std::erase_if(modulators_of(modulator_owner(modulator)),
                  [modulator](const Modulator& found) { return found.id == modulator; });
    make_whole();
}

void Project::set_modulator(const Modulator& modulator)
{
    Modulator& target = modulator_in(modulator.id);
    check_settings(modulator);
    if (target.of_clips() != modulator.of_clips()) {
        throw std::invalid_argument("Project: Clip Modulation stays what it is");
    }
    if (const Follower* const follower = modulator.follower();
        follower != nullptr && follower->source && *follower->source != main_track) {
        (void)find_track(tracks_, *follower->source);
    }
    const bool moves = move_with(target, modulator.kind);
    const bool fewer = output_count(modulator.kind) < output_count(target.kind)
                       || modulator_settings(modulator.kind).size()
                              < modulator_settings(target.kind).size();
    target = modulator;
    target.outputs.resize(std::min(target.outputs.size(), output_count(target.kind)));
    if (fewer || moves) {
        // Those of the inputs and outputs that are gone, and of the strengths of what is.
        drop_loose_amounts();
    }
}

void Project::set_lfo(ModulatorId lfo, const Lfo& settings)
{
    Modulator changed = modulator(lfo);
    if (changed.lfo() == nullptr) {
        throw std::out_of_range("Project: that Modulator is not an LFO");
    }
    changed.kind = settings;
    set_modulator(changed);
}

void Project::set_lfo_rate(ModulatorId lfo, double rate_hz)
{
    Lfo changed = this->lfo(lfo);
    changed.rate_hz = rate_hz;
    changed.synced = false;
    set_lfo(lfo, changed);
}

ModulatorId Project::duplicate_modulator(ModulatorId modulator, bool with_amounts)
{
    const ModulatorOwner owner = modulator_owner(modulator);
    std::vector<Modulator>& modulators = modulators_of(owner);
    const auto original = std::ranges::find(modulators, modulator, &Modulator::id);
    require_room(original->kind, owner);
    Modulator copy = *original;
    copy.id = ModulatorId{new_id()};
    if (is_named_by_tag(copy)) {
        copy.name.clear(); // gets one with its tag
    } else {
        copy.name += " copy";
    }
    copy.tag = 0;
    const ModulatorId id = copy.id;
    const bool of_clips = copy.of_clips();
    modulators.insert(original + 1, std::move(copy));
    make_whole();
    if (of_clips) {
        // Its curves in the clips are its settings.
        for_each_clip(find_track(tracks_, *owner.track), [&](auto& clip) {
            const auto curve = std::ranges::find(clip.curves, modulator, &ClipCurve::source);
            if (curve != clip.curves.end()) {
                ClipCurve own = *curve;
                own.source = id;
                clip.curves.push_back(std::move(own));
            }
        });
    }
    const std::array<std::pair<ModulatorId, ModulatorId>, 1> copies{{{modulator, id}}};
    std::vector<std::pair<AmountId, AmountId>> copied; // each original, and its copy
    const auto redirected = [&](const ModulationDestination& destination) {
        return copied_destination(destination, {.amounts = copied, .modulators = copies});
    };
    // The notes that it takes are one of its settings, as what starts it is.
    copy_notes_cables(contents_.notes_cables, {.modulators = copies}, {});
    if (!with_amounts) {
        copy_lanes(contents_.lanes, redirected);
        // What starts it is one of its settings.
        const Modulator& made = this->modulator(id);
        const std::array starts{gate_setting(made.kind), gate_velocity_setting(made.kind)};
        const std::vector<ModulationAmount> all = contents_.amounts;
        set_gate(id, std::nullopt);
        for (const ModulationAmount& amount : all) {
            const auto* const to = std::get_if<ModulatorSettingDestination>(&amount.destination);
            if (to != nullptr && to->modulator == modulator
                && std::ranges::count(starts, std::optional(to->setting)) > 0) {
                contents_.amounts.push_back(amount);
                contents_.amounts.back().id = AmountId{new_id()};
                contents_.amounts.back().destination = ModulatorSettingDestination{id, to->setting};
            }
        }
        return id;
    }
    const auto from_it = [modulator](const ModulationAmount& amount) {
        const auto* const source = std::get_if<ModuleOutput>(&amount.source);
        return source != nullptr && source->module == modulator;
    };
    // An Amount is copied with the one whose strength it moves, which may come
    // after it: so until no more are found.
    for (std::size_t before = 0;;) {
        for (const ModulationAmount& amount : contents_.amounts) {
            const bool to_it = redirected(amount.destination).has_value();
            const bool from = from_it(amount) && (amount.mode != ModulationMode::range || to_it);
            if (!copy_among(copied, amount.id) && (to_it || from)) {
                copied.emplace_back(amount.id, AmountId{new_id()});
            }
        }
        if (copied.size() == before) {
            break;
        }
        before = copied.size();
    }
    std::vector<ModulationAmount> amounts;
    for (const ModulationAmount& original_amount : contents_.amounts) {
        if (const std::optional<AmountId> own = copy_among(copied, original_amount.id)) {
            ModulationAmount amount = original_amount;
            amount.id = *own;
            if (from_it(amount)) {
                amount.source = id;
            }
            amount.destination =
                redirected(original_amount.destination).value_or(original_amount.destination);
            amounts.push_back(amount);
        }
    }
    contents_.amounts.insert(contents_.amounts.end(), amounts.begin(), amounts.end());
    copy_lanes(contents_.lanes, redirected);
    return id;
}

ModulatorId Project::paste_modulator(const Project& from, ModulatorId modulator,
                                     ModulatorOwner owner)
{
    std::vector<Modulator>& modulators = modulators_of(owner);
    require_room(from.modulator(modulator).kind, owner);
    std::vector<Modulator> copy{from.modulator(modulator)};
    copy.front().row = last_row(modulators);
    if (!is_named_by_tag(copy.front())
        && std::ranges::count(modulators, copy.front().name, &Modulator::name) > 0) {
        copy.front().name += " copy";
    }
    RenewedIds renewed;
    renew_ids(copy, renewed);
    const Track* const beside = owner.stack ? track_with(*owner.stack) : nullptr;
    const std::optional<TrackId> onto = beside != nullptr ? std::optional(beside->id) : owner.track;
    if (const std::optional<TrackId> off = from.modulator_owner(modulator).track; onto && off) {
        hear_notes_of(*onto, *off, renewed);
    }
    copy_amounts(renewed, from);
    const ModulatorId id = copy.front().id;
    modulators.push_back(std::move(copy.front()));
    make_whole();
    settle_gates(renewed, from);
    return id;
}

void Project::arrange_modulators(ModulatorOwner owner,
                                 std::span<const std::vector<ModulatorId>> rows)
{
    std::vector<Modulator>& modulators = modulators_of(owner); // throws for no such owner
    const auto refuse = [] {
        throw std::invalid_argument("Project: rows have each Modulator of the owner once");
    };
    std::vector<Modulator> arranged;
    arranged.reserve(modulators.size());
    for (std::size_t row = 0; row < rows.size(); ++row) {
        for (const ModulatorId id : rows[row]) {
            const auto found = std::ranges::find(modulators, id, &Modulator::id);
            if (found == modulators.end()
                || std::ranges::count(arranged, id, &Modulator::id) != 0) {
                refuse();
            }
            arranged.push_back(*found);
            arranged.back().row = static_cast<int>(row);
        }
    }
    if (rows.size() > static_cast<std::size_t>(Modulator::max_rows)
        || arranged.size() != modulators.size()) {
        refuse();
    }
    modulators = std::move(arranged);
}

void Project::move_modulator(ModulatorId modulator, ModulatorOwner owner)
{
    std::vector<Modulator>& to = modulators_of(owner); // throws for no such owner
    std::vector<Modulator>& from = modulators_of(modulator_owner(modulator));
    if (&from == &to) {
        return;
    }
    const auto moved = std::ranges::find(from, modulator, &Modulator::id);
    if (moved->of_clips()) {
        throw std::invalid_argument(
            "Project: Clip Modulation stays on its track, whose clips have its curves");
    }
    const std::optional<TrackId> was_on = modulator_track(modulator);
    moved->row = last_row(to);
    to.push_back(std::move(*moved));
    from.erase(moved);
    make_whole();
    // What its track started, the one that it is on now starts.
    const std::vector<ModulationSource> gates = gates_into(modulator);
    if (gates.size() == 1 && was_on && was_on != modulator_track(modulator)
        && (gates.front()
                == ModulationSource{NoteValueSource{.track = *was_on, .value = NoteValue::gate}}
            || gates.front() == ModulationSource{LaunchSource{*was_on}})) {
        const std::optional<TrackId> on = modulator_track(modulator);
        const std::optional<ModulationSource> same =
            !on ? std::nullopt
            : std::holds_alternative<LaunchSource>(gates.front())
                ? std::optional<ModulationSource>(LaunchSource{*on})
                : std::optional<ModulationSource>(
                      NoteValueSource{.track = *on, .value = NoteValue::gate});
        set_gate(modulator, same && has(*same) ? *same : usual_gate(modulator));
    }
    // So with the notes that it takes.
    if (was_on && was_on != modulator_track(modulator)
        && std::erase_if(contents_.notes_cables, [&](const NotesCable& cable) {
               return cable.to == NotesInput{modulator} && cable.from == NotesSource{*was_on};
           }) > 0
        && !hears_notes(modulator)) {
        hear_usual_notes(modulator);
        if (!hears_notes(modulator)) {
            (void)add_notes_cable(*was_on, modulator); // where there are none, those it had
        }
    }
}

namespace {

// Whether there is a pitch and gate device with this id and this voice, from 0.
bool has_voice(const std::vector<Track>& tracks, DeviceId id, std::size_t voice) noexcept
{
    return std::ranges::any_of(tracks, [&](const Track& track) {
        const Device* const device = track.device(id);
        const auto* const pitch_gate =
            device != nullptr ? std::get_if<PitchGateDevice>(device) : nullptr;
        return pitch_gate != nullptr && voice < pitch_gate->voices.size();
    });
}

} // namespace

const Track* Project::track_with(DeviceId device) const noexcept
{
    if (contents_.main.device(device) != nullptr) {
        return &contents_.main;
    }
    const auto found = std::ranges::find_if(
        tracks_, [device](const Track& track) { return track.device(device) != nullptr; });
    return found == tracks_.end() ? nullptr : &*found;
}

bool Project::has(const ModulationSource& source) const noexcept
{
    if (const auto* const voice = std::get_if<VoiceSource>(&source)) {
        return has_voice(tracks_, voice->device, voice->voice);
    }
    if (const auto* const own = std::get_if<MacroId>(&source)) {
        return macro(*own) != nullptr;
    }
    if (const auto* const note = std::get_if<NoteValueSource>(&source)) {
        const auto found = std::ranges::find(tracks_, note->track, &Track::id);
        return found != tracks_.end() && found->kind == TrackKind::midi;
    }
    if (const auto* const launches = std::get_if<LaunchSource>(&source)) {
        const auto found = std::ranges::find(tracks_, launches->track, &Track::id);
        return found != tracks_.end() && !sums_tracks(found->kind);
    }
    if (std::holds_alternative<TransportSource>(source)) {
        return true;
    }
    if (const auto* const gate = std::get_if<OpenGateSource>(&source)) {
        const Track* const on = track_with(gate->device);
        const auto* const effect =
            on != nullptr ? on->device<EffectDevice>(gate->device) : nullptr;
        return effect != nullptr && effect->effect == EffectKind::gate;
    }
    const auto* const output = std::get_if<ModuleOutput>(&source);
    const Modulator* const modulator =
        output != nullptr ? find_modulator(output->module) : nullptr;
    return modulator != nullptr && output->output < output_count(modulator->kind);
}

bool Project::has_signal(const ScopeSignal& signal) const noexcept
{
    if (const auto* const source = std::get_if<ModulationSource>(&signal)) {
        return has(*source);
    }
    const auto* const cable = std::get_if<AmountId>(&signal);
    return cable == nullptr
           || std::ranges::find(contents_.amounts, *cable, &ModulationAmount::id) != contents_.amounts.end();
}

bool Project::has(const ModulationDestination& destination) const noexcept
{
    return destination_exists(*this, destination);
}

const EffectSetting* Project::effect_setting(const EffectSettingDestination& set) const noexcept
{
    const Track* const track = track_with(set.device);
    if (track == nullptr) {
        return nullptr;
    }
    const auto* const device = track->device<EffectDevice>(set.device);
    if (device == nullptr && track->device<PitchGateDevice>(set.device) == nullptr) {
        return nullptr;
    }
    const auto settings =
        effect_type(device != nullptr ? device->effect : EffectKind::hardware_instrument).settings;
    return set.setting < settings.size() ? &settings[set.setting] : nullptr;
}

void Project::set_effect_setting(TrackId track, DeviceId device, std::size_t setting, double value)
{
    change_device<EffectDevice>(track, device, [&](EffectDevice& effect) {
        effect.values.at(setting) = value;
    });
}

// ---- Stacks -------------------------------------------------------------------

namespace {

// Where the Device with this id is among `devices`; throws if it is not there.
std::size_t place_of(const std::vector<Device>& devices, DeviceId id)
{
    const auto found = std::ranges::find(devices, id, id_of);
    if (found == devices.end()) {
        throw std::out_of_range("Project: no such device");
    }
    return static_cast<std::size_t>(found - devices.begin());
}

// "Layer n", by the lowest n that none of the Stack's Layers is named with (STK-5).
std::string new_layer_name(const StackDevice& stack)
{
    for (std::size_t n = 1;; ++n) {
        std::string name = "Layer " + std::to_string(n);
        if (std::ranges::find(stack.layers, name, &Layer::name) == stack.layers.end()) {
            return name;
        }
    }
}

} // namespace

DeviceId Project::add_device_to_layer(LayerId layer, Device device)
{
    const TrackId track = track_holding(layer).id;
    check_place(track, device);
    if (takes_instrument_position(device) && stack_of(layer)->role == StackRole::effect) {
        throw std::invalid_argument("Project: an Effect Stack holds no Instrument");
    }
    if (is_midi_effect(device) && stack_of(layer)->role == StackRole::effect) {
        throw std::invalid_argument("Project: an Effect Stack holds no MIDI effects");
    }
    RenewedIds renewed;
    renew_ids(device, renewed);
    const DeviceId id = id_of(device);
    put_in(layer_in(layer).devices, std::move(device));
    make_whole();
    return id;
}

DeviceId Project::stack_devices(TrackId track, DeviceId first, DeviceId last)
{
    std::vector<Device>& chain = chain_of(track, first);
    const std::size_t from = place_of(chain, first);
    const std::size_t to = place_of(chain, last);
    if (to < from) {
        throw std::invalid_argument("Project: the first of the Devices comes before the last");
    }
    const auto begin = chain.begin() + static_cast<std::ptrdiff_t>(from);
    const auto end = chain.begin() + static_cast<std::ptrdiff_t>(to) + 1;
    const bool as_instrument = std::any_of(begin, end, takes_instrument_position);
    if (!as_instrument && std::any_of(begin, end, is_midi_effect)) {
        throw std::invalid_argument("Project: MIDI effects are stacked with their Instrument");
    }
    StackDevice stack =
        StackDevice::of(as_instrument ? StackRole::instrument : StackRole::effect);
    stack.id = DeviceId{new_id()};
    for (Macro& macro : stack.macros) {
        macro.id = MacroId{new_id()};
    }
    Layer layer{.id = LayerId{new_id()}, .name = new_layer_name(stack)};
    layer.devices.assign(std::make_move_iterator(begin), std::make_move_iterator(end));
    stack.layers.push_back(std::move(layer));
    const DeviceId id = stack.id;
    *begin = std::move(stack);
    chain.erase(begin + 1, end);
    make_whole();
    return id;
}

void Project::unstack(TrackId track, DeviceId stack)
{
    std::vector<Device>& chain = chain_of(track, stack);
    const auto place = chain.begin() + static_cast<std::ptrdiff_t>(place_of(chain, stack));
    auto* const found = std::get_if<StackDevice>(&*place);
    if (found == nullptr || found->layers.size() != 1) {
        throw std::invalid_argument("Project: only a Stack with one Layer is unstacked");
    }
    std::vector<Device> held = std::move(found->layers.front().devices);
    // Its Modulators go on, so that what they move sounds the same.
    std::vector<Modulator> modulators = std::move(found->modulators);
    ModulatorOwner owner = track;
    for_each_layer(devices_on(track), [&](const StackDevice& around, const Layer& layer) {
        if (&layer.devices == &chain) {
            owner = around.id;
        }
    });
    std::ranges::move(modulators, std::back_inserter(modulators_of(owner)));
    chain.insert(chain.erase(place), std::make_move_iterator(held.begin()),
                 std::make_move_iterator(held.end()));
    make_whole();
}

DeviceId Project::duplicate_stack(DeviceId stack)
{
    const Track* const track = track_with(stack);
    if (track == nullptr) {
        throw std::out_of_range("Project: no such Stack");
    }
    const auto* const found = track->device<StackDevice>(stack);
    if (found == nullptr || found->role != StackRole::effect) {
        throw std::invalid_argument("Project: only an Effect Stack is copied in its chain");
    }
    const TrackId on = track == &contents_.main ? main_track : track->id;
    std::optional<LayerId> layer;
    for_each_layer(track->devices, [&](const StackDevice&, const Layer& each) {
        if (std::ranges::count(each.devices, stack, id_of) > 0) {
            layer = each.id;
        }
    });
    return paste_devices(*this, {stack}, on, layer, stack).front();
}

std::vector<DeviceId> Project::paste_devices(const Project& from,
                                             const std::vector<DeviceId>& originals, TrackId track,
                                             std::optional<LayerId> layer,
                                             std::optional<DeviceId> after)
{
    std::vector<Device>& on_track = devices_on(track);
    if (layer && find_layer(on_track, *layer) == nullptr) {
        throw std::out_of_range("Project: no such Layer on the track");
    }
    std::vector<Device>& chain = layer ? layer_in(*layer).devices : on_track;
    std::vector<Device> copies;
    for (const DeviceId original : originals) {
        const Track* const holds = from.track_with(original);
        if (holds == nullptr) {
            throw std::out_of_range("Project: no such device to paste");
        }
        copies.push_back(*holds->device(original));
        const Device& copy = copies.back();
        check_place(track, copy);
        const bool of_notes = takes_instrument_position(copy) || is_midi_effect(copy);
        if (of_notes && layer && stack_of(*layer)->role == StackRole::effect) {
            throw std::invalid_argument("Project: an Effect Stack holds no Instrument");
        }
        // As they stood in their chain: MIDI effects, an Instrument, effects.
        if (of_notes && copies.size() > 1 && !is_midi_effect(copies[copies.size() - 2])) {
            throw std::invalid_argument("Project: an Instrument goes first in its chain");
        }
    }
    std::size_t place = after ? place_of(chain, *after) + 1 : chain.size();
    RenewedIds renewed;
    std::vector<DeviceId> ids;
    for (Device& copy : copies) {
        if (auto* const stack = std::get_if<StackDevice>(&copy);
            stack != nullptr && std::ranges::any_of(chain, [stack](const Device& there) {
                const auto* const other = std::get_if<StackDevice>(&there);
                return other != nullptr && other->name == stack->name;
            })) {
            stack->name += " copy";
        }
        renew_ids(copy, renewed);
        ids.push_back(id_of(copy));
    }
    for (const DeviceId original : originals) {
        hear_notes_of(track, from.track_with(original)->id, renewed);
    }
    copy_amounts(renewed, from);
    auto first = copies.begin();
    for (std::size_t at = std::min(place, instrument_place(chain));
         first != copies.end() && is_midi_effect(*first); ++first) {
        chain.insert(chain.begin() + static_cast<std::ptrdiff_t>(at++), std::move(*first));
        ++place;
    }
    if (first != copies.end() && takes_instrument_position(*first)) {
        const std::size_t at = instrument_place(chain);
        if (instrument_position_taken(chain)) {
            chain[at] = std::move(*first);
        } else {
            chain.insert(chain.begin() + static_cast<std::ptrdiff_t>(at), std::move(*first));
            ++place;
        }
        ++first;
    }
    // Effects come after both.
    place = std::max(place, instrument_place(chain) + (instrument_position_taken(chain) ? 1U : 0U));
    chain.insert(chain.begin() + static_cast<std::ptrdiff_t>(place),
                 std::make_move_iterator(first), std::make_move_iterator(copies.end()));
    make_whole();
    settle_gates(renewed, from);
    return ids;
}

void Project::replace_settings(DeviceId device, const Project& from, DeviceId source)
{
    const Track* const holds = track_with(device);
    const Track* const has = from.track_with(source);
    if (holds == nullptr || has == nullptr) {
        throw std::out_of_range("Project: no such device");
    }
    const Device& now = *holds->device(device);
    Device copy = *has->device(source);
    if (!has_presets(now) || preset_kind(now) != preset_kind(copy)) {
        throw std::invalid_argument("Project: those are the settings of another kind of device");
    }
    if (const auto* const effect = std::get_if<EffectDevice>(&now)) {
        const auto& settings = std::get<EffectDevice>(copy);
        EffectDevice changed = *effect;
        changed.values = settings.values;
        if (changed.other.empty()) {
            changed.other = effect->values; // that stays as it is
        }
        change_device<EffectDevice>(holds->id, device,
                                    [&](EffectDevice& kept) { kept = std::move(changed); });
        return;
    }
    if (const auto* const plugin = std::get_if<PluginDevice>(&copy)) {
        // The rest of a plugin's are in its state.
        change_device<PluginDevice>(holds->id, device,
                                    [&](PluginDevice& kept) { kept.panel = plugin->panel; });
        return;
    }
    const auto* const stack = std::get_if<StackDevice>(&now);
    if (stack == nullptr) {
        return;
    }
    check_place(holds->id, copy);
    const TrackId track = holds->id;
    const std::string name = stack->name;
    RenewedIds renewed;
    renew_ids(copy, renewed);
    // The Stack itself stays the one it is.
    set_id(copy, device);
    renewed.devices.front().second = device;
    hear_notes_of(track, from.track_with(source)->id, renewed);
    auto& settings = std::get<StackDevice>(copy);
    settings.name = name;
    settings.enabled = stack->enabled;
    std::vector<Device>& chain = chain_of(track, device);
    chain[place_of(chain, device)] = std::move(copy);
    copy_amounts(renewed, from);
    make_whole();
    settle_gates(renewed, from);
}

void Project::replace_settings(ModulatorId modulator, const Project& from, ModulatorId source)
{
    Modulator& kept = modulator_in(modulator);
    const Modulator& settings = from.modulator(source);
    if (kept.kind.index() != settings.kind.index()) {
        throw std::invalid_argument("Project: those are the settings of another Modulator");
    }
    // What it does to itself is a setting too.
    const std::vector<std::pair<ModulatorId, ModulatorId>> itself{{modulator, modulator}};
    std::erase_if(contents_.amounts, [&](const ModulationAmount& amount) {
        const auto* const of = std::get_if<ModuleOutput>(&amount.source);
        return of != nullptr && of->module == modulator
               && copied_destination(amount.destination, {.modulators = itself}).has_value();
    });
    // And what starts it, or plays it.
    set_gate(modulator, std::nullopt);
    std::erase_if(contents_.notes_cables, [modulator](const NotesCable& cable) {
        return cable.to == NotesInput{modulator} || cable.from == NotesSource{modulator};
    });
    std::erase_if(contents_.amounts, [&](const ModulationAmount& amount) {
        const auto velocity = gate_velocity_setting(kept.kind);
        return velocity
               && amount.destination
                      == ModulationDestination{ModulatorSettingDestination{modulator, *velocity}};
    });
    Modulator changed = settings;
    changed.id = kept.id;
    changed.name = kept.name;
    changed.tag = kept.tag;
    changed.colour = kept.colour;
    changed.on = kept.on;
    changed.row = kept.row;
    if (Follower* const follower = changed.follower()) {
        follower->source = kept.follower()->source;
    }
    kept = std::move(changed);
    RenewedIds renewed;
    renewed.modulators.emplace_back(source, modulator);
    const std::optional<TrackId> onto = modulator_owner(modulator).track;
    if (const std::optional<TrackId> off = from.modulator_owner(source).track; onto && off) {
        hear_notes_of(*onto, *off, renewed);
    }
    copy_amounts(renewed, from);
    make_whole();
    settle_gates(renewed, from);
}

void Project::skip_ids_of(const Project& other) noexcept
{
    unmade_id_ = std::max({unmade_id_, other.contents_.next_id, other.unmade_id_});
}

LayerId Project::add_layer(TrackId track, DeviceId stack)
{
    std::vector<Device>& chain = chain_of(track, stack);
    const auto place = std::ranges::find(chain, stack, id_of);
    auto* const found = std::get_if<StackDevice>(&*place);
    if (found == nullptr) {
        throw std::invalid_argument("Project: Layers are a Stack's");
    }
    const LayerId id{new_id()};
    found->layers.push_back(Layer{.id = id, .name = new_layer_name(*found)});
    return id;
}

void Project::remove_layer(LayerId layer)
{
    Track& track = track_holding(layer);
    StackDevice& stack = *stack_holding(track.devices, layer);
    std::erase_if(stack.layers, [layer](const Layer& each) { return each.id == layer; });
    make_whole();
}

LayerId Project::duplicate_layer(LayerId layer)
{
    const DeviceId stack = stack_holding(track_holding(layer).devices, layer)->id;
    return paste_layer(*this, layer, stack, layer);
}

LayerId Project::paste_layer(const Project& from, LayerId layer, DeviceId stack,
                             std::optional<LayerId> after)
{
    const Layer* const original = from.layer(layer);
    const StackDevice* const original_stack = from.stack_of(layer);
    const Track* const track = track_with(stack);
    Device* const device =
        track != nullptr ? find_device(devices_on(track == &contents_.main ? main_track : track->id), stack)
                         : nullptr;
    auto* const into = device != nullptr ? std::get_if<StackDevice>(device) : nullptr;
    if (original == nullptr || original_stack == nullptr || into == nullptr) {
        throw std::out_of_range("Project: no such Layer or Stack");
    }
    if (original_stack->role != into->role) {
        throw std::invalid_argument("Project: a Layer goes into a Stack of the same kind");
    }
    for (const Device& held : original->devices) {
        check_place(track == &contents_.main ? main_track : track->id, held);
    }
    std::size_t place = into->layers.size();
    if (after) {
        const auto found = std::ranges::find(into->layers, *after, &Layer::id);
        if (found == into->layers.end()) {
            throw std::out_of_range("Project: no such Layer in the Stack");
        }
        place = static_cast<std::size_t>(found - into->layers.begin()) + 1;
    }
    Layer copy = *original;
    if (std::ranges::count(into->layers, copy.name, &Layer::name) > 0) {
        copy.name = new_layer_name(*into);
    }
    copy.strip.solo = false; // as a copied track's (MIX-4)
    RenewedIds renewed;
    copy.id = LayerId{new_id()};
    renewed.layers.emplace_back(layer, copy.id);
    for (Device& held : copy.devices) {
        renew_ids(held, renewed);
    }
    if (const Track* const off = from.track_with(layer)) {
        hear_notes_of(track->id, off->id, renewed);
    }
    copy_amounts(renewed, from);
    const LayerId id = copy.id;
    into->layers.insert(into->layers.begin() + static_cast<std::ptrdiff_t>(place),
                        std::move(copy));
    make_whole();
    settle_gates(renewed, from);
    return id;
}

void Project::move_layer(LayerId layer, std::size_t index)
{
    StackDevice& stack = *stack_holding(track_holding(layer).devices, layer);
    const auto from = static_cast<std::size_t>(
        std::ranges::find(stack.layers, layer, &Layer::id) - stack.layers.begin());
    move_within(stack.layers, from, index);
}

void Project::rename_layer(LayerId layer, std::string name)
{
    layer_in(layer).name = std::move(name);
}

void Project::set_layer_colour(LayerId layer, std::optional<Colour> colour)
{
    layer_in(layer).colour = colour;
}

void Project::set_layer_strip(LayerId layer, const MixerStrip& strip)
{
    Layer& changed = layer_in(layer);
    Layer probe;
    probe.strip = strip;
    StackDevice check;
    check.layers.push_back(std::move(probe));
    check_settings(check);
    changed.strip = strip;
}

void Project::set_layer_zones(LayerId layer, const NoteZones& zones)
{
    Layer& changed = layer_in(layer);
    Layer probe;
    probe.zones = zones;
    StackDevice check = StackDevice::of(stack_of(layer)->role);
    check.layers.push_back(std::move(probe));
    check_settings(check);
    changed.zones = zones;
}

void Project::set_layer_selector_zone(LayerId layer, const NoteZone& zone)
{
    Layer& changed = layer_in(layer);
    Layer probe;
    probe.selector = zone;
    StackDevice check;
    check.layers.push_back(std::move(probe));
    check_settings(check);
    changed.selector = zone;
}

void Project::spread_selector_zones(TrackId track, DeviceId stack)
{
    Device* const device = find_device(devices_on(track), stack);
    auto* const spread = device != nullptr ? std::get_if<StackDevice>(device) : nullptr;
    if (spread == nullptr) {
        throw std::out_of_range("Project: no such Stack");
    }
    constexpr std::size_t values = StackDevice::max_selector + 1;
    const std::size_t count = spread->layers.size();
    for (std::size_t n = 0; n < count; ++n) {
        const std::size_t low = n * values / count;
        const std::size_t end = (n + 1) * values / count;
        spread->layers[n].selector = {
            .low = static_cast<std::uint8_t>(low),
            .high = static_cast<std::uint8_t>(std::max(end, low + 1) - 1)};
    }
}

const Macro* Project::macro(MacroId macro) const noexcept
{
    const Track* const track = track_with(macro);
    return track != nullptr ? find_macro(track->devices, macro) : nullptr;
}

const Track* Project::track_with(MacroId macro) const noexcept
{
    if (find_macro(contents_.main.devices, macro) != nullptr) {
        return &contents_.main;
    }
    const auto found = std::ranges::find_if(tracks_, [macro](const Track& track) {
        return find_macro(track.devices, macro) != nullptr;
    });
    return found == tracks_.end() ? nullptr : &*found;
}

MacroId Project::add_macro(TrackId track, DeviceId stack)
{
    Device* const device = find_device(devices_on(track), stack);
    auto* const holder = device != nullptr ? std::get_if<StackDevice>(device) : nullptr;
    if (holder == nullptr) {
        throw std::out_of_range("Project: no such Stack");
    }
    if (holder->macros.size() >= Macro::max_count) {
        throw std::invalid_argument("Project: a Stack has at most 16 Macros");
    }
    const MacroId id{new_id()};
    holder->macros.push_back({.id = id});
    make_whole();
    return id;
}

void Project::remove_macro(MacroId macro)
{
    const Track* const track = track_with(macro);
    if (track == nullptr) {
        throw std::out_of_range("Project: no such Macro");
    }
    for_each_device(devices_on(track->id), [macro](Device& device) {
        if (auto* const stack = std::get_if<StackDevice>(&device)) {
            std::erase_if(stack->macros, [macro](const Macro& each) { return each.id == macro; });
        }
    });
    make_whole();
}

void Project::set_macro(const Macro& macro)
{
    const Track* const track = track_with(macro.id);
    if (track == nullptr) {
        throw std::out_of_range("Project: no such Macro");
    }
    StackDevice check;
    check.macros.push_back(macro);
    check_settings(check);
    *find_macro(devices_on(track->id), macro.id) = macro;
}

bool Project::takes_notes(const NotesInput& input) const noexcept
{
    if (const auto* const module = std::get_if<ModulatorId>(&input)) {
        const Modulator* const found = find_modulator(*module);
        return found != nullptr && engine::takes_notes(found->kind);
    }
    const auto* const layer = std::get_if<LayerId>(&input);
    const auto found =
        layer != nullptr ? tracks_.end()
                         : std::ranges::find(tracks_, std::get<TrackId>(input), &Track::id);
    const Track* const track = layer != nullptr         ? track_with(*layer)
                               : found != tracks_.end() ? &*found
                                                        : nullptr;
    return track != nullptr && track->kind == TrackKind::midi;
}

bool Project::has_notes_jacks(const NotesInput& input) const noexcept
{
    const auto* const module = std::get_if<ModulatorId>(&input);
    const Modulator* const found = module != nullptr ? find_modulator(*module) : nullptr;
    return takes_notes(input) && (module == nullptr || engine::has_notes_jacks(found->kind));
}

bool Project::sends_notes(const NotesSource& source) const noexcept
{
    if (const auto* const track = std::get_if<TrackId>(&source)) {
        return has(NoteValueSource{.track = *track});
    }
    const Modulator* const found = find_modulator(std::get<ModulatorId>(source));
    return found != nullptr && engine::sends_notes(found->kind);
}

bool Project::notes_lead(const NotesInput& from, const NotesSource& to) const
{
    std::vector<NotesInput> next{from};
    for (std::size_t n = 0; n < next.size(); ++n) {
        const NotesInput at = next[n];
        const auto also = [&next](const NotesInput& input) {
            if (std::ranges::find(next, input) == next.end()) {
                next.push_back(input);
            }
        };
        const auto goes_on = [&](const NotesSource& source) {
            for (const NotesCable& cable : contents_.notes_cables) {
                if (cable.from == source) {
                    also(cable.to);
                }
            }
            return source == to;
        };
        if (const auto* const module = std::get_if<ModulatorId>(&at)) {
            if (goes_on(*module)) {
                return true;
            }
        } else if (const auto* const track = std::get_if<TrackId>(&at)) {
            if (goes_on(*track)) {
                return true;
            }
            for (const Track& each : tracks_) {
                if (each.midi_input.track == *track) {
                    also(each.id);
                }
            }
        }
    }
    return false;
}

std::optional<std::string> Project::notes_cable_refusal(const NotesSource& from,
                                                        const NotesInput& to) const
{
    if (!sends_notes(from)) {
        return "Only a MIDI Track and some modules send notes.";
    }
    if (std::holds_alternative<TrackId>(to) && std::holds_alternative<TrackId>(from)) {
        return "A track takes another's notes as its MIDI input.";
    }
    if (!takes_notes(to)) {
        return "That takes no notes.";
    }
    if (std::ranges::any_of(contents_.notes_cables, [&](const NotesCable& cable) {
            return cable.from == from && cable.to == to;
        })) {
        return "Those are joined already.";
    }
    if (notes_lead(to, from)) {
        return "The notes would go round for ever.";
    }
    return std::nullopt;
}

void Project::check_notes_cable(const NotesSource& from, const NotesInput& to) const
{
    if (const auto refused = notes_cable_refusal(from, to)) {
        throw std::invalid_argument("Project: " + *refused);
    }
}

NotesCableId Project::add_notes_cable(const NotesSource& from, const NotesInput& to)
{
    check_notes_cable(from, to);
    contents_.notes_cables.push_back({.id = NotesCableId{new_id()}, .from = from, .to = to});
    return contents_.notes_cables.back().id;
}

void Project::remove_notes_cable(NotesCableId cable)
{
    if (std::erase_if(contents_.notes_cables, [cable](const NotesCable& each) { return each.id == cable; })
        == 0) {
        throw std::out_of_range("Project: no such cable");
    }
}

void Project::drop_loose_amounts()
{
    std::erase_if(contents_.notes_cables, [this](const NotesCable& cable) {
        return !sends_notes(cable.from) || !takes_notes(cable.to);
    });
    const auto loose = [this](const ModulationAmount& amount) {
        return !has(amount.source) || !has(amount.destination);
    };
    // One at a time: each may have been the Destination of others.
    for (auto found = std::ranges::find_if(contents_.amounts, loose); found != contents_.amounts.end();
         found = std::ranges::find_if(contents_.amounts, loose)) {
        contents_.amounts.erase(found);
    }
    std::erase_if(contents_.lanes, [this](const AutomationLane& lane) { return !has(lane.destination); });
    std::erase_if(contents_.controller_mappings, [this](const ControllerMapping& mapping) {
        return !has(mapping.destination);
    });
    std::erase_if(contents_.switch_mappings,
                  [this](const SwitchMapping& mapping) { return !has(mapping.target); });
    drop_loose_clip_automation();
    settle_perform_controls();
}

void Project::copy_lanes(
    const std::vector<AutomationLane>& originals,
    const std::function<std::optional<ModulationDestination>(const ModulationDestination&)>&
        copy_of)
{
    std::vector<AutomationLane> copies;
    for (const AutomationLane& original : originals) {
        if (const auto on_copy = copy_of(original.destination);
            on_copy && lane(*on_copy) == nullptr) {
            copies.push_back(original); // sharing its points
            copies.back().destination = *on_copy;
        }
    }
    std::ranges::move(copies, std::back_inserter(contents_.lanes));
}

const AutomationLane* Project::lane(const ModulationDestination& destination) const noexcept
{
    const auto found = std::ranges::find(contents_.lanes, destination, &AutomationLane::destination);
    return found == contents_.lanes.end() ? nullptr : &*found;
}

void Project::set_automation(const ModulationDestination& destination, AutomationPoints points)
{
    if (!has(destination)) {
        throw std::out_of_range("Project: no such Destination");
    }
    for (AutomationPoint& point : points) {
        point.value = kept_range_end(destination, point.value);
    }
    if (const auto refused = points_refusal(*this, destination, points)) {
        throw std::invalid_argument("Project: " + *refused);
    }
    const auto found = std::ranges::find(contents_.lanes, destination, &AutomationLane::destination);
    if (points.empty()) {
        if (found != contents_.lanes.end()) {
            contents_.lanes.erase(found);
        }
        return;
    }
    AutomationLane lane(destination, std::move(points));
    if (found != contents_.lanes.end()) {
        *found = std::move(lane);
    } else {
        contents_.lanes.push_back(std::move(lane));
    }
}

namespace {

std::vector<ClipAutomation>& automation_in(Slot& slot)
{
    return slot.clip->automation;
}

// Of a Slot that is not empty, or of a clip on the Timeline.
template <typename Holder>
std::vector<ClipCurve>& curves_in(Holder& holder)
{
    return holder.clip->curves;
}

// How many of the clip's places a file's frame lasts, in a clip that is not stretched.
double places_per_frame(const AudioClip& clip)
{
    const std::uint32_t rate = clip.audio ? clip.audio->sample_rate() : 48000;
    return static_cast<double>(ClipAutomation::ticks_per_second) / static_cast<double>(rate);
}

// Moves every point of what goes round with the clip. What has a length of its own begins where
// the clip does, and only gets `slower` as many times.
template <typename To>
void move_places(AudioClip& clip, const To& to, double slower = 1.0)
{
    const auto move = [&](const AutomationPoints& points, std::optional<Tick>& length) {
        if (!length) {
            return with_ticks(points, to);
        }
        const auto scaled = [slower](Tick at) {
            return static_cast<Tick>(std::llround(static_cast<double>(at) * slower));
        };
        length = std::max<Tick>(scaled(*length), 1);
        return with_ticks(points, scaled);
    };
    for (ClipAutomation& automation : clip.automation) {
        automation.curve = AutomationLane(automation.curve.destination,
                                          move(automation.curve.points(), automation.length));
    }
    for (ClipCurve& curve : clip.curves) {
        curve.points =
            std::make_shared<const AutomationPoints>(move(*curve.points, curve.length));
    }
}

} // namespace

void Project::settle_clip_automation(Slot& slot, TrackId track)
{
    if (slot.empty()) {
        return;
    }
    std::vector<ClipAutomation> kept;
    for (ClipAutomation& automation : automation_in(slot)) {
        if (track_of(automation.curve.destination) != track) {
            const auto here = on_track(automation.curve.destination, track);
            if (!here) {
                continue;
            }
            automation.curve.destination = *here;
        }
        if (has(automation.curve.destination)) {
            kept.push_back(std::move(automation));
        }
    }
    automation_in(slot) = std::move(kept);
    settle_clip_curves(curves_in(slot), track);
}

void Project::settle_clip_curves(std::vector<ClipCurve>& curves, TrackId track)
{
    const std::vector<ModulatorId> here = clip_modulation(track);
    if (std::ranges::all_of(curves, [&here](const ClipCurve& curve) {
            return std::ranges::count(here, curve.source) > 0;
        })) {
        return;
    }
    // Out of the document while Sources are added: that takes loose curves away.
    std::vector<ClipCurve> settled = std::exchange(curves, {});
    for (std::size_t n = 0; n < settled.size(); ++n) {
        // Which of the Sources of its track it is of, or of the clip's if that is gone.
        std::size_t place = n;
        if (find_modulator(settled[n].source) != nullptr) {
            const std::vector<ModulatorId> there =
                clip_modulation(modulator_owner(settled[n].source).track.value_or(main_track));
            place = static_cast<std::size_t>(std::ranges::find(there, settled[n].source)
                                             - there.begin());
        }
        std::vector<ModulatorId> onto = clip_modulation(track);
        while (onto.size() <= place && can_add_clip_modulation(track)) {
            onto.push_back(add_clip_modulation(track));
        }
        settled[n].source = place < onto.size() ? onto[place] : ModulatorId{};
    }
    std::erase_if(settled, [](const ClipCurve& curve) { return curve.source == ModulatorId{}; });
    curves = std::move(settled);
}

bool Project::move_with(const Modulator& was, const ModulatorKind& now)
{
    if (moved_setting(was.kind, now, std::numeric_limits<std::size_t>::max()).has_value()) {
        return false; // of a kind of which nothing moves
    }
    const auto lost = [&](ModulationDestination& destination) {
        auto* const to = std::get_if<ModulatorSettingDestination>(&destination);
        if (to == nullptr || to->modulator != was.id) {
            return false;
        }
        const auto moved = moved_setting(was.kind, now, to->setting);
        to->setting = moved.value_or(0);
        return !moved.has_value();
    };
    std::erase_if(contents_.amounts, [&](ModulationAmount& amount) {
        auto* const from = std::get_if<ModuleOutput>(&amount.source);
        if (from != nullptr && from->module == was.id) {
            const auto moved = moved_output(was.kind, now, from->output);
            if (!moved) {
                return true;
            }
            from->output = *moved;
        }
        return lost(amount.destination);
    });
    std::erase_if(contents_.lanes, [&](AutomationLane& lane) { return lost(lane.destination); });
    for_each_chain_owner([&](Track& track) { std::erase_if(track.perform_controls, lost); });
    for (Track& track : tracks_) {
        for (Slot& slot : track.slots) {
            if (!slot.empty()) {
                std::erase_if(automation_in(slot), [&](ClipAutomation& automation) {
                    return lost(automation.curve.destination);
                });
            }
        }
    }
    return true;
}

void Project::drop_loose_clip_automation()
{
    for (Track& track : tracks_) {
        const std::vector<ModulatorId> sources = clip_modulation(track.id);
        for_each_clip(track, [&sources](auto& clip) {
            std::erase_if(clip.curves, [&sources](const ClipCurve& curve) {
                return std::ranges::count(sources, curve.source) == 0;
            });
        });
        for (Slot& slot : track.slots) {
            if (!slot.empty()) {
                std::erase_if(automation_in(slot), [&](const ClipAutomation& automation) {
                    return !has(automation.curve.destination)
                           || track_of(automation.curve.destination) != track.id;
                });
            }
        }
    }
}

const std::vector<ClipAutomation>& Project::clip_automation(ClipId clip) const
{
    const ClipPlace place = where_is(clip);
    return place.basics().automation;
}

const std::vector<ClipCurve>& Project::clip_curves(ClipId clip) const
{
    const ClipPlace place = where_is(clip);
    return place.basics().curves;
}

void Project::set_clip_curve(ClipId clip, ModulatorId source, AutomationPoints points,
                             std::optional<Tick> length)
{
    TimelineClip* const take = take_in(clip);
    const ClipPlace place = take == nullptr ? where_is(clip) : ClipPlace{.track = find_take(clip)->track};
    const std::vector<ModulatorId> sources = clip_modulation(place.track);
    if (std::ranges::count(sources, source) == 0) {
        throw std::out_of_range("Project: no such Clip Modulation on the clip's track");
    }
    if (length && *length <= 0) {
        throw std::invalid_argument("Project: a length is above 0");
    }
    if (const auto refused = order_refusal(points)) {
        throw std::invalid_argument("Project: " + *refused);
    }
    if (!std::ranges::all_of(points, [](const AutomationPoint& point) {
            return point.value >= ClipCurve::range.min && point.value <= ClipCurve::range.max;
        })) {
        throw std::invalid_argument("Project: a point of Clip Modulation is from -1 to 1");
    }
    TimelineClip* const there = take != nullptr ? take : placed(clip);
    std::vector<ClipCurve>& all =
        there != nullptr ? curves_in(*there) : curves_in(slot(place.track, place.scene));
    const auto found = std::ranges::find(all, source, &ClipCurve::source);
    if (points.empty()) {
        if (found != all.end()) {
            all.erase(found);
        }
        return;
    }
    ClipCurve curve{.source = source,
                    .points = std::make_shared<const AutomationPoints>(std::move(points)),
                    .length = length};
    if (found != all.end()) {
        *found = std::move(curve);
    } else {
        all.push_back(std::move(curve));
    }
}

void Project::set_controller_curve(ClipId id, const MidiController& controller,
                                   AutomationPoints points)
{
    TimelineClip* const take = take_in(id);
    if (take != nullptr && !take->clip.is_midi()) {
        throw std::invalid_argument("Project: only a MIDI clip has controllers");
    }
    std::vector<ControllerCurve>& all =
        (take != nullptr ? *take->clip.midi() : midi_clip_in(id)).controllers;
    if (points.empty()) {
        std::erase_if(all, [&controller](const ControllerCurve& curve) {
            return curve.controller == controller;
        });
        return;
    }
    if (const auto refused = points_refusal(controller, points)) {
        throw std::invalid_argument("Project: " + *refused);
    }
    ControllerCurve curve(controller, std::move(points));
    const auto place = std::ranges::lower_bound(all, controller, {}, &ControllerCurve::controller);
    if (place != all.end() && place->controller == controller) {
        *place = std::move(curve);
    } else {
        all.insert(place, std::move(curve));
    }
}

bool Project::has_clip_automation(const ModulationDestination& destination) const noexcept
{
    const std::optional<TrackId> on = track_of(destination);
    const auto track = on ? std::ranges::find(tracks_, *on, &Track::id) : tracks_.end();
    return track != tracks_.end()
           && std::ranges::any_of(track->slots, [&destination](const Slot& slot) {
                  return !slot.empty()
                         && std::ranges::any_of(
                             slot.clip->automation,
                             [&destination](const ClipAutomation& automation) {
                                 return automation.curve.destination == destination;
                             });
              });
}

void Project::set_clip_automation(ClipId clip, const ModulationDestination& destination,
                                  AutomationPoints points, std::optional<Tick> length)
{
    const ClipPlace place = where_is(clip);
    if (place.timeline != nullptr) {
        throw std::invalid_argument("Project: a clip on the Timeline has no Clip Automation");
    }
    if (!has(destination) || track_of(destination) != place.track) {
        throw std::out_of_range("Project: no such Destination on the clip's track");
    }
    if (length && *length <= 0) {
        throw std::invalid_argument("Project: a length is above 0");
    }
    for (AutomationPoint& point : points) {
        point.value = kept_range_end(destination, point.value);
    }
    if (const auto refused = points_refusal(*this, destination, points)) {
        throw std::invalid_argument("Project: " + *refused);
    }
    std::vector<ClipAutomation>& all = automation_in(slot(place.track, place.scene));
    const auto found = std::ranges::find(all, destination, [](const ClipAutomation& automation) {
        return automation.curve.destination;
    });
    if (points.empty()) {
        if (found != all.end()) {
            all.erase(found);
        }
        return;
    }
    ClipAutomation automation{.curve = AutomationLane(destination, std::move(points)),
                              .length = length};
    if (found != all.end()) {
        *found = std::move(automation);
    } else {
        all.push_back(std::move(automation));
    }
}

std::optional<TrackId>
Project::track_of(const ModulationDestination& destination) const noexcept
{
    const auto id_of_track = [](const Track* track) {
        return track != nullptr ? std::optional(track->id) : std::nullopt;
    };
    // A strength can move another's, and those can go round.
    const ModulationDestination* at = &destination;
    for (std::size_t steps = 0; steps <= contents_.amounts.size(); ++steps) {
        const auto* const strength = std::get_if<AmountDestination>(at);
        if (strength == nullptr) {
            break;
        }
        const auto moved = std::ranges::find(contents_.amounts, strength->amount, &ModulationAmount::id);
        if (moved == contents_.amounts.end()) {
            return std::nullopt;
        }
        at = &moved->destination;
    }
    if (!has(*at)) {
        return std::nullopt;
    }
    return std::visit(
        [&]<class To>(const To& to) -> std::optional<TrackId> {
            if constexpr (std::is_same_v<To, MainVolumeDestination>
                          || std::is_same_v<To, CrossfaderDestination>
                          || std::is_same_v<To, GrooveAmountDestination>) {
                return main_track;
            } else if constexpr (requires { to.track; }) {
                return to.track;
            } else if constexpr (requires { to.device; }) {
                return id_of_track(track_with(to.device));
            } else if constexpr (requires { to.stack; }) {
                return id_of_track(track_with(to.stack));
            } else if constexpr (requires { to.layer; }) {
                return id_of_track(track_with(to.layer));
            } else if constexpr (requires { to.macro; }) {
                return id_of_track(track_with(to.macro));
            } else if constexpr (requires { to.modulator; }) {
                return modulator_track(to.modulator);
            } else if constexpr (std::is_same_v<To, NotesJackDestination>) {
                const auto* const layer = std::get_if<LayerId>(&to.to);
                const auto* const module = std::get_if<ModulatorId>(&to.to);
                return layer != nullptr    ? id_of_track(track_with(*layer))
                       : module != nullptr ? modulator_track(*module)
                                           : std::optional(std::get<TrackId>(to.to));
            } else {
                return std::nullopt; // strengths that go round
            }
        },
        *at);
}

bool Project::shown_in_perform(const ModulationDestination& destination) const noexcept
{
    const auto has_it = [&destination](const Track& track) {
        return std::ranges::find(track.perform_controls, destination)
               != track.perform_controls.end();
    };
    return has_it(contents_.main) || std::ranges::any_of(tracks_, has_it);
}

void Project::show_in_perform(TrackId track, const ModulationDestination& destination)
{
    if (!has(destination)) {
        throw std::out_of_range("Project: no such Destination");
    }
    if (std::holds_alternative<VoicePitchDestination>(destination)) {
        throw std::invalid_argument("Project: the pitch of a voice has no control");
    }
    const TrackId on = track_of(destination).value_or(track);
    Track& owner = on == main_track ? contents_.main : find_track(tracks_, on);
    if (shown_in_perform(destination)) {
        return;
    }
    if (owner.perform_controls.size() >= max_perform_controls) {
        throw std::invalid_argument("Project: a track shows at most 16 controls in Perform");
    }
    owner.perform_controls.push_back(destination);
}

void Project::hide_in_perform(const ModulationDestination& destination)
{
    for_each_chain_owner(
        [&destination](Track& track) { std::erase(track.perform_controls, destination); });
}

void Project::settle_perform_controls()
{
    std::vector<ModulationDestination> moved;
    for_each_chain_owner([&](Track& track) {
        std::erase_if(track.perform_controls, [&](const ModulationDestination& shown) {
            if (!has(shown)) {
                return true;
            }
            const auto on = track_of(shown);
            if (!on || *on == track.id) {
                return false;
            }
            moved.push_back(shown);
            return true;
        });
    });
    for (const ModulationDestination& shown : moved) {
        const TrackId on = *track_of(shown);
        Track& owner = on == main_track ? contents_.main : find_track(tracks_, on);
        if (owner.perform_controls.size() < max_perform_controls) {
            owner.perform_controls.push_back(shown);
        }
    }
}

ModulationAmount& Project::amount(AmountId amount)
{
    for (ModulationAmount& found : contents_.amounts) {
        if (found.id == amount) {
            return found;
        }
    }
    throw std::out_of_range("Project: no such Amount");
}

bool Project::goes_one_way(const ModulationSource& source) const noexcept
{
    const auto* const output = std::get_if<ModuleOutput>(&source);
    if (output == nullptr) {
        return is_unipolar(source);
    }
    const Modulator* const modulator = find_modulator(output->module);
    return modulator != nullptr && modulator->range(output->output).unipolar();
}

void Project::set_output_range(const ModuleOutput& output, OutputRange range)
{
    if (!has(output)) {
        throw std::out_of_range("Project: no such output");
    }
    std::vector<Modulator::Output>& all = modulator_in(output.module).outputs;
    all.resize(std::max(all.size(), output.output + 1));
    all[output.output].range = range;
    while (!all.empty() && all.back() == Modulator::Output{}) {
        all.pop_back();
    }
}

AmountId Project::add_offset(const ModulationSource& source,
                             const ModulationDestination& destination, double strength)
{
    if (!has(source)) {
        throw std::out_of_range("Project: no such Modulation Source");
    }
    if (!has(destination)) {
        throw std::out_of_range("Project: no such Destination");
    }
    (void)checked_strength(strength);
    const AmountId id{new_id()};
    contents_.amounts.push_back(ModulationAmount{.id = id,
                                        .source = source,
                                        .destination = destination,
                                        .mode = ModulationMode::offset,
                                        .strength = strength});
    return id;
}

void Project::set_amount_strength(AmountId amount, double strength)
{
    ModulationAmount& target = this->amount(amount);
    target.strength = checked_strength(strength);
    target.mode = ModulationMode::offset;
    target.minimum = target.maximum = 0.0;
}

void Project::set_amount_range(AmountId amount, double minimum, double maximum)
{
    ModulationAmount& target = this->amount(amount);
    const auto checked = [this, &target](double end) {
        const double value = kept_range_end(target.destination, end);
        if (const auto refused = range_end_refusal(*this, target.destination, value)) {
            throw std::invalid_argument("Project: " + *refused);
        }
        return value;
    };
    minimum = checked(minimum);
    maximum = checked(maximum);
    if (target.mode != ModulationMode::range && amounts_to(target.destination).range) {
        throw std::invalid_argument("Project: a Destination has at most one Range mapping");
    }
    target.mode = ModulationMode::range;
    target.strength = ModulationAmount::default_strength;
    target.minimum = minimum;
    target.maximum = maximum;
}

void Project::move_amount(AmountId amount, const ModulationDestination& destination, double minimum,
                          double maximum)
{
    ModulationAmount& target = this->amount(amount);
    if (!has(destination)) {
        throw std::out_of_range("Project: no such Destination");
    }
    const ModulationAmount before = target;
    target.destination = destination;
    if (target.mode == ModulationMode::range) {
        target.mode = ModulationMode::offset; // for set_amount_range() to see the others there
        try {
            set_amount_range(amount, minimum, maximum);
        } catch (...) {
            target = before;
            throw;
        }
        target.strength = before.strength;
    } else if (target.mode == ModulationMode::octaves && !is_pitched(*this, destination)) {
        target.mode = ModulationMode::offset;
    }
}

void Project::set_amount_octaves(AmountId amount)
{
    ModulationAmount& target = this->amount(amount);
    if (!is_pitched(*this, target.destination)) {
        throw std::invalid_argument("Project: only a pitch or a frequency is moved by octaves");
    }
    target.mode = ModulationMode::octaves;
    target.strength = ModulationAmount::default_strength;
    target.minimum = target.maximum = 0.0;
}

void Project::set_cv_limit(double volts)
{
    if (!(volts >= cv_lowest_limit && volts <= cv_highest_limit)) {
        throw std::invalid_argument("Project: the limit of CV is from 5 to 100 V");
    }
    contents_.cv_limit = volts;
}

namespace {

void require_scale(const std::optional<Scale>& scale)
{
    if (scale && !scale->valid()) {
        throw std::invalid_argument("Project: a scale has a root from C to B, and a pitch");
    }
}

} // namespace

void Project::set_scale(const std::optional<Scale>& scale)
{
    require_scale(scale);
    contents_.scale = scale;
}

void Project::set_amount_curve(AmountId amount, double curve)
{
    ModulationAmount& target = this->amount(amount);
    if (!(curve >= ModulationAmount::min_curve && curve <= ModulationAmount::max_curve)) {
        throw std::invalid_argument("Project: an Amount's curve is from -1 to +1");
    }
    target.curve = curve;
}

void Project::set_amount_unipolar(AmountId amount, bool unipolar)
{
    this->amount(amount).unipolar = unipolar;
}

DestinationAmounts Project::amounts_to(const ModulationDestination& destination) const noexcept
{
    DestinationAmounts found;
    for (const ModulationAmount& amount : contents_.amounts) {
        if (amount.destination == destination) {
            (amount.mode == ModulationMode::range ? found.range : found.offsets) = true;
        }
    }
    return found;
}

ControllerMapping Project::checked(ControllerMapping mapping) const
{
    if (!has(mapping.destination)) {
        throw std::out_of_range("Project: no such Destination");
    }
    if (const auto refused = refusal(mapping.port, mapping.control)) {
        throw std::invalid_argument("Project: " + *refused);
    }
    if (mapping.steps && mapping.control.kind != ControlKind::control_change) {
        throw std::invalid_argument("Project: only a control change of 7 bits sends steps");
    }
    if (!(mapping.step > 0.0 && mapping.step <= 1.0)) {
        throw std::invalid_argument("Project: a step is more than 0 and at most the whole travel");
    }
    for (double* const end : {&mapping.minimum, &mapping.maximum}) {
        *end = kept_range_end(mapping.destination, *end);
        if (const auto refused = range_end_refusal(*this, mapping.destination, *end)) {
            throw std::invalid_argument("Project: " + *refused);
        }
    }
    return mapping;
}

ControllerMappingId Project::add_controller_mapping(ControllerMapping mapping)
{
    mapping = checked(std::move(mapping));
    mapping.id = ControllerMappingId{new_id()};
    contents_.controller_mappings.push_back(std::move(mapping));
    return contents_.controller_mappings.back().id;
}

void Project::set_controller_mapping(const ControllerMapping& mapping)
{
    const auto found =
        std::ranges::find(contents_.controller_mappings, mapping.id, &ControllerMapping::id);
    if (found == contents_.controller_mappings.end()) {
        throw std::out_of_range("Project: no such controller mapping");
    }
    *found = checked(mapping);
}

void Project::remove_controller_mapping(ControllerMappingId mapping)
{
    if (std::erase_if(contents_.controller_mappings,
                      [mapping](const ControllerMapping& each) { return each.id == mapping; })
        == 0) {
        throw std::out_of_range("Project: no such controller mapping");
    }
}

void Project::check(const PadMapping& mapping) const
{
    if (const auto refused = refusal(mapping)) {
        throw std::invalid_argument("Project: " + *refused);
    }
    if (mapping.track && track(*mapping.track).kind == TrackKind::return_track) {
        throw std::out_of_range("Project: a Return has no Slots");
    }
    if (mapping.scene
        && std::ranges::find(contents_.scenes, *mapping.scene, &Scene::id) == contents_.scenes.end()) {
        throw std::out_of_range("Project: no such Scene");
    }
}

PadMappingId Project::add_pad_mapping(PadMapping mapping)
{
    check(mapping);
    mapping.id = PadMappingId{new_id()};
    contents_.pad_mappings.push_back(std::move(mapping));
    return contents_.pad_mappings.back().id;
}

void Project::set_pad_mapping(const PadMapping& mapping)
{
    const auto found = std::ranges::find(contents_.pad_mappings, mapping.id, &PadMapping::id);
    if (found == contents_.pad_mappings.end()) {
        throw std::out_of_range("Project: no such mapping of pads");
    }
    check(mapping);
    *found = mapping;
}

void Project::remove_pad_mapping(PadMappingId mapping)
{
    if (std::erase_if(contents_.pad_mappings,
                      [mapping](const PadMapping& each) { return each.id == mapping; })
        == 0) {
        throw std::out_of_range("Project: no such mapping of pads");
    }
}

bool Project::has(const SwitchTarget& target) const noexcept
{
    using Kind = SwitchTarget::Kind;
    if (target.kind == Kind::device) {
        const Track* const in = track_with(target.device);
        return in != nullptr && switched_on(*in->device(target.device)).has_value();
    }
    const auto found = std::ranges::find(tracks_, target.track, &Track::id);
    if (found == tracks_.end()) {
        return false;
    }
    const bool plays = found->kind == TrackKind::audio || found->kind == TrackKind::midi;
    return target.kind == Kind::arm    ? plays
           : target.kind == Kind::stop ? found->kind != TrackKind::return_track
                                       : true;
}

void Project::check(const SwitchMapping& mapping) const
{
    if (const auto refused = refusal(mapping)) {
        throw std::invalid_argument("Project: " + *refused);
    }
    if (!has(mapping.target)) {
        throw std::out_of_range("Project: there is no such switch");
    }
}

SwitchMappingId Project::add_switch_mapping(SwitchMapping mapping)
{
    check(mapping);
    mapping.id = SwitchMappingId{new_id()};
    contents_.switch_mappings.push_back(std::move(mapping));
    return contents_.switch_mappings.back().id;
}

void Project::set_switch_mapping(const SwitchMapping& mapping)
{
    const auto found = std::ranges::find(contents_.switch_mappings, mapping.id, &SwitchMapping::id);
    if (found == contents_.switch_mappings.end()) {
        throw std::out_of_range("Project: no such mapping of a switch");
    }
    check(mapping);
    *found = mapping;
}

void Project::remove_switch_mapping(SwitchMappingId mapping)
{
    if (std::erase_if(contents_.switch_mappings,
                      [mapping](const SwitchMapping& each) { return each.id == mapping; })
        == 0) {
        throw std::out_of_range("Project: no such mapping of a switch");
    }
}

void Project::leave_tracks(std::size_t from, std::size_t end)
{
    std::erase_if(contents_.pad_mappings, [&](PadMapping& mapping) {
        if (!mapping.track) {
            return false;
        }
        const std::size_t first = position_of(*mapping.track);
        if (first < from || first >= end) {
            return false;
        }
        if (first + static_cast<std::size_t>(mapping.across) <= end || end >= tracks_.size()
            || tracks_[end].kind == TrackKind::return_track) {
            return true;
        }
        mapping.track = tracks_[end].id;
        return false;
    });
}

void Project::leave_scene(std::size_t scene)
{
    std::erase_if(contents_.pad_mappings, [&](PadMapping& mapping) {
        if (mapping.scene != contents_.scenes[scene].id) {
            return false;
        }
        if (mapping.down == 1 || scene + 1 >= contents_.scenes.size()) {
            return true;
        }
        mapping.scene = contents_.scenes[scene + 1].id;
        return false;
    });
}

void Project::remove_amount(AmountId amount)
{
    const ModulationAmount& target = this->amount(amount);
    contents_.amounts.erase(contents_.amounts.begin() + (&target - contents_.amounts.data()));
    make_whole();
}

bool is_audio_effect(const Device& device) noexcept
{
    if (const auto* const plugin = std::get_if<PluginDevice>(&device)) {
        return plugin->role == PluginRole::effect;
    }
    if (const auto* const stack = std::get_if<StackDevice>(&device)) {
        const auto holds_effects = [](const Layer& layer) {
            return std::ranges::all_of(layer.devices,
                                       [](const Device& each) { return is_audio_effect(each); });
        };
        return stack->role == StackRole::effect
               && std::ranges::all_of(stack->layers, holds_effects);
    }
    const auto* const effect = std::get_if<EffectDevice>(&device);
    return effect != nullptr && !effect_type(effect->effect).instrument
           && !effect_type(effect->effect).notes;
}

const Device* Track::device(DeviceId wanted) const noexcept
{
    return find_device(devices, wanted);
}

const PluginDevice* Track::instrument() const noexcept
{
    return std::get_if<PluginDevice>(instrument_in(devices));
}

const PitchGateDevice* Track::pitch_gate() const noexcept
{
    return std::get_if<PitchGateDevice>(instrument_in(devices));
}

const StackDevice* Track::instrument_stack() const noexcept
{
    return std::get_if<StackDevice>(instrument_in(devices));
}

bool Track::has_sound() const noexcept
{
    if (kind != TrackKind::midi) {
        return true;
    }
    if (!instrument_position_taken(devices)) {
        return false;
    }
    const PitchGateDevice* const gates = pitch_gate();
    return gates == nullptr || gates->audio_input.has_value();
}

bool Track::can_record() const noexcept
{
    return kind == TrackKind::midi || (kind == TrackKind::audio && audio_input.is_chosen());
}

std::vector<const PluginDevice*> Track::effects() const
{
    auto plugins = devices_of<PluginDevice>();
    std::erase_if(plugins, [](const PluginDevice* plugin) {
        return plugin->role != PluginRole::effect;
    });
    return plugins;
}

std::vector<Device>& Project::devices_on(TrackId track)
{
    if (track == main_track) {
        return contents_.main.devices;
    }
    Track& on = find_track(tracks_, track);
    if (on.frozen) { // FRZ-4
        throw FrozenTrack("Project: the Devices of a frozen track stay as they are");
    }
    return on.devices;
}

const std::vector<Device>& Project::devices_on(TrackId track) const
{
    return track == main_track ? contents_.main.devices : find_track(tracks_, track).devices;
}

const Device& Project::device(TrackId track, DeviceId device) const
{
    const Device* const found = find_device(devices_on(track), device);
    if (found == nullptr) {
        throw std::out_of_range("Project: no such device");
    }
    return *found;
}

std::vector<Device>& Project::chain_of(TrackId track, DeviceId device)
{
    std::vector<Device>* const chain = chain_holding(devices_on(track), device);
    if (chain == nullptr) {
        throw std::out_of_range("Project: no such device");
    }
    return *chain;
}

Track& Project::track_holding(LayerId layer)
{
    if (find_layer(contents_.main.devices, layer) != nullptr) {
        return contents_.main;
    }
    const auto found = std::ranges::find_if(
        tracks_, [layer](Track& track) { return find_layer(track.devices, layer) != nullptr; });
    if (found == tracks_.end()) {
        throw std::out_of_range("Project: no such Layer");
    }
    return *found;
}

Layer& Project::layer_in(LayerId layer)
{
    return *find_layer(track_holding(layer).devices, layer);
}

const Layer* Project::layer(LayerId layer) const noexcept
{
    const Track* const track = track_with(layer);
    return track != nullptr ? find_layer(track->devices, layer) : nullptr;
}

const StackDevice* Project::stack_of(LayerId layer) const noexcept
{
    const Track* const track = track_with(layer);
    // Not changed: the same search finds what holds it.
    return track != nullptr
               ? stack_holding(const_cast<std::vector<Device>&>(track->devices), layer)
               : nullptr;
}

const Track* Project::track_with(LayerId layer) const noexcept
{
    if (find_layer(contents_.main.devices, layer) != nullptr) {
        return &contents_.main;
    }
    const auto found = std::ranges::find_if(tracks_, [layer](const Track& track) {
        return find_layer(track.devices, layer) != nullptr;
    });
    return found == tracks_.end() ? nullptr : &*found;
}

void Project::check_place(TrackId track, const Device& device) const
{
    check_settings(device);
    const bool as_instrument = takes_instrument_position(device);
    if (track == main_track) {
        if (!is_audio_effect(device)) {
            throw std::invalid_argument("Project: only audio effects go on Main");
        }
    } else if (sums_tracks(find_track(tracks_, track).kind)) {
        if (!is_audio_effect(device)) {
            throw std::invalid_argument("Project: only audio effects go on a Group or a Return");
        }
    } else if (as_instrument && find_track(tracks_, track).kind != TrackKind::midi) {
        throw std::invalid_argument("Project: only a MIDI Track has an Instrument");
    } else if (is_midi_effect(device) && find_track(tracks_, track).kind != TrackKind::midi) {
        throw std::invalid_argument("Project: only a MIDI Track has MIDI effects");
    }
}

void Project::renew_ids(Device& device, RenewedIds& renewed)
{
    const DeviceId original = id_of(device);
    set_id(device, DeviceId{new_id()});
    renewed.devices.emplace_back(original, id_of(device));
    if (auto* const stack = std::get_if<StackDevice>(&device)) {
        for (Macro& macro : stack->macros) {
            const MacroId was = macro.id;
            macro.id = MacroId{new_id()};
            macro.tag = 0;
            renewed.macros.emplace_back(was, macro.id);
        }
        renew_ids(stack->modulators, renewed);
        for (Layer& layer : stack->layers) {
            const LayerId was = layer.id;
            layer.id = LayerId{new_id()};
            renewed.layers.emplace_back(was, layer.id);
            for (Device& inner : layer.devices) {
                renew_ids(inner, renewed);
            }
        }
    }
}

void Project::renew_ids(std::vector<Modulator>& modulators, RenewedIds& renewed)
{
    for (Modulator& modulator : modulators) {
        const ModulatorId was = modulator.id;
        modulator.id = ModulatorId{new_id()};
        if (is_named_by_tag(modulator)) {
            modulator.name.clear(); // gets one with its tag
        }
        modulator.tag = 0;
        renewed.modulators.emplace_back(was, modulator.id);
    }
}

void Project::copy_notes_cables(const std::vector<NotesCable>& originals,
                                const DestinationCopies& copies,
                                std::span<const std::pair<TrackId, TrackId>> notes)
{
    const auto among = [](std::span<const std::pair<TrackId, TrackId>> pairs, TrackId track) {
        const auto found = std::ranges::find(pairs, track, &std::pair<TrackId, TrackId>::first);
        return found == pairs.end() ? std::nullopt : std::optional(found->second);
    };
    std::vector<NotesCable> made;
    for (const NotesCable& cable : originals) {
        if (const auto to = copied_notes_input(cable.to, copies)) {
            NotesSource source = cable.from;
            if (const auto* const track = std::get_if<TrackId>(&source)) {
                source = among(copies.tracks, *track)
                             .value_or(among(notes, *track).value_or(*track));
            } else if (const auto copy =
                           copied_notes_input(std::get<ModulatorId>(source), copies)) {
                source = std::get<ModulatorId>(*copy);
            }
            made.push_back({.id = NotesCableId{new_id()}, .from = source, .to = *to});
        }
    }
    contents_.notes_cables.insert(contents_.notes_cables.end(), made.begin(), made.end());
}

void Project::copy_amounts(const RenewedIds& renewed,
                           const Project& from, std::span<Track> copies)
{
    const std::vector<ModulationAmount>& originals = from.contents_.amounts;
    std::vector<std::pair<AmountId, AmountId>> copied; // each original, and its copy
    const auto redirected = [&](const ModulationDestination& destination) {
        return copied_destination(destination, {.tracks = renewed.tracks,
                                                .devices = renewed.devices,
                                                .layers = renewed.layers,
                                                .macros = renewed.macros,
                                                .amounts = copied,
                                                .modulators = renewed.modulators});
    };
    // An Amount is copied with the one whose strength it moves, which may come
    // after it: so until no more are found.
    for (std::size_t before = 0;;) {
        for (const ModulationAmount& amount : originals) {
            if (!copy_among(copied, amount.id) && redirected(amount.destination)) {
                copied.emplace_back(amount.id, AmountId{new_id()});
            }
        }
        if (copied.size() == before) {
            break;
        }
        before = copied.size();
    }
    std::vector<ModulationAmount> amounts;
    for (const ModulationAmount& original : originals) {
        if (const std::optional<AmountId> own = copy_among(copied, original.id)) {
            ModulationAmount amount = original;
            amount.id = *own;
            if (auto* const of = std::get_if<ModuleOutput>(&amount.source)) {
                of->module = copy_among(renewed.modulators, of->module).value_or(of->module);
            } else if (auto* const voice = std::get_if<VoiceSource>(&amount.source)) {
                voice->device = copy_among(renewed.devices, voice->device).value_or(voice->device);
            } else if (auto* const note = std::get_if<NoteValueSource>(&amount.source)) {
                note->track = copy_among(renewed.tracks, note->track)
                                  .value_or(copy_among(renewed.notes, note->track)
                                                .value_or(note->track));
            } else if (auto* const launches = std::get_if<LaunchSource>(&amount.source)) {
                launches->track = copy_among(renewed.tracks, launches->track)
                                      .value_or(copy_among(renewed.launches, launches->track)
                                                    .value_or(launches->track));
            } else if (auto* const gate = std::get_if<OpenGateSource>(&amount.source)) {
                gate->device = copy_among(renewed.devices, gate->device).value_or(gate->device);
            } else if (auto* const macro = std::get_if<MacroId>(&amount.source)) {
                *macro = copy_among(renewed.macros, *macro).value_or(*macro);
            }
            amount.destination = *redirected(original.destination);
            amounts.push_back(amount);
        }
    }
    contents_.amounts.insert(contents_.amounts.end(), amounts.begin(), amounts.end());
    copy_notes_cables(from.contents_.notes_cables,
                      {.tracks = renewed.tracks,
                       .layers = renewed.layers,
                       .modulators = renewed.modulators},
                      renewed.notes);
    copy_lanes(from.contents_.lanes, redirected);
    for (Track& copy : copies) {
        for_each_clip(copy, [&renewed](auto& clip) {
            for (ClipCurve& curve : clip.curves) {
                curve.source =
                    copy_among(renewed.modulators, curve.source).value_or(curve.source);
            }
        });
        for (Slot& slot : copy.slots) {
            if (slot.empty()) {
                continue;
            }
            std::vector<ClipAutomation> kept;
            for (ClipAutomation& automation : automation_in(slot)) {
                if (const auto on_copy = redirected(automation.curve.destination)) {
                    automation.curve.destination = *on_copy;
                    kept.push_back(std::move(automation));
                }
            }
            automation_in(slot) = std::move(kept);
        }
        std::vector<ModulationDestination> own;
        for (const ModulationDestination& shown : copy.perform_controls) {
            if (const auto on_copy = redirected(shown)) {
                own.push_back(*on_copy);
            }
        }
        copy.perform_controls = std::move(own);
    }
}

DeviceId Project::add_device(TrackId track, Device device)
{
    std::vector<Device>& devices = devices_on(track);
    // A delay or reverb starts at 30 % Mix anywhere but on a Return (FX-4).
    if (auto* const effect = std::get_if<EffectDevice>(&device)) {
        const EffectType& type = effect_type(effect->effect);
        const bool on_return =
            track != main_track && find_track(tracks_, track).kind == TrackKind::return_track;
        if (type.mix_off_return && !on_return && effect->values == type.initial()) {
            effect->values = type.initial(false);
        }
    }
    check_place(track, device);
    RenewedIds renewed;
    renew_ids(device, renewed);
    const DeviceId id = id_of(device);
    put_in(devices, std::move(device));
    make_whole();
    return id;
}

void Project::put_in(std::vector<Device>& chain, Device device)
{
    const auto place = chain.begin() + static_cast<std::ptrdiff_t>(instrument_place(chain));
    if (is_midi_effect(device)) {
        chain.insert(place, std::move(device));
    } else if (!takes_instrument_position(device)) {
        chain.push_back(std::move(device));
    } else if (instrument_position_taken(chain)) {
        *place = std::move(device);
    } else {
        chain.insert(place, std::move(device));
    }
}

DeviceId Project::set_instrument(TrackId track, const PluginInfo& plugin)
{
    if (!is_instrument(plugin)) {
        throw std::invalid_argument("Project: only an instrument goes in the Instrument position");
    }
    return add_device(track, PluginDevice{.role = PluginRole::instrument,
                                          .format = plugin.format,
                                          .plugin_id = plugin.id,
                                          .name = plugin.name});
}

DeviceId Project::add_plugin_effect(TrackId track, const PluginInfo& plugin)
{
    if (!is_audio_effect(plugin)) {
        throw std::invalid_argument("Project: only an audio effect goes in a track's effects");
    }
    return add_device(track, PluginDevice{.role = PluginRole::effect,
                                          .format = plugin.format,
                                          .plugin_id = plugin.id,
                                          .name = plugin.name});
}

void Project::remove_device(TrackId track, DeviceId device)
{
    auto& devices = chain_of(track, device);
    devices.erase(devices.begin() + static_cast<std::ptrdiff_t>(place_of(devices, device)));
    make_whole();
}

void Project::remove_instrument(TrackId track)
{
    auto& devices = devices_on(track);
    if (instrument_position_taken(devices)) {
        devices.erase(devices.begin() + static_cast<std::ptrdiff_t>(instrument_place(devices)));
        make_whole();
    }
}

void Project::rename_device(DeviceId device, std::string name)
{
    const Track* const holds = track_with(device);
    if (holds == nullptr) {
        throw std::out_of_range("Project: no such device");
    }
    std::vector<Device>& chain = chain_of(holds->id, device);
    Device& renamed = chain[place_of(chain, device)];
    if (name.empty() && std::holds_alternative<StackDevice>(renamed)) {
        name = StackDevice::of(std::get<StackDevice>(renamed).role).name;
    }
    own_name_of(renamed) = std::move(name);
}

void Project::move_device_to(DeviceId device, TrackId track, std::optional<LayerId> layer,
                             std::optional<DeviceId> after)
{
    const Track* const holds = track_with(device);
    if (holds == nullptr) {
        throw std::out_of_range("Project: no such device");
    }
    const TrackId from = holds->id;
    Device moved = *holds->device(device);
    // Before anything is changed: neither may be frozen.
    std::vector<Device>& was_in = chain_of(from, device);
    if (const std::vector<Device>& there = devices_on(track);
        layer && find_layer(there, *layer) == nullptr) {
        throw std::out_of_range("Project: no such Layer on the track");
    }
    check_place(track, moved);
    const bool of_notes = takes_instrument_position(moved) || is_midi_effect(moved);
    if (of_notes && layer && stack_of(*layer)->role == StackRole::effect) {
        throw std::invalid_argument("Project: an Effect Stack holds no Instrument");
    }
    // All that moves, which stays what it is.
    RenewedIds same;
    const std::span<const Device> alone(&moved, 1);
    for_each_device(alone, [&same](const Device& each) {
        same.devices.emplace_back(id_of(each), id_of(each));
        if (const auto* const stack = std::get_if<StackDevice>(&each)) {
            for (const Macro& macro : stack->macros) {
                same.macros.emplace_back(macro.id, macro.id);
            }
            for (const Modulator& modulator : stack->modulators) {
                same.modulators.emplace_back(modulator.id, modulator.id);
            }
            for (const Layer& its : stack->layers) {
                same.layers.emplace_back(its.id, its.id);
            }
        }
    });
    if ((layer && copy_among(same.layers, *layer)) || (after && copy_among(same.devices, *after))) {
        throw std::invalid_argument("Project: a device does not go into itself");
    }
    const auto chain_there = [&]() -> std::vector<Device>& {
        return layer ? layer_in(*layer).devices : devices_on(track);
    };
    if (after) {
        (void)place_of(chain_there(), *after); // throws if it is not there
    }

    was_in.erase(was_in.begin() + static_cast<std::ptrdiff_t>(place_of(was_in, device)));
    std::vector<Device>& chain = chain_there(); // now: it may be in a Stack that stood behind
    const std::size_t place = after ? place_of(chain, *after) + 1 : chain.size();
    const std::size_t instrument = instrument_place(chain);
    const bool taken = instrument_position_taken(chain);
    if (takes_instrument_position(moved) && taken) {
        chain[instrument] = std::move(moved);
    } else {
        const std::size_t at = takes_instrument_position(moved) ? instrument
                               : is_midi_effect(moved)          ? std::min(place, instrument)
                                                       : std::max(place, instrument + (taken ? 1U : 0U));
        chain.insert(chain.begin() + static_cast<std::ptrdiff_t>(at), std::move(moved));
    }
    if (from != track) {
        follow_to_track(same, from, track);
        if (from != main_track) {
            // A clip has Clip Automation for its own track only (CLA-1).
            for (Slot& slot : find_track(tracks_, from).slots) {
                settle_clip_automation(slot, from);
            }
        }
    }
    make_whole();
}

void Project::follow_to_track(RenewedIds& moved, TrackId from, TrackId to)
{
    hear_notes_of(to, from, moved);
    const DestinationCopies among{.devices = moved.devices,
                                  .layers = moved.layers,
                                  .macros = moved.macros,
                                  .modulators = moved.modulators};
    for (ModulationAmount& amount : contents_.amounts) {
        if (!copied_destination(amount.destination, among)) {
            continue;
        }
        if (auto* const note = std::get_if<NoteValueSource>(&amount.source)) {
            note->track = copy_among(moved.notes, note->track).value_or(note->track);
        } else if (auto* const launches = std::get_if<LaunchSource>(&amount.source)) {
            launches->track = copy_among(moved.launches, launches->track).value_or(launches->track);
        }
    }
    for (NotesCable& cable : contents_.notes_cables) {
        if (auto* const track = std::get_if<TrackId>(&cable.from);
            track != nullptr && copied_notes_input(cable.to, among)) {
            *track = copy_among(moved.notes, *track).value_or(*track);
        }
    }
    // Who takes a further output of a plugin that moved.
    for (Track& taker : tracks_) {
        AudioInput& input = taker.audio_input;
        if (input.output && input.track == from && copy_among(moved.devices, input.output->device)
            && taker.id != to && loop_of_input(taker.id, to).empty()) {
            input.track = to;
        }
    }
}

void Project::move_device(TrackId track, DeviceId device, std::size_t index)
{
    auto& devices = chain_of(track, device);
    const std::size_t from = place_of(devices, device);
    if (takes_instrument_position(devices[from])) {
        return;
    }
    const std::size_t place = instrument_place(devices);
    if (is_midi_effect(devices[from])) {
        move_within(devices, from, std::min(index, place - 1));
        return;
    }
    move_within(devices, from,
                std::max(index, instrument_position_taken(devices) ? place + 1 : place));
}

void Project::replace_device(TrackId track, DeviceId device, Device changed)
{
    auto& devices = chain_of(track, device);
    Device& now = devices[place_of(devices, device)];
    if (id_of(changed) != device
        || takes_instrument_position(changed) != takes_instrument_position(now)
        || is_midi_effect(changed) != is_midi_effect(now)) {
        throw std::invalid_argument("Project: a Device keeps its id and its position");
    }
    check_place(track, changed);
    // A Stack keeps what it holds: that changes through the functions for it.
    const auto* const stack = std::get_if<StackDevice>(&now);
    if (stack != nullptr
        && (std::get<StackDevice>(changed).layers != stack->layers
            || std::get<StackDevice>(changed).macros != stack->macros
            || std::get<StackDevice>(changed).modulators != stack->modulators)) {
        throw std::invalid_argument(
            "Project: a Stack's Layers, Macros and Modulators change one at a time");
    }
    if (const Sidechain* const sidechain = sidechain_of(changed);
        sidechain != nullptr && sidechain->source) {
        (void)find_track(tracks_, *sidechain->source);
    }
    now = std::move(changed);
    make_whole();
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
    const std::size_t from = position_of(track);
    const std::size_t end = track_end(from);
    // The part of the list that holds the track: the Returns, the other tracks, or
    // its Group's.
    const std::optional<TrackId> group = tracks_[from].group;
    const bool is_return = tracks_[from].kind == TrackKind::return_track;
    const std::size_t first = group       ? position_of(*group) + 1
                              : is_return ? first_return()
                                          : 0;
    const std::size_t last = group       ? track_end(first - 1)
                             : is_return ? tracks_.size()
                                         : first_return();
    index = std::clamp(index, first, last - 1);
    if (index >= from && index < end) {
        return;
    }
    // The track beside it that is there, or holds what is there.
    std::size_t place = first;
    while (track_end(place) <= index) {
        place = track_end(place);
    }
    (void)move_tracks(from, end, place < from ? place : track_end(place));
    make_whole();
}

Scene& Project::scene_at(std::size_t scene)
{
    if (scene >= contents_.scenes.size()) {
        throw std::out_of_range("Project: no such Scene");
    }
    return contents_.scenes[scene];
}

SceneId Project::add_scene(std::string name, std::size_t index)
{
    index = std::min(index, contents_.scenes.size());
    const SceneId id{new_id()};
    contents_.scenes.insert(contents_.scenes.begin() + static_cast<std::ptrdiff_t>(index),
                   Scene{.id = id, .name = std::move(name), .colour = std::nullopt});
    for (Track& track : tracks_) {
        track.slots.insert(track.slots.begin() + static_cast<std::ptrdiff_t>(index), Slot{});
    }
    return id;
}

void Project::remove_scene(std::size_t scene)
{
    (void)scene_at(scene);
    leave_scene(scene);
    contents_.scenes.erase(contents_.scenes.begin() + static_cast<std::ptrdiff_t>(scene));
    for (Track& track : tracks_) {
        track.slots.erase(track.slots.begin() + static_cast<std::ptrdiff_t>(scene));
    }
}

SceneId Project::duplicate_scene(std::size_t scene)
{
    Scene copy = scene_at(scene);
    copy.id = SceneId{new_id()};
    const SceneId id = copy.id;
    contents_.scenes.insert(contents_.scenes.begin() + static_cast<std::ptrdiff_t>(scene) + 1, std::move(copy));
    for (Track& track : tracks_) {
        Slot slot = track.slots[scene];
        if (!slot.empty()) {
            slot.clip->id = ClipId{new_id()};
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

void Project::set_scene_tempo(std::size_t scene, std::optional<Tempo> tempo)
{
    scene_at(scene).tempo = tempo;
}

void Project::set_scene_next_action(std::size_t scene, const NextAction& action)
{
    Scene& changed = scene_at(scene);
    check_next_action(action);
    changed.next_action = action;
}

void Project::set_scene_time_signature(std::size_t scene, std::optional<TimeSignature> signature)
{
    Scene& changed = scene_at(scene);
    if (signature && !signature->valid()) {
        throw std::invalid_argument("Project: not a time signature");
    }
    changed.time_signature = signature;
}

void Project::move_scene(std::size_t scene, std::size_t index)
{
    (void)scene_at(scene);
    move_within(contents_.scenes, scene, index);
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
    if (from.clip.is_audio()) {
        require_audio_track(find_track(tracks_, to_track));
    } else {
        require_midi_track(find_track(tracks_, to_track));
    }
    if (&from != &to) {
        to.clip = std::move(from.clip);
        from.clip.reset();
        settle_clip_automation(to, to_track);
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
    settle_clip_automation(to, to_track);
    return *to.clip.audio();
}

const MidiClip& Project::copy_midi_clip(TrackId from_track, std::size_t from_scene,
                                        TrackId to_track, std::size_t to_scene)
{
    const MidiClip& source = notes_clip_in(clip_at(from_track, from_scene));
    Slot& to = slot(to_track, to_scene);
    require_midi_track(find_track(tracks_, to_track));
    MidiClip copy = copy_of(source);
    to.clip = std::move(copy);
    settle_clip_automation(to, to_track);
    return *to.clip.midi();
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
            slots[below].clip = source.clip;
            slots[below].clip->id = ClipId{new_id()};
            return below;
        }
    }
    return std::nullopt;
}

std::int64_t TimelineClip::plays_for() const noexcept
{
    if (loops()) {
        return length;
    }
    if (const MidiClip* const midi = clip.midi()) {
        return midi->region_end() - midi->start;
    }
    const AudioClip& audio = *clip.audio();
    if (audio.stretch) {
        return audio.end_tick.value_or(audio.start_tick) - audio.start_tick;
    }
    return static_cast<std::int64_t>(audio.region_end()) - static_cast<std::int64_t>(audio.start);
}

Tick TimelineClip::end(const TempoMap& song) const noexcept
{
    if (by_ticks()) {
        return position + plays_for();
    }
    const auto& audio = clip.audio()->audio;
    const std::uint32_t rate = audio ? audio->sample_rate() : 48000;
    const TickPosition end = SongRate(rate, song).advance({.tick = position}, plays_for());
    return end.tick + (end.fraction > 0 ? 1 : 0);
}

void TimelineClip::limit_fades() noexcept
{
    const std::int64_t whole = clip.is_midi() ? 0 : std::max<std::int64_t>(plays_for(), 0);
    fade_in.length = std::clamp<std::int64_t>(fade_in.length, 0, whole);
    fade_out.length = std::clamp<std::int64_t>(fade_out.length, 0, whole - fade_in.length);
}

namespace {

// Writes down where what an audio clip plays ends, if its file is there to tell.
void write_end(TimelineClip& placed)
{
    if (!placed.clip.audio() || placed.clip.audio()->offline()) {
        return;
    }
    AudioClip& clip = *placed.clip.audio();
    clip.end = clip.region_end();
    if (!clip.anchors.empty()) {
        clip.end_tick = clip.region_end_tick();
    }
}

// How long one pass of a clip that loops is, from its start marker; 0 for another.
Tick one_pass(const TimelineClip& placed)
{
    if (placed.clip.midi()) {
        return placed.clip.midi()->loop_end() - placed.clip.midi()->start;
    }
    const AudioClip& clip = *placed.clip.audio();
    const Tick begin = clip.loop_start.value_or(clip.start_tick);
    const Tick end = begin + clip.loop_length.value_or(clip.region_end_tick() - begin);
    return clip.stretch ? end - clip.start_tick : 0;
}

} // namespace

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
    return utf8_generic(file);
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

void Project::take(AudioClip& clip, FittedAnchors fitted)
{
    clip.anchors = std::move(fitted.anchors);
    clip.source_tempo = fitted.source_tempo;
    clip.tempo_from = fitted.from;
    clip.tempo_sure = fitted.sure;
}

void Project::fit(AudioClip& clip, const FileTempo& metadata,
                  std::span<const Transient> transients, std::size_t heard) const
{
    const std::size_t frames = clip.audio ? clip.audio->frames() : 0;
    const std::uint32_t rate = clip.audio ? clip.audio->sample_rate() : 1;
    if (auto fitted = fit_anchors_from_metadata(frames, rate, metadata)) {
        take(clip, std::move(*fitted));
        return;
    }
    auto told = fit_anchors_from_transients(transients, heard, frames, rate, tempo(),
                                            time_signature());
    const bool in_doubt = told && !told->sure;
    if (told && told->sure) {
        take(clip, std::move(*told));
        return;
    }
    FittedAnchors fitted = fit_anchors(frames, rate, tempo(), time_signature());
    fitted.sure = !in_doubt;
    take(clip, std::move(fitted));
}

const AudioClip& Project::import_audio_clip(TrackId track, std::size_t scene,
                                            const std::filesystem::path& file, bool fit_to_tempo,
                                            MediaStorage storage)
{
    Slot& target = slot(track, scene);
    require_audio_track(find_track(tracks_, track));
    target.clip = read_audio(file, fit_to_tempo, storage);
    return *target.clip.audio();
}

namespace {

// Of sound that is played from the disk: its file is now this one (SoundSource::read_from()).
void read_from(const AudioData& audio, const std::filesystem::path& file)
{
    if (audio.disk() == nullptr) {
        return;
    }
    const SoundSource* source = audio.disk()->source().get();
    while (source->made_from() != nullptr) {
        source = source->made_from();
    }
    source->read_from(file);
}

} // namespace

namespace {

// Those that count for a clip that is new, within what was listened to.
std::vector<Transient> telling_transients(const std::optional<std::vector<Transient>>& all,
                                          std::size_t heard)
{
    std::vector<Transient> telling;
    if (all) {
        std::ranges::copy_if(*all, std::back_inserter(telling), [heard](const Transient& each) {
            return each.frame < heard
                   && each.strength_db >= weakest_transient_db(AudioClip{}.transient_sensitivity);
        });
    }
    return telling;
}

} // namespace

AudioClip Project::read_audio(const std::filesystem::path& file, bool fit_to_tempo,
                              MediaStorage storage)
{
    // The tempo the file states, if it is to be fitted (AUD-20).
    const FileTempo tempo_metadata = fit_to_tempo ? read_file_tempo(file) : FileTempo{};
    // Read first, so a file that is not audio is never copied in.
    auto audio = sound_opener()(file);
    std::filesystem::path stored = storage == MediaStorage::reference
                                       ? reference_in_place(file)
                                       : copy_into_project(file, folder_);
    const AudioClip* const shared = loaded(stored);
    if (shared != nullptr) {
        audio = shared->audio;
    } else {
        read_from(*audio, stored.is_absolute() ? stored : folder_ / stored);
    }
    // Its transients tell its tempo, so they are found now. That takes a second for ten
    // minutes; of what is longer, the beginning will do.
    const std::size_t heard = std::min<std::size_t>(
        audio->frames(), std::size_t{600} * audio->sample_rate());
    std::optional<std::vector<Transient>> transients;
    if (fit_to_tempo && !tempo_metadata.bpm && !tempo_metadata.beats) {
        if (shared != nullptr && shared->found_transients && shared->found_transients->complete()) {
            const auto all = shared->found_transients->all();
            transients.emplace(all.begin(), all.end());
        } else {
            transients = find_transients(*audio, heard);
        }
    }
    const std::vector<Transient> telling = telling_transients(transients, heard);
    Analysis analysis;
    if (shared != nullptr) {
        analysis = {.overview = shared->overview, .transients = shared->found_transients};
    } else {
        if (heard < audio->frames()) {
            transients.reset(); // the rest is looked at in the background
        }
        analysis = start_analysis(stored.is_absolute() ? stored : folder_ / stored, audio,
                                  std::move(transients));
    }
    AudioClip clip;
    clip.id = ClipId{new_id()};
    clip.name = utf8(file.stem());
    clip.file = std::move(stored);
    clip.audio = std::move(audio);
    clip.overview = std::move(analysis.overview);
    clip.found_transients = std::move(analysis.transients);
    if (fit_to_tempo) {
        clip.stretch = true;
        clip.loop = true;
        fit(clip, tempo_metadata, telling, heard);
    }
    return clip;
}

std::size_t Project::collect_media()
{
    // Every copy is made before any clip changes. A clip that is offline is
    // left as it is (AUD-50): its file may not be there to copy.
    std::map<std::filesystem::path, std::filesystem::path> collected;
    for_each_audio_clip(tracks_, [&](const AudioClip& clip) {
        if (!clip.offline() && clip.file.is_absolute() && !collected.contains(clip.file)) {
            collected.emplace(clip.file, copy_into_project(clip.file, folder_));
        }
    });
    std::size_t changed = 0;
    for_each_audio_clip(tracks_, [&](AudioClip& clip) {
        if (!clip.offline() && clip.file.is_absolute()) {
            clip.file = collected.at(clip.file);
            ++changed;
        }
    });
    read_from_own_files();
    return changed;
}

void Project::read_from_own_files()
{
    for_each_media_file(tracks_, [this](const std::filesystem::path& file, const auto& sound,
                                        MediaUse) {
        if (sound) {
            read_from(*sound, folder_ / file);
        }
    });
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
    for_each_audio_clip(tracks_, [&](const AudioClip& clip) {
        if (!clip.offline()) {
            return;
        }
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
    });
    return found;
}

std::size_t Project::relink_media(const std::filesystem::path& missing,
                                  const std::filesystem::path& file, MediaStorage storage)
{
    std::vector<AudioClip*> clips;
    for_each_audio_clip(tracks_, [&](AudioClip& clip) {
        if (clip.offline() && same_reference(clip.file, missing)) {
            clips.push_back(&clip);
        }
    });
    if (clips.empty()) {
        throw std::invalid_argument("Project: no clip is offline for that file");
    }
    // Read first, so a file that is not audio is never copied in, and nothing
    // changes if it will not do.
    auto audio = sound_opener()(file);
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
    Analysis analysis;
    // Shared with a clip that has the file loaded, unless the file has changed
    // since and what that clip holds does not fit these.
    const AudioClip* shared = loaded(stored);
    if (shared != nullptr && std::ranges::none_of(clips, [&](const AudioClip* clip) {
            return media_mismatch(*clip, shared->audio).has_value();
        })) {
        audio = shared->audio;
        analysis = {.overview = shared->overview, .transients = shared->found_transients};
    } else {
        const std::filesystem::path own = stored.is_absolute() ? stored : folder_ / stored;
        read_from(*audio, own);
        analysis = start_analysis(own, audio);
    }
    for (AudioClip* clip : clips) {
        clip->file = stored;
        clip->audio = audio;
        clip->overview = analysis.overview;
        clip->found_transients = analysis.transients;
        clip->fault.reset();
    }
    return clips.size();
}

std::optional<ClipPlace> Project::find_clip(ClipId id) const
{
    for (const Track& track : tracks_) {
        for (std::size_t scene = 0; scene < track.slots.size(); ++scene) {
            const Slot& slot = track.slots[scene];
            if (slot.clip.audio() && slot.clip->id == id) {
                return ClipPlace{.track = track.id, .scene = scene, .audio = slot.clip.audio()};
            }
            if (slot.clip.midi() && slot.clip.midi()->id == id) {
                return ClipPlace{.track = track.id, .scene = scene, .midi = slot.clip.midi()};
            }
        }
        for (const TimelineClip& placed : track.timeline) {
            if (placed.id() == id) {
                return ClipPlace{.track = track.id,
                                 .timeline = &placed,
                                 .audio = placed.clip.audio(),
                                 .midi = placed.clip.midi()};
            }
        }
    }
    return std::nullopt;
}

ClipId Project::clip_at(TrackId track, std::size_t scene) const
{
    const Track& on = find_track(tracks_, track);
    if (scene >= on.slots.size()) {
        throw std::out_of_range("Project: no such Scene");
    }
    const std::optional<ClipId> clip = clip_in_slot(on.slots[scene]);
    if (!clip) {
        throw std::invalid_argument("Project: the Slot holds no clip");
    }
    return *clip;
}

ClipPlace Project::where_is(ClipId id) const
{
    const std::optional<ClipPlace> place = find_clip(id);
    if (!place) {
        throw std::out_of_range("Project: no such clip");
    }
    return *place;
}

// For a change of what the clip plays: on a frozen track that would not be heard (FRZ-4), and on
// another it is no longer what was rendered of it before it was moved there.
ClipBasics& Project::sound_of_clip(ClipId id)
{
    const ClipPlace place = where_is(id);
    if (find_track(tracks_, place.track).frozen) {
        throw FrozenTrack("Project: what a clip of a frozen track plays stays as it is");
    }
    TimelineClip* const there = placed(id);
    ClipBasics& clip =
        there != nullptr ? *there->clip.operator->() : *slot(place.track, place.scene).clip.operator->();
    clip.frozen.reset();
    return clip;
}

AudioClip& Project::clip_in(ClipId id)
{
    (void)sound_of_clip(id);
    return audio_clip_in(id);
}

MidiClip& Project::midi_clip_in(ClipId id)
{
    (void)sound_of_clip(id);
    return notes_clip_in(id);
}

AudioClip& Project::audio_clip_in(ClipId id)
{
    const ClipPlace place = where_is(id);
    if (place.audio == nullptr) {
        throw std::invalid_argument("Project: this is no audio clip");
    }
    TimelineClip* const there = placed(id);
    return there != nullptr ? *there->clip.audio() : *slot(place.track, place.scene).clip.audio();
}

TimelineClip* Project::placed(ClipId id)
{
    const ClipPlace place = where_is(id);
    if (place.timeline == nullptr) {
        return nullptr;
    }
    auto& timeline = find_track(tracks_, place.track).timeline;
    return &*std::ranges::find(timeline, id, &TimelineClip::id);
}

void Project::pin_end(ClipId id)
{
    if (TimelineClip* const there = placed(id)) {
        write_end(*there);
    }
}

void Project::keep_length(ClipId id, bool loop)
{
    TimelineClip* const there = placed(id);
    if (there == nullptr || there->loops() == loop) {
        return;
    }
    if (loop) {
        there->length = there->plays_for();
        return;
    }
    // What is left is a part of the first pass, at most.
    if (MidiClip* const midi = there->clip.midi()) {
        midi->end = std::min(midi->region_end(), midi->start + there->length);
    } else {
        AudioClip& audio = *there->clip.audio();
        audio.end_tick = std::min(audio.region_end_tick(), audio.start_tick + there->length);
    }
}

Tick Project::placed_end(ClipId id)
{
    const TimelineClip* const there = placed(id);
    return there != nullptr ? there->end(contents_.tempo_map) : 0;
}

void Project::settle(ClipId id, Tick end_before)
{
    TimelineClip* const there = placed(id);
    if (there == nullptr) {
        return;
    }
    Track& track = find_track(tracks_, where_is(id).track);
    const auto next = std::ranges::find(track.timeline, id, &TimelineClip::id) + 1;
    if (next != track.timeline.end()) {
        const Tick room = std::max(next->position, end_before);
        if (there->end(contents_.tempo_map) > room) {
            if (auto held = with_edges(*there, there->position, room, contents_.tempo_map)) {
                *there = std::move(*held);
            }
        }
    }
    there->limit_fades();
    drop_loose_crossfades(track);
}

namespace {

// The Lanes do its work on the Timeline (CLA-5).
void drop_clip_automation(TimelineClip& placed)
{
    placed.clip->automation.clear();
}

} // namespace

TimelineClip Project::as_on_timeline(ClipId clip) const
{
    const ClipPlace from = where_is(clip);
    TimelineClip copy;
    if (from.timeline != nullptr) {
        copy = *from.timeline;
        copy.crossfade.reset(); // which is with the next one, that stays
    } else {
        copy.clip = from.audio != nullptr ? AnyClip(*from.audio) : AnyClip(*from.midi);
        write_end(copy);
        copy.length = one_pass(copy);
    }
    copy.position = 0;
    if (copy.plays_for() <= 0) {
        throw std::invalid_argument("Project: how long the clip is is not known without its file");
    }
    return copy;
}

ClipId Project::put_in_slot(TrackId track, std::size_t scene, const TimelineClip& clip)
{
    Slot& target = slot(track, scene);
    const Track& on = find_track(tracks_, track);
    if (clip.clip.is_midi()) {
        require_midi_track(on);
    } else {
        require_audio_track(on);
    }
    TimelineClip copy = copy_of(clip);
    const ClipId id = copy.id();
    target.clip = std::move(copy.clip);
    settle_clip_automation(target, track);
    return id;
}

ClipId Project::reserve_clip_id() noexcept
{
    const std::uint64_t id = std::max(contents_.next_id, unmade_id_);
    unmade_id_ = id + 1;
    return ClipId{id};
}

void Project::put_recorded(TrackId track, std::size_t scene, ClipId id, AnyClip clip)
{
    Slot& target = slot(track, scene);
    if (!target.empty()) {
        throw std::invalid_argument("Project: there is a clip in this Slot");
    }
    const Track& on = find_track(tracks_, track);
    if (clip.is_midi()) {
        require_midi_track(on);
    } else {
        require_audio_track(on);
    }
    clip->id = id;
    target.clip = std::move(clip);
    settle_clip_automation(target, track);
    contents_.next_id = std::max(contents_.next_id, static_cast<std::uint64_t>(id) + 1);
}

ClipId Project::create_midi_clip_at(TrackId track, Tick position, Tick length)
{
    if (length <= 0) {
        throw std::invalid_argument("Project: a clip is longer than nothing");
    }
    MidiClip clip;
    clip.name = "MIDI clip";
    clip.length = length;
    clip.scale = contents_.scale;
    TimelineClip placed;
    placed.clip = std::move(clip);
    placed.length = length;
    return place_clip(track, std::move(placed), position);
}

TimelineClip Project::read_audio_clip(const std::filesystem::path& file, bool fit_to_tempo,
                                      MediaStorage storage)
{
    TimelineClip placed;
    placed.clip = read_audio(file, fit_to_tempo, storage);
    write_end(placed);
    placed.length = one_pass(placed);
    return placed;
}

TimelineClip Project::recorded_clip(const std::filesystem::path& stored,
                                    std::shared_ptr<const AudioData> audio)
{
    AudioClip clip;
    clip.id = ClipId{new_id()};
    clip.name = utf8(stored.stem());
    clip.file = stored;
    clip.tempo_from = TempoFrom::recording;
    if (const AudioClip* const shared = audio ? loaded(stored) : nullptr) {
        clip.audio = shared->audio;
        clip.overview = shared->overview;
        clip.found_transients = shared->found_transients;
    } else if (audio) {
        Analysis analysis = start_analysis(folder_ / stored, audio);
        clip.overview = std::move(analysis.overview);
        clip.found_transients = std::move(analysis.transients);
        clip.audio = std::move(audio);
    }
    TimelineClip placed;
    placed.clip = std::move(clip);
    return placed;
}

std::vector<TimelineClip> Project::read_midi_clips(const std::filesystem::path& file,
                                                   MidiFileNotes notes)
{
    std::vector<TimelineClip> clips;
    for (MidiClip& clip : read_notes(file, notes)) {
        TimelineClip& placed = clips.emplace_back();
        placed.clip = std::move(clip);
        placed.length = one_pass(placed);
    }
    return clips;
}

namespace {

void require_kind(const Track& track, const TimelineClip& clip)
{
    if (clip.clip.is_midi()) {
        require_midi_track(track);
    } else {
        require_audio_track(track);
    }
}

} // namespace

void Project::put_on_timeline(Track& track, TimelineClip clip)
{
    clip.broken_off = false;
    drop_clip_automation(clip);
    settle_clip_curves(curves_in(clip), track.id);
    clear_span(track.timeline, clip.position, clip.end(contents_.tempo_map), contents_.tempo_map,
               [this] { return ClipId{new_id()}; });
    const auto next =
        std::ranges::upper_bound(track.timeline, clip.position, {}, &TimelineClip::position);
    track.timeline.insert(next, std::move(clip));
}

void Project::drop_loose_crossfades(Track& track)
{
    for (std::size_t n = 0; n < track.timeline.size(); ++n) {
        TimelineClip& clip = track.timeline[n];
        if (clip.crossfade
            && (n + 1 == track.timeline.size()
                || !clips_touch(clip, track.timeline[n + 1], contents_.tempo_map))) {
            clip.crossfade.reset();
        }
    }
}

std::pair<std::vector<TimelineClip>*, std::size_t> Project::audio_on_timeline(ClipId clip)
{
    const ClipPlace place = where_is(clip);
    if (place.timeline == nullptr || !place.timeline->clip.audio()) {
        throw std::out_of_range("Project: no such audio clip on the Timeline");
    }
    auto& timeline = find_track(tracks_, place.track).timeline;
    return {&timeline, static_cast<std::size_t>(
                           std::ranges::find(timeline, clip, &TimelineClip::id) - timeline.begin())};
}

namespace {

void require_fade(const Fade& fade)
{
    // NaN fails both tests.
    if (fade.length < 0 || !(fade.curve >= -1.0 && fade.curve <= 1.0)) {
        throw std::invalid_argument("Project: no such fade");
    }
}

} // namespace

void Project::set_clip_fade_in(ClipId clip, const Fade& fade)
{
    require_fade(fade);
    const auto [timeline, n] = audio_on_timeline(clip);
    TimelineClip& there = (*timeline)[n];
    there.fade_in = {std::min(fade.length, there.plays_for() - there.fade_out.length), fade.curve};
    if (fade.length > 0 && n > 0 && clips_touch((*timeline)[n - 1], there, contents_.tempo_map)) {
        (*timeline)[n - 1].crossfade.reset();
    }
}

void Project::set_clip_fade_out(ClipId clip, const Fade& fade)
{
    require_fade(fade);
    const auto [timeline, n] = audio_on_timeline(clip);
    TimelineClip& there = (*timeline)[n];
    there.fade_out = {std::min(fade.length, there.plays_for() - there.fade_in.length), fade.curve};
    if (fade.length > 0) {
        there.crossfade.reset();
    }
}

void Project::set_crossfade(ClipId clip, const std::optional<Crossfade>& crossfade)
{
    const auto [timeline, n] = audio_on_timeline(clip);
    TimelineClip& there = (*timeline)[n];
    if (!crossfade) {
        there.crossfade.reset();
        return;
    }
    if (crossfade->length <= 0) {
        throw std::invalid_argument("Project: a crossfade is longer than nothing");
    }
    if (n + 1 == timeline->size() || !clips_touch(there, (*timeline)[n + 1], contents_.tempo_map)) {
        throw std::invalid_argument("Project: a crossfade is between two clips that touch");
    }
    there.crossfade = crossfade;
    there.fade_out = {};
    (*timeline)[n + 1].fade_in = {};
}

std::vector<ClipId> Project::move_clips(const std::vector<ClipMove>& moves, bool copy)
{
    std::vector<TimelineClip> clips;
    clips.reserve(moves.size());
    for (const ClipMove& move : moves) {
        const ClipPlace from = where_is(move.clip);
        if (from.timeline == nullptr) {
            throw std::out_of_range("Project: no such clip on the Timeline");
        }
        if (move.position < 0) {
            throw std::invalid_argument("Project: the Timeline begins at tick 0");
        }
        require_kind(find_track(tracks_, move.track), *from.timeline);
        clips.push_back(*from.timeline);
        clips.back().position = move.position;
        if (clips.back().crossfade) {
            // It comes along only with the clip that it is to (TED-14).
            const auto& timeline = find_track(tracks_, from.track).timeline;
            const auto next = std::ranges::find(timeline, move.clip, &TimelineClip::id) + 1;
            if (next == timeline.end() || std::ranges::none_of(moves, [&](const ClipMove& other) {
                    return other.clip == next->id() && other.track == move.track
                           && other.position - next->position
                                  == move.position - from.timeline->position;
                })) {
                clips.back().crossfade.reset();
            }
        }
    }
    std::vector<ClipId> moved;
    moved.reserve(moves.size());
    for (std::size_t n = 0; n < moves.size(); ++n) {
        if (copy) {
            clips[n] = copy_of(clips[n]);
        } else {
            remove_clip(moves[n].clip);
        }
        moved.push_back(clips[n].id());
    }
    for (Track& track : tracks_) {
        drop_loose_crossfades(track); // from those that stayed
    }
    for (std::size_t n = 0; n < moves.size(); ++n) {
        put_on_timeline(find_track(tracks_, moves[n].track), std::move(clips[n]));
    }
    for (Track& track : tracks_) {
        drop_loose_crossfades(track);
    }
    return moved;
}

ClipId Project::place_clip(TrackId track, TimelineClip clip, Tick position)
{
    Track& on = find_track(tracks_, track);
    require_kind(on, clip);
    if (position < 0) {
        throw std::invalid_argument("Project: the Timeline begins at tick 0");
    }
    clip = copy_of(clip);
    clip.position = position;
    const ClipId id = clip.id();
    put_on_timeline(on, std::move(clip));
    drop_loose_crossfades(on);
    return id;
}

void Project::clear_timeline(TrackId track, Tick from, Tick to)
{
    clear_span(find_track(tracks_, track).timeline, from, to, contents_.tempo_map,
               [this] { return ClipId{new_id()}; });
    drop_loose_crossfades(find_track(tracks_, track));
}

void Project::insert_time(Tick at, Tick length)
{
    if (at < 0 || length < 0) {
        throw std::invalid_argument("Project: time is inserted at tick 0 or later");
    }
    if (length == 0) {
        return;
    }
    for (Track& track : tracks_) {
        for_each_row(track, [&](std::vector<TimelineClip>& row) {
            open_span(row, at, length, contents_.tempo_map, [this] { return ClipId{new_id()}; });
        });
    }
    contents_.tempo_map = contents_.tempo_map.with_time_inserted(at, length);
    for (Track& track : tracks_) {
        drop_loose_crossfades(track); // by the tempo there is where they are now
    }
    for (Place& place : contents_.places) {
        place.at += place.at >= at ? length : 0;
    }
    if (contents_.loop_range.start >= at) {
        contents_.loop_range.start += length;
    }
    if (contents_.loop_range.end > at) {
        contents_.loop_range.end += length;
    }
}

void Project::remove_time(Tick from, Tick to)
{
    from = std::max<Tick>(from, 0);
    if (from >= to) {
        return;
    }
    const Tick length = to - from;
    for (Track& track : tracks_) {
        for_each_row(track, [&](std::vector<TimelineClip>& row) {
            clear_span(row, from, to, contents_.tempo_map, [this] { return ClipId{new_id()}; });
        });
        drop_loose_crossfades(track);
        for_each_row(track,
                     [&](std::vector<TimelineClip>& row) { close_span(row, from, to); });
        std::erase_if(track.takes, [](const auto& row) { return row.empty(); });
    }
    contents_.tempo_map = contents_.tempo_map.with_time_removed(from, to);
    const auto after = [&](Tick tick) {
        return tick <= from ? tick : std::max(tick - length, from);
    };
    // Those in what is taken out go with it.
    std::erase_if(contents_.places, [&](const Place& place) { return place.at >= from && place.at < to; });
    for (Place& place : contents_.places) {
        place.at = after(place.at);
    }
    contents_.loop_range.start = after(contents_.loop_range.start);
    contents_.loop_range.end = std::max(after(contents_.loop_range.end), contents_.loop_range.start + LoopRange::least);
}

std::optional<ClipId> Project::split_clip(ClipId clip, Tick at)
{
    TimelineClip* const there = placed(clip);
    if (there == nullptr) {
        throw std::out_of_range("Project: no such clip on the Timeline");
    }
    auto parts = cut_in_two(*there, at, contents_.tempo_map);
    if (!parts) {
        return std::nullopt;
    }
    TimelineClip second = copy_of(parts->second);
    const ClipId id = second.id();
    auto& timeline = find_track(tracks_, where_is(clip).track).timeline;
    *there = std::move(parts->first);
    timeline.insert(std::ranges::find(timeline, clip, &TimelineClip::id) + 1, std::move(second));
    return id;
}

void Project::trim_clip(ClipId clip, Tick start, Tick end)
{
    TimelineClip* const there = placed(clip);
    if (there == nullptr) {
        throw std::out_of_range("Project: no such clip on the Timeline");
    }
    const auto& timeline = find_track(tracks_, where_is(clip).track).timeline;
    const auto at = std::ranges::find(timeline, clip, &TimelineClip::id);
    if (at != timeline.begin()) {
        // One before that runs into this one is heard up to it (TLN-5).
        start = std::max(start, std::min(std::prev(at)->end(contents_.tempo_map), at->position));
    }
    if (std::next(at) != timeline.end() && end != at->end(contents_.tempo_map)) {
        end = std::min(end, std::next(at)->position);
    }
    if (auto trimmed = with_edges(*there, start, end, contents_.tempo_map)) {
        *there = std::move(*trimmed);
        there->limit_fades();
        drop_loose_crossfades(find_track(tracks_, where_is(clip).track));
    }
}

void Project::slip_clip(ClipId clip, Tick by)
{
    TimelineClip* const there = placed(clip);
    if (there == nullptr) {
        throw std::out_of_range("Project: no such clip on the Timeline");
    }
    *there = slipped(*there, by, contents_.tempo_map);
}

// ---- Takes (TAKE-1 to TAKE-12) --------------------------------------------------

std::optional<TakePlace> Project::find_take(ClipId take) const
{
    for (const Track& track : tracks_) {
        for (std::size_t row = 0; row < track.takes.size(); ++row) {
            const auto found = std::ranges::find(track.takes[row], take, &TimelineClip::id);
            if (found != track.takes[row].end()) {
                return TakePlace{.track = track.id, .row = row, .take = &*found};
            }
        }
    }
    return std::nullopt;
}

TimelineClip* Project::take_in(ClipId id) noexcept
{
    for (Track& track : tracks_) {
        for (std::vector<TimelineClip>& row : track.takes) {
            if (const auto found = std::ranges::find(row, id, &TimelineClip::id);
                found != row.end()) {
                return &*found;
            }
        }
    }
    return nullptr;
}

std::vector<ClipId> Project::add_takes(TrackId track, std::vector<TimelineClip> takes)
{
    Track& on = find_track(tracks_, track);
    for (const TimelineClip& take : takes) {
        require_kind(on, take);
        if (take.position < 0) {
            throw std::invalid_argument("Project: the Timeline begins at tick 0");
        }
    }
    if (takes.empty()) {
        return {};
    }
    const auto over_one = [&](const TimelineClip& take) {
        return std::ranges::any_of(on.takes.back(), [&](const TimelineClip& there) {
            return there.position < take.end(contents_.tempo_map) && there.end(contents_.tempo_map) > take.position;
        });
    };
    if (on.takes.empty() || std::ranges::any_of(takes, over_one)) {
        on.takes.emplace_back();
    }
    std::vector<TimelineClip>& row = on.takes.back();
    std::vector<ClipId> ids;
    for (TimelineClip& take : takes) {
        take = copy_of(take);
        take.crossfade.reset();
        take.clip->active = true; // it is to be heard once it is used
        drop_clip_automation(take);
        settle_clip_curves(curves_in(take), track);
        ids.push_back(take.id());
        row.insert(std::ranges::upper_bound(row, take.position, {}, &TimelineClip::position),
                   std::move(take));
    }
    return ids;
}

void Project::keep_as_takes(TrackId track, Tick from, Tick to)
{
    const Track& on = find_track(tracks_, track);
    constexpr Tick far = std::numeric_limits<Tick>::max() / 2;
    const auto no_id = [] { return ClipId{}; }; // each gets one as a take
    std::vector<TimelineClip> parts = on.timeline;
    clear_span(parts, 0, from, contents_.tempo_map, no_id);
    clear_span(parts, to, far, contents_.tempo_map, no_id);
    std::erase_if(parts, [&](const TimelineClip& part) {
        const Tick end = part.end(contents_.tempo_map);
        if (part.clip.midi() && part.clip.midi()->notes.empty()) {
            return true;
        }
        // What a clip that ends on a sample has over the edge is nothing to keep.
        if (contents_.tempo_map.seconds_at(static_cast<double>(end))
                - contents_.tempo_map.seconds_at(static_cast<double>(part.position))
            < use_crossfade) {
            return true;
        }
        return std::ranges::any_of(on.takes, [&](const std::vector<TimelineClip>& row) {
            return std::ranges::any_of(row, [&](const TimelineClip& take) {
                const std::vector<TickSpan> same = same_in(take, part, contents_.tempo_map);
                return same.size() == 1 && same.front().from <= part.position + 1
                       && same.front().to >= end - 1;
            });
        });
    });
    (void)add_takes(track, std::move(parts));
}

std::optional<ClipId> Project::use_take(ClipId take, Tick from, Tick to)
{
    const std::optional<TakePlace> place = find_take(take);
    if (!place) {
        throw std::out_of_range("Project: no such take");
    }
    const TimelineClip& whole = *place->take;
    const Tick end = whole.end(contents_.tempo_map);
    from = std::max(from, whole.position);
    to = std::min(to, end);
    if (from >= to) {
        return std::nullopt;
    }
    std::optional<TimelineClip> part = with_edges(whole, from, to, contents_.tempo_map);
    if (!part) {
        return std::nullopt;
    }
    if (from > whole.position) {
        cut_start(*part);
    }
    if (to < end) {
        cut_end(*part);
    }
    Track& on = find_track(tracks_, place->track);
    TimelineClip used = copy_of(*part);
    const ClipId id = used.id();
    put_on_timeline(on, std::move(used));
    drop_loose_crossfades(on);
    const auto there = std::ranges::find(on.timeline, id, &TimelineClip::id);
    const auto n = static_cast<std::size_t>(there - on.timeline.begin());
    if (n > 0) {
        crossfade_after(on, n - 1);
    }
    crossfade_after(on, n);
    return id;
}

void Project::set_take_name(ClipId take, std::string name)
{
    TimelineClip* const there = take_in(take);
    if (there == nullptr) {
        throw std::out_of_range("Project: no such take");
    }
    there->clip->name = std::move(name);
}

void Project::set_take_colour(ClipId take, std::optional<Colour> colour)
{
    TimelineClip* const there = take_in(take);
    if (there == nullptr) {
        throw std::out_of_range("Project: no such take");
    }
    there->clip->colour = colour;
}

void Project::remove_take(ClipId take)
{
    const std::optional<TakePlace> place = find_take(take);
    if (!place) {
        throw std::out_of_range("Project: no such take");
    }
    Track& on = find_track(tracks_, place->track);
    std::erase_if(on.takes[place->row],
                  [take](const TimelineClip& each) { return each.id() == take; });
    std::erase_if(on.takes, [](const std::vector<TimelineClip>& row) { return row.empty(); });
}

std::size_t Project::remove_unused_takes(TrackId track)
{
    Track& on = find_track(tracks_, track);
    std::size_t gone = 0;
    for (std::vector<TimelineClip>& row : on.takes) {
        gone += std::erase_if(row, [&](const TimelineClip& take) {
            return parts_in_use(on, take, contents_.tempo_map).empty();
        });
    }
    std::erase_if(on.takes, [](const std::vector<TimelineClip>& row) { return row.empty(); });
    return gone;
}

void Project::play_takes(TrackId track, std::size_t row)
{
    Track& on = find_track(tracks_, track);
    on.timeline = on.takes.at(row);
    on.takes.clear();
}

void Project::crossfade_after(Track& track, std::size_t n)
{
    std::vector<TimelineClip>& timeline = track.timeline;
    timeline[n].crossfade.reset(); // that into what was there
    if (n + 1 >= timeline.size() || !timeline[n].clip.audio()
        || !clips_touch(timeline[n], timeline[n + 1], contents_.tempo_map)
        || plays_on_into(timeline[n], timeline[n + 1], contents_.tempo_map)) {
        return;
    }
    const double cut = contents_.tempo_map.seconds_at(static_cast<double>(timeline[n + 1].position));
    const double length =
        contents_.tempo_map.tick_at(cut + use_crossfade) - contents_.tempo_map.tick_at(cut);
    timeline[n].crossfade =
        Crossfade{.length = std::max<Tick>(static_cast<Tick>(std::llround(length)), 2)};
    if (crossfade_reach(timeline, n, contents_.tempo_map) == 0) {
        timeline[n].crossfade.reset(); // one of them has no more sound
        return;
    }
    timeline[n].fade_out = {};
    timeline[n + 1].fade_in = {};
}

void Project::remove_clip(ClipId clip)
{
    const ClipPlace place = where_is(clip);
    if (place.timeline != nullptr) {
        Track& track = find_track(tracks_, place.track);
        std::erase_if(track.timeline,
                      [clip](const TimelineClip& placed) { return placed.id() == clip; });
        drop_loose_crossfades(track);
    } else {
        remove_clip(place.track, place.scene);
    }
}

template <typename Change>
void Project::change_clip(ClipId id, Change change)
{
    const ClipPlace place = where_is(id);
    if (place.midi != nullptr) {
        change(notes_clip_in(id));
    } else {
        change(audio_clip_in(id));
    }
}

void Project::set_clip_launch_quantization(ClipId id,
                                           std::optional<LaunchQuantization> quantization)
{
    change_clip(id, [&](auto& clip) { clip.launch_quantization = quantization; });
}

void Project::set_stop_mark(TrackId track, std::size_t scene, bool on)
{
    slot(track, scene).stop_mark = on;
}

void Project::set_clip_legato(ClipId id, bool legato)
{
    change_clip(id, [&](auto& clip) { clip.legato = legato; });
}

void Project::set_clip_velocity_to_volume(ClipId id, double share)
{
    if (!(share >= 0.0 && share <= 1.0)) {
        throw std::invalid_argument("Project: velocity to volume is from 0 to 100 %");
    }
    change_clip(id, [&](auto& clip) { clip.velocity_to_volume = share; });
}

void Project::set_clip_next_action(ClipId id, const NextAction& action)
{
    change_clip(id, [&](auto& clip) {
        check_next_action(action);
        clip.next_action = action;
    });
}

void Project::set_clip_launch_mode(ClipId id, LaunchMode mode)
{
    change_clip(id, [&](auto& clip) { clip.launch_mode = mode; });
}

void Project::set_clip_region(ClipId id, std::size_t start, std::optional<std::size_t> end)
{
    AudioClip& clip = clip_in(id);
    if (clip.offline()) {
        throw std::invalid_argument("Project: an offline clip has no file to play a part of");
    }
    const std::size_t frames = clip.audio->frames();
    if (end.value_or(frames) > frames || start >= end.value_or(frames)) {
        throw std::invalid_argument(
            "Project: a clip's start must be before its end, and its end within the file");
    }
    const Tick before = placed_end(id);
    clip.start = start;
    clip.end = end;
    pin_end(id);
    settle(id, before);
}

void Project::set_clip_stretch(ClipId id, bool stretch)
{
    AudioClip& clip = clip_in(id);
    const TimelineClip* const there = placed(id);
    const std::int64_t before = there != nullptr ? there->plays_for() : 0;
    if (stretch && clip.anchors.empty()) {
        if (clip.offline()) {
            // Fitting needs the file's length (AUD-50).
            throw std::invalid_argument("Project: an offline clip has no file to fit to the tempo");
        }
        const std::size_t frames = clip.audio->frames();
        if (clip.found_transients && !clip.found_transients->complete()) {
            const std::size_t heard =
                std::min(frames, std::size_t{600} * clip.audio->sample_rate());
            fit(clip, {}, telling_transients(find_transients(*clip.audio, heard), heard), heard);
        } else {
            fit(clip, {}, counted_transients(clip), frames);
        }
    }
    if (clip.stretch != stretch && !(clip.automation.empty() && clip.curves.empty())) {
        // It stays at the same sound (CLA-2).
        const double by_frame = places_per_frame(clip);
        const std::uint32_t rate = clip.audio ? clip.audio->sample_rate() : 48000;
        const AnchorMap map(clip.anchors, 1.0, frames_per_tick(rate, clip.source_tempo));
        std::size_t hint = 0;
        const double by_tick =
            map.frames_per_tick_at(static_cast<double>(clip.start_tick), hint) * by_frame;
        move_places(
            clip,
            [&](Tick at) {
                return static_cast<Tick>(std::llround(
                    stretch ? map.tick_at(static_cast<double>(at) / by_frame)
                            : map.frame_at(static_cast<double>(at), hint) * by_frame));
            },
            stretch ? 1.0 / by_tick : by_tick);
    }
    clip.stretch = stretch;
    if (!stretch) {
        keep_length(id, false);
        clip.loop = false; // only a stretched clip loops (AUD-12)
    }
    pin_end(id);
    if (TimelineClip* const now = placed(id); now != nullptr && before > 0) {
        // The fades are as much of the clip as they were (TED-11).
        const double scale = static_cast<double>(now->plays_for()) / static_cast<double>(before);
        for (Fade* const fade : {&now->fade_in, &now->fade_out}) {
            fade->length = std::llround(static_cast<double>(fade->length) * scale);
        }
        now->limit_fades();
    }
    if (there != nullptr) {
        drop_loose_crossfades(find_track(tracks_, where_is(id).track)); // its end may have moved
    }
}

void Project::set_clip_stretch_mode(ClipId id, StretchMode mode)
{
    clip_in(id).stretch_mode = mode;
}

void Project::set_clip_slices(ClipId id, const SliceSettings& slices)
{
    if (!(slices.length >= SliceSettings::least_length && slices.length <= 1.0)) {
        throw std::invalid_argument("The length of the slices is from 1 to 100 %");
    }
    clip_in(id).slices = slices;
}

void Project::set_clip_transpose(ClipId id, int semitones)
{
    AudioClip& clip = clip_in(id);
    if (semitones < -AudioClip::max_transpose || semitones > AudioClip::max_transpose) {
        throw std::invalid_argument("Project: a clip is transposed by at most 48 semitones");
    }
    if (semitones != 0 && !clip.can_transpose()) {
        throw std::invalid_argument("Project: only a stretched clip in Smooth can be "
                                    "transposed");
    }
    clip.transpose = semitones;
}

void Project::set_clip_detune_cents(ClipId id, double cents)
{
    AudioClip& clip = clip_in(id);
    // NaN fails both tests.
    if (!(cents >= -AudioClip::max_detune_cents && cents <= AudioClip::max_detune_cents)) {
        throw std::invalid_argument("Project: a clip is detuned by at most 50 cents");
    }
    if (cents != 0.0 && !clip.can_transpose()) {
        throw std::invalid_argument("Project: only a stretched clip in Smooth can be "
                                    "detuned");
    }
    clip.detune_cents = cents;
}

void Project::set_clip_preserve_formants(ClipId id, bool preserve)
{
    clip_in(id).preserve_formants = preserve;
}

void Project::set_clip_anchors(ClipId id, std::vector<Anchor> anchors)
{
    AudioClip& clip = clip_in(id);
    if (clip.offline()) {
        // Anchors are frames of the file (AUD-50): none can be checked.
        throw std::invalid_argument("Project: an offline clip has no file to place Anchors in");
    }
    if (!valid_anchors(anchors, clip.audio->frames())) {
        throw std::invalid_argument(
            "Project: Anchors need at least one, with frames and ticks that increase, in the file");
    }
    const Tempo before = clip.implied_tempo();
    clip.anchors = std::move(anchors);
    if (clip.implied_tempo() != before) {
        clip.tempo_from = TempoFrom::user;
        clip.tempo_sure = true;
    }
}

bool Project::find_tempo_again(ClipId id)
{
    AudioClip& clip = clip_in(id);
    if (!clip.stretch || clip.offline()) {
        throw std::invalid_argument("Project: only a stretched clip with its file has a tempo");
    }
    if (!clip.found_transients || !clip.found_transients->complete()) {
        return false;
    }
    const FileTempo metadata =
        clip.reversed ? FileTempo{}
                      : read_file_tempo(clip.file.is_absolute() ? clip.file : folder_ / clip.file);
    AudioClip fitted = clip;
    fit(fitted, metadata, counted_transients(clip), clip.audio->frames());
    const Tick before = placed_end(id);
    clip.anchors = std::move(fitted.anchors);
    clip.source_tempo = fitted.source_tempo;
    clip.tempo_from = fitted.tempo_from;
    clip.tempo_sure = fitted.tempo_sure;
    clip.start_tick = 0;
    clip.end_tick.reset();
    clip.loop_start.reset();
    clip.loop_length.reset();
    pin_end(id);
    settle(id, before);
    return true;
}

namespace {

// Two Anchors nearer to each other than that, in seconds, would tell a speed of rounding.
constexpr double least_between_anchors = 0.01;

// A transient of a clip, with the time at which it is heard.
struct TimedTransient {
    std::size_t frame = 0;
    double tick = 0.0;
};
std::vector<TimedTransient> timed_transients(const AudioClip& clip, Project::Frames part)
{
    if (!clip.stretch || clip.offline()) {
        throw std::invalid_argument("Project: only a stretched clip with its file has Anchors");
    }
    const AnchorMap map(clip.anchors, 1.0,
                        frames_per_tick(clip.audio->sample_rate(), clip.source_tempo));
    std::vector<TimedTransient> all;
    for (const std::size_t frame : transients_of(clip)) {
        if (frame >= part.first && frame < part.last) {
            all.push_back({.frame = frame, .tick = map.tick_at(static_cast<double>(frame))});
        }
    }
    return all;
}

// How far each of them goes, at an amount of 1.
std::vector<double> grooved_cuts(const std::vector<TimedTransient>& all, const Groove& groove,
                                 const GrooveUse& use, Tick begins)
{
    std::vector<double> moves;
    moves.reserve(all.size());
    for (const TimedTransient& each : all) {
        moves.push_back(cut_moved(groove, use, each.tick, begins));
    }
    return moves;
}

} // namespace

std::size_t Project::set_anchors_on_transients(ClipId id, Frames part)
{
    const AudioClip& clip = clip_in(id);
    std::vector<Anchor> anchors = clip.anchors;
    const auto beside = static_cast<std::size_t>(least_between_anchors
                                                 * (clip.audio ? clip.audio->sample_rate() : 0));
    std::size_t came = 0;
    for (const TimedTransient& each : timed_transients(clip, part)) {
        const Tick tick = static_cast<Tick>(std::llround(each.tick));
        const auto next = std::ranges::lower_bound(anchors, each.frame, {}, &Anchor::sample);
        const bool taken =
            tick < 0 || (next != anchors.end() && next->sample - each.frame <= beside)
            || (next != anchors.begin() && each.frame - std::prev(next)->sample <= beside);
        if (!taken) {
            anchors.insert(next, {.sample = each.frame, .tick = tick});
            ++came;
        }
    }
    if (came > 0) {
        const TempoFrom from = clip.tempo_from;
        const bool sure = clip.tempo_sure;
        set_clip_anchors(id, std::move(anchors));
        AudioClip& changed = clip_in(id); // the tempo is what it was
        changed.tempo_from = from;
        changed.tempo_sure = sure;
    }
    return came;
}

std::size_t Project::quantize_transients(ClipId id, Tick step, double strength, Frames part)
{
    if (step <= 0 || !(strength >= 0.0 && strength <= 1.0)) {
        throw std::invalid_argument("Project: Quantize needs a step, and a strength from 0 to 1");
    }
    const AudioClip& clip = clip_in(id);
    const std::vector<TimedTransient> all = timed_transients(clip, part);
    if (strength == 0.0) {
        return 0;
    }
    const auto start = static_cast<double>(clip.start_tick);
    const auto end = static_cast<double>(clip.region_end_tick());
    struct Moved {
        std::size_t frame = 0;
        Tick step = 0;
        double from = 0.0;
    };
    std::vector<Moved> moved;
    for (const TimedTransient& each : all) {
        const Tick to = static_cast<Tick>(std::llround(each.tick / static_cast<double>(step))) * step;
        const double off = std::abs(each.tick - static_cast<double>(to));
        if (each.tick < start - static_cast<double>(step) / 2.0 || to < clip.start_tick
            || static_cast<double>(to) >= end || off * 2.0 >= static_cast<double>(step)) {
            continue;
        }
        if (!moved.empty() && moved.back().step == to) {
            if (off < std::abs(moved.back().from - static_cast<double>(to))) {
                moved.back() = {.frame = each.frame, .step = to, .from = each.tick};
            }
            continue;
        }
        moved.push_back({.frame = each.frame, .step = to, .from = each.tick});
    }
    if (moved.empty()) {
        return 0;
    }
    std::vector<Anchor> anchors;
    for (const Moved& each : moved) {
        const double tick = each.from + strength * (static_cast<double>(each.step) - each.from);
        anchors.push_back({.sample = each.frame, .tick = static_cast<Tick>(std::llround(tick))});
    }
    // Of the Anchors there were, the ends stay where they can, and the others where no hit is
    // near: they hold the tempo of what has none.
    std::vector<Anchor> whole = anchors;
    for (std::size_t n = 0; n < clip.anchors.size(); ++n) {
        const Anchor& before = clip.anchors[n];
        const bool is_end = n == 0 || n + 1 == clip.anchors.size();
        const bool in_the_way = std::ranges::any_of(anchors, [&](const Anchor& hit) {
            return hit.sample == before.sample || hit.tick == before.tick
                   || (hit.sample < before.sample) != (hit.tick < before.tick)
                   || (!is_end && std::abs(hit.tick - before.tick) < step);
        });
        if (!in_the_way) {
            whole.push_back(before);
        }
    }
    std::ranges::sort(whole, {}, &Anchor::sample);
    if (!valid_anchors(whole, clip.audio->frames())) {
        return 0;
    }
    if (whole.size() >= 2) {
        set_clip_anchors(id, std::move(whole));
    }
    return moved.size();
}

namespace {

// Calls `visit` with each track and what its clips have in common: in Slots, on the Timeline and,
// if `takes`, among the takes too, which do not play.
template <typename Tracks, typename Visit>
void for_each_clip_basics(Tracks& tracks, bool takes, Visit&& visit)
{
    const auto look = [&](auto& track, auto& content) {
        if (auto* const clip = content.operator->()) {
            visit(track, *clip);
        }
    };
    for (auto& track : tracks) {
        for (auto& slot : track.slots) {
            look(track, slot.clip);
        }
        for (auto& placed : track.timeline) {
            look(track, placed.clip);
        }
        for (auto& row : track.takes) {
            for (auto& take : row) {
                if (takes) {
                    look(track, take.clip);
                }
            }
        }
    }
}

} // namespace

std::size_t Project::clips_with_groove(GrooveId id) const
{
    std::size_t count = 0;
    for_each_clip_basics(tracks_, true, [&](const Track&, const ClipBasics& clip) {
        if (clip.groove && clip.groove->groove == id) {
            ++count;
        }
    });
    return count;
}

void Project::remove_groove(GrooveId id)
{
    for_each_clip_basics(tracks_, false, [id](const Track& track, const ClipBasics& clip) {
        if (track.frozen && clip.groove && clip.groove->groove == id) {
            throw FrozenTrack("Project: what a clip of a frozen track plays stays as it is");
        }
    });
    std::erase_if(contents_.grooves, [id](const Groove& each) { return each.id == id; });
    for_each_clip_basics(tracks_, true, [id](const Track&, ClipBasics& clip) {
        if (clip.groove && clip.groove->groove == id) {
            clip.groove.reset();
            clip.frozen.reset();
        }
    });
}

void Project::set_clip_groove(ClipId id, const std::optional<GrooveUse>& use)
{
    if (use && (!use->valid() || groove(use->groove) == nullptr)) {
        throw std::invalid_argument("Project: a clip has a groove of the Project, with amounts "
                                    "in their ranges");
    }
    sound_of_clip(id).groove = use;
}

Tick Project::groove_begins(ClipId id) const
{
    const ClipPlace place = where_is(id);
    const Tick start = place.midi != nullptr ? place.midi->start : place.audio->start_tick;
    return place.timeline != nullptr ? start - place.timeline->position : start;
}

Groove Project::groove_from_clip(ClipId id, Tick step, std::string name) const
{
    const ClipPlace place = where_is(id);
    const Tick begins = groove_begins(id);
    const Tick bar = place.basics().time_signature.value_or(time_signature()).ticks_per_bar();
    std::vector<GrooveStart> starts;
    Tick from = 0;
    Tick to = 0;
    if (place.midi != nullptr) {
        from = place.midi->start;
        to = place.midi->region_end();
        for (const MidiNote& note : place.midi->notes) {
            if (!note.off && note.start >= from && note.start < to) {
                starts.push_back({.start = note.start - begins, .velocity = note.velocity});
            }
        }
    } else {
        from = place.audio->start_tick;
        to = place.audio->region_end_tick();
        for (const TimedTransient& each : timed_transients(*place.audio, {})) {
            const Tick tick = std::llround(each.tick);
            if (tick >= from && tick < to) {
                starts.push_back({.start = tick - begins, .velocity = 0});
            }
        }
    }
    if (starts.empty()) {
        throw std::invalid_argument("Project: the clip has nothing that a groove could be of");
    }
    return groove_of(starts, step, bar, to - from, std::move(name));
}

void Project::write_groove(ClipId id, std::optional<double> heard_amount)
{
    const double amount = heard_amount.value_or(contents_.groove_amount);
    const std::optional<GrooveUse> use = where_is(id).basics().groove;
    const Groove* const its = use ? groove(use->groove) : nullptr;
    if (its == nullptr) {
        throw std::invalid_argument("Project: the clip has no groove");
    }
    const Tick begins = groove_begins(id);
    if (where_is(id).midi != nullptr) {
        const MidiClip& clip = midi_clip_in(id);
        const Tick end = clip.loop ? std::max(clip.region_end(), clip.loop_end())
                                   : clip.region_end();
        set_midi_notes(id, groove_notes(clip.notes, *its, *use, begins, clip.start, end,
                                        amount)
                               .notes);
    } else {
        const AudioClip& clip = clip_in(id);
        const std::vector<TimedTransient> all = timed_transients(clip, {});
        const auto start = static_cast<double>(clip.start_tick);
        const auto end = static_cast<double>(clip.region_end_tick());
        // The edges stay, so what is there keeps its length.
        std::vector<Anchor> whole;
        for (const Anchor& each : clip.anchors) {
            if (each.tick <= clip.start_tick || each.tick >= clip.region_end_tick()) {
                whole.push_back(each);
            }
        }
        const AnchorMap map(clip.anchors, 1.0,
                            frames_per_tick(clip.audio->sample_rate(), clip.source_tempo));
        std::size_t hint = 0;
        for (const Tick edge : {clip.start_tick, clip.region_end_tick()}) {
            const double frame = std::round(map.frame_at(static_cast<double>(edge), hint));
            if (frame >= 0.0 && frame <= static_cast<double>(clip.audio->frames())) {
                whole.push_back({.sample = static_cast<std::size_t>(frame), .tick = edge});
            }
        }
        const std::vector<double> moved = grooved_cuts(all, *its, *use, begins);
        for (std::size_t n = 0; n < all.size(); ++n) {
            if (all[n].tick > start && all[n].tick < end) {
                whole.push_back({.sample = all[n].frame,
                                 .tick = std::llround(all[n].tick + amount * moved[n])});
            }
        }
        std::ranges::stable_sort(whole, {}, &Anchor::sample);
        // One that would go past the one before it is left out.
        std::vector<Anchor> anchors;
        for (const Anchor& each : whole) {
            if (anchors.empty()
                || (each.sample > anchors.back().sample && each.tick > anchors.back().tick)) {
                anchors.push_back(each);
            }
        }
        if (all.empty() || anchors.size() < 2 || !valid_anchors(anchors, clip.audio->frames())) {
            throw std::invalid_argument("Project: no transients of the clip are known");
        }
        set_clip_anchors(id, std::move(anchors));
    }
    set_clip_groove(id, std::nullopt);
}

bool Project::follow_beats(ClipId id, Follow follow)
{
    AudioClip& clip = clip_in(id);
    if (!clip.stretch || clip.offline()) {
        throw std::invalid_argument("Project: only a stretched clip with its file has beats");
    }
    const std::uint32_t rate = clip.audio->sample_rate();
    const std::vector<Beat> beats = engine::follow_beats(
        counted_transients(clip), clip.audio->frames(), rate, clip.implied_tempo().bpm());
    if (beats.empty()) {
        return false;
    }
    const AnchorMap map(clip.anchors, 1.0, frames_per_tick(rate, clip.source_tempo));
    const Tick first = static_cast<Tick>(std::llround(
                           map.tick_at(beats.front().frame)
                           / static_cast<double>(ticks_per_quarter_note)))
                       * ticks_per_quarter_note;
    const Tick every =
        follow == Follow::bars
            ? clip.time_signature.value_or(time_signature()).ticks_per_bar()
            : ticks_per_quarter_note;
    std::vector<Anchor> anchors;
    for (std::size_t n = 0; n < beats.size(); ++n) {
        const Tick tick = first + static_cast<Tick>(n) * ticks_per_quarter_note;
        if (beats[n].told && tick >= 0 && tick % every == 0) {
            anchors.push_back(
                {.sample = static_cast<std::size_t>(std::llround(beats[n].frame)), .tick = tick});
        }
    }
    if (anchors.size() < 2 || !valid_anchors(anchors, clip.audio->frames())) {
        return false;
    }
    set_clip_anchors(id, std::move(anchors));
    clip.source_tempo = clip.implied_tempo();
    clip.tempo_from = TempoFrom::transients;
    clip.tempo_sure = true;
    return true;
}

void Project::set_clip_source_tempo(ClipId id, Tempo tempo)
{
    AudioClip& clip = clip_in(id);
    const Tempo before = clip.implied_tempo();
    clip.source_tempo = tempo;
    if (clip.implied_tempo() != before) {
        clip.tempo_from = TempoFrom::user;
        clip.tempo_sure = true;
    }
}

void Project::set_clip_tick_region(ClipId id, Tick start, std::optional<Tick> end)
{
    AudioClip& clip = clip_in(id);
    if (start < 0 || (!end && clip.anchors.empty())) {
        throw std::invalid_argument("Project: a clip's start is a tick from 0, and without an "
                                    "end the clip needs Anchors");
    }
    AudioClip trial = clip;
    trial.end_tick = end;
    if (start >= trial.region_end_tick()) {
        throw std::invalid_argument("Project: a clip's start must be before its end");
    }
    const Tick before = placed_end(id);
    clip.start_tick = start;
    clip.end_tick = end;
    pin_end(id);
    settle(id, before);
}

void Project::set_clip_loop(ClipId id, bool loop,
                            std::optional<Tick> loop_start, std::optional<Tick> loop_length)
{
    AudioClip& clip = clip_in(id);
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
    const Tick before = placed_end(id);
    keep_length(id, loop);
    clip.loop = loop;
    clip.loop_start = loop_start;
    clip.loop_length = loop_length;
    settle(id, before);
}

void Project::set_clip_gain_db(ClipId id, double gain_db)
{
    AudioClip& clip = clip_in(id);
    // NaN fails the first test; -infinity (silence) is allowed.
    if (!(gain_db <= AudioClip::max_gain_db)) {
        throw std::invalid_argument("Project: a clip's gain is at most +24 dB");
    }
    clip.gain_db = gain_db;
}

void Project::set_clip_declick(ClipId id, bool declick)
{
    clip_in(id).declick = declick;
}

void Project::reverse_clip(ClipId id)
{
    AudioClip& clip = clip_in(id);
    const auto start = [&clip] {
        return clip.stretch ? static_cast<double>(clip.start_tick)
                            : static_cast<double>(clip.start) * places_per_frame(clip);
    };
    const double before = start();
    if (TimelineClip* const there = placed(id)) {
        reverse(*there);
    } else {
        reverse(clip);
    }
    // What is heard is turned round, and the automation goes on as it did.
    const Tick by = static_cast<Tick>(std::llround(start() - before));
    move_places(clip, [by](Tick at) { return at + by; });
}

void Project::set_clip_active(ClipId id, bool active)
{
    change_clip(id, [&](auto& clip) { clip.active = active; });
}

void Project::set_clip_name(ClipId id, std::string name)
{
    change_clip(id, [&](auto& clip) { clip.name = std::move(name); });
}

void Project::set_clip_colour(ClipId id, std::optional<Colour> colour)
{
    change_clip(id, [&](auto& clip) { clip.colour = colour; });
}

void Project::set_clip_time_signature(ClipId id, std::optional<TimeSignature> signature)
{
    if (signature && !signature->valid()) {
        throw std::invalid_argument("Project: a time signature is 1 to 99 over 1, 2, 4, 8 or 16");
    }
    change_clip(id, [&](auto& clip) { clip.time_signature = signature; });
}

void Project::remove_clip(TrackId track, std::size_t scene)
{
    Slot& target = slot(track, scene);
    target.clip.reset();
}

// ---- MIDI output and MIDI clips ---------------------------------------------

void Project::set_track_midi_output(TrackId track, std::optional<MidiOutputTarget> output)
{
    Track& target = find_track(tracks_, track);
    if (!accepts_midi_clips(target.kind)) {
        throw IncompatibleSlot("Project: only a MIDI Track has a MIDI output");
    }
    if (output && (output->port.empty() != output->track.has_value()
                   || output->channel < MidiOutputTarget::min_channel
                   || output->channel > MidiOutputTarget::max_channel)) {
        throw std::invalid_argument(
            "Project: a MIDI output is a named port or a track, and a channel from 1 to 16");
    }
    if (output && output->mpe
        && (output->track || output->mpe->channels < 1
            || output->mpe->channels > MpeOutput::most_channels || output->mpe->range < 1
            || output->mpe->range > MpeOutput::most_range)) {
        throw std::invalid_argument(
            "Project: MPE goes to a port, with 1 to 15 channels and 1 to 96 semitones");
    }
    if (output && output->track) {
        require_other_midi_track(tracks_, track, *output->track);
    }
    target.midi_output = std::move(output);
}

void Project::set_track_midi_input(TrackId track, MidiInputSource input)
{
    Track& target = find_track(tracks_, track);
    if (!accepts_midi_clips(target.kind)) {
        throw IncompatibleSlot("Project: only a MIDI Track has a MIDI input");
    }
    if ((input.port && input.port->empty())
        || (input.channel && (*input.channel < MidiInputSource::min_channel
                              || *input.channel > MidiInputSource::max_channel))) {
        throw std::invalid_argument(
            "Project: a MIDI input is all ports or a named one, and all channels or one from 1 "
            "to 16");
    }
    if (input.track) {
        if (input.port || input.channel) {
            throw std::invalid_argument(
                "Project: a MIDI input is a port and a channel, or a track");
        }
        require_other_midi_track(tracks_, track, *input.track);
        if (!loop_of_midi_input(track, *input.track).empty()) {
            throw std::invalid_argument("Project: the track's notes would come back to it");
        }
    }
    target.midi_input = std::move(input);
}

std::vector<TrackId> Project::loop_of_midi_input(TrackId track, TrackId from) const
{
    (void)find_track(tracks_, track);
    // Against the way of the notes: each track takes those of one other at most.
    std::vector<TrackId> loop{from};
    while (loop.back() != track) {
        const std::optional<TrackId> before = find_track(tracks_, loop.back()).midi_input.track;
        if (!before || loop.size() > tracks_.size()) {
            return {};
        }
        loop.push_back(*before);
    }
    std::reverse(loop.begin() + 1, loop.end());
    return loop;
}

MidiClip& Project::notes_clip_in(ClipId id)
{
    const ClipPlace place = where_is(id);
    if (place.midi == nullptr) {
        throw IncompatibleSlot("Project: this is no MIDI clip");
    }
    TimelineClip* const there = placed(id);
    return there != nullptr ? *there->clip.midi() : *slot(place.track, place.scene).clip.midi();
}

const MidiClip& Project::create_midi_clip(TrackId track, std::size_t scene)
{
    Slot& target = slot(track, scene);
    require_midi_track(find_track(tracks_, track));
    MidiClip clip;
    clip.id = ClipId{new_id()};
    clip.name = "MIDI clip";
    clip.length = time_signature().ticks_per_bar();
    clip.scale = contents_.scale;
    target.clip = std::move(clip);
    return *target.clip.midi();
}

std::vector<ClipId> Project::import_midi_file(TrackId track, std::size_t scene,
                                              const std::filesystem::path& file,
                                              MidiFileNotes notes)
{
    (void)slot(track, scene);
    require_midi_track(find_track(tracks_, track));
    // Read first, so a file that is not a MIDI file changes nothing.
    std::vector<MidiClip> clips = read_notes(file, notes);
    // A track of the file for each Slot, so Scenes are added to fit them.
    while (find_track(tracks_, track).slots.size() < scene + clips.size()) {
        (void)add_scene();
    }
    std::vector<ClipId> ids;
    for (std::size_t n = 0; n < clips.size(); ++n) {
        ids.push_back(clips[n].id);
        Slot& target = slot(track, scene + n);
        target.clip = std::move(clips[n]);
    }
    return ids;
}

std::vector<MidiClip> Project::read_notes(const std::filesystem::path& file, MidiFileNotes notes)
{
    // The notes are copied out of it; nothing of the file is kept (MID-2).
    std::vector<MidiFileTrack> parts = read_midi_file(file, notes);
    if (parts.empty()) {
        throw MidiFileError("the file \"" + utf8(file) + "\" holds no notes");
    }
    const Tick bar = time_signature().ticks_per_bar();
    std::vector<MidiClip> clips;
    for (std::size_t n = 0; n < parts.size(); ++n) {
        MidiClip& clip = clips.emplace_back();
        clip.id = ClipId{new_id()};
        clip.scale = contents_.scale;
        clip.name = !parts[n].name.empty() ? std::move(parts[n].name)
                    : parts.size() > 1     ? utf8(file.stem()) + " " + std::to_string(n + 1)
                                           : utf8(file.stem());
        Tick last = 0;
        for (const MidiNote& note : parts[n].notes) {
            last = std::max(last, note.end());
        }
        clip.length = std::max<Tick>(1, (last + bar - 1) / bar) * bar;
        clip.notes = std::move(parts[n].notes);
        clip.controllers = std::move(parts[n].controllers);
    }
    return clips;
}

void Project::add_midi_note(ClipId id, const MidiNote& note)
{
    add_note(midi_clip_in(id).notes, note);
}

void Project::dismiss_gaps(ClipId id)
{
    audio_clip_in(id).gaps.clear();
}

namespace {

// Those of the file, for a clip that has its audio.
std::size_t turned(const AudioClip& clip, std::size_t frame)
{
    return clip.reversed ? clip.audio->frames() - std::min(frame, clip.audio->frames()) : frame;
}

// Two this near to each other are the same one: found ones never are. So what the user removed
// stays away if a newer Evenflow finds it a little beside.
bool same_transient(const AudioClip& clip, std::size_t a, std::size_t b)
{
    return (a > b ? a - b : b - a) <= clip.audio->sample_rate() / 500;
}

auto same_as(const AudioClip& clip, std::size_t frame)
{
    return [&clip, frame](std::size_t other) { return same_transient(clip, frame, other); };
}

// `frame` as the clip counts, as one of the file.
std::size_t transient_in_file(const AudioClip& clip, std::size_t frame)
{
    if (!clip.audio || frame >= clip.audio->frames()) {
        throw std::invalid_argument("There is no audio there");
    }
    return std::min(turned(clip, frame), clip.audio->frames() - 1);
}

} // namespace

std::vector<Transient> counted_transients(const AudioClip& clip)
{
    if (!clip.audio) {
        return {};
    }
    std::vector<Transient> all;
    if (clip.found_transients) {
        for (const Transient& each : clip.found_transients->all()) {
            if (each.strength_db >= weakest_transient_db(clip.transient_sensitivity)
                && std::ranges::none_of(clip.removed_transients, same_as(clip, each.frame))
                && std::ranges::none_of(clip.added_transients, same_as(clip, each.frame))) {
                all.push_back(each);
            }
        }
    }
    for (const std::size_t frame : clip.added_transients) {
        if (frame < clip.audio->frames()) {
            all.push_back({.frame = frame, .strength_db = 0.0F});
        }
    }
    for (Transient& each : all) {
        each.frame = std::min(turned(clip, each.frame), clip.audio->frames() - 1);
    }
    std::ranges::sort(all, {}, &Transient::frame);
    return all;
}

std::vector<std::size_t> transients_of(const AudioClip& clip)
{
    std::vector<std::size_t> frames;
    for (const Transient& each : counted_transients(clip)) {
        frames.push_back(each.frame);
    }
    return frames;
}

void Project::set_transient_sensitivity(ClipId id, double sensitivity)
{
    if (!(sensitivity >= 0.0 && sensitivity <= 1.0)) {
        throw std::invalid_argument("The Sensitivity is from 0 to 100 %");
    }
    clip_in(id).transient_sensitivity = sensitivity;
}

void Project::add_transient(ClipId id, std::size_t frame)
{
    AudioClip& clip = clip_in(id);
    const std::size_t in_file = transient_in_file(clip, frame);
    std::erase_if(clip.removed_transients, same_as(clip, in_file));
    if (std::ranges::none_of(transients_of(clip), same_as(clip, frame))) {
        clip.added_transients.push_back(in_file);
        std::ranges::sort(clip.added_transients);
    }
}

void Project::remove_transient(ClipId id, std::size_t frame)
{
    AudioClip& clip = clip_in(id);
    const std::size_t in_file = transient_in_file(clip, frame);
    if (std::ranges::none_of(transients_of(clip), same_as(clip, frame))) {
        throw std::invalid_argument("There is no transient there");
    }
    std::erase_if(clip.added_transients, same_as(clip, in_file));
    // One of those found may be there too, also one that counts at another Sensitivity.
    if (clip.found_transients) {
        for (const Transient& found : clip.found_transients->all()) {
            if (same_transient(clip, found.frame, in_file)
                && std::ranges::none_of(clip.removed_transients, same_as(clip, found.frame))) {
                clip.removed_transients.push_back(found.frame);
            }
        }
    }
    std::ranges::sort(clip.removed_transients);
}

void Project::move_transient(ClipId id, std::size_t from, std::size_t to)
{
    (void)transient_in_file(clip_in(id), to); // before anything changes
    remove_transient(id, from);
    AudioClip& clip = clip_in(id);
    const std::size_t in_file = transient_in_file(clip, to);
    // Exactly there, also right beside where one was found.
    if (std::ranges::none_of(transients_of(clip), same_as(clip, to))) {
        clip.added_transients.push_back(in_file);
        std::ranges::sort(clip.added_transients);
    }
}

void Project::place_midi_notes(ClipId id, std::span<const NotePlacement> placements, bool copy)
{
    place_notes(midi_clip_in(id).notes, placements, copy);
}

void Project::set_midi_notes(ClipId id, std::vector<MidiNote> notes)
{
    MidiClip& clip = midi_clip_in(id);
    if (!valid_notes(notes)) {
        throw std::invalid_argument("Project: a clip's notes are in order, and those of one "
                                    "pitch do not overlap");
    }
    clip.notes = std::move(notes);
}

void Project::set_midi_clip_scale(ClipId id, const std::optional<Scale>& scale)
{
    require_scale(scale);
    midi_clip_in(id).scale = scale;
}

void Project::reverse_midi_clip(ClipId id)
{
    MidiClip& clip = midi_clip_in(id);
    const Tick before = placed_end(id);
    clip = reversed_clip(clip);
    settle(id, before);
}

void Project::stretch_midi_clip(ClipId id, Tick times, Tick parts)
{
    MidiClip& clip = midi_clip_in(id);
    const Tick before = placed_end(id);
    clip = stretched_clip(clip, times, parts);
    settle(id, before);
}

void Project::remove_midi_notes(ClipId id, std::span<const std::size_t> indices)
{
    MidiClip& clip = midi_clip_in(id);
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

void Project::remove_midi_note(ClipId id, std::size_t index)
{
    MidiClip& clip = midi_clip_in(id);
    if (index >= clip.notes.size()) {
        throw std::out_of_range("Project: no such note");
    }
    clip.notes.erase(clip.notes.begin() + static_cast<std::ptrdiff_t>(index));
}

void Project::set_midi_clip_length(ClipId id, Tick length)
{
    MidiClip& clip = midi_clip_in(id);
    if (length <= 0 || length < clip.end.value_or(0) || clip.start >= length) {
        throw std::invalid_argument(
            "Project: a clip's length is above 0 and reaches past its region's start and end");
    }
    clip.length = length;
}

void Project::set_midi_clip_region(ClipId id, Tick start, std::optional<Tick> end)
{
    MidiClip& clip = midi_clip_in(id);
    if (start < 0 || end.value_or(clip.length) > clip.length || start >= end.value_or(clip.length)) {
        throw std::invalid_argument(
            "Project: a clip's start must be before its end, and its end within the clip");
    }
    const Tick before = placed_end(id);
    clip.start = start;
    clip.end = end;
    settle(id, before);
}

void Project::set_midi_clip_loop(ClipId id, bool loop,
                                 std::optional<Tick> loop_start, std::optional<Tick> loop_length)
{
    MidiClip& clip = midi_clip_in(id);
    const Tick begin = loop_start.value_or(clip.start);
    if (begin < 0 || loop_length.value_or(clip.region_end() - begin) <= 0) {
        throw std::invalid_argument(
            "Project: a loop starts at tick 0 or later and lasts longer than nothing");
    }
    const Tick before = placed_end(id);
    keep_length(id, loop);
    clip.loop = loop;
    clip.loop_start = loop_start;
    clip.loop_length = loop_length;
    settle(id, before);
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
    const AudioClip* found = nullptr;
    for_each_audio_clip(tracks_, [&](const AudioClip& clip) {
        if (found == nullptr && clip.audio && clip.file == file) {
            found = &clip;
        }
    });
    return found;
}

DecodeCache& Project::cache()
{
    if (!services_.cache) {
        services_.cache = std::make_shared<DecodeCache>(DecodeCache::default_folder());
    }
    return *services_.cache;
}

SoundOpener Project::sound_opener()
{
    (void)cache();
    return [cache = services_.cache, from_disk = services_.from_disk](
               const std::filesystem::path& file) { return cache->open(file, from_disk); };
}

bool Project::let_go_of_unreadable()
{
    bool any = false;
    for_each_audio_clip(tracks_, [&any](AudioClip& clip) {
        const DiskSound* const sound = clip.audio ? clip.audio->disk() : nullptr;
        if (sound == nullptr || !sound->source()->given_up()) {
            return;
        }
        clip.fault = MediaFault{.kind = MediaFault::Kind::unreadable,
                                .message = "\"" + utf8(clip.file) + "\" cannot be read any more: "
                                           + sound->source()->why()};
        clip.audio.reset();
        clip.overview.reset();
        clip.found_transients.reset();
        any = true;
    });
    // What was rendered of a frozen track is made again (FRZ-9).
    for_each_media_file(tracks_, [&any](const std::filesystem::path&, auto& sound, MediaUse use) {
        if (use == MediaUse::rendered && sound && sound->disk() != nullptr
            && sound->disk()->source()->given_up()) {
            sound.reset();
            any = true;
        }
    });
    return any;
}

void Project::load_media(AudioClip& clip)
{
    if (const AudioClip* shared = loaded(clip.file)) {
        clip.audio = shared->audio;
        clip.overview = shared->overview;
        clip.found_transients = shared->found_transients;
        return;
    }
    // An absolute path (a file referenced in place, PRJ-4) replaces the
    // folder.
    const std::filesystem::path file = folder_ / clip.file;
    auto audio = sound_opener()(file);
    Analysis analysis = start_analysis(file, audio);
    clip.overview = std::move(analysis.overview);
    clip.found_transients = std::move(analysis.transients);
    clip.audio = std::move(audio);
}

Project::Analysis Project::start_analysis(const std::filesystem::path& stored,
                                          const std::shared_ptr<const AudioData>& audio,
                                          std::optional<std::vector<Transient>> transients)
{
    (void)cache();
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
            const std::string hash = cache->known_hash(stored);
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
    // After it, as it takes longer and is wanted later.
    auto found = std::make_shared<FoundTransients>();
    if (transients) {
        found->set(std::move(*transients));
    }
    services_.worker->post([cache = services_.cache, found,
                            weak = std::weak_ptr<const AudioData>(audio), stored] {
        std::string hash;
        try {
            hash = cache->known_hash(stored);
            if (found->complete()) {
                cache->store_transients(hash, *found);
                return;
            }
            if (cache->load_transients(hash, *found)) {
                return;
            }
        } catch (const std::exception&) {
            hash.clear(); // look for them without the cache
        }
        try {
            if (const auto strong = weak.lock(); strong && !found->complete()) {
                found->set(find_transients(*strong));
                if (!hash.empty()) {
                    cache->store_transients(hash, *found);
                }
            }
        } catch (const std::exception&) {
            // The file cannot be read: its clips say so where it matters.
        }
        if (!found->complete()) {
            found->set({}); // nobody waits for them in vain
        }
    });
    return {.overview = std::move(overview), .transients = std::move(found)};
}

// ---- Undo (PRJ-30) ----------------------------------------------------------

namespace {

// A copy of the track without its Slots, its Timeline and its takes. The binding names every member of a
// Track, so it stops compiling when Track gains one: none can be left out of a
// snapshot by mistake.
Track head_of(const Track& track)
{
    const auto& [id, kind, group, name, colour, slots, timeline, takes, mixer, devices, midi_output,
                 midi_input, modulators, sends, audio_output, audio_input, delay,
                 placed_as_heard, frozen, perform_controls, tuning, bend_range] = track;
    (void)slots;
    (void)timeline;
    (void)takes;
    return Track{.id = id,
                 .kind = kind,
                 .group = group,
                 .name = name,
                 .colour = colour,
                 .slots = {},
                 .timeline = {},
                 .takes = {},
                 .mixer = mixer,
                 .devices = devices,
                 .midi_output = midi_output,
                 .midi_input = midi_input,
                 .modulators = modulators,
                 .sends = sends,
                 .audio_output = audio_output,
                 .audio_input = audio_input,
                 .delay = delay,
                 .placed_as_heard = placed_as_heard,
                 .frozen = frozen,
                 .perform_controls = perform_controls,
                 .tuning = tuning,
                 .bend_range = bend_range};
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
    const std::uint64_t id = std::max(contents_.next_id, unmade_id_);
    contents_.next_id = id + 1;
    unmade_id_ = id + 1;
    return id;
}

ProjectSnapshot Project::snapshot(const ProjectSnapshot* previous) const
{
    using Part = ProjectSnapshot::TrackPart;
    using SharedSlot = std::shared_ptr<const Slot>;
    using SharedClips = std::vector<std::shared_ptr<const TimelineClip>>;

    ProjectSnapshot shot;
    shot.contents_ = contents_;

    // Every empty Slot with its stop mark is the same one, the previous snapshot's if it has one.
    SharedSlot empty;
    if (previous != nullptr) {
        for (const auto& part : previous->tracks_) {
            const auto* found = find_from(part->slots, 0,
                                          [](const SharedSlot& slot) {
                                              return slot->empty() && slot->stop_mark;
                                          });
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
        Part part{.head = head_of(track), .slots = {}, .timeline = {}, .takes = {}, .take_rows = {}};
        part.slots.reserve(track.slots.size());
        bool same = before != nullptr && (*before)->head == part.head
                    && (*before)->slots.size() == track.slots.size()
                    && (*before)->timeline.size() == track.timeline.size();
        for (std::size_t s = 0; s < track.slots.size(); ++s) {
            const Slot& slot = track.slots[s];
            SharedSlot kept;
            if (slot.empty() && slot.stop_mark) {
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
        const auto share = [&same](const std::vector<TimelineClip>& clips, SharedClips& to,
                                   const SharedClips* from) {
            for (const TimelineClip& clip : clips) {
                const std::size_t n = to.size();
                std::shared_ptr<const TimelineClip> kept;
                if (from != nullptr) {
                    const auto* found = find_from(
                        *from, n, [&clip](const auto& old) { return old->id() == clip.id(); });
                    if (found != nullptr && **found == clip) {
                        kept = *found;
                    }
                }
                if (!kept) {
                    kept = std::make_shared<const TimelineClip>(clip);
                }
                same = same && n < from->size() && kept == (*from)[n];
                to.push_back(std::move(kept));
            }
        };
        const Part* const old = before != nullptr ? before->get() : nullptr;
        part.timeline.reserve(track.timeline.size());
        share(track.timeline, part.timeline, old != nullptr ? &old->timeline : nullptr);
        for (const std::vector<TimelineClip>& row : track.takes) {
            part.take_rows.push_back(row.size());
            share(row, part.takes, old != nullptr ? &old->takes : nullptr);
        }
        same = same && old->take_rows == part.take_rows;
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
        track.timeline.reserve(part->timeline.size());
        for (const auto& clip : part->timeline) {
            track.timeline.push_back(*clip);
        }
        std::size_t take = 0;
        for (const std::size_t many : part->take_rows) {
            std::vector<TimelineClip>& row = track.takes.emplace_back();
            row.reserve(many);
            for (const std::size_t end = take + many; take < end; ++take) {
                row.push_back(*part->takes[take]);
            }
        }
        tracks.push_back(std::move(track));
    }
    tracks_ = std::move(tracks);
    unmade_id_ = std::max(unmade_id_, contents_.next_id);
    contents_ = snapshot.contents_;
}

bool operator==(const ProjectSnapshot& a, const ProjectSnapshot& b)
{
    if (!(a.contents_ == b.contents_) || a.tracks_.size() != b.tracks_.size()) {
        return false;
    }
    for (std::size_t t = 0; t < a.tracks_.size(); ++t) {
        const auto& x = a.tracks_[t];
        const auto& y = b.tracks_[t];
        if (x == y) {
            continue;
        }
        const auto same = [](const auto& a_clip, const auto& b_clip) {
            return a_clip == b_clip || *a_clip == *b_clip;
        };
        if (!(x->head == y->head) || x->slots.size() != y->slots.size()
            || !std::ranges::equal(x->timeline, y->timeline, same)
            || x->take_rows != y->take_rows || !std::ranges::equal(x->takes, y->takes, same)) {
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

bool ProjectSnapshot::same_but_for_mixer(const ProjectSnapshot& now) const
{
    if (tracks_.size() != now.tracks_.size()) {
        return false;
    }
    const auto shared = [](const auto& a, const auto& b) {
        return std::ranges::equal(a, b, [](const auto& x, const auto& y) {
            return x == y || (x != nullptr && y != nullptr && *x == *y);
        });
    };
    for (std::size_t t = 0; t < tracks_.size(); ++t) {
        const TrackPart& before = *tracks_[t];
        const TrackPart& after = *now.tracks_[t];
        if (&before == &after) {
            continue;
        }
        if (before.head.id != after.head.id || before.take_rows != after.take_rows
            || !shared(before.slots, after.slots) || !shared(before.timeline, after.timeline)
            || !shared(before.takes, after.takes)) {
            return false;
        }
        if (!(before.head == after.head)) {
            Track head = before.head;
            take_mixer(head, after.head);
            if (!(head == after.head)) {
                return false;
            }
        }
    }
    if (contents_ == now.contents_) {
        return true;
    }
    ProjectContents contents = contents_;
    take_mixer(contents, now.contents_);
    // Of a song that changes neither, the first is the Transport's alone.
    if (!contents.tempo_map.changes_tempo() && !now.contents_.tempo_map.changes_tempo()) {
        contents.tempo_map =
            TempoMap(now.contents_.tempo_map.tempos(), contents.tempo_map.signatures());
    }
    return contents == now.contents_;
}

namespace {

std::size_t bytes_of(const std::string& text) noexcept
{
    return text.capacity() + 1;
}

std::size_t bytes_of(const Track& head) noexcept
{
    std::size_t bytes = sizeof(Track) + bytes_of(head.name);
    bytes += head.devices.capacity() * sizeof(Device);
    for (const Device& device : head.devices) {
        bytes += extra_bytes_of(device);
    }
    bytes += head.modulators.capacity() * sizeof(Modulator);
    bytes += head.sends.capacity() * sizeof(Send);
    return bytes;
}

std::size_t bytes_of(const std::vector<ClipAutomation>& all) noexcept
{
    std::size_t bytes = all.capacity() * sizeof(ClipAutomation);
    for (const ClipAutomation& automation : all) {
        bytes += sizeof(AutomationPoints)
                 + automation.curve.points().capacity() * sizeof(AutomationPoint);
    }
    return bytes;
}

std::size_t bytes_of(const std::vector<ClipCurve>& all) noexcept
{
    std::size_t bytes = all.capacity() * sizeof(ClipCurve);
    for (const ClipCurve& curve : all) {
        bytes += sizeof(AutomationPoints) + curve.points->capacity() * sizeof(AutomationPoint);
    }
    return bytes;
}

// Of a Slot or a clip on the Timeline.
template <typename Holder>
std::size_t bytes_of_clip(const Holder& slot) noexcept
{
    std::size_t bytes = sizeof(Holder);
    if (slot.clip.audio()) {
        bytes += bytes_of(slot.clip->name) + slot.clip.audio()->file.native().capacity()
                 + slot.clip.audio()->anchors.capacity() * sizeof(Anchor)
                 + bytes_of(slot.clip->automation) + bytes_of(slot.clip->curves);
    }
    if (slot.clip.midi()) {
        bytes += bytes_of(slot.clip.midi()->name)
                 + slot.clip.midi()->notes.capacity() * sizeof(MidiNote)
                 + bytes_of(slot.clip.midi()->automation)
                 + bytes_of(slot.clip.midi()->curves)
                 + slot.clip.midi()->controllers.capacity() * sizeof(ControllerCurve);
        for (const MidiNote& note : slot.clip.midi()->notes) {
            bytes += note.curves.bytes();
        }
        for (const ControllerCurve& curve : slot.clip.midi()->controllers) {
            bytes += curve.points().capacity() * sizeof(AutomationPoint)
                     + curve.steps().capacity() * sizeof(ControllerCurve::Step);
        }
    }
    return bytes;
}

// What they hold beside themselves, without the curves that `other` has too. The binding names every
// field, so that it stops compiling when there is a new one: what it holds has to be counted.
std::size_t bytes_of(const ProjectContents& contents, const ProjectContents& other) noexcept
{
    const auto& [scenes, main, modulators, amounts, controller_mappings, pad_mappings,
                 switch_mappings, notes_cables, lanes, tempo_map, loop_range, crossfader, grooves, groove_amount, tuning, places,
                 launch_quantization, cv_limit, scale, next_actions, next_id] = contents;
    const auto of_all = [](const auto&... all) {
        return ((all.capacity() * sizeof(all.front())) + ...);
    };
    std::size_t bytes = of_all(scenes, modulators, amounts, controller_mappings, pad_mappings,
                               switch_mappings, notes_cables, lanes, grooves, places)
                        + tempo_map.tempos().size() * sizeof(TempoChange)
                        + tempo_map.signatures().size() * sizeof(SignatureChange)
                        + bytes_of(main) - sizeof(Track); // in the contents themselves
    for (const Scene& scene : scenes) {
        bytes += bytes_of(scene.name);
    }
    for (const Groove& groove : grooves) {
        bytes += bytes_of(groove.name) + groove.steps.capacity() * sizeof(Groove::Step);
    }
    for (const Place& place : places) {
        bytes += bytes_of(place.name);
    }
    for (const AutomationLane& lane : lanes) {
        if (std::ranges::find(other.lanes, lane.shared_points(), &AutomationLane::shared_points)
            == other.lanes.end()) {
            bytes += sizeof(AutomationPoints) + lane.points().capacity() * sizeof(AutomationPoint);
        }
    }
    // Nothing beside themselves, but for a tuning, which is shared:
    (void)loop_range;
    (void)crossfader;
    (void)groove_amount;
    (void)tuning;
    (void)launch_quantization;
    (void)cv_limit;
    (void)scale;
    (void)next_actions;
    (void)next_id;
    return bytes;
}

} // namespace

ProjectSnapshot ProjectSnapshot::with_tempo(Tempo tempo) const
{
    ProjectSnapshot other = *this;
    std::vector<TempoChange> changes = contents_.tempo_map.tempos();
    changes.front().tempo = tempo;
    other.contents_.tempo_map = TempoMap(std::move(changes), contents_.tempo_map.signatures());
    return other;
}

ProjectSnapshot ProjectSnapshot::with_time_signature(TimeSignature signature) const
{
    ProjectSnapshot other = *this;
    std::vector<SignatureChange> changes = contents_.tempo_map.signatures();
    changes.front().signature = signature;
    other.contents_.tempo_map = TempoMap(contents_.tempo_map.tempos(), std::move(changes));
    return other;
}

std::size_t ProjectSnapshot::bytes_beyond(const ProjectSnapshot& other) const
{
    std::size_t bytes = sizeof(ProjectSnapshot) + bytes_of(contents_, other.contents_)
                        + tracks_.capacity() * sizeof(tracks_.front());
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
            bytes += bytes_of_clip(*slot);
        }
        // Only the same track has the same clip.
        const auto old = std::ranges::find_if(other.tracks_, [&part](const auto& one) {
            return one->head.id == part->head.id;
        });
        const auto add = [&](const auto& clips, const auto& before) {
            bytes += clips.capacity() * sizeof(clips.front());
            for (std::size_t n = 0; n < clips.size(); ++n) {
                if (old == other.tracks_.end()
                    || find_from(before(**old), n, [&](const auto& one) { return one == clips[n]; })
                           == nullptr) {
                    bytes += bytes_of_clip(*clips[n]);
                }
            }
        };
        add(part->timeline, [](const TrackPart& one) -> const auto& { return one.timeline; });
        add(part->takes, [](const TrackPart& one) -> const auto& { return one.takes; });
        bytes += part->take_rows.capacity() * sizeof(std::size_t);
    }
    return bytes;
}

} // namespace evenflow::engine
