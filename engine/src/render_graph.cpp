// SPDX-License-Identifier: AGPL-3.0-or-later

#include "render_graph.hpp"

#include "slice_voice.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <string>
#include <utility>
#include <variant>

namespace evenflow::engine {
namespace {

// How long a CV output that a pitch and gate device sends to goes on showing
// that it clipped, after the last sample that did, in seconds.
constexpr double clip_seconds = 0.25;

// `frames` of a file at rate `from`, as frames at rate `to`, no more than
// `limit`.
std::size_t frames_at_rate(std::size_t frames, std::uint32_t from, std::uint32_t to,
                           std::size_t limit) noexcept
{
    if (from == to) {
        return std::min(frames, limit);
    }
    const auto scaled = std::llround(static_cast<double>(frames) * static_cast<double>(to)
                                     / static_cast<double>(from));
    return std::min(static_cast<std::size_t>(scaled), limit);
}

} // namespace

EffectNode* RenderGraph::effect_node(DeviceId device) noexcept
{
    if (EffectNode* const node = main_.chain.effect_node(device)) {
        return node;
    }
    for (TrackNode& track : tracks_) {
        if (EffectNode* const node = track.chain.effect_node(device)) {
            return node;
        }
    }
    return nullptr;
}

std::optional<EffectReading> RenderGraph::effect_readings(DeviceId device) noexcept
{
    EffectNode* const node = effect_node(device);
    return node != nullptr ? node->take_reading() : std::nullopt;
}

GearLevels RenderGraph::gear_levels(DeviceId device) noexcept
{
    EffectNode* const node = effect_node(device);
    return node != nullptr ? node->take_gear_levels() : GearLevels{};
}

std::optional<EffectSound> RenderGraph::effect_sound(DeviceId device, EffectSignal where,
                                                     std::span<float> into) noexcept
{
    EffectNode* const node = effect_node(device);
    return node != nullptr ? node->sound(where, into) : std::nullopt;
}

void RenderGraph::follow_modular(const CvClockInputs& inputs, std::uint64_t number)
{
    cv_clock_ = inputs;
    clock_source_ = {.modular = number};
    clock_offset_ = std::llround(inputs.source.offset_ms * sample_rate_ / 1000.0);
}

void RenderGraph::listen_to_band(DeviceId device, std::optional<std::size_t> band) noexcept
    EVENFLOW_REALTIME
{
    main_.chain.listen_to_band(device, band);
    for (TrackNode& track : tracks_) {
        track.chain.listen_to_band(device, band);
    }
}

namespace {

// The sidechain of a device of `track`; null if it has no such device, or that has none.
const Sidechain* sidechain_of(const Track& track, DeviceId listener) noexcept
{
    const Device* const device = find_device(track.devices, listener);
    return device != nullptr ? engine::sidechain_of(*device) : nullptr;
}

const Sidechain* sidechain_of(const Project& project, const SendNode& send) noexcept
{
    if (send.to == main_track) {
        return sidechain_of(project.main(), send.listener);
    }
    const auto track = std::ranges::find(project.tracks(), send.to, &Track::id);
    return track != project.tracks().end() ? sidechain_of(*track, send.listener) : nullptr;
}

} // namespace

void RenderGraph::set_mixer(const Project& project) noexcept
{
    main_.chain.set(project.main());
    for (TrackNode& node : tracks_) {
        for (const Track& track : project.tracks()) {
            if (track.id == node.id) {
                node.chain.set(track);
                node.mixer.gain.store(db_to_gain(track.mixer.volume_db),
                                      std::memory_order_relaxed);
                node.mixer.pan.store(track.mixer.pan, std::memory_order_relaxed);
                node.mixer.mute.store(track.mixer.mute, std::memory_order_relaxed);
                node.mixer.solo.store(track.mixer.solo, std::memory_order_relaxed);
                node.mixer.solo_safe.store(track.mixer.solo_safe, std::memory_order_relaxed);
                for (SendNode& send : node.sends) {
                    if (send.kind == SendNode::Kind::sidechain) {
                        if (const Sidechain* const side = sidechain_of(project, send)) {
                            send.gain.store(db_to_gain(side->gain_db), std::memory_order_relaxed);
                        }
                    }
                    if (send.kind != SendNode::Kind::send) {
                        continue;
                    }
                    const auto set = std::ranges::find(track.sends, send.to, &Send::to);
                    if (set != track.sends.end()) {
                        send.gain.store(db_to_gain(set->level_db), std::memory_order_relaxed);
                        send.pre_fader.store(set->pre_fader, std::memory_order_relaxed);
                    }
                }
                break;
            }
        }
    }
    main_.gain.store(db_to_gain(project.main_volume_db()), std::memory_order_relaxed);
    for (const MacroNode& node : macros_) {
        if (const Macro* const macro = project.macro(node.id)) {
            node.value->store(macro->value, std::memory_order_relaxed);
        }
    }
}

void RenderGraph::set_armed(std::span<const TrackId> armed) noexcept
{
    for (TrackNode& node : tracks_) {
        node.armed.store(std::ranges::find(armed, node.id) != armed.end(),
                         std::memory_order_relaxed);
    }
}

TakenIn RenderGraph::taken_in(TrackId track) const noexcept
{
    const TrackNode* const node = find(track);
    if (node == nullptr || node->kind != TrackKind::audio) {
        return {};
    }
    return {.hardware = node->hardware_input,
            .tracks = node->takes_tracks,
            .tracks_late = node->input_latency,
            .main = node->takes_main};
}

bool RenderGraph::has_sends_of(const Project& project) const noexcept
{
    return std::ranges::all_of(project.tracks(), [this](const Track& track) {
        const TrackNode* const node = find(track.id);
        return node == nullptr || std::ranges::all_of(track.sends, [&](const Send& send) {
            return send.level_db == MixerStrip::min_volume_db
                   || std::ranges::any_of(node->sends, [&send](const SendNode& each) {
                          return each.kind == SendNode::Kind::send && each.to == send.to;
                      });
        });
    });
}

bool RenderGraph::sidechain_is_late(DeviceId device) const noexcept
{
    return std::ranges::any_of(tracks_, [device](const TrackNode& track) {
        return std::ranges::any_of(track.sends, [device](const SendNode& send) {
            return send.kind == SendNode::Kind::sidechain && send.listener == device
                   && send.closes_loop;
        });
    });
}

void RenderGraph::follow_monitors() noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        track.block.input_heard = track.input_monitor == InputMonitor::on
                                  || (track.input_monitor == InputMonitor::automatic
                                      && track.armed.load(std::memory_order_relaxed)
                                      && (track.playing.player.idle() || track.block.clips_rest));
    }
}

bool RenderGraph::read_solo() noexcept EVENFLOW_REALTIME
{
    bool any = false;
    for (TrackNode& track : tracks_) {
        // A Group comes before what it holds.
        track.block.soloed = track.mixer.solo.load(std::memory_order_relaxed)
                             || (track.group != nullptr && track.group->block.soloed);
        any = any || track.block.soloed;
    }
    return any;
}

void RenderGraph::follow_solo(bool any_solo, std::size_t fade_frames,
                              std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        track.block.from_solo = track.block.soloed;
        track.block.to_solo = track.block.soloed;
    }
    // A way can lead through several tracks, so each is looked for until nothing
    // more is found on it.
    const auto mark = [](bool& found) noexcept EVENFLOW_REALTIME {
        return !std::exchange(found, true);
    };
    for (bool more = any_solo; more;) {
        more = false;
        for (TrackNode& track : tracks_) {
            if (!track.block.from_solo) {
                continue;
            }
            // An input that is not heard is no way (TRK-34).
            if (track.output_track != nullptr && track.output_track->block.input_heard) {
                more = mark(track.output_track->block.from_solo) || more;
            }
            // Its notes sound in another track's Instrument (TRK-26).
            if (track.notes_to != nullptr) {
                more = mark(track.notes_to->block.from_solo) || more;
            }
            for (const SendNode& send : track.sends) {
                // What is soloed is not heard through what listens to it.
                if (send.kind != SendNode::Kind::sidechain && send.target->block.input_heard) {
                    more = mark(send.target->block.from_solo) || more;
                }
            }
        }
    }
    // What is on the way from a soloed track is not also on the way to one: it would
    // bring there what is to be heard nowhere else.
    for (bool more = any_solo; more;) {
        more = false;
        for (TrackNode& track : tracks_) {
            if (track.block.from_solo || track.block.to_solo) {
                continue;
            }
            const auto is_way = [](const TrackNode& to) noexcept EVENFLOW_REALTIME {
                return to.block.to_solo && to.block.input_heard;
            };
            bool leads = track.output_track != nullptr && is_way(*track.output_track);
            for (const SendNode& send : track.sends) {
                leads = leads
                        || (send.kind != SendNode::Kind::sidechain && is_way(*send.target));
            }
            track.block.to_solo = leads;
            more = more || leads;
        }
    }
    // What is listened to sounds as ever there, if nothing else lets it be heard: all that
    // goes into it goes on doing so (MIX-12).
    for (TrackNode& track : tracks_) {
        track.block.feeds_sidechain = false;
    }
    for (bool more = any_solo; more;) {
        more = false;
        for (TrackNode& track : tracks_) {
            if (track.block.feeds_sidechain || track.block.from_solo
                || track.mixer.solo_safe.load(std::memory_order_relaxed)) {
                continue;
            }
            bool feeds =
                track.output_track != nullptr && track.output_track->block.feeds_sidechain;
            for (const SendNode& send : track.sends) {
                feeds = feeds || send.kind == SendNode::Kind::sidechain
                        || send.target->block.feeds_sidechain;
            }
            track.block.feeds_sidechain = feeds;
            more = more || feeds;
        }
    }
    for (TrackNode& track : tracks_) {
        const bool all = !any_solo || track.block.from_solo;
        const bool safe = track.mixer.solo_safe.load(std::memory_order_relaxed);
        track.block.output_open =
            all
            || (track.output_track != nullptr ? track.output_track->block.to_solo
                                                    || track.output_track->block.feeds_sidechain
                                              : safe);
        track.block.ramp_frames = track.leaving ? fade_frames : ramp_frames;
        // What is only on the way from a soloed track brings nothing of its own.
        track.block.clip_open =
            !any_solo || !track.block.from_solo || track.block.to_solo || safe;
        for (SendNode& send : track.sends) {
            // Solo-safe Returns go on sending to each other, or to themselves, so that
            // what is left in a loop of them does not stop short.
            send.open = all || send.kind == SendNode::Kind::sidechain
                        || send.target->block.to_solo || send.target->block.feeds_sidechain
                        || (safe
                            && send.target->mixer.solo_safe.load(std::memory_order_relaxed));
        }
    }
}

bool RenderGraph::leads_to(TrackId from, TrackId to) const
{
    std::vector<TrackId> found{from};
    for (std::size_t n = 0; n < found.size(); ++n) {
        if (found[n] == to) {
            return true;
        }
        const auto add = [&found](TrackId next) {
            if (std::ranges::find(found, next) == found.end()) {
                found.push_back(next);
            }
        };
        const TrackNode& track = *find(found[n]);
        if (track.output_track != nullptr) {
            add(track.output_track->id);
        }
        for (const SendNode& send : track.sends) {
            if (!send.closes_loop && send.target != nullptr) {
                add(send.to);
            }
        }
        for (const TrackNode* const after : track.followed_by) {
            add(after->id);
        }
    }
    return false;
}

void RenderGraph::link_late_notes(const Project& project)
{
    const std::vector<Track>& tracks = project.tracks();
    const auto place_of = [&tracks](TrackId id) {
        return static_cast<std::size_t>(std::ranges::find(tracks, id, &Track::id)
                                        - tracks.begin());
    };
    const auto make = [&](TrackId to, std::uint64_t by, DestinationValues::NotesIndex notes) {
        TrackNode& node = tracks_[place_of(to)];
        if (!node.late_notes) {
            node.late_notes = std::make_unique<LateNotes>(*this, node);
            node.late_notes->tape.prepare();
        }
        node.late_notes->made.push_back({.by = by, .notes = notes});
    };
    for (const Track& track : tracks) {
        const bool patched =
            std::ranges::any_of(project.amounts(), [&track](const ModulationAmount& amount) {
                const auto* const jack = std::get_if<NotesJackDestination>(&amount.destination);
                return jack != nullptr && jack->to == NotesInput{track.id};
            });
        if (patched) {
            make(track.id, static_cast<std::uint64_t>(track.id),
                 destinations_.add_notes(track.id));
        }
    }
    for (const NotesCable& cable : project.notes_cables()) {
        const auto* const to = std::get_if<TrackId>(&cable.to);
        const auto* const module = std::get_if<ModulatorId>(&cable.from);
        if (to != nullptr && module != nullptr) {
            const auto by = static_cast<std::uint64_t>(cable.id);
            make(*to, by, destinations_.add_notes(*module, by));
        }
    }
    // So come those of the tracks that take their notes.
    std::vector<DestinationValues::Needs> needs(tracks.size());
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        for (std::optional<TrackId> at = tracks[n].id; at;
             at = tracks[place_of(*at)].midi_input.track) {
            if (const LateNotes* const late = tracks_[place_of(*at)].late_notes.get()) {
                for (const LateNotes::Made& made : late->made) {
                    needs[n].notes.push_back(made.notes);
                }
            }
        }
    }
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        if (needs[n].empty()) {
            continue;
        }
        if (!tracks_[n].late_notes) {
            tracks_[n].late_notes = std::make_unique<LateNotes>(*this, tracks_[n]);
        }
        tracks_[n].late_notes->needs = std::move(needs[n]);
    }
}

void RenderGraph::link_heard_notes(const Project& project)
{
    const auto heard_at = [this](const NotesInput& input) -> HeardNotes& {
        const auto found = std::ranges::find_if(
            heard_notes_, [&input](const auto& each) { return each->input == input; });
        return found != heard_notes_.end()
                   ? **found
                   : *heard_notes_.emplace_back(std::make_unique<HeardNotes>(*this, input));
    };
    // A module always has one, and a Layer, which ends the notes of a cable that is taken out.
    const auto add_modules = [&heard_at](const std::vector<Modulator>& modulators) {
        for (const Modulator& modulator : modulators) {
            if (takes_notes(modulator.kind)) {
                (void)heard_at(modulator.id);
            }
        }
    };
    add_modules(project.modulators());
    const auto add_all = [&add_modules](const Track& track) {
        for_each_modulators(track, [&](const std::vector<Modulator>& modulators, const auto&) {
            add_modules(modulators);
        });
    };
    add_all(project.main());
    std::ranges::for_each(project.tracks(), add_all);
    for (const Track& track : project.tracks()) {
        if (track.kind != TrackKind::midi) {
            continue;
        }
        for_each_device(track.devices, [&heard_at](const Device& device) {
            if (const auto* const stack = std::get_if<StackDevice>(&device)) {
                for (const Layer& layer : stack->layers) {
                    (void)heard_at(layer.id);
                }
            }
        });
    }

    for (const ModulationAmount& amount : project.amounts()) {
        const auto* const jack = std::get_if<NotesJackDestination>(&amount.destination);
        if (jack == nullptr || std::holds_alternative<TrackId>(jack->to)) {
            continue;
        }
        const TrackId player{std::visit(
            [](const auto id) { return static_cast<std::uint64_t>(id); }, jack->to)};
        HeardNotes& heard = heard_at(jack->to);
        if (std::ranges::find(heard.from, player, &HeardNotes::From::player) == heard.from.end()) {
            heard.from.push_back({.player = player, .made = destinations_.add_notes(jack->to)});
            heard.needs.notes.push_back(heard.from.back().made);
        }
    }
    const std::vector<Track>& tracks = project.tracks();
    for (const NotesCable& cable : project.notes_cables()) {
        if (std::holds_alternative<TrackId>(cable.to)) {
            continue; // among its LateNotes
        }
        HeardNotes& heard = heard_at(cable.to);
        const auto player = static_cast<std::uint64_t>(cable.id);
        if (const auto* const module = std::get_if<ModulatorId>(&cable.from)) {
            heard.from.push_back({.player = TrackId{player},
                                  .made = destinations_.add_notes(*module, player)});
            heard.needs.notes.push_back(heard.from.back().made);
            continue;
        }
        TrackNode& track = tracks_[static_cast<std::size_t>(
            std::ranges::find(tracks, std::get<TrackId>(cable.from), &Track::id)
            - tracks.begin())];
        track.notes_sent.prepare();
        heard.from.push_back({.player = TrackId{player}, .track = &track});
        if (track.late_notes) {
            heard.needs.add(track.late_notes->needs);
        }
    }
}

void RenderGraph::link_layers(HeardNotes& notes)
{
    const auto* const layer = std::get_if<LayerId>(&notes.input);
    if (layer == nullptr) {
        return;
    }
    const auto add = [layer](auto& to, const auto& from) {
        for (const auto& each : from) {
            const auto found = std::ranges::find(each.layers, *layer);
            if (found == each.layers.end()) {
                continue;
            }
            auto own = each;
            own.through.erase(own.through.begin(),
                              own.through.begin() + (found - each.layers.begin()));
            to.push_back(std::move(own));
        }
    };
    add(notes.instruments, instruments_);
    for (const TrackNode& track : tracks_) {
        add(notes.voices, track.pitch_gate_voices);
    }
}

void RenderGraph::route_notes(const Project& project)
{
    for (TrackNode& node : tracks_) {
        node.chain.for_each_notes([this, &node](InstrumentNotes& notes,
                                               const std::vector<NoteZones>& through,
                                               const std::vector<LayerId>& layers) {
            instruments_.push_back(
                {.track = node.id, .notes = &notes, .through = through, .layers = layers});
        });
    }
    for (const auto& heard : heard_notes_) {
        link_layers(*heard);
    }
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        const Track& track = project.tracks()[n];
        TrackNode& node = tracks_[n];
        if (track.midi_input.track) {
            node.notes_from = find(*track.midi_input.track);
            node.notes_from->notes_sent.prepare();
            node.midi_input = HeardMidi{.ports = 1, .track = node.notes_from->id};
        }
        // With an Instrument of its own, the notes are for it alone (TRK-12).
        if (track.midi_output && track.midi_output->track
            && !instrument_position_taken(track.devices)) {
            TrackNode& to = *find(*track.midi_output->track);
            if (to.chain.plays_notes()) {
                node.notes_to = &to;
                node.midi_destination = MidiDestination{
                    .channel = static_cast<std::uint8_t>(track.midi_output->channel - 1),
                    .instruments = to.id,
                    .source = node.id};
            }
        }
    }
    for (TrackNode& node : tracks_) {
        const auto place = note_order_.size();
        for (TrackNode* from = &node;
             from != nullptr && std::ranges::find(note_order_, from) == note_order_.end();
             from = from->notes_from) {
            note_order_.insert(note_order_.begin() + static_cast<std::ptrdiff_t>(place), from);
        }
    }
}

void RenderGraph::find_loops()
{
    // Outputs and inputs close none by themselves (TRK-27). The Sends are added one by
    // one, in the order of the tracks, each unless it closes a loop with those and with
    // the Sends before it. Then the sidechains, likewise: one closes a loop rather than a
    // Send. What goes into Main comes back nowhere.
    for (TrackNode& track : tracks_) {
        for (SendNode& send : track.sends) {
            send.target = find(send.to);
            send.closes_loop = send.kind != SendNode::Kind::input && send.target != nullptr;
        }
    }
    for (const SendNode::Kind kind : {SendNode::Kind::send, SendNode::Kind::sidechain}) {
        for (TrackNode& track : tracks_) {
            for (SendNode& send : track.sends) {
                if (send.kind == kind && send.closes_loop) {
                    // A Device can listen to what goes into its own chain, which an
                    // Instrument makes only as that plays.
                    const bool own_input =
                        send.to == track.id && send.is_dry() && !track.chain.has_instrument();
                    send.closes_loop = !own_input && leads_to(send.to, track.id);
                }
            }
        }
    }
}

// What goes to an Outboard leaves so much earlier than Main's sound that what comes back is only
// as late as Main's own chain makes it (LAT-10).
void RenderGraph::leave_early(std::span<const Outboard> outboards,
                              std::span<const MidiOutputPort> midi_ports,
                              std::int32_t click_output)
{
    for (const Outboard& outboard : outboards) {
        const std::size_t ahead =
            static_cast<std::size_t>(outboard.trip_frames) + main_.chain.reported_latency();
        const auto has = [&outboard](std::uint32_t channel) {
            return std::ranges::count(outboard.outputs, channel) > 0;
        };
        for (CvLine& line : cv_lines_) {
            line.ahead = has(line.channel) ? ahead : line.ahead;
        }
        for (HardwareNode& output : hardware_) {
            const bool in_it = has(output.left) || (output.right && has(*output.right));
            output.ahead = in_it ? ahead : output.ahead;
        }
        for (std::size_t n = 0; n < midi_outputs_.size(); ++n) {
            if (std::ranges::count(outboard.midi_outputs, midi_ports[n].name) > 0) {
                midi_outputs_[n].offset -= static_cast<std::int64_t>(ahead); // SYNC-16
            }
        }
        if (click_output >= 0 && has(static_cast<std::uint32_t>(click_output))) {
            click_ahead_ = ahead;
        }
    }
}

std::size_t RenderGraph::hardware_ahead(const TrackNode& track) const noexcept
{
    const auto found = std::ranges::find(hardware_, track.output.channel, &HardwareNode::left);
    return track.output.to == WayOut::To::hardware && found != hardware_.end() ? found->ahead : 0;
}

std::size_t RenderGraph::voltages_ahead(const TrackNode& track) const noexcept
{
    std::size_t ahead = 0;
    for (const TrackNode::CvLane& lane : track.cv_lanes) {
        ahead = std::max(ahead, cv_lines_[lane.line].ahead);
    }
    return ahead;
}

// What is played live waits for nothing (LAT-8): the tracks that it goes through on the way
// to the speakers start as late as they can and still be in time, so that nothing has to wait
// after their chains. Their clips wait ahead of them, which is what `input_latency` does.
void RenderGraph::start_live_late()
{
    if (latency_ == 0) {
        return;
    }
    // All that a live track goes into, by its output and its Sends. What only listens, a
    // sidechain or a follower, hears it as it is.
    std::vector<bool> on_the_way(tracks_.size(), false);
    const auto place_of = [this](const TrackNode* track) {
        return static_cast<std::size_t>(track - tracks_.data());
    };
    const auto goes_in = [](const SendNode& send) {
        return !send.closes_loop && send.kind != SendNode::Kind::sidechain;
    };
    // The tracks whose notes sound in each other's Instruments, or are heard by the other, start
    // together, so that one's notes and the other's stay in time.
    std::vector<std::pair<std::size_t, std::size_t>> together;
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        for (const TrackNode* const other : {tracks_[n].notes_to, tracks_[n].notes_from}) {
            if (other != nullptr) {
                together.emplace_back(n, place_of(other));
            }
        }
    }
    std::vector<std::size_t> next;
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        if (tracks_[n].live) {
            next.push_back(n);
        }
    }
    while (!next.empty()) {
        const std::size_t n = next.back();
        next.pop_back();
        if (on_the_way[n]) {
            continue;
        }
        on_the_way[n] = true;
        if (tracks_[n].output_track != nullptr) {
            next.push_back(place_of(tracks_[n].output_track));
        }
        for (const SendNode& send : tracks_[n].sends) {
            if (goes_in(send) && send.target != nullptr) {
                next.push_back(place_of(send.target));
            }
        }
        for (const auto& [one, other] : together) {
            if (one == n || other == n) {
                next.push_back(one == n ? other : one);
            }
        }
    }
    // Backwards from Main: nowhere may it come later than the rest does. Nothing here goes
    // round in a circle, so this ends.
    constexpr std::size_t open = std::numeric_limits<std::size_t>::max();
    std::vector<std::size_t> starts(tracks_.size(), open);
    const auto start_of = [&](const TrackNode& track) {
        const std::size_t n = place_of(&track);
        return on_the_way[n] ? starts[n] : track.input_latency;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t n = 0; n < tracks_.size(); ++n) {
            const TrackNode& track = tracks_[n];
            if (!on_the_way[n]) {
                continue;
            }
            const auto early = static_cast<std::size_t>(std::max<std::int64_t>(0, -track.own_delay));
            const auto within = [&](std::size_t there, std::size_t takes) {
                if (there != open && there - takes < starts[n]) {
                    starts[n] = there - takes;
                    changed = true;
                }
            };
            const std::size_t through = track.chain.reported_latency() + early;
            // Notes for a port, and voltages, leave with Main's sound and not before it. A port
            // with an offset has them that much earlier.
            const auto leaves_at = [&](std::int64_t offset) {
                return static_cast<std::size_t>(std::clamp<std::int64_t>(
                    static_cast<std::int64_t>(latency_) + offset, static_cast<std::int64_t>(early),
                    static_cast<std::int64_t>(latency_)));
            };
            if (track.midi_destination.port >= 0) {
                within(leaves_at(midi_outputs_[static_cast<std::size_t>(track.midi_destination.port)]
                                     .offset),
                       early);
            }
            if (std::ranges::any_of(track.cv_lanes, [](const TrackNode::CvLane& lane) {
                    return lane.of_notes && !lane.at_once;
                })) {
                within(latency_ - std::min(latency_, voltages_ahead(track)), early);
            }
            const bool sounds = track.kind != TrackKind::midi || track.chain.plays_notes();
            switch (sounds ? track.output.to : WayOut::To::nowhere) {
            case WayOut::To::track: within(start_of(*track.output_track), through); break;
            case WayOut::To::main: within(main_.input_latency, through); break;
            case WayOut::To::hardware:
                within(latency_ - hardware_ahead(track), through);
                break;
            case WayOut::To::nowhere: break;
            }
            for (const SendNode& send : track.sends) {
                if (goes_in(send)) {
                    within(send.target != nullptr ? start_of(*send.target) : main_.input_latency,
                           send.reported_tap(track) - track.input_latency + early);
                }
            }
        }
        for (const auto& [one, other] : together) {
            if (on_the_way[one] && starts[one] != starts[other]) {
                starts[one] = starts[other] = std::min(starts[one], starts[other]);
                changed = true;
            }
        }
    }
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        if (starts[n] != open) {
            tracks_[n].input_latency = starts[n];
        }
    }
}

void RenderGraph::compensate_latency()
{
    // What a Group holds comes after it, so from the last track on, all that goes
    // into one is known when its turn comes. A Return that sends to a later one,
    // or an Audio Track that takes in an earlier track, takes another pass.
    const auto arrive = [](std::size_t& into, std::size_t late) {
        const bool later = late > into;
        into = std::max(into, late);
        return later;
    };
    // A track's own delay (TRK-30): a later one waits in its own delay line, and an
    // earlier one makes all it meets wait as long instead (LAT-3).
    const auto early = [](const TrackNode& track) {
        return static_cast<std::size_t>(std::max<std::int64_t>(0, -track.own_delay));
    };
    const auto moved = [](std::size_t late, const TrackNode& track) {
        return static_cast<std::size_t>(static_cast<std::int64_t>(late) + track.own_delay);
    };
    const std::size_t on_main = main_.chain.reported_latency();
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t n = tracks_.size(); n-- > 0;) {
            TrackNode& track = tracks_[n];
            const std::size_t late =
                track.input_latency + track.chain.reported_latency() + early(track);
            switch (track.output.to) {
            case WayOut::To::track:
                changed = arrive(track.output_track->input_latency, late) || changed;
                break;
            case WayOut::To::main:
                changed = arrive(main_.input_latency, late) || changed;
                break;
            case WayOut::To::hardware:
                // It leaves with Main, which is as late again after its chain (LAT-4), or
                // earlier.
                changed = arrive(main_.input_latency,
                                 std::max(late + hardware_ahead(track), on_main) - on_main)
                          || changed;
                break;
            case WayOut::To::nowhere:
                break;
            }
            for (const SendNode& send : track.sends) {
                if (!send.closes_loop) {
                    std::size_t& there =
                        send.target != nullptr ? send.target->input_latency : main_.input_latency;
                    std::size_t tap = send.reported_tap(track);
                    if (send.kind == SendNode::Kind::sidechain) {
                        // What runs before the Device gives it that much time. That is less
                        // once one of those is switched off: then all may come later.
                        const Chain& chain =
                            send.target != nullptr ? send.target->chain : main_.chain;
                        tap -= std::min(tap, chain.running_latency_before(send.listener));
                    }
                    if (send.target != &track) { // a Device of its own hears it at once
                        tap += early(track);
                    }
                    changed = arrive(there, tap) || changed;
                }
            }
        }
    }
    // A MIDI port can only send earlier than the audio if the audio waits (SYNC-3),
    // and so can a track's notes and CV (TRK-30).
    const auto wait_for = [&](std::int64_t ahead) {
        if (ahead > static_cast<std::int64_t>(on_main)) {
            main_.input_latency =
                std::max(main_.input_latency, static_cast<std::size_t>(ahead) - on_main);
        }
    };
    for (const MidiOutputNode& port : midi_outputs_) {
        if (port.used) {
            wait_for(-port.offset);
        }
    }
    for (const TrackNode& track : tracks_) {
        wait_for(-track.own_delay);
        for (const TrackNode::CvLane& lane : track.cv_lanes) {
            wait_for(static_cast<std::int64_t>(cv_lines_[lane.line].ahead) - track.own_delay);
        }
        if (track.midi_destination.port >= 0) {
            const auto port = static_cast<std::size_t>(track.midi_destination.port);
            wait_for(-(midi_outputs_[port].offset + track.own_delay));
        }
    }
    for (const CvLine& line : cv_lines_) {
        if (line.dynamic) {
            wait_for(static_cast<std::int64_t>(line.ahead));
        }
    }
    for (const CvLevelNode& node : cv_levels_) {
        wait_for(static_cast<std::int64_t>(cv_lines_[node.line].ahead) - node.track_delay);
    }
    wait_for(static_cast<std::int64_t>(click_ahead_));
    latency_ = main_.input_latency + on_main;
    start_live_late();
    for (MidiOutputNode& port : midi_outputs_) {
        port.delay = static_cast<std::size_t>(
            std::max<std::int64_t>(0, static_cast<std::int64_t>(latency_) + port.offset));
    }
    // Going live and back, a track's delays change by no more than this, and what has gone
    // through is kept for as long, so that there is no gap (LAT-8).
    const std::size_t room = latency_;
    // How late each track's sound is where it goes.
    const auto arrives = [this, &early](const TrackNode& track) {
        switch (track.output.to) {
        case WayOut::To::track:
            return track.output_track->input_latency;
        case WayOut::To::main:
            break;
        case WayOut::To::hardware:
            return latency_ - hardware_ahead(track);
        case WayOut::To::nowhere:
            return track.input_latency + track.chain.reported_latency() + early(track);
        }
        return main_.input_latency;
    };
    for (TrackNode& track : tracks_) {
        // As late as it is heard, its own delay and all.
        track.output_latency = arrives(track);
        const std::size_t late = moved(track.output_latency, track);
        if (track.kind == TrackKind::audio) {
            track.clip_delay.prepare(track.input_latency, room);
        }
        // A live MIDI Track without an Instrument starts by its port and its CV alone, which
        // may be later than that, and has no sound to hold back (LAT-8).
        const std::size_t through = track.input_latency + track.chain.running_latency();
        track.delay.prepare(late - std::min(late, through), room);
        // Its strip comes after the delay, and a plugin's parameters act on what
        // goes into it.
        for (const DestinationValues::Index strip : {track.volume, track.pan, track.mute}) {
            destinations_.set_lateness(strip, late);
        }
        track.strip_lateness = late;
        for (SendNode& send : track.sends) {
            // One that closes a loop is as late as the loop makes it (LAT-4).
            const std::size_t tap = send.running_tap(track);
            std::size_t there = tap + static_cast<std::size_t>(std::max<std::int64_t>(
                                          0, track.own_delay));
            if (!send.closes_loop) {
                there = send.target != nullptr ? send.target->input_latency : main_.input_latency;
                if (send.kind == SendNode::Kind::sidechain) {
                    // With the sound that the Device acts on (SIDE-5).
                    const Chain& chain =
                        send.target != nullptr ? send.target->chain : main_.chain;
                    there += chain.running_latency_before(send.listener);
                }
                if (send.target != &track) {
                    there = moved(there, track);
                }
            }
            // Live sound may come too late for one that only listens (LAT-8).
            send.delay.prepare(there - std::min(there, tap), room);
            if (send.kind == SendNode::Kind::send) {
                destinations_.set_lateness(send.level, there);
            }
            if (send.uses_strip()) {
                for (const DestinationValues::Index reading : send.strip_readings) {
                    destinations_.set_lateness(reading, there);
                }
            }
        }
        track.chain.set_lateness(destinations_, track.input_latency);
        if (track.late_notes) { // with those of its clips (LAT-8)
            for (const LateNotes::Made& made : track.late_notes->made) {
                destinations_.set_notes_lateness(made.notes, track.input_latency);
            }
        }
        for (const std::unique_ptr<PitchGateNode>& device : track.pitch_gates) {
            for (const PitchGateNode::Rendered& voice : device->rendered) {
                destinations_.set_lateness(voice.added_pitch, track.input_latency);
            }
        }
        for (const auto& heard : heard_notes_) { // so in the Layers of the track
            const bool in_it =
                std::ranges::any_of(heard->instruments, [&track](const TrackInstrument& each) {
                    return each.track == track.id;
                });
            for (const HeardNotes::From& from : heard->from) {
                if (in_it && from.track == nullptr) {
                    destinations_.set_notes_lateness(from.made, track.input_latency);
                }
            }
        }
    }
    main_.delay.prepare(on_main - main_.chain.running_latency());
    main_.chain.set_lateness(destinations_, main_.input_latency);
    destinations_.set_lateness(main_.volume, latency_);
    click_delay_.prepare(latency_ - click_ahead_);
    // At a CV line.
    const auto with_delay = [this](std::int64_t delay, std::size_t line) {
        const auto leaves = static_cast<std::int64_t>(latency_ - cv_lines_[line].ahead);
        return static_cast<std::size_t>(std::max<std::int64_t>(0, leaves + delay));
    };
    for (const CvLevelNode& node : cv_levels_) {
        destinations_.set_lateness(node.level, with_delay(node.track_delay, node.line));
    }
    for (const TrackNode& track : tracks_) {
        if (track.midi_destination.port < 0) {
            continue;
        }
        // Its notes have waited for some of what the port waits.
        const std::int64_t further = track.own_delay - static_cast<std::int64_t>(track.input_latency);
        if (further != 0) {
            midi_source_delays_.push_back(
                {.source = static_cast<std::uint32_t>(track.id), .frames = further});
        }
    }
    for (const HardwareSender& each : hardware_senders_) {
        // One without an input plays with Main's sound, as a track that sends to the port does.
        const auto waits = static_cast<std::int64_t>(midi_outputs_[each.way.port].delay);
        const TrackNode& track = *find(each.track);
        midi_source_delays_.push_back(
            {.source = each.way.source(),
             .frames = each.in_time ? -waits
                                    : track.own_delay
                                          - static_cast<std::int64_t>(track.input_latency)});
    }
    // The lines that are dynamic by now are those that devices send to.
    for (CvLine& line : cv_lines_) {
        if (line.dynamic) {
            line.delay.prepare(latency_ - line.ahead);
        }
    }
    for (TrackNode& track : tracks_) {
        for (TrackNode::CvLane& lane : track.cv_lanes) {
            // What of it the notes have waited already.
            const std::size_t late = lane.at_once ? 0 : with_delay(track.own_delay, lane.line);
            lane.delay.prepare(late - (lane.of_notes ? std::min(late, track.input_latency) : 0));
        }
    }
}

void TrackNode::spread_broken() noexcept EVENFLOW_REALTIME
{
    if (heard_broken) {
        return;
    }
    heard_broken = true;
    for (SendNode& send : sends) {
        if (send.into != nullptr && send.into->track != nullptr) {
            send.into->track->spread_broken();
        }
    }
    for (const MixRoute* const route : {&place.output, &place.former_output}) {
        if (route->to != nullptr && route->to->track != nullptr) {
            route->to->track->spread_broken();
        }
    }
}

void TrackNode::forget_sound() noexcept EVENFLOW_REALTIME
{
    chain.reset();
    delay.clear();
    clip_delay.clear();
    for (SendNode& send : sends) {
        send.clear_delays();
    }
}

void RenderGraph::clear_delays() noexcept
{
    for (TrackNode& track : tracks_) {
        track.delay.clear();
        track.clip_delay.clear();
        for (SendNode& send : track.sends) {
            send.clear_delays();
        }
    }
    main_.delay.clear();
    click_delay_.clear();
    for (CvLine& line : cv_lines_) {
        line.delay.clear();
    }
}

void RenderGraph::delay_click(double* click, std::size_t frames, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    click_delay_.process({click}, frames, fade_frames);
}

void RenderGraph::watch(const ScopeSignals& signals, std::uint32_t number,
                        std::shared_ptr<ScopeFeed> feed)
{
    destinations_.watch(signals);
    watched_ = {.feed = std::move(feed), .number = number};
    for (std::size_t trace = 0; trace < signals.size(); ++trace) {
        const auto* const name =
            signals[trace] ? std::get_if<std::string>(&*signals[trace]) : nullptr;
        const auto line = name != nullptr ? std::ranges::find(cv_lines_, *name, &CvLine::name)
                                          : cv_lines_.end();
        if (line != cv_lines_.end()) {
            watched_.lines[trace] = static_cast<std::size_t>(line - cv_lines_.begin());
        }
    }
}

void RenderGraph::feed_scope(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (!watched_.feed
        || !watched_.feed->begin(
            {.frames = static_cast<std::uint32_t>(frames),
             .number = watched_.number,
             .sample_rate = sample_rate_,
             .tick = static_cast<double>(modulation_time_.tick) + modulation_time_.into_tick,
             .ticks_per_frame = modulation_time_.ticks_per_frame,
             .playing = modulation_time_.playing})) {
        return;
    }
    const std::span<double> volts = std::span(watched_.volts).first(frames);
    for (std::size_t trace = 0; trace < scope_traces; ++trace) {
        if (const std::optional<std::size_t> at = watched_.lines[trace]) {
            // What leaves, before the calibration, no further than the output goes.
            const CvLine& line = cv_lines_[*at];
            for (std::size_t n = 0; n < frames; ++n) {
                const double asked = line.test_volts ? *line.test_volts
                                     : line.dynamic  ? line.scratch[n]
                                                     : line.volts;
                volts[n] = std::clamp(asked, -line.span_volts, line.span_volts);
            }
        } else if (!destinations_.read_watched(trace, volts)) {
            continue;
        }
        watched_.feed->write(trace, volts);
    }
    watched_.feed->send();
}

void RenderGraph::reserve_block(std::size_t frames, std::size_t device_frames)
{
    watched_.volts.assign(watched_.feed ? frames : 0, 0.0);
    main_.chain.reserve_block(frames);
    for (FollowerTap& tap : taps_) {
        tap.left.resize(std::max(frames, tap.left.size()));
        tap.right.resize(std::max(frames, tap.right.size()));
    }
    for (TrackNode& track : tracks_) {
        track.chain.reserve_block(frames);
        if (track.block.out_left.size() < frames) {
            track.block.out_left.assign(frames, 0.0);
            track.block.out_right.assign(frames, 0.0);
            track.block.moved.assign(frames, 0.0);
            track.block.early_left.assign(frames, 0.0);
            track.block.early_right.assign(frames, 0.0);
            track.block.dry_left.assign(frames, 0.0);
            track.block.dry_right.assign(frames, 0.0);
            track.block.in_left.assign(frames, 0.0);
            track.block.in_right.assign(frames, 0.0);
        }
        track.strip.reserve_block(frames);
        for (SendNode& send : track.sends) {
            send.reserve_block(frames, device_frames);
        }
        for (const std::unique_ptr<PitchGateNode>& device : track.pitch_gates) {
            for (PitchGateNode::Rendered& voice : device->rendered) {
                for (auto* const buffer :
                     {&voice.pitch_volts, &voice.pitch, &voice.gate, &voice.velocity}) {
                    buffer->resize(std::max(frames, buffer->size()));
                }
                voice.played.resize(std::max(frames, voice.played.size()));
            }
        }
    }
    for (HardwareNode& output : hardware_) {
        if (output.sum_left.size() < frames) {
            output.sum_left.assign(frames, 0.0);
            output.sum_right.assign(frames, 0.0);
        }
    }
    destinations_.reserve_block(frames, sample_rate_);
    // Every line's: an edit can leave modulation fading out on one (RT-1).
    for (CvLine& line : cv_lines_) {
        if (line.scratch.size() < frames) {
            line.scratch.assign(frames, 0.0);
        }
    }
    for (TrackNode& track : tracks_) {
        for (TrackNode::CvLane& lane : track.cv_lanes) {
            if (lane.scratch.size() < frames) {
                lane.scratch.assign(frames, 0.0);
            }
        }
    }
}

namespace {

// Runs `body(track)` for every track of `tracks` in `stage`, in parallel on
// `bus.pool` when there is one and they are several.
template <typename Body>
void for_each_track(const MixBus& bus, std::vector<TrackNode>& tracks, std::size_t stage,
                    Body& body) noexcept EVENFLOW_REALTIME
{
    auto task = [&tracks, stage, &body](std::size_t index) noexcept EVENFLOW_REALTIME {
        if (tracks[index].place.stage == stage) {
            body(tracks[index]);
        }
    };
    std::size_t in_stage = 0;
    for (const TrackNode& track : tracks) {
        in_stage += track.place.stage == stage ? 1 : 0;
    }
    if (bus.pool != nullptr && in_stage > 1) {
        auto waits = [&bus]() noexcept EVENFLOW_REALTIME {
            bus.performance.end_phase(BlockPhase::tracks);
        };
        bus.pool->run(tracks.size(), task, waits);
        bus.performance.end_phase(BlockPhase::threads);
    } else {
        for (std::size_t n = 0; n < tracks.size(); ++n) {
            task(n);
        }
        bus.performance.end_phase(BlockPhase::tracks);
    }
}

} // namespace

void PitchGateNode::render(const Part& part) noexcept EVENFLOW_REALTIME
{
    const auto retrigger = static_cast<std::uint32_t>(
        std::llround(settings.retrigger_ms * 1.0e-3 / part.seconds_per_frame));
    const std::span<PitchGateVoice> all = voices.voices();
    for (std::size_t v = 0; v < all.size(); ++v) {
        Rendered& out = rendered[v];
        all[v].render(static_cast<std::uint32_t>(part.first), part.frames, settings, retrigger,
                      out.pitch_volts.data(), out.gate.data(), out.velocity.data(),
                      out.played.data());
        for (std::size_t n = 0; n < part.frames; ++n) {
            out.pitch[n] = std::clamp(out.pitch_volts[n] / VoiceSource::pitch_octaves, -1.0, 1.0);
        }
        part.values->set_output(out.pitch_source, out.pitch.data());
        part.values->set_output(out.gate_source, out.gate.data());
        part.values->set_output(out.velocity_source, out.velocity.data());
    }
}

void LateNotes::take_over_from(const LateNotes& old) noexcept EVENFLOW_REALTIME
{
    ended = old.ended;
    for (const Made& was : old.made) {
        const auto now = std::ranges::find(made, was.by, &Made::by);
        if (now != made.end()) {
            now->held = was.held;
        } else { // a cable that was taken out
            ended |= was.held;
        }
    }
    for (const Made& each : made) {
        ended &= ~each.held;
    }
}

void LateNotes::feed() noexcept EVENFLOW_REALTIME
{
    graph.deal_late(*this);
}

void HeardNotes::feed() noexcept EVENFLOW_REALTIME
{
    graph.deal_heard(*this);
}

void PitchGateNode::feed() noexcept EVENFLOW_REALTIME
{
    for (SourceFeed* const each : late) {
        each->feed();
    }
    // For the first of its Sources; the others have theirs with it.
    const std::optional<Part> part = std::exchange(due, std::nullopt);
    if (!part) {
        return;
    }
    for (std::size_t n = 0; n < waiting.events().size(); ++n) {
        const LiveMidiEvent& event = waiting.events()[n];
        if (event.frame < part->first || event.frame >= part->first + part->frames) {
            continue;
        }
        const std::uint8_t pitch = event.message.data1;
        if (event.message.is_controller()) {
            voices.control(event.message, event.frame);
        } else if (!event.message.is_note_on()) {
            voices.note_off(pitch, event.frame);
        } else if (const std::uint8_t velocity =
                       velocity_chosen(choices, *part->values, event.frame - part->first,
                                       event.message.data2)) {
            voices.note_on(pitch, velocity, event.frame, waiting.voice(n));
        }
    }
    render(*part);
}

void RenderGraph::render_voices(std::size_t first, std::size_t frames,
                                double seconds_per_frame) noexcept EVENFLOW_REALTIME
{
    const PitchGateNode::Part part{.values = &destinations_,
                                   .first = first,
                                   .frames = frames,
                                   .seconds_per_frame = seconds_per_frame};
    for (TrackNode& track : tracks_) {
        for (const std::unique_ptr<PitchGateNode>& device : track.pitch_gates) {
            device->due = part;
            if (device->choices.empty() && device->late.empty()) {
                device->feed();
            }
        }
    }
}

void RenderGraph::set_bases() noexcept EVENFLOW_REALTIME
{
    for (const TrackNode& track : tracks_) {
        destinations_.set_base(track.volume, track.mixer.gain.load(std::memory_order_relaxed));
        destinations_.set_base(track.pan, track.mixer.pan.load(std::memory_order_relaxed));
        destinations_.set_base(track.mute,
                               track.mixer.mute.load(std::memory_order_relaxed) ? 1.0 : 0.0);
        for (const SendNode& send : track.sends) {
            if (send.kind == SendNode::Kind::send) {
                destinations_.set_base(send.level, send.gain.load(std::memory_order_relaxed));
            }
        }
        track.chain.set_bases(destinations_);
    }
    destinations_.set_base(main_.volume, main_.gain.load(std::memory_order_relaxed));
    main_.chain.set_bases(destinations_);
    for (const MacroNode& macro : macros_) {
        destinations_.set_base(macro.index, macro.value->load(std::memory_order_relaxed));
    }
}

void RenderGraph::run_modulation(const TransportBlock& transport, std::size_t first,
                                 std::size_t frames, double seconds_per_frame,
                                 std::size_t ramp_frames, const DeviceInputs& inputs) noexcept
    EVENFLOW_REALTIME
{
    // The graph that replaced this one plays the voices on; here they stay where
    // they were, for what fades out.
    run_from_ = first;
    if (!replaced_) {
        for (TrackNode& track : tracks_) {
            if (track.late_notes) {
                track.late_notes->due = true;
            }
        }
        render_voices(first, frames, seconds_per_frame);
    }
    set_bases();
    if (!replaced_) { // else its tracks have been taken over, with what plays
        let_lanes_count(first, frames);
        for (ClipLink& link : clip_links_) {
            const std::span<const ClipPart> parts = link.track->playing.player.parts(
                transport, link.track->all_clips(), first, frames, seconds_per_frame, link.parts);
            for (const DestinationValues::Index place : link.places) {
                destinations_.set_clip_parts(place, parts);
            }
            for (const DestinationValues::SourceIndex source : link.sources) {
                destinations_.set_source_parts(source, parts);
            }
        }
    }
    const TickRate rate = transport.rate();
    const TickPosition at =
        transport.playing() ? rate.advance(transport.start(), static_cast<std::int64_t>(first))
                            : transport.start();
    modulation_time_ = {.seconds_per_frame = seconds_per_frame,
                        .ticks_per_frame = rate.ticks_per_sample(),
                        .tick = at.tick,
                        .into_tick = static_cast<double>(at.fraction)
                                     / static_cast<double>(rate.fraction_denominator()),
                        .playing = transport.playing(),
                        .starts = transport.starts() && first == 0,
                        .ticks_per_bar = transport.meter().signature.ticks_per_bar(),
                        .first_bar = transport.meter().origin};
    if (!replaced_) {
        press_gates(first, frames);
    }
    block_frames_ = frames;
    destinations_.hear_device(inputs.channels, inputs.first);
    destinations_.run(frames, modulation_time_, ramp_frames, first);
    if (!in_time_) {
        // The tracks render in other stages than the wait points were worked out for,
        // while one graph replaces another: what the followers heard in the block
        // before, at once.
        for (FollowerTap& tap : taps_) {
            give_sound(tap);
        }
        destinations_.reach_all();
    }
}

void RenderGraph::let_lanes_count(std::size_t first, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    for (LaneLink& link : lanes_) {
        const TrackPlayer& player = link.track->playing.player;
        const bool after = !player.with_grid();
        const std::optional<std::size_t> changed = player.changed_at();
        const bool counts = changed && *changed >= first + frames ? !after : after;
        if (link.counts != counts) {
            link.counts = counts;
            const bool within = changed && *changed > first && *changed < first + frames;
            destinations_.set_lane_counts(link.place, counts,
                                          within ? std::optional(*changed - first) : std::nullopt);
        }
    }
}

void RenderGraph::link_clips(const Project& project)
{
    for (const Track& track : project.tracks()) {
        std::vector<std::pair<ModulationDestination, std::vector<CurveOfClip>>> all;
        for (const Slot& slot : track.slots) {
            if (slot.empty()) {
                continue;
            }
            const ClipId clip = slot.clip->id;
            for (const ClipAutomation& automation :
                 slot.clip->automation) {
                auto of_it = std::ranges::find_if(all, [&automation](const auto& each) {
                    return each.first == automation.curve.destination;
                });
                if (of_it == all.end()) {
                    of_it = all.insert(all.end(), {automation.curve.destination, {}});
                }
                of_it->second.push_back({.points = automation.curve.shared_points(),
                                         .clip = clip,
                                         .length = automation.length});
            }
        }
        const std::vector<ModulatorId> sources = project.clip_modulation(track.id);
        TrackNode* const node = all.empty() && sources.empty() ? nullptr : find(track.id);
        if (node == nullptr) {
            continue;
        }
        ClipLink link{.track = node, .places = {}, .sources = {}, .parts = {}};
        for (const ModulatorId id : sources) {
            std::vector<CurveOfClip> curves;
            const auto add = [&curves, id](const auto& holder) {
                if (holder.clip.empty()) {
                    return;
                }
                const std::vector<ClipCurve>& own =
                    holder.clip->curves;
                const auto curve = std::ranges::find(own, id, &ClipCurve::source);
                if (curve != own.end()) {
                    curves.push_back(
                        {.points = curve->points,
                         .clip = holder.clip->id,
                         .length = curve->length});
                }
            };
            std::ranges::for_each(track.slots, add);
            std::ranges::for_each(track.timeline, add);
            const DestinationValues::SourceIndex source = destinations_.source_of(id);
            destinations_.set_clip_curves(source, curves);
            link.sources.push_back(source);
        }
        for (const auto& [destination, clips] : all) {
            const auto places = destinations_.add_clip_automation(destination, clips);
            link.places.insert(link.places.end(), places.begin(), places.end());
        }
        link.parts.resize(ClipPlaces::most_parts);
        clip_links_.push_back(std::move(link));
    }
}

// Each works as a CV level that stands at 0 V and has the module's voltage patched to it, by the
// module's id, which no Device has. Returns those cables.
std::vector<ModulationAmount> RenderGraph::add_hardware_cv_outs(const Project& project)
{
    std::vector<ModulationAmount> amounts;
    const auto add = [&](const Modulator& modulator, const TrackNode* track) {
        const auto* const out = std::get_if<HardwareCvOut>(&modulator.kind);
        if (out == nullptr) {
            return;
        }
        const auto line = std::ranges::find(cv_lines_, out->output, &CvLine::name);
        if (out->output.empty() || line == cv_lines_.end()) {
            return;
        }
        const auto id = static_cast<std::uint64_t>(modulator.id);
        const CvLevelDestination level{DeviceId{id}};
        cv_levels_.push_back(
            {.id = level.device,
             .line = static_cast<std::size_t>(line - cv_lines_.begin()),
             .level = destinations_.add(level, DestinationRange::cv_level(line->span_volts)),
             .track_delay = track != nullptr ? track->own_delay : 0});
        // At full strength 5 V move a control by all of its range.
        amounts.push_back({.id = AmountId{id},
                           .source = modulator.id,
                           .destination = level,
                           .strength = 5.0 / (2.0 * line->span_volts)});
    };
    const auto add_all = [&](const std::vector<Modulator>& modulators, const TrackNode* track) {
        for (const Modulator& modulator : modulators) {
            add(modulator, track);
        }
    };
    add_all(project.modulators(), nullptr);
    const auto add_of = [&](const Track& track, const TrackNode* node) {
        for_each_modulators(track, [&](const std::vector<Modulator>& modulators, const auto&) {
            add_all(modulators, node);
        });
    };
    add_of(project.main(), nullptr);
    for (const Track& track : project.tracks()) {
        add_of(track, find(track.id));
    }
    return amounts;
}

void RenderGraph::add_note_value(const NoteValueSource& value)
{
    TrackNode* const track = find(value.track);
    if (track == nullptr) {
        return;
    }
    LateNotes* const late = track->late_notes.get();
    const DestinationValues::SourceIndex source =
        late != nullptr ? destinations_.add_note_value(value, late->needs, *late)
                        : destinations_.add_note_value(value);
    destinations_.set_voices(source, track->playing.voices);
    destinations_.set_source_lateness(source, track->input_latency);
    if (value.value == NoteValue::gate) {
        track->notes_sent.prepare();
        gates_.push_back({.source = source, .track = track, .of_notes = true});
    }
}

void RenderGraph::add_launches(const LaunchSource& launches)
{
    if (TrackNode* const track = find(launches.track); track != nullptr) {
        gates_.push_back(
            {.source = destinations_.add_source(launches), .track = track, .of_notes = false});
    }
}

void RenderGraph::press_gates(std::size_t first, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    for (const GateLink& link : gates_) {
        if (!link.of_notes || !link.track->late_notes) {
            press_gate(link, first, frames);
        }
    }
}

void RenderGraph::press_gate(const GateLink& link, std::size_t first,
                             std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const std::size_t end = first + frames;
    if (link.of_notes) {
        for (const LiveMidiEvent& event : link.track->notes_sent.events()) {
            if (event.frame < first || event.frame >= end) {
                continue;
            }
            const std::size_t at = event.frame - first;
            if (event.message.is_note_on() && event.message.data2 != 0) {
                destinations_.press(link.source, at,
                                    static_cast<double>(event.message.data2) / 127.0);
            } else if (event.message.is_note_on() || event.message.is_note_off()) {
                destinations_.let_go(link.source, at);
            }
        }
        return;
    }
    // A clip that starts lets go of the one before; one that stops, of itself.
    for (const ClipPlayer::Change& change : link.track->playing.player.changes()) {
        if (change.frame < first || change.frame >= end) {
            continue;
        }
        const std::size_t at = change.frame - first;
        destinations_.let_go(link.source, at);
        if (change.starts) {
            destinations_.press(link.source, at);
        }
    }
}

void RenderGraph::mix_tracks(std::size_t stage, const MixBus& bus, std::size_t first,
                             std::size_t frames, std::size_t fade_frames, const Pace& pace,
                             MixPass from, MixPass to) noexcept EVENFLOW_REALTIME
{
    // Each track on a thread of its own: its clips, its strip, its meter, into
    // its own buffers (RT-3).
    auto sound = [&](TrackNode& track) noexcept EVENFLOW_REALTIME {
        TrackBlock& block = track.block;
        block.sounds = true;
        GainRamp& moved = track.playing.moved;
        block.moving = !moved.settled();
        if (block.moving) {
            for (std::size_t n = 0; n < frames; ++n) {
                block.moved[n] = moved.next();
            }
        }
        if (block.sound_ready) {
            return; // by begin_chains()
        }
        if (!track.chain.plays_plugins() && !track.has_sound() && !track.chain.rings()
            && track.delay.drained() && !track.sends_wait()) {
            // A track with nothing to play, and nothing held back, adds nothing
            // (SIG-3); its gains still move on with the clock, and its meter falls
            // silent.
            block.sounds = false;
            track.skip_sound(frames, fade_frames);
            skip_sides(track.place, frames, fade_frames);
            return;
        }
        track.render_sound(bus.inputs, frames, fade_frames, pace);
        fill_sides(track.place, track.chain, frames, fade_frames);
        block.sound_ready = true;
    };
    auto chain = [&](TrackNode& track) noexcept EVENFLOW_REALTIME {
        if (!track.block.sounds) {
            track.chain.skip(destinations_, modulation_time_, frames, fade_frames);
            track.playing.clearing.advance(frames);
            return;
        }
        if (track.chain.needs_rounds()) {
            track.chain.finish(); // begun by begin_chains()
        } else {
            track.chain.begin(chain_block(track, first, frames, fade_frames));
            track.chain.finish();
        }
        track.playing.clearing.apply(track.block.out_left.data(), track.block.out_right.data(),
                                     frames);
    };
    auto out = [&](TrackNode& track) noexcept EVENFLOW_REALTIME {
        TrackBlock& block = track.block;
        block.sound_ready = false;
        const StripGains::Hearing hearing = track.hearing(block.output_open);
        track.playing.meter.configure(bus.meter_slot_frames);
        const auto silent_taps = [&]() noexcept EVENFLOW_REALTIME {
            for (FollowerTap& tap : taps_) {
                if (tap.track == &track && tap.tap == TapPoint::after_strip) {
                    tap.sounds = false;
                }
            }
        };
        if (!block.sounds) {
            track.delay.skip(frames);
            track.strip.skip(frames, hearing);
            track.playing.meter.add_silence(frames);
            track.playing.level.publish(track.playing.meter.take());
            silent_taps();
            return;
        }
        double* const out_left = block.out_left.data();
        double* const out_right = block.out_right.data();
        block.tap_left = out_left;
        block.tap_right = out_right;
        if (!track.delay.passes_through()) {
            std::copy_n(out_left, frames, block.early_left.data());
            std::copy_n(out_right, frames, block.early_right.data());
            block.tap_left = block.early_left.data();
            block.tap_right = block.early_right.data();
            track.delay.process({out_left, out_right}, frames, fade_frames);
        }

        // The strip's gains, and the level the track adds with them, in 64 bits (SIG-4).
        // The sum it goes into applies them (add_inputs()), and the Sends what they need
        // of them.
        track.strip.work_out(frames, hearing);
        if (track.strip.state() == StripGains::State::silent) {
            track.playing.meter.add_silence(frames); // the track plays on, unheard
            silent_taps();
        }
        track.strip.apply([&](auto left_gain, auto right_gain) noexcept EVENFLOW_REALTIME {
            track.playing.meter.add_each(
                frames,
                [=](std::size_t at) noexcept EVENFLOW_REALTIME {
                    return left_gain(at) * out_left[at];
                },
                [=](std::size_t at) noexcept EVENFLOW_REALTIME {
                    return right_gain(at) * out_right[at];
                });
            // What a follower hears after the strip (FOL-1).
            for (FollowerTap& tap : taps_) {
                if (tap.track == &track && tap.tap == TapPoint::after_strip) {
                    for (std::size_t n = 0; n < frames; ++n) {
                        tap.left[n] = left_gain(n) * out_left[n];
                        tap.right[n] = right_gain(n) * out_right[n];
                    }
                    tap.sounds = true;
                }
            }
        });
        track.playing.level.publish(track.playing.meter.take());
    };
    const auto runs = [from, to](MixPass pass) noexcept EVENFLOW_REALTIME {
        return from <= pass && pass <= to;
    };
    auto render_track = [&](TrackNode& track) noexcept EVENFLOW_REALTIME {
        if (runs(MixPass::sound)) {
            sound(track);
        }
        if (runs(MixPass::chain)) {
            chain(track);
        }
        if (runs(MixPass::out)) {
            out(track);
        }
    };
    for_each_track(bus, tracks_, stage, render_track);
}

void RenderGraph::give_sound(FollowerTap& tap) noexcept EVENFLOW_REALTIME
{
    destinations_.set_sound(tap.source, tap.sounds ? tap.left.data() : nullptr,
                            tap.sounds ? tap.right.data() : nullptr);
}

void RenderGraph::reach(std::size_t stage, MixPass done) noexcept EVENFLOW_REALTIME
{
    const TapPoint at = done == MixPass::sound   ? TapPoint::before_effects
                        : done == MixPass::chain ? TapPoint::after_effects
                                                 : TapPoint::after_strip;
    for (FollowerTap& tap : taps_) {
        if (tap.track == nullptr || tap.track->place.stage != stage || tap.tap != at) {
            continue;
        }
        if (done != MixPass::out) { // after the strip, the last pass copied it
            const TrackBlock& block = tap.track->block;
            tap.sounds = block.sounds;
            if (block.sounds) {
                std::copy_n(block.out_left.data(), block_frames_, tap.left.data());
                std::copy_n(block.out_right.data(), block_frames_, tap.right.data());
            }
        }
        if (in_time_) {
            give_sound(tap);
        }
    }
    if (in_time_ && stage < stage_count_) {
        destinations_.reach(DestinationValues::point_of(stage, static_cast<std::size_t>(done))
                            + 1);
    }
}

void RenderGraph::reach_main(MixPass done, const double* left, const double* right) noexcept
    EVENFLOW_REALTIME
{
    const TapPoint at = done == MixPass::sound   ? TapPoint::before_effects
                        : done == MixPass::chain ? TapPoint::after_effects
                                                 : TapPoint::after_strip;
    for (FollowerTap& tap : taps_) {
        if (tap.track != nullptr || tap.tap != at) {
            continue;
        }
        tap.sounds = left != nullptr;
        if (tap.sounds) {
            std::copy_n(left, block_frames_, tap.left.data());
            std::copy_n(right, block_frames_, tap.right.data());
        }
        if (in_time_) {
            give_sound(tap);
        }
    }
    if (in_time_) {
        destinations_.reach(
            DestinationValues::point_of(stage_count_, static_cast<std::size_t>(done)) + 1);
    }
}

void RenderGraph::finish_modulation(const double* left, const double* right) noexcept
    EVENFLOW_REALTIME
{
    reach_main(MixPass::out, left, right);
    destinations_.reach_all();
}

void RenderGraph::check_stages() noexcept EVENFLOW_REALTIME
{
    in_time_ = std::ranges::all_of(tracks_, [](const TrackNode& track) noexcept EVENFLOW_REALTIME {
        return track.place.stage == track.own_stage;
    });
}

bool RenderGraph::close_loops(std::size_t frames, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    bool any = false;
    for (TrackNode& track : tracks_) {
        for (SendNode& send : track.sends) {
            send.close_loop(frames, fade_frames);
            any = send.broken || any;
        }
    }
    return any;
}

void RenderGraph::follow_broken_loops() noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        for (SendNode& send : track.sends) {
            if (send.broken) {
                send.into->track->spread_broken(); // Main is in no loop
            }
        }
    }
}

void RenderGraph::forget_broken_loops() noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        if (std::exchange(track.heard_broken, false)) {
            track.forget_sound();
        }
    }
}

void RenderGraph::forget_all_sound() noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        track.forget_sound();
    }
    main_.chain.reset();
    main_.delay.clear();
    click_delay_.clear();
}

void RenderGraph::clear_sound(TrackId track, std::optional<DeviceId> device,
                              std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    ChainClearing* clearing = nullptr;
    if (track == main_track) {
        clearing = &main_.clearing;
    } else if (TrackNode* const node = find(track)) {
        clearing = &node->playing.clearing;
    }
    if (clearing == nullptr) {
        return;
    }
    if (device) {
        clearing->begin(fade_frames, *device);
    } else {
        clearing->begin(fade_frames);
    }
}

void RenderGraph::go_on_clearing(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        ChainClearing& clearing = track.playing.clearing;
        if (!clearing.end_block(0, fade_frames)) {
            continue;
        }
        const bool all = clearing.all();
        for (const DeviceId device : clearing.devices()) {
            track.chain.reset(device);
        }
        clearing.done();
        if (!all) {
            continue;
        }
        // What its delays hold back has left the chain, faded out at its end, and is still
        // to be heard; but not if it goes round to the chain again.
        const bool loops = std::ranges::any_of(
            track.sends, [](const SendNode& send) noexcept EVENFLOW_REALTIME {
                return send.closes_loop;
            });
        if (loops) {
            track.forget_sound();
        } else {
            track.chain.reset();
        }
    }
    if (main_.clearing.end_block(0, fade_frames)) {
        if (main_.clearing.all()) {
            main_.chain.reset();
        }
        for (const DeviceId device : main_.clearing.devices()) {
            main_.chain.reset(device);
        }
        main_.clearing.done();
    }
}

bool RenderGraph::begin_chains(std::size_t stage, const MixBus& bus, std::size_t first,
                               std::size_t frames, std::size_t fade_frames,
                               const Pace& pace) noexcept EVENFLOW_REALTIME
{
    bool any = false;
    auto look = [&](Chain& chain) noexcept EVENFLOW_REALTIME {
        chain.let_rest(destinations_, first, frames);
        any = any || chain.needs_rounds();
    };
    for_each_chain(stage, look);
    if (!any) {
        return false;
    }
    auto begin = [&](TrackNode& track) noexcept EVENFLOW_REALTIME {
        if (track.chain.needs_rounds()) {
            if (!track.block.sound_ready) {
                track.render_sound(bus.inputs, frames, fade_frames, pace);
                fill_sides(track.place, track.chain, frames, fade_frames);
                track.block.sound_ready = true;
            }
            track.chain.begin(chain_block(track, first, frames, fade_frames));
        }
    };
    for_each_track(bus, tracks_, stage, begin);
    return true;
}

bool TrackNode::has_sound() const noexcept EVENFLOW_REALTIME
{
    if (!playing.player.idle() || !clip_delay.drained() || takes_in_sound(place)
        || playing.hardware.sounds(hardware_input, hears_hardware())) {
        return true;
    }
    for (const SendNode* first : {place.first_send, place.first_sidechain}) {
        for (const SendNode* send = first; send != nullptr; send = send->next) {
            // What it starts from is not rendered yet.
            if (!send->hears_own_input() && send->sounds()) {
                return true;
            }
        }
    }
    return false;
}

void TrackNode::aim_shares() noexcept EVENFLOW_REALTIME
{
    playing.input_share.set_target(block.input_heard ? 1.0 : 0.0, block.ramp_frames);
    playing.clip_share.set_target(block.clip_open && !block.clips_rest ? 1.0 : 0.0,
                                  block.ramp_frames);
    playing.hardware.follow(hardware_input, hears_hardware(), block.ramp_frames);
}

void TrackNode::skip_sound(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    aim_shares();
    playing.input_share.advance(frames);
    playing.clip_share.advance(frames);
    playing.hardware.skip(frames);
    clip_delay.skip(frames);
    for (SendNode* send = place.first_send; send != nullptr; send = send->next) {
        send->skip(frames, fade_frames);
    }
}

void TrackNode::render_sound(const DeviceInputs& inputs, std::size_t frames,
                             std::size_t fade_frames,
                             const Pace& pace) noexcept EVENFLOW_REALTIME
{
    double* const left = block.out_left.data();
    double* const right = block.out_right.data();
    std::fill_n(left, frames, 0.0);
    std::fill_n(right, frames, 0.0);
    aim_shares();
    const auto is_whole = [](const GainRamp& share) noexcept EVENFLOW_REALTIME {
        return share.settled() && share.value() == 1.0;
    };
    if (!sums_tracks(kind)) {
        playing.player.render_audio(all_clips(), left, right, frames, fade_frames, pace);
        clip_delay.process({left, right}, frames, fade_frames);
        if (!is_whole(playing.clip_share)) {
            for (std::size_t n = 0; n < frames; ++n) {
                const double by = playing.clip_share.next();
                left[n] *= by;
                right[n] *= by;
            }
        }
    }
    playing.hardware.add_to(left, right, inputs, frames);
    const auto take_in = [&](double* to_left, double* to_right) noexcept EVENFLOW_REALTIME {
        add_inputs(place, to_left, to_right, frames);
        for (SendNode* send = place.first_send; send != nullptr; send = send->next) {
            send->add_to(to_left, to_right, frames, fade_frames);
        }
    };
    const bool recorded = block.brought[0] != nullptr;
    if (is_whole(playing.input_share) && !recorded) {
        take_in(left, right);
        return;
    }
    double* const in_left = block.in_left.data();
    double* const in_right = block.in_right.data();
    std::fill_n(in_left, frames, 0.0);
    std::fill_n(in_right, frames, 0.0);
    take_in(in_left, in_right);
    if (recorded) {
        for (std::size_t n = 0; n < frames; ++n) {
            block.brought[0][inputs.first + n] = static_cast<float>(in_left[n]);
            block.brought[1][inputs.first + n] = static_cast<float>(in_right[n]);
        }
    }
    for (std::size_t n = 0; n < frames; ++n) {
        const double by = playing.input_share.next();
        left[n] += by * in_left[n];
        right[n] += by * in_right[n];
    }
}

std::size_t RenderGraph::steps_left(std::span<Stretcher*> into) const noexcept EVENFLOW_REALTIME
{
    std::size_t count = 0;
    for (const TrackNode& track : tracks_) {
        count += track.playing.player.steps_left(into.subspan(count));
    }
    return count;
}

void RenderGraph::begin_midi() noexcept EVENFLOW_REALTIME
{
    for (const TrackInstrument& each : instruments_) {
        each.notes->begin_block();
    }
    for (const HardwareSender& each : hardware_senders_) {
        each.notes->begin_block();
    }
}

void RenderGraph::send_hardware(std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME
{
    std::size_t on = 0;
    for (const HardwareSender& each : hardware_senders_) {
        if (each.device->enabled) {
            hardware_ways_[on++] = each.way;
        }
    }
    hardware_notes_.end_others(std::span<const HardwareWay>(hardware_ways_).first(on), ports);
    for (const HardwareSender& each : hardware_senders_) {
        if (each.device->take_cleared()) {
            hardware_notes_.clear(each.way, ports);
        }
        hardware_notes_.send(each.way, each.notes->events(), ports);
    }
}

namespace {

struct Tuned {
    std::uint8_t pitch = 0;
    double tune = 0.0; // how far above it, in semitones
};
Tuned nearest_note(double pitch) noexcept EVENFLOW_REALTIME
{
    const auto nearest = static_cast<std::uint8_t>(std::lround(pitch));
    // Nothing hears a hundredth of a cent: that is rounding.
    const double off = pitch - nearest;
    return {.pitch = nearest, .tune = std::abs(off) > 1.0e-4 ? off : 0.0};
}

} // namespace

void RenderGraph::render_midi(const TransportBlock& block, std::span<const LiveMidiEvent> live,
                              TrackId selected, std::span<MidiBuffer* const> ports,
                              std::span<const TrackInstrument> instruments) noexcept
    EVENFLOW_REALTIME
{
    dealing_ = {.block = &block,
                .live = live,
                .selected = selected,
                .ports = ports,
                .instruments = instruments};
    for (TrackNode* const node : note_order_) {
        if (node->late_notes) {
            node->late_notes->dealt = false;
            node->late_notes->tape.begin_block();
            node->notes_sent.begin_block();
            if (!replaced_) {
                continue;
            }
        }
        deal_notes(*node);
    }
    for (const auto& heard : heard_notes_) {
        heard->dealt = false;
        if (replaced_) {
            end_all_heard(*heard, instruments);
        } else if (heard->needs.empty()) {
            deal_heard(*heard);
        }
    }
}

void RenderGraph::play_heard(HeardNotes& notes, HeardNotes::From& from, std::uint32_t frame,
                             std::uint8_t pitch, std::uint8_t velocity, double tune) noexcept
    EVENFLOW_REALTIME
{
    if (from.held[pitch]) {
        end_heard(notes, from, frame, pitch, notes.instruments);
    }
    from.held.set(pitch);
    if (notes.module) {
        destinations_.note_on(*notes.module, frame, pitch, velocity, tune);
        return;
    }
    for (const TrackInstrument& each : notes.instruments) {
        if (const std::uint8_t passed = velocity_past(each.through, pitch, velocity)) {
            // One that has no room leaves it out, and then its end does nothing.
            (void)each.notes->note_on(from.player, 0, pitch, passed, frame, std::nullopt, tune);
        }
    }
    for (const TrackVoices& each : notes.voices) {
        if (const std::uint8_t passed = velocity_past(each.through, pitch, velocity)) {
            each.note_on(pitch, passed, frame, NoteVoices::Place{.tune = tune});
        }
    }
}

void RenderGraph::end_heard(const HeardNotes& notes, HeardNotes::From& from, std::uint32_t frame,
                            std::uint8_t pitch,
                            std::span<const TrackInstrument> instruments) noexcept
    EVENFLOW_REALTIME
{
    if (!from.held[pitch]) {
        return;
    }
    from.held.reset(pitch);
    if (notes.module) {
        destinations_.note_off(*notes.module, frame, pitch);
        return;
    }
    for (const TrackInstrument& each : instruments) {
        each.notes->note_off(from.player, 0, pitch, frame);
    }
    for (const TrackVoices& each : notes.voices) {
        each.note_off(pitch, frame);
    }
}

void RenderGraph::end_all_heard(HeardNotes& notes,
                                std::span<const TrackInstrument> instruments) noexcept
    EVENFLOW_REALTIME
{
    for (HeardNotes::From& from : notes.from) {
        for (std::size_t pitch = 0; from.held.any() && pitch < from.held.size(); ++pitch) {
            end_heard(notes, from, 0, static_cast<std::uint8_t>(pitch), instruments);
        }
    }
}

void RenderGraph::deal_heard(HeardNotes& notes) noexcept EVENFLOW_REALTIME
{
    if (std::exchange(notes.dealt, true)) {
        return;
    }
    for (std::size_t pitch = 0; notes.ended.any() && pitch < notes.ended.size(); ++pitch) {
        if (notes.ended[pitch]) {
            notes.ended.reset(pitch);
            for (const TrackVoices& each : notes.voices) {
                each.note_off(static_cast<std::uint8_t>(pitch), 0);
            }
        }
    }
    for (HeardNotes::From& from : notes.from) {
        if (from.track == nullptr) {
            destinations_.take_notes(
                from.made, dealing_.block->frames(),
                [&](std::uint32_t at, const CvNoteEvent& event) noexcept EVENFLOW_REALTIME {
                    const Tuned note = nearest_note(event.pitch);
                    if (event.starts()) {
                        play_heard(notes, from, at, note.pitch, event.velocity, note.tune);
                    } else {
                        end_heard(notes, from, at, note.pitch, notes.instruments);
                    }
                });
            continue;
        }
        if (from.track->late_notes) {
            from.track->late_notes->feed();
        }
        for (const LiveMidiEvent& event : from.track->notes_sent.events()) {
            if (event.message.is_note_on() && event.message.data2 != 0) {
                play_heard(notes, from, event.frame, event.message.data1, event.message.data2,
                           event.tune);
            } else if (event.message.is_note_on() || event.message.is_note_off()) {
                end_heard(notes, from, event.frame, event.message.data1, notes.instruments);
            }
        }
    }
}

void RenderGraph::deal_late(LateNotes& notes) noexcept EVENFLOW_REALTIME
{
    TrackNode& track = notes.track;
    if (!std::exchange(notes.due, false)) {
        return;
    }
    if (track.notes_from != nullptr && track.notes_from->late_notes) {
        track.notes_from->late_notes->feed();
    }
    if (!std::exchange(notes.dealt, true)) {
        for (std::size_t pitch = 0; notes.ended.any() && pitch < notes.ended.size(); ++pitch) {
            if (notes.ended[pitch]) {
                notes.ended.reset(pitch);
                notes.tape.note_off(static_cast<std::uint8_t>(pitch), 0);
            }
        }
        for (LateNotes::Made& made : notes.made) {
            destinations_.take_notes(
                made.notes, dealing_.block->frames(),
                [&notes, &made](std::uint32_t frame, const CvNoteEvent& event) noexcept
                EVENFLOW_REALTIME {
                    const auto [pitch, tune] = nearest_note(event.pitch);
                    if (event.starts()) {
                        made.held.set(pitch);
                        notes.tape.note_on(pitch, event.velocity, frame, {.tune = tune});
                    } else if (made.held[pitch]) {
                        made.held.reset(pitch);
                        if (!notes.sounds(pitch)) { // by another of them
                            notes.tape.note_off(pitch, frame);
                        }
                    }
                });
        }
        deal_notes(track);
    }
    destinations_.hear_voices(track.playing.voices);
    for (const GateLink& link : gates_) {
        if (link.of_notes && link.track == &track) {
            press_gate(link, run_from_, block_frames_);
        }
    }
}

void RenderGraph::deal_notes(TrackNode& track) noexcept EVENFLOW_REALTIME
{
    const TransportBlock& block = *dealing_.block;
    const std::span<const TrackInstrument> instruments = dealing_.instruments;
    for (const TrackVoices& each : track.pitch_gate_voices) {
        each.begin_block();
    }
    track.notes_sent.begin_block();
    if (track.kind == TrackKind::midi) {
        // What sounded in the block before keeps its voices (VOX-7).
        NoteVoices& voices = track.playing.voices;
        std::bitset<NoteVoices::count> known;
        std::bitset<NoteVoices::count> plays;
        for (const TrackInstrument& each : instruments) {
            each.notes->follow(track.id, voices, known, plays);
        }
        voices.end_block(static_cast<double>(block.frames())
                             * modulation_time_.seconds_per_frame,
                         (destinations_.sounding(voices) & ~known) | plays);
        track.playing.voices.begin_block();
    }
    const NoteOutputs out{.ports = dealing_.ports,
                          .instruments = instruments,
                          .pitch_gates = track.pitch_gate_voices,
                          .tape = &track.notes_sent,
                          .voices = replaced_ ? nullptr : &track.playing.voices};
    if (replaced_) {
        // The notes of a track the edit removed end where they were sent.
        track.playing.notes.end_all(out);
        return;
    }
    // Another track's notes are heard whichever track is selected.
    const bool monitored = track.midi_monitor == InputMonitor::on
                           || (track.midi_monitor == InputMonitor::automatic
                               && (track.notes_from != nullptr || track.id == dealing_.selected
                                   || track.armed.load(std::memory_order_relaxed)));
    track.block.hears_notes = monitored;
    const HeardMidi heard = monitored ? track.midi_input : HeardMidi{};
    if (!(heard == track.playing.hearing)) {
        // The end of a note it has started hearing may not come any more.
        track.playing.notes.end_all_of(NoteSource::input, out);
        track.playing.notes.rest_controllers_of(NoteSource::input, out);
        track.playing.hearing = heard;
    }
    const bool made = track.late_notes && !track.late_notes->made.empty();
    if (std::exchange(track.playing.has_made_notes, made) && !made) {
        track.playing.notes.end_all_of(NoteSource::made, out); // nor of one that CV made
    }
    const LiveNotes notes_in(track.notes_from != nullptr ? track.notes_from->notes_sent.events()
                                                         : dealing_.live,
                             heard);
    track.playing.waiting.set_delay(track.input_latency);
    BlockNotes sent(track.playing.notes, track.playing.previews, notes_in,
                    made ? track.late_notes->tape.events() : std::span<const LiveMidiEvent>{},
                    track.midi_destination, out, track.block.clips_rest, track.playing.waiting);
    if (track.kind == TrackKind::midi) {
        track.playing.player.render_midi(block, track.all_clips(), sent);
    }
    sent.finish(block.frames());
}

void RenderGraph::silence_midi(std::span<MidiBuffer* const> ports,
                               std::span<const TrackInstrument> instruments) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        track.playing.notes.end_all(NoteOutputs{.ports = ports,
                                                .instruments = instruments,
                                                .pitch_gates = track.pitch_gate_voices});
        if (track.kind == TrackKind::midi) {
            track.playing.player.forget();
        }
        track.playing.previews = {};
        track.playing.waiting.clear();
        track.playing.voices.clear();
        for (const TrackVoices& each : track.pitch_gate_voices) {
            each.voices->silence();
        }
    }
    hardware_notes_.end_all(ports);
    // Their ends are not among the notes that a track sent.
    for (const GateLink& link : gates_) {
        destinations_.let_go_all(link.source);
    }
    for (const auto& heard : heard_notes_) {
        if (heard->module) {
            destinations_.end_notes(*heard->module);
            for (HeardNotes::From& from : heard->from) {
                from.held.reset();
            }
        } else {
            end_all_heard(*heard, instruments);
        }
    }
}

namespace {
// At least one frame, so that a pulse is never lost.
std::uint32_t frames_of(double milliseconds, double seconds_per_frame) noexcept EVENFLOW_REALTIME
{
    return static_cast<std::uint32_t>(
        std::max(1.0, std::round(milliseconds * 1.0e-3 / seconds_per_frame)));
}

// Adds the clock device's high level to the frames [from, to) of `volts`.
void raise(double* volts, std::size_t from, std::size_t to) noexcept EVENFLOW_REALTIME
{
    if (volts != nullptr) {
        for (std::size_t n = from; n < to; ++n) {
            volts[n] += ClockDevice::high_volts;
        }
    }
}
} // namespace

std::uint32_t ClockNode::width_frames(double period_frames, double seconds_per_frame) const
    noexcept EVENFLOW_REALTIME
{
    if (settings.width_mode == ClockWidthMode::milliseconds) {
        return frames_of(settings.width_ms, seconds_per_frame);
    }
    return static_cast<std::uint32_t>(
        std::max(1.0, std::round(period_frames * settings.width_percent / 100.0)));
}

void ClockNode::render(const TransportBlock& transport, std::size_t first, std::size_t count,
                       double seconds_per_frame, double* clock, double* reset,
                       double* run) noexcept EVENFLOW_REALTIME
{
    if (!transport.playing()) {
        playing = {}; // 0 V at once (CV-33)
        return;
    }
    // Where in these frames playing starts (SYNC-12).
    const std::size_t lead_in = std::max<std::size_t>(transport.lead_in(), first) - first;
    if (lead_in >= count) {
        playing = {};
        return;
    }
    if (lead_in > 0) {
        playing = {};
    }
    render_pulses(transport, first, count, seconds_per_frame, clock);
    const bool starts = transport.starts() && transport.lead_in() >= first;
    render_reset(starts, lead_in, count, seconds_per_frame, reset);
    raise(run, lead_in, count);
}

void ClockNode::render_reset(bool starts, std::size_t from, std::size_t count,
                             double seconds_per_frame, double* volts) noexcept EVENFLOW_REALTIME
{
    std::size_t rise = from;
    if (starts) {
        // One still high drops for a frame first, so that this one rises too.
        rise += playing.reset_left > 0 ? 1 : 0;
        playing.reset_left = frames_of(settings.reset_width_ms, seconds_per_frame);
    }
    const std::size_t to = std::min<std::size_t>(from + playing.reset_left, count);
    raise(volts, rise, to);
    playing.reset_left -= static_cast<std::uint32_t>(to - from);
}

void ClockNode::render_pulses(const TransportBlock& transport, std::size_t first,
                              std::size_t count, double seconds_per_frame,
                              double* volts) noexcept EVENFLOW_REALTIME
{
    const Tick per_pulse = ticks_per_quarter_note / settings.pulses_per_quarter;
    const double period_frames = static_cast<double>(per_pulse) / transport.rate().ticks_per_sample();
    std::size_t at = first;
    if (transport.starts() && playing.high_left > 0 && count > 0) {
        // The place has changed under one still high: it is over, and a pulse there rises a
        // frame late, as a reset does.
        playing.high_left = 0;
        at = first + 1;
    }
    // The pulse in progress runs up to frame `until`, leaving the frame before
    // the next pulse low.
    const auto run_to = [&](std::size_t until, bool before_pulse) {
        const std::size_t room = until - at;
        const std::size_t high = std::min<std::size_t>(
            playing.high_left, before_pulse && room > 0 ? room - 1 : room);
        raise(volts, at - first, at - first + high);
        playing.high_left -= static_cast<std::uint32_t>(std::min<std::size_t>(playing.high_left,
                                                                              room));
        at = until;
    };
    const std::size_t end = first + count;
    Tick pulse = (transport.first_tick() + per_pulse - 1) / per_pulse * per_pulse;
    for (; pulse < transport.end_tick(); pulse += per_pulse) {
        const std::size_t start = transport.sample_offset(pulse);
        if (start < first) {
            continue; // in an earlier chunk of this block
        }
        if (start >= end) {
            break;
        }
        if (start > at) {
            run_to(start, true);
        }
        playing.high_left = width_frames(period_frames, seconds_per_frame);
    }
    // A pulse on the very next frame, in the next chunk or block, needs the last
    // frame here low: a faster tempo can bring it on before this one's width is up.
    const std::int64_t next = transport.rate().samples_until(transport.start(), pulse);
    run_to(end, next == static_cast<std::int64_t>(end));
}

void RenderGraph::add_voice_pitch(const NoteVoices& voices, PitchGateNode::Rendered& voice,
                                  const PitchTable& table, double* volts, std::size_t count) noexcept EVENFLOW_REALTIME
{
    const std::uint64_t track = voices.track();
    double added = 0.0;
    for (std::size_t n = 0; n < count; ++n) {
        const NoteVoices::Place& played = voice.played[n];
        if (played.began == 0) {
            // No note yet, or one without a voice: what all have.
            added = destinations_.at(voice.added_pitch).at(n);
        } else {
            const double shared = destinations_.without_voices(voice.added_pitch, track, n);
            if (voices.voice(played.voice).began == played.began) {
                added = destinations_.voice_at(voice.added_pitch, track, played.voice, n);
                voice.kept = added - shared;
            } else {
                added = std::clamp(shared + voice.kept, -VoicePitchDestination::max_semitones,
                                   VoicePitchDestination::max_semitones);
            }
        }
        const double asked = voice.pitch_volts[n] + added / 12.0;
        volts[n] += asked + table.added_at(asked);
    }
    destinations_.show(voice.added_pitch, added);
}

void RenderGraph::render_cv(const TransportBlock& transport, std::span<float* const> outputs,
                            std::size_t first, std::size_t count,
                            double seconds_per_frame) noexcept EVENFLOW_REALTIME
{
    for (CvLine& line : cv_lines_) {
        if (line.dynamic) {
            std::fill_n(line.scratch.data(), count, 0.0);
            line.level_clipped = false;
        }
    }
    for (TrackNode& track : tracks_) {
        for (TrackNode::CvLane& lane : track.cv_lanes) {
            std::fill_n(lane.scratch.data(), count, 0.0);
        }
    }
    for (TrackNode& track : tracks_) {
        // A track with a delay of its own sends to its lanes (TRK-30).
        const auto scratch = [this, &track](std::ptrdiff_t line, bool of_notes,
                                            bool at_once = false) noexcept
                                 EVENFLOW_REALTIME -> double* {
            if (line == PitchGateNode::no_line) {
                return nullptr;
            }
            const auto index = static_cast<std::size_t>(line);
            for (TrackNode::CvLane& lane : track.cv_lanes) {
                if (lane.line == index && lane.of_notes == of_notes && lane.at_once == at_once) {
                    return lane.scratch.data();
                }
            }
            return cv_lines_[index].scratch.data();
        };
        for (ClockNode& clock : track.clocks) {
            clock.render(transport, first, count, seconds_per_frame, scratch(clock.line, false),
                         scratch(clock.reset_line, false), scratch(clock.run_line, false));
        }
        for (const std::unique_ptr<PitchGateNode>& device : track.pitch_gates) {
            PitchGateNode& node = *device;
            const bool at_once = node.settings.audio_input.has_value();
            for (std::size_t v = 0; v < node.rendered.size(); ++v) {
                const PitchGateNode::VoiceLines& lines = node.lines[v];
                PitchGateNode::Rendered& voice = node.rendered[v];
                if (double* const volts = scratch(lines.pitch, true, at_once)) {
                    if (destinations_.hears_voices(voice.added_pitch)) {
                        add_voice_pitch(track.playing.voices, voice, node.tables[v], volts,
                                        count);
                    } else {
                        const DestinationBlock added = destinations_.at(voice.added_pitch);
                        for (std::size_t n = 0; n < count; ++n) {
                            const double asked = voice.pitch_volts[n] + added.at(n) / 12.0;
                            volts[n] += asked + node.tables[v].added_at(asked);
                        }
                    }
                }
                if (double* const volts = scratch(lines.gate, true, at_once)) {
                    for (std::size_t n = 0; n < count; ++n) {
                        volts[n] += voice.gate[n] * node.settings.gate_volts;
                    }
                }
                if (double* const volts = scratch(lines.velocity, true, at_once)) {
                    for (std::size_t n = 0; n < count; ++n) {
                        volts[n] += voice.velocity[n] * node.settings.velocity_max_volts;
                    }
                }
            }
        }
    }
    // The devices' voltages leave with the audio of their musical time (CV-6).
    for (CvLine& line : cv_lines_) {
        if (line.dynamic) {
            line.delay.process(line.scratch.data(), count);
        }
    }
    for (TrackNode& track : tracks_) {
        for (TrackNode::CvLane& lane : track.cv_lanes) {
            lane.delay.process(lane.scratch.data(), count);
            CvLine& line = cv_lines_[lane.line];
            for (std::size_t n = 0; n < count; ++n) {
                line.scratch[n] += lane.scratch[n];
            }
        }
    }
    // The CV levels, whose modulation is already as late, add to them.
    for (const CvLevelNode& node : cv_levels_) {
        CvLine& line = cv_lines_[node.line];
        if (line.dynamic) {
            const DestinationBlock level = destinations_.at(node.level);
            for (std::size_t n = 0; n < count; ++n) {
                line.scratch[n] += level.at(n);
            }
            line.level_clipped = line.level_clipped || level.clamped;
        }
    }
    // Then through each line's calibration, span and clamp (CV-3, CV-4, CV-5).
    const auto hold = static_cast<std::size_t>(clip_seconds / seconds_per_frame);
    for (CvLine& line : cv_lines_) {
        if (!line.dynamic) {
            continue;
        }
        // Modulation that asks for more than the span is clamped before it
        // gets here (MOD-1), and the output shows that too (CV-4).
        bool clipped_any = line.level_clipped && !line.test_volts;
        float* const output = line.channel < outputs.size() ? outputs[line.channel] + first : nullptr;
        for (std::size_t n = 0; n < count; ++n) {
            bool clipped = false;
            const float sample = line.sample_for(line.scratch[n], clipped);
            clipped_any = clipped_any || clipped;
            if (output != nullptr) {
                output[n] = sample;
            }
            if (n + 1 == count) {
                line.playing.dynamic_sample.publish(sample);
            }
        }
        std::size_t& left = line.playing.clip_hold;
        left = clipped_any ? hold : left - std::min(left, count);
        line.playing.dynamic_clipping.publish(left > 0);
    }
}

void RenderGraph::apply_main_volume(double* left, double* right, double* click,
                                    std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const DestinationBlock volume = destinations_.at(main_.volume);
    for (std::size_t n = 0; n < frames; ++n) {
        const double gain = volume.at(n);
        left[n] *= gain;
        right[n] *= gain;
        if (click != nullptr) {
            click[n] *= gain;
        }
    }
}

namespace {

// What clips with no media play (AUD-50): about a second of silence. Every
// graph shares the one buffer, because a playing clip goes on through an edit
// only if the new graph holds the same audio for it (AudioPlayer::follow()).
const std::shared_ptr<const AudioData>& offline_silence()
{
    static const auto silence = std::make_shared<const AudioData>(
        48'000, std::vector<std::vector<float>>(1, std::vector<float>(48'000)));
    return silence;
}

// One function out of several, for std::visit.
template <typename... Functions>
struct Overloaded : Functions... {
    using Functions::operator()...;
};
template <typename... Functions>
Overloaded(Functions...) -> Overloaded<Functions...>;

} // namespace

StackNode RenderGraph::stack_node(const StackDevice& device, double sample_rate)
{
    StackNode stack;
    stack.id = device.id;
    stack.enabled = device.enabled;
    stack.is_instrument = device.role == StackRole::instrument;
    stack.meter_slot_frames = LevelMeter::slot_frames_for(sample_rate);
    stack.rest_after =
        static_cast<std::size_t>(std::llround(sample_rate * StackNode::rest_after_seconds));
    stack.selector = destinations_.add(LayerSelectorDestination{device.id},
                                       DestinationRange::layer_selector());
    stack.selector_value = std::make_unique<std::atomic<double>>(device.selector);
    destinations_.set_base(stack.selector, device.selector);
    for (const Layer& layer : device.layers) {
        auto node = std::make_unique<LayerNode>();
        node->id = layer.id;
        node->zones = layer.zones;
        node->selector = layer.selector;
        const auto setting = [&](LayerSetting which, const DestinationRange& range) {
            return destinations_.add(LayerSettingDestination{layer.id, which}, range);
        };
        node->volume = setting(LayerSetting::volume, DestinationRange::volume());
        node->pan = setting(LayerSetting::pan, DestinationRange::pan());
        node->mute = setting(LayerSetting::mute, DestinationRange::mute());
        node->strip.follow(destinations_, node->volume, node->pan, node->mute,
                           StripGains::Pan::balance);
        node->gain.store(db_to_gain(layer.strip.volume_db), std::memory_order_relaxed);
        node->pan_value.store(layer.strip.pan, std::memory_order_relaxed);
        node->muted.store(layer.strip.mute, std::memory_order_relaxed);
        node->solo.store(layer.strip.solo, std::memory_order_relaxed);
        destinations_.set_base(node->volume, db_to_gain(layer.strip.volume_db));
        destinations_.set_base(node->pan, layer.strip.pan);
        destinations_.set_base(node->mute, layer.strip.mute ? 1.0 : 0.0);
        stack.layers.push_back(std::move(node));
    }
    return stack;
}

Chain::DeviceLevel* RenderGraph::find_level(DeviceId id) noexcept
{
    if (Chain::DeviceLevel* const found = main_.chain.level_of(id)) {
        return found;
    }
    for (TrackNode& track : tracks_) {
        if (Chain::DeviceLevel* const found = track.chain.level_of(id)) {
            return found;
        }
    }
    return nullptr;
}

LayerNode* RenderGraph::find_layer(LayerId id) noexcept
{
    if (LayerNode* const found = main_.chain.layer(id)) {
        return found;
    }
    for (TrackNode& track : tracks_) {
        if (LayerNode* const found = track.chain.layer(id)) {
            return found;
        }
    }
    return nullptr;
}

namespace {

// What plays from a recording into a Slot until its clip is in the Project.
ClipNode recording_node(const std::shared_ptr<SlotRecording>& recording,
                        const LaunchQuantization& quantization)
{
    ClipNode node;
    node.id = recording->wanted().clip;
    node.launch_quantization = quantization;
    if (recording->has_sound()) {
        AudioClipNode sound;
        sound.audio = recording->head();
        sound.settings.stretch = &recording->plan(); // the node keeps that
        node.content = std::move(sound);
    } else {
        node.content = MidiClipNode{.notes = recording->notes,
                                    .controllers = recording->controllers,
                                    .loop = true,
                                    .open_loop_end = &recording->loop_end()};
    }
    node.recording = recording;
    return node;
}

} // namespace

RenderGraph::RenderGraph(const Project& project, const AudioSelector& select,
                         std::span<const CvOutput> cv_outputs,
                         std::span<const MidiOutputPort> midi_ports,
                         std::span<const MidiInputPort> midi_inputs, double sample_rate,
                         const PluginResolver& resolve, const StretcherSelector& stretchers,
                         std::span<const HardwareOutput> hardware,
                         std::span<const ModulationDestination> by_hand,
                         std::span<const HardwareInput> hardware_inputs,
                         std::span<const std::shared_ptr<SlotRecording>> recordings,
                         std::span<const TrackId> live, std::span<const CvInput> cv_inputs,
                         std::span<const Outboard> outboards, std::int32_t click_output,
                         std::span<const Outboard> all_outboards)
    : tracks_(project.tracks().size()),
      cv_lines_(cv_outputs.size()),
      hardware_(hardware.size()),
      sample_rate_(sample_rate > 0.0 ? sample_rate : 48000.0),
      project_quantization_(project.launch_quantization())
{
    destinations_.set_cv_inputs(cv_inputs);
    song_ = project.tempo_map();
    range_ = project.loop_range();
    if (project.loops()) {
        loop_ = range_;
    }
    for (const Scene& scene : project.scenes()) {
        scenes_.push_back(SceneNode{.id = scene.id,
                                    .tempo = scene.tempo,
                                    .time_signature = scene.time_signature,
                                    .entries = {}});
    }
    const auto frames_of = [&](double milliseconds) {
        return std::int64_t{std::llround(milliseconds * sample_rate / 1000.0)};
    };
    for (const MidiOutputPort& port : midi_ports) {
        midi_outputs_.push_back({.sends_clock = port.sync,
                                 .used = port.sync,
                                 .offset = frames_of(port.offset_ms)});
    }
    for (const MidiInputPort& port : midi_inputs) {
        if (port.sync) {
            clock_source_.midi_input = midi_input_delays_.size();
            clock_offset_ = frames_of(port.offset_ms);
        }
        midi_inputs_early_.push_back(std::max<std::int64_t>(0, -frames_of(port.offset_ms)));
        midi_input_delays_.push_back(
            static_cast<std::size_t>(std::max<std::int64_t>(0, frames_of(port.offset_ms))));
    }
    for (std::size_t n = 0; n < hardware.size(); ++n) {
        hardware_[n].left = hardware[n].left;
        hardware_[n].right = hardware[n].right;
    }
    // Where a track's sound goes, as the Project has it (TRK-20).
    const auto way_out = [&](const Track& track, const TrackNode* group) {
        switch (track.audio_output.kind) {
        case AudioOutput::Kind::main_or_group:
            break;
        case AudioOutput::Kind::hardware: {
            const auto found =
                std::ranges::find(hardware, track.audio_output.hardware, &HardwareOutput::name);
            return found != hardware.end()
                       ? WayOut{.to = WayOut::To::hardware, .track = {}, .channel = found->left}
                       : WayOut{.to = WayOut::To::nowhere, .track = {}, .channel = 0};
        }
        case AudioOutput::Kind::track:
            return WayOut{.to = WayOut::To::track, .track = track.audio_output.track, .channel = 0};
        case AudioOutput::Kind::sends_only:
            return WayOut{.to = WayOut::To::nowhere, .track = {}, .channel = 0};
        }
        return group != nullptr ? WayOut{.to = WayOut::To::track, .track = group->id, .channel = 0}
                                : WayOut{};
    };
    for (std::size_t n = 0; n < cv_outputs.size(); ++n) {
        const CvOutput& output = cv_outputs[n];
        CvLine& line = cv_lines_[n];
        line.name = output.name;
        line.channel = output.channel;
        line.span_volts = output.span_volts;
        line.calibration = output.calibration;
        line.test_volts = output.test_volts;
    }
    // The CV line a device's output is, or no_line if it names none of the
    // audio device's CV outputs: what the device sends there is then not sent.
    const auto line_of = [&](const std::optional<std::string>& name) {
        const auto found = name ? std::ranges::find(cv_outputs, *name, &CvOutput::name)
                                : cv_outputs.end();
        return found == cv_outputs.end() ? PitchGateNode::no_line
                                         : static_cast<std::ptrdiff_t>(found - cv_outputs.begin());
    };
    // The same for a device that changes the voltage as it plays.
    const auto dynamic_line_of = [&](const std::optional<std::string>& name) {
        const std::ptrdiff_t line = line_of(name);
        if (line != PitchGateNode::no_line) {
            cv_lines_[static_cast<std::size_t>(line)].dynamic = true;
        }
        return line;
    };
    const auto resolved = [&](const PluginDevice& device) {
        return resolve ? resolve(device) : ResolvedPlugin{};
    };
    std::size_t next = 0;
    // The plugins' parameters are Destinations only where something moves them.
    std::vector<AutomationLane> curves = project.lanes();
    for (const Track& track : project.tracks()) {
        for (const Slot& slot : track.slots) {
            if (slot.empty()) {
                continue;
            }
            for (const ClipAutomation& automation :
                 slot.clip->automation) {
                curves.push_back(automation.curve);
            }
        }
    }
    for (const ModulationDestination& destination : by_hand) {
        curves.emplace_back(destination, AutomationPoints{{}});
    }
    link_late_notes(project);
    link_heard_notes(project);
    // Where a Hardware Device is joined, and how long the way there and back is. The way of
    // an Outboard that has its output is that one's (HWD-10).
    const auto hardware_link = [&](const EffectDevice& device, const Device& sends) {
        HardwareLink link;
        const EffectType& type = effect_type(device.effect);
        // An effect is nowhere without both.
        if (!type.hardware || !device.cables.input
            || (!type.instrument && !device.cables.output)) {
            return link;
        }
        if (const auto output = std::ranges::find(hardware, device.cables.output.value_or(""),
                                                  &HardwareOutput::name);
            output != hardware.end()) {
            link.output = InputChannels{.left = output->left, .right = output->right};
        }
        std::int64_t trip = 0;
        if (const auto input =
                std::ranges::find(hardware_inputs, *device.cables.input, &HardwareInput::name);
            input != hardware_inputs.end()) {
            link.input = InputChannels{.left = input->left, .right = input->right};
            trip = input->trip_frames;
        } else {
            // While it is not there, as late as any is (HWD-11).
            for (const HardwareInput& each : hardware_inputs) {
                trip = std::max(trip, each.trip_frames);
            }
        }
        trip += std::llround(device.values[*type.setting("time")] * sample_rate / 1000.0);
        if (const Outboard* const of = outboard_of(sends, all_outboards, cv_outputs, hardware)) {
            trip = of->trip_frames;
        }
        link.latency = static_cast<std::size_t>(std::max<std::int64_t>(0, trip));
        return link;
    };
    for (const Track& track : project.tracks()) {
        TrackNode& node = tracks_[next++];
        node.id = track.id;
        node.own_delay = track.delay.frames(sample_rate);
        node.volume = destinations_.add(TrackVolumeDestination{track.id},
                                        DestinationRange::volume());
        node.pan = destinations_.add(TrackPanDestination{track.id}, DestinationRange::pan());
        node.mute = destinations_.add(TrackMuteDestination{track.id}, DestinationRange::mute());
        node.strip.follow(destinations_, node.volume, node.pan, node.mute);
        // One that is at -inf and stays there is not there at all (SEND-7).
        std::vector<TrackId> sent_to;
        for (const Send& send : track.sends) {
            const ModulationDestination level = SendLevelDestination{track.id, send.to};
            if (send.level_db > MixerStrip::min_volume_db
                || std::ranges::find(project.amounts(), level, &ModulationAmount::destination)
                       != project.amounts().end()
                || std::ranges::find(curves, level, &AutomationLane::destination)
                       != curves.end()) {
                sent_to.push_back(send.to);
            }
        }
        // The Audio Tracks that take it in (TRK-23).
        std::vector<const Track*> takers;
        for (const Track& taker : project.tracks()) {
            if (taker.audio_input.track == track.id) {
                takers.push_back(&taker);
            }
        }
        // The devices that listen to it (SIDE-1), and whose they are.
        struct Listener {
            DeviceId device{};
            TapPoint tap{};
            TrackId owner{};
        };
        std::vector<Listener> listeners;
        const auto add_listeners = [&](const Track& owner) {
            if (!owner.has_sound()) {
                return; // it has no chain
            }
            for_each_device(owner.devices, [&](const Device& device) {
                const Sidechain* const sidechain = engine::sidechain_of(device);
                if (sidechain != nullptr && sidechain->source == track.id) {
                    listeners.push_back(
                        {.device = id_of(device), .tap = sidechain->tap, .owner = owner.id});
                }
            });
        };
        std::ranges::for_each(project.tracks(), add_listeners);
        add_listeners(project.main());
        // What the strip does, in the time of where it is heard.
        const auto follow_strip = [&](SendNode& send) {
            // A track can listen in several places, each in its own time.
            constexpr std::uint64_t of_device = std::uint64_t{1} << 63;
            const auto reading = send.kind == SendNode::Kind::sidechain
                                     ? of_device | static_cast<std::uint64_t>(send.listener)
                                     : static_cast<std::uint64_t>(send.to);
            send.strip_readings = {destinations_.add_reading(node.volume, reading),
                                   destinations_.add_reading(node.pan, reading),
                                   destinations_.add_reading(node.mute, reading)};
            const auto [volume, pan, mute] = send.strip_readings;
            send.strip.follow(destinations_, volume, pan, mute);
        };
        node.sends =
            std::vector<SendNode>(sent_to.size() + takers.size() + listeners.size());
        for (std::size_t n = 0; n < listeners.size(); ++n) {
            SendNode& side = node.sends[sent_to.size() + takers.size() + n];
            side.kind = SendNode::Kind::sidechain;
            side.to = listeners[n].owner;
            side.listener = listeners[n].device;
            side.tap = listeners[n].tap;
            if (side.uses_strip()) {
                follow_strip(side);
            }
        }
        for (std::size_t n = 0; n < takers.size(); ++n) {
            SendNode& input = node.sends[sent_to.size() + n];
            input.to = takers[n]->id;
            input.kind = SendNode::Kind::input;
            input.tap = takers[n]->audio_input.tap;
            input.output = takers[n]->audio_input.output;
            if (input.uses_strip()) {
                follow_strip(input);
            }
        }
        for (std::size_t n = 0; n < sent_to.size(); ++n) {
            SendNode& send = node.sends[n];
            send.to = sent_to[n];
            send.values = &destinations_;
            send.level = destinations_.add(SendLevelDestination{track.id, send.to},
                                           DestinationRange::send_level());
            follow_strip(send);
        }
        node.kind = track.kind;
        node.input_monitor = track.audio_input.monitor;
        node.takes_main = track.audio_input.main;
        if (const auto input = std::ranges::find(hardware_inputs, track.audio_input.hardware,
                                                 &HardwareInput::name);
            input != hardware_inputs.end()) {
            node.hardware_input = InputChannels{.left = input->left, .right = input->right};
        }
        // It comes earlier in the Project, so it is compiled by now.
        node.group = track.group ? find(*track.group) : nullptr;
        node.output = way_out(track, node.group);
        // A MIDI Track without an Instrument has no audio to put through an effect.
        const bool has_audio = track.has_sound();
        // The chain, in order. Every kind of Device is compiled here: one that
        // is missing does not build.
        // The chain that audio devices go in: the track's, or a Layer's (STK-1).
        Chain* into = &node.chain;
        // The zones of the Layers it is in, the outermost first (STK-20).
        std::vector<NoteZones> through;
        std::vector<LayerId> layers;
        // Those of them that a Layer Selector may keep from playing (STK-22).
        std::vector<LayerChoice> choices;
        const auto add_plugin = [&](const PluginDevice& device) {
            if (has_audio) {
                into->add(device, resolved(device), project.amounts(), curves, destinations_);
            }
        };
        // Its notes go to a port (HWD-1), if the device has that.
        const auto add_sender = [&](const EffectDevice& device) {
            const auto port = std::ranges::find(midi_ports, device.cables.midi_port.value_or(""),
                                                &MidiOutputPort::name);
            if (!effect_type(device.effect).instrument || port == midi_ports.end()) {
                return;
            }
            into->send_notes();
            const auto place = static_cast<std::size_t>(port - midi_ports.begin());
            midi_outputs_[place].used = true;
            hardware_senders_.push_back(
                {.way = {.device = device.id,
                         .port = place,
                         .channel = static_cast<std::uint8_t>(device.cables.channel - 1)},
                 .track = node.id,
                 .in_time = device.cables.input.has_value()});
        };
        const auto add_effect = [&](const EffectDevice& device) {
            if (has_audio) {
                into->add(device, sample_rate, destinations_, hardware_link(device, device));
                add_sender(device);
            }
        };
        // It plays the track's notes in place of a plugin Instrument (CV-10).
        const auto add_pitch_gate = [&](const PitchGateDevice& device) {
            if (device.audio_input && has_audio) {
                into->add(audio_input_of(device), sample_rate, destinations_,
                          hardware_link(audio_input_of(device), device));
            }
            node.pitch_gates.push_back(std::make_unique<PitchGateNode>(device));
            PitchGateNode& pitch_gate = *node.pitch_gates.back();
            pitch_gate.choices = choices;
            // In a Layer, which others than its track may play too, they come in order there.
            if (!layers.empty()) {
                pitch_gate.waiting.prepare();
            }
            node.pitch_gate_voices.push_back(
                {.voices = &pitch_gate.voices,
                 .through = through,
                 .waiting = layers.empty() ? nullptr : &pitch_gate.waiting,
                 .layers = layers});
            DestinationValues::Needs selectors;
            for (const LayerChoice& choice : choices) {
                selectors.values.push_back(choice.selector);
            }
            if (node.late_notes) {
                pitch_gate.late.push_back(node.late_notes.get());
                selectors.add(node.late_notes->needs);
            }
            for (const auto& heard : heard_notes_) {
                const auto* const layer = std::get_if<LayerId>(&heard->input);
                if (layer != nullptr && !heard->needs.empty()
                    && std::ranges::count(layers, *layer) > 0) {
                    pitch_gate.late.push_back(heard.get());
                    selectors.add(heard->needs);
                }
            }
            for (const PitchGateVoiceOutputs& voice : device.voices) {
                pitch_gate.lines.push_back({.pitch = dynamic_line_of(voice.pitch),
                                            .gate = dynamic_line_of(voice.gate),
                                            .velocity = dynamic_line_of(voice.velocity)});
                PitchTable& table = pitch_gate.tables.emplace_back();
                if (const std::ptrdiff_t line = pitch_gate.lines.back().pitch;
                    line != PitchGateNode::no_line && voice.pitch_table) {
                    const auto& all = cv_outputs[static_cast<std::size_t>(line)].pitch_tables;
                    const auto found =
                        std::ranges::find(all, *voice.pitch_table, &PitchTable::name);
                    if (found != all.end()) {
                        table = *found;
                    }
                }
                const std::size_t v = pitch_gate.rendered.size();
                const auto source = [&](VoiceOutput output) {
                    const VoiceSource from{.device = device.id, .voice = v, .output = output};
                    return selectors.empty()
                               ? destinations_.add_source(from)
                               : destinations_.add_source(from, selectors, pitch_gate);
                };
                PitchGateNode::Rendered rendered;
                rendered.pitch_source = source(VoiceOutput::pitch);
                rendered.gate_source = source(VoiceOutput::gate);
                rendered.velocity_source = source(VoiceOutput::velocity);
                rendered.added_pitch = destinations_.add(VoicePitchDestination{device.id, v},
                                                         DestinationRange::voice_pitch());
                pitch_gate.rendered.push_back(std::move(rendered));
            }
        };
        // Those aimed at one output add their voltages, on any track (CV-20):
        // clamped once, after the sum.
        const auto add_cv_level = [&](const CvLevelDevice& device) {
            const std::ptrdiff_t found = line_of(device.output);
            if (found == PitchGateNode::no_line) {
                return;
            }
            const auto index = static_cast<std::size_t>(found);
            CvLine& line = cv_lines_[index];
            line.volts += device.level_volts;
            const DestinationValues::Index level = destinations_.add(
                CvLevelDestination{device.id}, DestinationRange::cv_level(line.span_volts));
            destinations_.set_base(level, device.level_volts);
            cv_levels_.push_back(
                {.id = device.id, .line = index, .level = level, .track_delay = node.own_delay});
        };
        const auto add_clock = [&](const ClockDevice& device) {
            node.clocks.push_back(ClockNode{.id = device.id, .settings = device});
            ClockNode& clock = node.clocks.back();
            clock.line = dynamic_line_of(device.output);
            clock.reset_line = dynamic_line_of(device.reset_output);
            clock.run_line = dynamic_line_of(device.run_output);
        };
        const auto add_devices = [&](const auto& self, const std::vector<Device>& devices) -> void {
            const auto add_stack = [&](const StackDevice& device) {
                Chain* const outer = into;
                StackNode stack = stack_node(device, sample_rate);
                for (std::size_t l = 0; l < device.layers.size(); ++l) {
                    into = &stack.layers[l]->chain;
                    through.push_back(device.layers[l].zones);
                    layers.push_back(device.layers[l].id);
                    const bool limited = device.layers[l].selector != NoteZone{};
                    if (limited) {
                        choices.push_back(
                            {.selector = stack.selector, .zone = device.layers[l].selector});
                    }
                    into->choose_by(choices);
                    self(self, device.layers[l].devices);
                    through.pop_back();
                    layers.pop_back();
                    if (limited) {
                        choices.pop_back();
                    }
                }
                into = outer;
                if (has_audio) {
                    into->add(std::move(stack));
                }
            };
            for (const Device& device : devices) {
                std::visit(Overloaded{add_plugin, add_pitch_gate, add_cv_level, add_clock,
                                      add_effect, add_stack},
                           device);
            }
        };
        add_devices(add_devices, track.devices);
        // With an Instrument, the notes are for it alone (TRK-12).
        if (instrument_position_taken(track.devices)) {
            node.midi_destination = MidiDestination{.instruments = node.id, .source = node.id};
        }
        // The lines its devices send to: its clocks through a lane of its own if it has a
        // delay (TRK-30), and what its notes make always, as those may wait before the device
        // (LAT-8).
        {
            const auto add_lane = [&](std::ptrdiff_t line, bool of_notes, bool at_once = false) {
                if (line == PitchGateNode::no_line || (!of_notes && node.own_delay == 0)
                    || std::ranges::any_of(node.cv_lanes, [&](const TrackNode::CvLane& lane) {
                           return lane.line == static_cast<std::size_t>(line)
                                  && lane.of_notes == of_notes && lane.at_once == at_once;
                       })) {
                    return;
                }
                const auto index = static_cast<std::size_t>(line);
                node.cv_lanes.push_back({.line = index,
                                         .of_notes = of_notes,
                                         .at_once = at_once,
                                         .channel = cv_lines_[index].channel,
                                         .scratch = {},
                                         .delay = {}});
            };
            for (const ClockNode& clock : node.clocks) {
                for (const std::ptrdiff_t line : {clock.line, clock.reset_line, clock.run_line}) {
                    add_lane(line, false);
                }
            }
            for (const std::unique_ptr<PitchGateNode>& device : node.pitch_gates) {
                for (const PitchGateNode::VoiceLines& lines : device->lines) {
                    for (const std::ptrdiff_t line : {lines.pitch, lines.gate, lines.velocity}) {
                        add_lane(line, true, device->settings.audio_input.has_value());
                    }
                }
            }
        }
        // What other tracks take of its plugins' further outputs (PLG-60).
        for (const SendNode& send : node.sends) {
            if (send.output) {
                node.chain.take(*send.output);
            }
        }
        if (track.midi_output && !track.midi_output->track
            && !instrument_position_taken(track.devices)) {
            // Where the track's output port is among the device's, if it is.
            const auto port = std::ranges::find(midi_ports, track.midi_output->port,
                                                &MidiOutputPort::name);
            if (port != midi_ports.end()) {
                node.midi_destination = MidiDestination{
                    .port = static_cast<std::int32_t>(port - midi_ports.begin()),
                    .channel = static_cast<std::uint8_t>(track.midi_output->channel - 1),
                    .source = track.id};
                midi_outputs_[static_cast<std::size_t>(port - midi_ports.begin())].used = true;
            }
        }
        for (std::size_t port = 0; port < midi_inputs.size(); ++port) {
            if (midi_inputs[port].track && !track.midi_input.track
                && (!track.midi_input.port || *track.midi_input.port == midi_inputs[port].name)) {
                node.midi_input.ports |= std::uint64_t{1} << port;
            }
        }
        if (track.midi_input.channel) {
            node.midi_input.channel = static_cast<std::uint8_t>(*track.midi_input.channel - 1);
        }
        node.midi_monitor = track.midi_input.monitor;
        const auto notes_of = [](const MidiClip& clip) {
            return MidiClipNode{.notes = clip.notes,
                                .controllers = clip.controllers,
                                .start = clip.start,
                                .region_end = clip.region_end(),
                                .loop = clip.loop && clip.loop_end() > clip.loop_begin(),
                                .loop_begin = clip.loop_begin(),
                                .loop_end = clip.loop_end()};
        };
        const auto audio_of = [&](const AudioClip& clip) {
            // The clip's region is in frames of its file; the audio the
            // graph plays may be at another rate.
            const auto [audio, turned] = select(clip);
            const AudioData& played = *audio;
            const auto frames_here = [&](std::size_t frames) {
                return frames_at_rate(frames, clip.audio->sample_rate(), played.sample_rate(),
                                      played.frames());
            };
            // A stretched clip plays by its Anchors, in ticks (AUD-11).
            std::shared_ptr<const StretchPlan> plan;
            if (clip.stretch && !clip.anchors.empty()) {
                const Tick end = clip.region_end_tick();
                const Tick loop_start = clip.loop_start.value_or(clip.start_tick);
                const Tick loop_length = clip.loop_length.value_or(end - loop_start);
                const bool loops = clip.loop && loop_length > 0;
                const double frame_scale = static_cast<double>(played.sample_rate())
                                           / static_cast<double>(clip.audio->sample_rate());
                StretchPlan made{
                    .stretchers = clip.stretch_mode == StretchMode::high_quality && stretchers
                                      ? stretchers(track.id,
                                                   {.scale = clip.sounding_pitch_scale(),
                                                    .preserve_formants =
                                                        clip.sounding_pitch_scale() != 1.0
                                                        && clip.preserve_formants})
                                      : nullptr,
                    .map = AnchorMap(clip.anchors,
                                     frame_scale,
                                     frames_per_tick(played.sample_rate(), clip.source_tempo),
                                     played.sample_rate()),
                    .start_tick = static_cast<double>(clip.start_tick),
                    .end_tick = static_cast<double>(end),
                    .loop = loops,
                    .loop_start_tick = static_cast<double>(loop_start),
                    .loop_end_tick = static_cast<double>(loop_start + loop_length),
                    .pitch_scale = clip.sounding_pitch_scale()};
                if (clip.stretch_mode == StretchMode::slices && made.start_tick < made.end_tick) {
                    made.slices = std::make_shared<const SlicePlan>(
                        slice(clip, made, frame_scale, played.frames(), played.sample_rate()));
                }
                plan = std::make_shared<const StretchPlan>(std::move(made));
            }
            return AudioClipNode{.audio = audio,
                                 .turned = turned,
                                 .settings = {.start = frames_here(clip.start),
                                              .end = frames_here(clip.region_end()),
                                              .gain = db_to_gain(clip.gain_db),
                                              .declick_in = clip.declick,
                                              .declick_out = clip.declick,
                                              .stretch = plan.get()},
                                 .plan = plan};
        };
        const auto add_clip = [&](const auto& clip, auto content) {
            node.clips.push_back(ClipNode{
                .id = clip.id,
                .active = clip.active,
                .launch_quantization =
                    clip.launch_quantization.value_or(project.launch_quantization()),
                .launch_mode = clip.launch_mode,
                .legato = clip.legato,
                .content = std::move(content)});
        };
        for (std::size_t scene = 0; scene < track.slots.size(); ++scene) {
            const Slot& slot = track.slots[scene];
            if (scene < scenes_.size()) {
                const bool filled = !slot.empty();
                scenes_[scene].entries.push_back(SceneEntry{
                    .track = next - 1,
                    .clip = filled           ? node.clips.size()
                            : slot.stop_mark ? SceneEntry::stop
                                             : SceneEntry::play_on});
            }
            if (slot.clip.midi()) {
                add_clip(*slot.clip.midi(), notes_of(*slot.clip.midi()));
            }
            if (slot.clip.audio() && slot.clip.audio()->offline()) {
                // A clip whose media is away plays silence (AUD-50): a
                // clip like any other, so it launches, stops and is
                // replaced as one, over a shared buffer of silence made
                // here, not on the audio thread (RT-1).
                const std::shared_ptr<const AudioData>& silence = offline_silence();
                add_clip(*slot.clip.audio(), AudioClipNode{.audio = silence,
                                                   .settings = {.start = 0,
                                                                .end = silence->frames(),
                                                                .gain = 1.0,
                                                                .declick_in = false,
                                                                .declick_out = false,
                                                                .stretch = nullptr},
                                                   .plan = nullptr});
            } else if (slot.clip.audio()) {
                add_clip(*slot.clip.audio(), audio_of(*slot.clip.audio()));
            }
        }
        // Last, for the Scenes know the others by their places.
        for (const std::shared_ptr<SlotRecording>& recording : recordings) {
            if (recording->wanted().track != track.id) {
                continue;
            }
            const auto there =
                std::ranges::find(node.clips, recording->wanted().clip, &ClipNode::id);
            if (there == node.clips.end() && !recording->in_project) {
                node.clips.push_back(recording_node(recording, project.launch_quantization()));
                holds_recordings_ = true;
            } else if (auto* const audio = there != node.clips.end()
                                               ? std::get_if<AudioClipNode>(&there->content)
                                               : nullptr) {
                audio->from_memory = recording->head().get();
            }
        }
        const std::vector<TimelineClip> joined = joined_clips(track.timeline, project.tempo_map());
        const std::vector<CrossfadedClip> crossfades = with_crossfades(joined, project.tempo_map());
        for (std::size_t n = 0; n < crossfades.size(); ++n) {
            const CrossfadedClip& crossfaded = crossfades[n];
            const TimelineClip& placed = crossfaded.clip;
            TimelineRun run;
            run.crossfade = crossfaded.over;
            run.shape = crossfaded.shape;
            run.clip.id = placed.id();
            run.start = placed.position;
            if (placed.clip.midi()) {
                run.clip.content = notes_of(*placed.clip.midi());
            } else {
                AudioClipNode audio = audio_of(*placed.clip.audio());
                if (audio.plan != nullptr && !audio.plan->loop) {
                    // It ends on the sample that is decided on, fading out from there
                    // (TLN-7).
                    StretchPlan endless = *audio.plan;
                    endless.end_tick = 1.0e12;
                    audio.plan = std::make_shared<const StretchPlan>(std::move(endless));
                    audio.settings.stretch = audio.plan.get();
                }
                audio.settings.declick_in = placed.clip.audio()->declick && placed.fade_in.length == 0
                                            && crossfaded.over == 0;
                audio.settings.declick_out = placed.clip.audio()->declick && placed.fade_out.length == 0
                                             && !crossfaded.gives_way;
                // In frames of the audio that is played, as the region is.
                const double scale =
                    placed.by_ticks() ? 1.0
                                      : static_cast<double>(audio.audio->sample_rate())
                                            / static_cast<double>(placed.clip.audio()->audio->sample_rate());
                audio.settings.fades = {
                    .in = static_cast<double>(placed.fade_in.length) * scale,
                    .out = static_cast<double>(placed.fade_out.length) * scale,
                    .total = static_cast<double>(placed.plays_for()) * scale,
                    .in_curve = placed.fade_in.curve,
                    .out_curve = placed.fade_out.curve};
                run.clip.content = std::move(audio);
            }
            const auto* const audio = std::get_if<AudioClipNode>(&run.clip.content);
            if (audio == nullptr || audio->settings.stretch != nullptr) {
                run.end = placed.position + placed.plays_for();
            }
            run.clip.pieces = pieces_of(track.timeline, joined[n], placed, project.tempo_map());
            node.timeline.add(std::move(run));
        }
        node.timeline.finish();
        compile_next_actions(project, track, node.clips);
    }
    compile_next_actions(project, scenes_);
    for (SceneNode& scene : scenes_) {
        for (const SceneEntry& entry : scene.entries) {
            if (entry.clip == SceneEntry::stop || entry.clip == SceneEntry::play_on) {
                continue;
            }
            const ClipNode& clip = tracks_[entry.track].clips[entry.clip];
            if (clip.active) {
                const PlayLength length = play_length(clip, scene.next.times);
                scene.through.ticks = std::max(scene.through.ticks, length.ticks);
                scene.through.frames = std::max(scene.through.frames, length.frames);
            }
        }
    }
    const auto add_main = [&](const auto& self, const std::vector<Device>& devices,
                              Chain& into) -> void {
        for (const Device& device : devices) {
            if (const auto* const plugin = std::get_if<PluginDevice>(&device)) {
                into.add(*plugin, resolved(*plugin), project.amounts(), curves, destinations_);
            } else if (const auto* const effect = std::get_if<EffectDevice>(&device)) {
                into.add(*effect, sample_rate, destinations_, hardware_link(*effect, *effect));
            } else if (const auto* const stack = std::get_if<StackDevice>(&device)) {
                StackNode node = stack_node(*stack, sample_rate);
                for (std::size_t l = 0; l < stack->layers.size(); ++l) {
                    self(self, stack->layers[l].devices, node.layers[l]->chain);
                }
                into.add(std::move(node));
            }
        }
    };
    add_main(add_main, project.main().devices, main_.chain);
    main_.volume = destinations_.add(MainVolumeDestination{}, DestinationRange::volume());
    const std::vector<ModulationAmount> to_cv_outs = add_hardware_cv_outs(project);
    // An Audio Track can come after what goes into it, so once all are compiled.
    for (TrackNode& node : tracks_) {
        node.output_track = node.output.to == WayOut::To::track ? find(node.output.track) : nullptr;
        node.live = std::ranges::find(live, node.id) != live.end();
    }
    for (TrackNode& node : tracks_) {
        node.chain.for_each_hardware([this](EffectNode& device, PortNotes& notes) {
            const auto sender = std::ranges::find(
                hardware_senders_, device.id,
                [](const HardwareSender& each) { return each.way.device; });
            sender->device = &device;
            sender->notes = &notes;
        });
    }
    hardware_ways_.resize(hardware_senders_.size());
    const auto sends = [this](EffectNode& device) {
        hardware_sends_.push_back(device.send.get());
    };
    for (TrackNode& node : tracks_) {
        node.chain.for_each_send(sends);
    }
    main_.chain.for_each_send(sends);
    route_notes(project);
    find_loops();
    leave_early(outboards, midi_ports, click_output);
    compensate_latency();
    // Every Destination is known by now, and every voice that is a Source; the
    // Amounts come last.
    std::vector<std::pair<DestinationValues::SourceIndex, std::optional<TrackId>>> followers;
    const auto add_modulator = [&](const Modulator& modulator, std::optional<TrackId> owner) {
        const DestinationValues::SourceIndex source =
            destinations_.add_modulator(modulator);
        if (project.per_voice(modulator.id)) {
            destinations_.set_voices(source, find(*owner)->playing.voices);
            destinations_.set_source_lateness(source, find(*owner)->input_latency);
        }
        if (modulator.follower() != nullptr) {
            followers.emplace_back(source, owner);
        }
        const auto heard = std::ranges::find_if(heard_notes_, [&modulator](const auto& each) {
            return each->input == NotesInput{modulator.id};
        });
        if (heard != heard_notes_.end()) {
            (*heard)->module = source;
            if (!(*heard)->needs.empty()) {
                destinations_.set_feed(source, (*heard)->needs, **heard);
            }
            std::size_t late = 0;
            for (const HeardNotes::From& from : (*heard)->from) {
                late = std::max(late, from.track != nullptr ? from.track->input_latency : 0);
            }
            destinations_.set_source_lateness(source, late);
        }
    };
    for (const Modulator& modulator : project.modulators()) {
        add_modulator(modulator, std::nullopt);
    }
    const auto add_modulators = [&](const Track& track, TrackId id) {
        for_each_modulators(track, [&](const std::vector<Modulator>& modulators, const auto&) {
            for (const Modulator& modulator : modulators) {
                add_modulator(modulator, id);
            }
        });
    };
    add_modulators(project.main(), main_track);
    for (const Track& track : project.tracks()) {
        add_modulators(track, track.id);
    }
    // Only the Macros that are mapped: the others move nothing and are moved by nothing.
    const auto add_macros = [&](const Track& track) {
        for_each_device(track.devices, [&](const Device& device) {
            const auto* const stack = std::get_if<StackDevice>(&device);
            if (stack == nullptr) {
                return;
            }
            for (const Macro& macro : stack->macros) {
                const bool mapped = std::ranges::any_of(
                    project.amounts(), [&macro](const ModulationAmount& amount) {
                        return amount.source == ModulationSource{macro.id}
                               || amount.destination
                                      == ModulationDestination{MacroDestination{macro.id}};
                    });
                if (mapped) {
                    macros_.push_back({.id = macro.id,
                                       .index = destinations_.add_macro(macro.id, macro.value)});
                    macros_.back().value->store(macro.value, std::memory_order_relaxed);
                }
            }
        });
    };
    // The same for what the notes of a track have (VOX-2), random values of its own for
    // each track.
    for (TrackNode& node : tracks_) {
        node.playing.voices = NoteVoices(static_cast<std::uint64_t>(node.id));
    }
    for (TrackNode& node : tracks_) {
        if (node.late_notes) { // so that they are dealt, whoever hears them
            add_note_value({.track = node.id, .value = NoteValue::gate});
        }
    }
    for (const auto& heard : heard_notes_) {
        // So with what CV plays in a Layer: a Source that nothing hears, by the Layer's id.
        const auto* const layer = std::get_if<LayerId>(&heard->input);
        if (layer != nullptr && !heard->needs.empty()) {
            (void)destinations_.add_source(
                ModuleOutput{ModulatorId{static_cast<std::uint64_t>(*layer)}}, heard->needs,
                *heard);
        }
    }
    for (const ModulationAmount& amount : project.amounts()) {
        if (destinations_.has(amount.source)) {
            continue;
        }
        if (const auto* const note = std::get_if<NoteValueSource>(&amount.source)) {
            add_note_value(*note);
        } else if (const auto* const launches = std::get_if<LaunchSource>(&amount.source)) {
            add_launches(*launches);
        } else if (std::holds_alternative<TransportSource>(amount.source)) {
            destinations_.add_source(amount.source);
        }
    }
    add_macros(project.main());
    std::ranges::for_each(project.tracks(), add_macros);
    destinations_.set_limit(project.cv_limit());
    std::vector<ModulationAmount> amounts = project.amounts();
    amounts.insert(amounts.end(), to_cv_outs.begin(), to_cv_outs.end());
    destinations_.connect(amounts);
    for (const AutomationLane& lane : project.lanes()) {
        const std::optional<TrackId> on = project.track_of(lane.destination);
        TrackNode* const track = on && *on != main_track ? find(*on) : nullptr;
        // Those of Groups, Returns, Main and the Project always count (AUT-9).
        const bool rests =
            track != nullptr
            && std::ranges::any_of(project.tracks(), [&](const Track& each) {
                   return each.id == *on && !sums_tracks(each.kind);
               });
        for (const DestinationValues::Index place : destinations_.add_lane(lane)) {
            if (rests) {
                lanes_.push_back({.track = track, .place = place});
            }
        }
    }
    for (const ModulationDestination& destination : by_hand) {
        destinations_.set_by_hand(destination);
    }
    link_clips(project);
    set_uses();
    wire_followers(followers);
    note_taken_tracks();
    follow_modulated_levels();
    set_mixer(project);

    // Once every CV level is added. A held test level is raw; otherwise the
    // output is asked for the voltage that its calibration turns into the
    // requested one (CV-3).
    for (CvLine& line : cv_lines_) {
        line.sample = line.sample_for(line.volts, line.clipping);
        // A dynamic line tells as it plays: what moves a level may keep it within
        // the span, and a Range mapping sets it aside (MOD-5).
        line.clipping = line.clipping && !line.dynamic;
    }
    main_.chain.measure_at(sample_rate);
    for (TrackNode& track : tracks_) {
        track.chain.measure_at(sample_rate);
    }
}

void RenderGraph::set_uses()
{
    // Users: 0 for the block's start, then each track, then Main, then the CV outputs
    // (DestinationValues::schedule()).
    const std::size_t main_user = tracks_.size() + 1;
    const auto user_of = [&](const TrackNode* track) {
        return track != nullptr ? static_cast<std::size_t>(track - tracks_.data()) + 1
                                : main_user;
    };
    for (TrackNode& track : tracks_) {
        const std::size_t user = user_of(&track);
        for (const DestinationValues::Index strip : {track.volume, track.pan, track.mute}) {
            destinations_.set_use(strip, {.user = user, .pass = 2});
        }
        track.chain.set_use(destinations_, {.user = user, .pass = 1});
        for (const SendNode& send : track.sends) {
            // What takes it in reads them as its sound is rendered; one that closes a
            // loop, after all the tracks.
            const DestinationUse there{
                .user = send.closes_loop ? main_user : user_of(send.target), .pass = 0};
            if (send.kind == SendNode::Kind::send) {
                destinations_.set_use(send.level, there);
            }
            if (send.kind == SendNode::Kind::send || send.uses_strip()) {
                for (const DestinationValues::Index reading : send.strip_readings) {
                    destinations_.set_use(reading, there);
                }
            }
        }
    }
    main_.chain.set_use(destinations_, {.user = main_user, .pass = 1});
    destinations_.set_use(main_.volume, {.user = main_user, .pass = 2});
    for (const CvLevelNode& node : cv_levels_) {
        destinations_.set_use(node.level, {.user = main_user + 1, .pass = 0});
    }
}

void RenderGraph::note_taken_tracks()
{
    const auto note = [this](TrackId into) {
        if (TrackNode* const found = find(into)) {
            found->takes_tracks = true;
        }
    };
    for (const TrackNode& track : tracks_) {
        if (track.output.to == WayOut::To::track) {
            note(track.output.track);
        }
        for (const SendNode& send : track.sends) {
            if (send.kind != SendNode::Kind::sidechain) {
                note(send.to);
            }
        }
    }
}

void RenderGraph::wire_followers(
    std::span<const std::pair<DestinationValues::SourceIndex, std::optional<TrackId>>> followers)
{
    if (followers.empty()) {
        return;
    }
    const std::size_t main_user = tracks_.size() + 1;
    for (const auto& [source, owner] : followers) {
        const Follower& follower = *destinations_.follower(source);
        // By default its own track, or Main for the Project's (FOL-1).
        const std::optional<TrackId> heard = follower.source ? follower.source : owner;
        TrackNode* track = nullptr;
        if (heard && *heard != main_track) {
            track = find(*heard);
            if (track == nullptr) {
                continue; // it listens to nothing
            }
        }
        taps_.push_back({.source = source,
                         .track = track,
                         .tap = follower.tap,
                         .left = {},
                         .right = {},
                         .sounds = false});
        if (track == nullptr) {
            continue; // Main comes after every track
        }
        // Each track it moves comes after it, unless its sound goes into it.
        for (const std::size_t user : destinations_.users_reached(source)) {
            if (user == 0 || user > tracks_.size()) {
                continue;
            }
            TrackNode* const moved = &tracks_[user - 1];
            if (moved != track && std::ranges::find(track->followed_by, moved)
                                      == track->followed_by.end()
                && !leads_to(moved->id, track->id)) {
                track->followed_by.push_back(moved);
            }
        }
    }
    // The stages the tracks have in this graph alone; with others, they may have
    // other ones (check_stages()).
    RenderGraph* alone = this;
    stage_count_ = connect_mix({&alone, 1}, 0);
    std::vector<std::size_t> stages(tracks_.size() + 3, 0);
    for (std::size_t n = 0; n < tracks_.size(); ++n) {
        tracks_[n].own_stage = tracks_[n].place.stage;
        stages[n + 1] = tracks_[n].own_stage;
    }
    stages[main_user] = stage_count_;
    stages[main_user + 1] = stage_count_ + 1;
    splits_.assign(stage_count_, false);
    for (const FollowerTap& tap : taps_) {
        const std::size_t pass = tap.tap == TapPoint::before_effects  ? 0
                                 : tap.tap == TapPoint::after_effects ? 1
                                                                      : 2;
        std::size_t lateness = 0;
        if (const TrackNode* const track = tap.track) {
            const std::size_t latenesses[] = {
                track->input_latency, track->input_latency + track->chain.running_latency(),
                track->strip_lateness};
            lateness = latenesses[pass];
            if (pass < 2) {
                splits_[track->own_stage] = true;
            }
        } else {
            const std::size_t latenesses[] = {
                main_.input_latency, main_.input_latency + main_.chain.running_latency(),
                latency_};
            lateness = latenesses[pass];
        }
        destinations_.set_tap(tap.source,
                              {.user = tap.track != nullptr
                                           ? static_cast<std::size_t>(tap.track - tracks_.data()) + 1
                                           : main_user,
                               .pass = pass},
                              lateness);
    }
    destinations_.schedule(stages);
}

void RenderGraph::follow_modulated_levels() noexcept EVENFLOW_REALTIME
{
    for (const CvLevelNode& node : cv_levels_) {
        if (!destinations_.unmodulated(node.level)) {
            cv_lines_[node.line].dynamic = true;
        }
    }
}

void RenderGraph::begin_recordings(std::optional<Tick> asked, bool runs) noexcept EVENFLOW_REALTIME
{
    if (!holds_recordings_) {
        return;
    }
    for (TrackNode& track : tracks_) {
        for (const ClipNode& clip : track.clips) {
            SlotRecording* const recording = clip.recording.get();
            if (recording == nullptr || recording->asked
                || recording->state() != SlotRecording::State::waits) {
                continue;
            }
            if (recording->stops()) {
                recording->drop();
            } else if (runs) {
                recording->asked = true;
                track.playing.player.launch(clip, asked, clip.launch_quantization);
            } else if (++recording->stood > 2) { // it was stopped again before it saw this
                recording->drop();
            }
        }
    }
}

void RenderGraph::end_recordings(std::uint32_t group, std::optional<Tick> asked) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        for (const ClipNode& clip : track.clips) {
            if (clip.recording != nullptr && clip.recording->wanted().group == group
                && clip.recording->state() == SlotRecording::State::records) {
                track.playing.player.launch(clip, asked, clip.launch_quantization);
            }
        }
    }
}

bool RenderGraph::recording_waits() const noexcept EVENFLOW_REALTIME
{
    return holds_recordings_
           && std::ranges::any_of(tracks_, [](const TrackNode& track) {
                  return std::ranges::any_of(track.clips, [](const ClipNode& clip) {
                      return clip.recording != nullptr
                             && clip.recording->state() == SlotRecording::State::waits;
                  });
              });
}

void RenderGraph::launch_clip(TrackId track, ClipId clip, std::optional<Tick> asked) noexcept
    EVENFLOW_REALTIME
{
    TrackNode* const node = find(track);
    if (node == nullptr) {
        return;
    }
    for (const ClipNode& launched : node->clips) {
        if (launched.id == clip) {
            node->playing.player.launch(launched, asked, launched.launch_quantization);
        }
    }
}

void RenderGraph::launch_clip_from(TrackId track, ClipId clip, double place,
                                   std::optional<Tick> asked) noexcept EVENFLOW_REALTIME
{
    TrackNode* const node = find(track);
    if (node == nullptr) {
        return;
    }
    for (const ClipNode& launched : node->clips) {
        if (launched.id == clip) {
            node->playing.player.launch_from(launched, asked, project_quantization_, place);
        }
    }
}

void RenderGraph::nudge(TrackId track, int steps) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& node : tracks_) {
        if (node.is_or_is_in(track)) {
            node.playing.player.nudge(steps, project_quantization_);
        }
    }
}

void RenderGraph::cancel(std::optional<TrackId> track) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& node : tracks_) {
        if (!track || node.is_or_is_in(*track)) {
            node.playing.player.cancel();
        }
    }
}

void RenderGraph::cancel_scene(SceneId scene) noexcept EVENFLOW_REALTIME
{
    for (const SceneNode& node : scenes_) {
        if (node.id != scene) {
            continue;
        }
        for (const SceneEntry& entry : node.entries) {
            TrackNode& track = tracks_[entry.track];
            TrackPlayer& player = track.playing.player;
            if (entry.clip == SceneEntry::play_on) {
                continue;
            }
            if (entry.clip == SceneEntry::stop ? player.stop_waits()
                                               : player.pending() == track.clips[entry.clip].id) {
                player.cancel();
            }
        }
    }
}

void RenderGraph::go_back(std::optional<TrackId> track, std::optional<Tick> asked) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& node : tracks_) {
        if (!track || node.is_or_is_in(*track)) {
            node.playing.player.go_back(asked, project_quantization_);
        }
    }
}

void RenderGraph::change_to(std::optional<TrackId> track, bool grid) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& node : tracks_) {
        if (!track || node.is_or_is_in(*track)) {
            node.playing.player.change_to(grid);
        }
    }
}

void RenderGraph::stop_all(std::optional<Tick> asked) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& node : tracks_) {
        node.playing.player.stop(asked, project_quantization_);
    }
}

void RenderGraph::press_clip(TrackId track, ClipId clip, bool down,
                             std::optional<Tick> asked) noexcept EVENFLOW_REALTIME
{
    TrackNode* const node = find(track);
    if (node == nullptr) {
        return;
    }
    for (const ClipNode& pressed : node->clips) {
        if (pressed.id == clip) {
            if (down) {
                node->playing.player.press(pressed, asked);
            } else {
                node->playing.player.release(pressed, asked);
            }
        }
    }
}

void RenderGraph::stop_track(TrackId track, std::optional<Tick> asked) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& node : tracks_) {
        if (node.is_or_is_in(track)) {
            node.playing.player.stop(asked, project_quantization_);
        }
    }
}

void RenderGraph::launch_scene(SceneId scene, std::optional<Tick> asked) noexcept
    EVENFLOW_REALTIME
{
    launch_row(scene, std::nullopt, asked);
}

void RenderGraph::come(const SceneNode* scene, Tick tick) noexcept EVENFLOW_REALTIME
{
    if (scene == nullptr) {
        for (TrackNode& track : tracks_) {
            track.playing.player.come(nullptr, tick, std::nullopt);
        }
        return;
    }
    for (const SceneEntry& entry : scene->entries) {
        if (entry.clip == SceneEntry::play_on) {
            continue;
        }
        TrackNode& track = tracks_[entry.track];
        track.playing.player.come(
            entry.clip == SceneEntry::stop ? nullptr : &track.clips[entry.clip], tick,
            clock_source_.exists() ? std::nullopt : scene->tempo);
    }
}

void RenderGraph::launch_group(TrackId group, SceneId scene, std::optional<Tick> asked) noexcept
    EVENFLOW_REALTIME
{
    launch_row(scene, group, asked);
}

void RenderGraph::launch_row(SceneId scene, std::optional<TrackId> group,
                             std::optional<Tick> asked) noexcept EVENFLOW_REALTIME
{
    for (const SceneNode& node : scenes_) {
        if (node.id != scene) {
            continue;
        }
        for (const SceneEntry& entry : node.entries) {
            TrackNode& track = tracks_[entry.track];
            if (group && !track.is_or_is_in(*group)) {
                continue;
            }
            if (entry.clip == SceneEntry::stop) {
                track.playing.player.stop(asked, project_quantization_);
            } else if (entry.clip != SceneEntry::play_on) {
                track.playing.player.launch(track.clips[entry.clip], asked,
                                            project_quantization_,
                                            group || clock_source_.exists() ? std::nullopt : node.tempo);
            }
        }
        return;
    }
}

TrackNode* RenderGraph::find(TrackId id) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        if (track.id == id) {
            return &track;
        }
    }
    return nullptr;
}

HardwareNode* RenderGraph::find_hardware(std::uint32_t left) noexcept EVENFLOW_REALTIME
{
    for (HardwareNode& output : hardware_) {
        if (output.left == left) {
            return &output;
        }
    }
    return nullptr;
}

void RenderGraph::sum_hardware(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    for (HardwareNode& output : hardware_) {
        std::fill_n(output.sum_left.begin(), frames, 0.0);
        std::fill_n(output.sum_right.begin(), frames, 0.0);
        add_inputs(output.place, output.sum_left.data(), output.sum_right.data(), frames);
    }
}

void RenderGraph::add_hardware(std::span<float* const> outputs, std::size_t first,
                               std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const auto add = [&](std::uint32_t channel, auto sample) noexcept EVENFLOW_REALTIME {
        if (channel < outputs.size()) {
            float* const out = outputs[channel] + first;
            for (std::size_t n = 0; n < frames; ++n) {
                out[n] = static_cast<float>(static_cast<double>(out[n]) + sample(n));
            }
        }
    };
    const auto add_sides = [&add](std::uint32_t to_left, std::optional<std::uint32_t> to_right,
                                  const double* left, const double* right) noexcept
                               EVENFLOW_REALTIME {
        if (to_right) {
            add(to_left, [left](std::size_t n) noexcept EVENFLOW_REALTIME { return left[n]; });
            add(*to_right,
                [right](std::size_t n) noexcept EVENFLOW_REALTIME { return right[n]; });
        } else {
            // Both sides at -6 dB (TRK-21).
            add(to_left, [left, right](std::size_t n) noexcept EVENFLOW_REALTIME {
                return 0.5 * (left[n] + right[n]);
            });
        }
    };
    for (const HardwareNode& output : hardware_) {
        add_sides(output.left, output.right, output.sum_left.data(), output.sum_right.data());
    }
    // What the Hardware Effects sent in this block, which leaves with nothing but itself.
    for (HardwareSend* const send : hardware_sends_) {
        if (std::exchange(send->sounds, false)) {
            add_sides(send->to.left, send->to.right, send->left.data(), send->right.data());
        }
    }
}

void RenderGraph::add_track(TrackId id, float* left, float* right, std::size_t frames,
                            bool before_strip) const noexcept EVENFLOW_REALTIME
{
    const TrackNode* const track = find(id);
    if (track == nullptr) {
        return;
    }
    const auto add = [&](auto left_gain, auto right_gain) noexcept EVENFLOW_REALTIME {
        const double* const from_left = track->block.out_left.data();
        const double* const from_right = track->block.out_right.data();
        for (std::size_t n = 0; n < frames; ++n) {
            left[n] = static_cast<float>(static_cast<double>(left[n]) + left_gain(n) * from_left[n]);
            right[n] =
                static_cast<float>(static_cast<double>(right[n]) + right_gain(n) * from_right[n]);
        }
    };
    if (before_strip) {
        if (!track->block.sounds) {
            return; // what is there is from a block before
        }
        const auto as_it_is = [](std::size_t) noexcept EVENFLOW_REALTIME { return 1.0; };
        add(as_it_is, as_it_is);
    } else {
        track->strip.apply(add);
    }
}

std::vector<HeldBack> RenderGraph::held_back(const TrackNode& live) const
{
    std::vector<HeldBack> all;
    for (const TrackNode* track = &live; track != nullptr; track = track->output_track) {
        const std::size_t through = track->input_latency + track->chain.reported_latency();
        // It waits only where a Return that hears it too is late.
        const SendNode* latest = nullptr;
        for (const SendNode& send : track->sends) {
            if (send.kind != SendNode::Kind::sidechain && !send.closes_loop
                && send.target != nullptr && send.target->kind == TrackKind::return_track
                && (latest == nullptr
                    || send.target->input_latency < latest->target->input_latency)) {
                latest = &send;
            }
        }
        if (latest != nullptr && track->output_latency > through) {
            all.push_back({.frames = track->output_latency - through, .by = latest->target->id});
        }
        if (track->output.to == WayOut::To::main && latency_ > main_.input_latency) {
            all.push_back({.frames = latency_ - main_.input_latency});
        }
    }
    return all;
}

std::size_t RenderGraph::output_latency(TrackId id) const noexcept
{
    const TrackNode* const track = find(id);
    return track != nullptr ? track->output_latency : 0;
}

const TrackNode* RenderGraph::find(TrackId id) const noexcept EVENFLOW_REALTIME
{
    for (const TrackNode& track : tracks_) {
        if (track.id == id) {
            return &track;
        }
    }
    return nullptr;
}

namespace {

// Hands what each node of `before` is doing (its `playing`) to the node of
// `nodes` with the same `id`. A node without one there begins anew.
template <class Node>
void take_over_each(std::vector<Node>& nodes, std::vector<Node>& before) noexcept EVENFLOW_REALTIME
{
    for (Node& node : nodes) {
        for (Node& old : before) {
            if (old.id == node.id) {
                node.playing = std::move(old.playing);
            }
        }
    }
}

} // namespace

void TrackNode::take_over_from(TrackNode& old, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    playing = std::move(old.playing);
    strip.take_over_from(old.strip);
    for (SendNode& send : sends) { // a new one is heard as far as the track is
        send.strip.take_over_from(old.strip);
    }
    old.playing.player = {};
    old.playing.previews = {};
    old.playing.notes = {};
    old.playing.hearing = {};
    old.playing.hardware = {};
    old.gone_on = true;
    if (old.output != output) {
        // Into another sum: from the one it was in, over a fade (RT-2). A move that
        // was still fading is done at once.
        playing.former_output = old.output;
        playing.moved = {};
        playing.moved.set_target(0.0, 0);
        playing.moved.set_target(1.0, fade_frames);
    }
    playing.player.follow(all_clips(), fade_frames);
    take_over_each(clocks, old.clocks);
    // What now waits before its chain and not after it any more: that plays out first, while
    // the clips wait, so that nothing is missing (LAT-8).
    const std::size_t more_before =
        input_latency - std::min(input_latency, old.input_latency);
    for (CvLane& lane : cv_lanes) {
        for (CvLane& before : old.cv_lanes) {
            if (before.channel == lane.channel && before.of_notes == lane.of_notes
                && before.at_once == lane.at_once) {
                lane.delay.take_over_from(before.delay);
                lane.delay.hold(more_before);
            }
        }
    }
    for (const std::unique_ptr<PitchGateNode>& device : pitch_gates) {
        for (const std::unique_ptr<PitchGateNode>& before : old.pitch_gates) {
            if (before->settings.id == device->settings.id) {
                device->voices.take_over_from(before->voices);
                const std::size_t both = std::min(device->rendered.size(), before->rendered.size());
                for (std::size_t v = 0; v < both; ++v) {
                    device->rendered[v].kept = before->rendered[v].kept;
                }
            }
        }
    }
    // Where the chain cannot go on from the old one, that plays on to fade out with the
    // track there, and what was held back still sounds there too.
    old.leaving = !chain.take_over_from(old.chain);
    if (old.leaving) {
        return;
    }
    if (more_before > 0 && delay.delay() < old.delay.delay()) {
        delay.take_over_from(old.delay);
        delay.hold(more_before);
    } else {
        delay.take_over_from(old.delay);
    }
    clip_delay.take_over_from(old.clip_delay);
    for (SendNode& send : sends) {
        const auto before =
            std::ranges::find_if(old.sends, [&send](const SendNode& other) noexcept
                                                EVENFLOW_REALTIME { return send.same_way(other); });
        if (before != old.sends.end()) {
            send.take_over_from(*before, fade_frames);
        } else {
            send.come_in();
        }
    }
    for (SendNode& send : old.sends) {
        if (!send.gone_on) {
            send.leave(fade_frames);
        }
    }
}

void TrackNode::begin_anew_from(TrackNode& old, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    playing.player = std::move(old.playing.player);
    old.playing.player = {};
    old.gone_on = true;
    playing.player.follow(all_clips(), fade_frames);
    chain.take_only_plugins_from(old.chain);
}

void TrackNode::publish_clips() noexcept EVENFLOW_REALTIME
{
    const auto published = [](std::optional<ClipId> clip) noexcept EVENFLOW_REALTIME {
        return clip ? static_cast<std::uint64_t>(*clip) : 0;
    };
    playing.clip.publish(published(playing.player.playing()));
    playing.progress.publish(playing.player.progress(all_clips()));
    playing.pending.publish(published(playing.player.pending()));
    const auto ticks = [](std::optional<Tick> left) noexcept EVENFLOW_REALTIME {
        return left ? static_cast<std::uint64_t>(*left) + 1 : 0;
    };
    playing.pending_left.publish(ticks(playing.player.pending_left()));
    playing.stop_left.publish(ticks(playing.player.stop_left()));
    playing.back_left.publish(ticks(playing.player.back_left()));
    playing.with_grid.publish(playing.player.with_grid());
    playing.idle.publish(playing.player.idle());
    playing.next_left.publish(ticks(playing.player.next_left()));
}

void RenderGraph::take_over_from(RenderGraph& previous, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    if (anew_) {
        for (TrackNode& track : tracks_) {
            if (TrackNode* const old = previous.find(track.id)) {
                track.begin_anew_from(*old, fade_frames);
            }
        }
        main_.chain.take_only_plugins_from(previous.main_.chain);
        previous.replaced_ = true;
        return;
    }
    for (TrackNode& track : tracks_) {
        if (TrackNode* old = previous.find(track.id)) {
            track.take_over_from(*old, fade_frames);
            if (track.late_notes && old->late_notes) {
                track.late_notes->take_over_from(*old->late_notes);
            }
        }
    }
    hardware_notes_ = previous.hardware_notes_;
    // Without an Instrument, it always can.
    (void)main_.chain.take_over_from(previous.main_.chain);
    main_.delay.take_over_from(previous.main_.delay);
    main_.clearing = previous.main_.clearing;
    click_delay_.take_over_from(previous.click_delay_);
    set_bases(); // it goes on from where they are now
    destinations_.take_over_from(previous.destinations_);
    for (const auto& heard : heard_notes_) {
        const auto old = std::ranges::find_if(previous.heard_notes_, [&heard](const auto& each) {
            return each->input == heard->input;
        });
        if (old == previous.heard_notes_.end()) {
            continue;
        }
        for (HeardNotes::From& was : (*old)->from) {
            const auto now = std::ranges::find(heard->from, was.player, &HeardNotes::From::player);
            if (now != heard->from.end()) {
                now->held = std::exchange(was.held, {});
            } else if (heard->module) {
                // A cable that was taken out.
                for (std::size_t pitch = 0; pitch < was.held.size(); ++pitch) {
                    if (was.held[pitch]) {
                        destinations_.note_off(*heard->module, 0, static_cast<std::uint8_t>(pitch));
                    }
                }
                was.held.reset();
            } else {
                // In a Layer the old graph ends its notes in the Instruments.
                heard->ended |= was.held;
            }
        }
    }
    follow_modulated_levels(); // what an edit took away fades out
    for (CvLine& line : cv_lines_) {
        for (CvLine& old : previous.cv_lines_) {
            // A line that no longer clips is reported again when it next does.
            if (old.channel == line.channel && (line.clipping || line.dynamic)) {
                line.playing = std::move(old.playing);
            }
            if (old.channel == line.channel) {
                line.delay.take_over_from(old.delay);
            }
        }
    }
    // Tracks the edit removed fade out in the old graph: their clips do, and at
    // the strip what comes after them, an Instrument, a Group's effects, what still
    // comes into a Return or an Audio Track, or sound that is late.
    for (TrackNode& old : previous.tracks()) {
        const bool late = previous.main_.input_latency != 0
                          || (previous.latency_ != 0
                              && (old.output.to == WayOut::To::hardware || !old.sends.empty()));
        const bool takes_in =
            old.kind == TrackKind::return_track
            || (old.kind == TrackKind::audio
                && (old.place.first_input != nullptr || old.place.first_send != nullptr
                    || old.hardware_input));
        const bool sounds_on = old.chain.plays_notes() || late
                               || takes_in || old.chain.rings()
                               || (old.kind == TrackKind::group && old.chain.needs_rounds());
        if (sounds_on && find(old.id) == nullptr) {
            old.leaving = true;
            for (SendNode& send : old.sends) {
                if (send.closes_loop) {
                    send.leave(fade_frames); // its strip's fade comes too late there
                }
            }
        }
        old.playing.player.fade_out(fade_frames);
    }
    previous.replaced_ = true;
}

} // namespace evenflow::engine
