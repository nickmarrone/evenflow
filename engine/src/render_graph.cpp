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

// How long a CV output that a pitch and gate device sends to goes on showing
// that it clipped, after the last sample that did, in seconds.
constexpr double clip_seconds = 0.25;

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

std::optional<MidiEffectNotes> RenderGraph::midi_effect_notes(DeviceId device) noexcept
{
    for (TrackNode& track : tracks_) {
        if (auto notes = track.note_effects.seen(device)) {
            return notes;
        }
    }
    for (const auto& layer : layer_notes_) {
        if (auto notes = layer->effects.seen(device)) {
            return notes;
        }
    }
    return std::nullopt;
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

void RenderGraph::set_mixer(const Project& project) noexcept
{
    main_.chain.set(project.main());
    for (TrackNode& node : tracks_) {
        for (const Track& track : project.tracks()) {
            if (track.id == node.id) {
                node.chain.set(track);
                for_each_device(track.devices, [&](const Device& device) {
                    if (is_midi_effect(device)) {
                        const auto& effect = std::get<EffectDevice>(device);
                        node.note_effects.set(effect);
                        for (const auto& layer : layer_notes_) {
                            layer->effects.set(effect);
                        }
                    }
                });
                node.mixer.gain.store(db_to_gain(track.mixer.volume_db),
                                      std::memory_order_relaxed);
                node.mixer.pan.store(track.mixer.pan, std::memory_order_relaxed);
                node.mixer.mute.store(track.mixer.mute, std::memory_order_relaxed);
                node.mixer.solo.store(track.mixer.solo, std::memory_order_relaxed);
                node.mixer.solo_safe.store(track.mixer.solo_safe, std::memory_order_relaxed);
                node.mixer.side.store(track.mixer.side, std::memory_order_relaxed);
                node.mixer.curve.store(project.crossfader().curve, std::memory_order_relaxed);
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
    main_.crossfade.store(project.crossfader().position, std::memory_order_relaxed);
    main_.groove.store(project.groove_amount(), std::memory_order_relaxed);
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

void RenderGraph::set_cued(std::span<const TrackId> cued) noexcept
{
    for (TrackNode& node : tracks_) {
        node.cued.store(std::ranges::find(cued, node.id) != cued.end(),
                        std::memory_order_relaxed);
    }
}

void RenderGraph::add_cued(double* left, double* right, std::size_t frames,
                           std::size_t fade_frames, std::size_t ramp_frames) noexcept
    EVENFLOW_REALTIME
{
    if (!has_cue_) {
        return;
    }
    for (TrackNode& track : tracks_) {
        if (track.gone_on && !track.leaving) {
            continue; // the newer graph has it
        }
        TrackNode::Cue& cue = track.cue;
        const bool cued = track.cued.load(std::memory_order_relaxed) && !track.leaving;
        cue.gain.set_target(cued ? 1.0 : 0.0, track.leaving ? fade_frames : ramp_frames);
        const bool heard = !cue.gain.settled() || cue.gain.value() != 0.0;
        if (!heard && cue.delay.passes_through()) {
            continue;
        }
        if (!track.block.sounds && cue.delay.drained()) {
            cue.delay.skip(frames);
            cue.gain.advance(frames);
            continue;
        }
        // Fed while it is not heard as well, so that a cue has no gap at its start.
        if (track.block.sounds) {
            std::copy_n(track.block.out_left.begin(), frames, cue_left_.begin());
            std::copy_n(track.block.out_right.begin(), frames, cue_right_.begin());
        } else {
            std::fill_n(cue_left_.begin(), frames, 0.0);
            std::fill_n(cue_right_.begin(), frames, 0.0);
        }
        cue.delay.process({cue_left_.data(), cue_right_.data()}, frames, fade_frames);
        if (!heard) {
            continue;
        }
        for (std::size_t n = 0; n < frames; ++n) {
            const double gain = cue.gain.next();
            left[n] += gain * cue_left_[n];
            right[n] += gain * cue_right_[n];
        }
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

bool RenderGraph::has_sides_of(const Project& project) const noexcept
{
    return std::ranges::all_of(project.tracks(), [this](const Track& track) {
        const TrackNode* const node = find(track.id);
        return track.mixer.side == CrossfadeSide::none || node == nullptr || node->crossfader;
    });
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
    cue.delay.clear();
    for (SendNode& send : sends) {
        send.clear_delays();
    }
}

void RenderGraph::clear_delays() noexcept
{
    for (TrackNode& track : tracks_) {
        track.delay.clear();
        track.clip_delay.clear();
        track.cue.delay.clear();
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

void RenderGraph::tape(std::vector<std::shared_ptr<VoltageTape>> tapes)
{
    std::vector<TapedSignal> signals;
    for (const auto& tape : tapes) {
        signals.push_back(tape->signal);
    }
    destinations_.tape(signals);
    tapes_ = std::move(tapes);
}

void RenderGraph::read_tape(const VoltageTape& tape, std::span<float> sound) const noexcept
    EVENFLOW_REALTIME
{
    const auto found = std::ranges::find(tapes_, &tape, &std::shared_ptr<VoltageTape>::get);
    if (found == tapes_.end()) {
        return;
    }
    const double scale = std::holds_alternative<ModulationSource>(tape.signal)
                             ? 1.0 / CvLevelDevice::sound_volts
                             : 1.0;
    const std::span<double> values = std::span(taped_).first(std::min(sound.size(), taped_.size()));
    if (destinations_.read_taped(static_cast<std::size_t>(found - tapes_.begin()), values)) {
        for (std::size_t n = 0; n < values.size(); ++n) {
            sound[n] = static_cast<float>(values[n] * scale);
        }
    }
}

std::size_t RenderGraph::lateness_of(const VoltageTape& tape) const noexcept
{
    const auto found = std::ranges::find(tapes_, &tape, &std::shared_ptr<VoltageTape>::get);
    return found == tapes_.end()
               ? 0
               : destinations_.lateness_of_taped(static_cast<std::size_t>(found - tapes_.begin()));
}

void RenderGraph::feed_tapes(std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    const double tick = static_cast<double>(modulation_time_.tick) + modulation_time_.into_tick;
    for (std::size_t n = 0; n < tapes_.size(); ++n) {
        VoltageTape& tape = *tapes_[n];
        // What is late is of where the song was before.
        const auto late = static_cast<std::int64_t>(destinations_.lateness_of_taped(n));
        std::int64_t last = 0;
        destinations_.taped(n, [&](std::size_t at, double value) noexcept EVENFLOW_REALTIME {
            last = static_cast<std::int64_t>(at) - late;
            tape.add({.frame = frame + last,
                      .tick = tick + static_cast<double>(last) * modulation_time_.ticks_per_frame,
                      .value = value});
        });
        tape.reached(frame + last);
    }
}

void RenderGraph::reserve_block(std::size_t frames, std::size_t device_frames)
{
    watched_.volts.assign(watched_.feed ? frames : 0, 0.0);
    cue_left_.assign(has_cue_ ? frames : 0, 0.0);
    cue_right_.assign(has_cue_ ? frames : 0, 0.0);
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
                     {&voice.pitch_volts, &voice.pitch, &voice.gate, &voice.velocity,
                      &voice.pressure, &voice.slide}) {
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
    if (!tapes_.empty()) {
        taped_.assign(frames, 0.0);
    }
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
                      out.pressure.data(), out.slide.data(), out.played.data());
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

void LayerNotes::feed() noexcept EVENFLOW_REALTIME
{
    graph.deal_layer(*this);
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
        if (!event.message.is_note()) {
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
        track.note_effects.set_bases(destinations_);
    }
    destinations_.set_base(main_.volume, main_.gain.load(std::memory_order_relaxed));
    destinations_.set_base(main_.crossfader, main_.crossfade.load(std::memory_order_relaxed));
    destinations_.set_base(main_.groove_amount, main_.groove.load(std::memory_order_relaxed));
    main_.chain.set_bases(destinations_);
    for (const auto& layer : layer_notes_) {
        layer->effects.set_bases(destinations_);
    }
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
    if (!replaced_) {
        for (const auto& layer : layer_notes_) {
            layer->feed(); // those that nothing has asked for yet
        }
    }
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
    if (link.effect != nullptr) {
        // What it did in the block before, as many frames into this one.
        if (GateTape* const tape = link.effect->gate_tape(); tape != nullptr && frames != 0) {
            for (const GateTape::Change& change : tape->changes()) {
                const std::size_t at = std::min(change.frame, frames - 1);
                if (change.open) {
                    destinations_.press(link.source, at);
                } else {
                    destinations_.let_go(link.source, at);
                }
            }
            tape->take();
        }
        return;
    }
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
        track.render_sound(bus, frames, fade_frames, pace);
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
        track.send_sound_as_volts(frames);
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
                track.render_sound(bus, frames, fade_frames, pace);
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

void TrackNode::render_sound(const MixBus& bus, std::size_t frames,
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
        playing.player.render_audio(all_clips(), left, right, frames, fade_frames, pace,
                                    bus.whole_frames);
        clip_delay.process({left, right}, frames, fade_frames);
        if (!is_whole(playing.clip_share)) {
            for (std::size_t n = 0; n < frames; ++n) {
                const double by = playing.clip_share.next();
                left[n] *= by;
                right[n] *= by;
            }
        }
    }
    playing.hardware.add_to(left, right, bus.inputs, frames);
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
            block.brought[0][bus.inputs.first + n] = static_cast<float>(in_left[n]);
            block.brought[1][bus.inputs.first + n] = static_cast<float>(in_right[n]);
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
        if (each.notes != nullptr) { // not the MIDI effects of a Layer
            each.notes->begin_block();
        }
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
                              std::span<const TrackInstrument> instruments,
                              WorkerPool* pool) noexcept EVENFLOW_REALTIME
{
    dealing_ = {.block = &block,
                .live = live,
                .selected = selected,
                .ports = ports,
                .instruments = instruments};
    make_ahead(pool);
    for (const auto& layer : layer_notes_) {
        layer->dealt = false;
        layer->taken.begin_block();
        layer->effects.read_settings(destinations_);
    }
    for (TrackNode* const node : note_order_) {
        if (node->late_notes) {
            node->late_notes->dealt = false;
            node->late_notes->tape.begin_block();
            node->notes_sent.begin_block();
            node->notes_before.begin_block();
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
    for (const auto& layer : layer_notes_) {
        if (replaced_) {
            end_layer_notes(*layer, instruments, 0);
        } else if (layer->needs.empty()) {
            layer->feed();
        }
    }
}

NoteTime RenderGraph::note_time() const noexcept EVENFLOW_REALTIME
{
    const TransportBlock& block = *dealing_.block;
    const TickRate rate = block.rate();
    return {.frames = block.frames(),
            .seconds_per_frame = 1.0 / static_cast<double>(rate.sample_rate()),
            .ticks_per_frame = rate.ticks_per_sample(),
            .ticks_per_bar = block.meter().signature.ticks_per_bar(),
            .playing = block.playing(),
            .halts = block.halts() || block.starts(),
            .tick = static_cast<double>(block.start().tick)
                    + static_cast<double>(block.start().fraction)
                          / static_cast<double>(rate.fraction_denominator()),
            .first_bar = block.meter().origin};
}

void RenderGraph::end_layer_notes(LayerNotes& notes,
                                  std::span<const TrackInstrument> instruments,
                                  std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    for (std::size_t pitch = 0; notes.sounding.any() && pitch < notes.sounding.size(); ++pitch) {
        if (!notes.sounding[pitch]) {
            continue;
        }
        notes.sounding.reset(pitch);
        for (const TrackInstrument& each : instruments) {
            each.note_off(notes.player(), 0, static_cast<std::uint8_t>(pitch), frame);
        }
        if (!replaced_) { // else the graph after this one has the voices
            for (const TrackVoices& each : notes.voices) {
                each.note_off(static_cast<std::uint8_t>(pitch), frame);
            }
        }
    }
}

void RenderGraph::deal_layer(LayerNotes& notes) noexcept EVENFLOW_REALTIME
{
    if (std::exchange(notes.dealt, true)) {
        return;
    }
    for (SourceFeed* const each : notes.late) {
        each->feed();
    }
    if (std::exchange(notes.fresh, false)) {
        for (const TrackVoices& each : notes.voices) {
            for (std::uint8_t pitch = 0; pitch <= MidiNote::max_pitch; ++pitch) {
                each.note_off(pitch, 0);
            }
        }
    }
    if (notes.effects.begins_anew()) {
        end_layer_notes(notes, notes.instruments, 0);
    }
    for (const LiveMidiEvent& event : notes.effects.run(notes.taken.read(), note_time())) {
        const std::uint8_t pitch = event.message.data1;
        if (!event.message.is_note()) {
            for (const TrackInstrument& each : notes.instruments) {
                if (each.plays()) {
                    each.control(event.message, event.frame);
                }
            }
            for (const TrackVoices& each : notes.voices) {
                each.control(event.message, event.frame);
            }
        } else if (!starts_note(event)) {
            notes.sounding.reset(pitch);
            for (const TrackInstrument& each : notes.instruments) {
                each.note_off(notes.player(), 0, pitch, event.frame, release_of(event));
            }
            for (const TrackVoices& each : notes.voices) {
                each.note_off(pitch, event.frame);
            }
        } else {
            notes.sounding.set(pitch);
            for (const TrackInstrument& each : notes.instruments) {
                const std::uint8_t passed =
                    each.plays() ? velocity_past(each.through, pitch, event.message.data2) : 0;
                if (passed != 0) {
                    (void)each.note_on(notes.player(), 0, pitch, passed, event.frame, std::nullopt,
                                       event.tune, event.ticks);
                }
            }
            for (const TrackVoices& each : notes.voices) {
                if (const std::uint8_t passed =
                        velocity_past(each.through, pitch, event.message.data2)) {
                    each.note_on(pitch, passed, event.frame, NoteVoices::Place{.tune = event.tune});
                }
            }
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
        const std::uint8_t passed =
            each.plays() ? velocity_past(each.through, pitch, velocity) : 0;
        if (passed != 0) {
            // One that has no room leaves it out, and then its end does nothing.
            (void)each.note_on(from.player, 0, pitch, passed, frame, std::nullopt, tune, 0.0);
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
        each.note_off(from.player, 0, pitch, frame);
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

bool RenderGraph::can_make_ahead(const TrackNode& track) const noexcept EVENFLOW_REALTIME
{
    return track.kind == TrackKind::midi && !replaced_ && !track.note_effects.empty()
           && track.playing.with_effects && track.notes_from == nullptr && !track.late_notes;
}

void RenderGraph::make_ahead(WorkerPool* pool) noexcept EVENFLOW_REALTIME
{
    std::size_t count = 0;
    for (const TrackNode& track : tracks_) {
        count += can_make_ahead(track) ? 1U : 0U;
    }
    if (pool == nullptr || count < 2) {
        return; // deal_notes() does it
    }
    auto make = [this](std::size_t n) noexcept EVENFLOW_REALTIME {
        if (can_make_ahead(tracks_[n])) {
            tracks_[n].made_ahead = make_notes(tracks_[n]);
        }
    };
    pool->run(tracks_.size(), make);
}

MadeNotes RenderGraph::make_notes(TrackNode& track) noexcept EVENFLOW_REALTIME
{
    track.notes_before.begin_block();
    play_notes(track, track.playing.notes_in, {},
               {.ports = {}, .instruments = {}, .pitch_gates = {}, .tape = &track.notes_before});
    const bool anew = track.note_effects.begins_anew();
    // As they were at the end of the block before, like the groove.
    track.note_effects.read_settings(destinations_);
    return {.notes = track.note_effects.run(track.notes_before.events(), note_time()),
            .anew = anew};
}

void RenderGraph::play_notes(TrackNode& track, TrackNotes& notes, const MidiDestination& to,
                             const NoteOutputs& into) noexcept EVENFLOW_REALTIME
{
    const TransportBlock& block = *dealing_.block;
    // Another track's notes are heard whichever track is selected.
    const bool monitored = track.midi_monitor == InputMonitor::on
                           || (track.midi_monitor == InputMonitor::automatic
                               && (track.notes_from != nullptr || track.id == dealing_.selected
                                   || track.armed.load(std::memory_order_relaxed)));
    track.block.hears_notes = monitored;
    const HeardMidi heard = monitored ? track.midi_input : HeardMidi{};
    if (!(heard == track.playing.hearing)) {
        // The end of a note it has started hearing may not come any more.
        notes.end_all_of(NoteSource::input, into);
        notes.rest_controllers_of(NoteSource::input, into);
        track.playing.hearing = heard;
    }
    const bool made = track.late_notes && !track.late_notes->made.empty();
    if (std::exchange(track.playing.has_made_notes, made) && !made) {
        notes.end_all_of(NoteSource::made, into); // nor of one that CV made
    }
    const LiveNotes notes_in(track.notes_from != nullptr ? track.taken_notes() : dealing_.live,
                             heard);
    track.playing.waiting.set_delay(track.input_latency);
    BlockNotes sent(notes, track.playing.previews, notes_in,
                    made ? track.late_notes->tape.events() : std::span<const LiveMidiEvent>{},
                    to, into, track.block.clips_rest, track.playing.waiting);
    if (track.kind == TrackKind::midi) {
        // As it was at the end of the block before: notes are settled ahead of it anyway.
        track.playing.player.set_groove_amount(groove_amount());
        track.playing.player.render_midi(block, track.all_clips(), sent);
    }
    sent.finish(block.frames());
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
            // The graph after this one has the voices, and the same notes.
            if (each.notes != nullptr && !replaced_) {
                each.notes->follow(track.id, voices, known, plays);
            }
        }
        voices.end_block(static_cast<double>(block.frames())
                             * modulation_time_.seconds_per_frame,
                         (destinations_.sounding(voices) & ~known) | plays);
        track.playing.voices.begin_block();
    }
    NoteOutputs out{.ports = dealing_.ports,
                    .instruments = instruments,
                    .pitch_gates = track.pitch_gate_voices,
                    .tape = &track.notes_sent,
                    .voices = replaced_ ? nullptr : &track.playing.voices,
                    .tuning = track.tuning,
                    .bend_range = track.bend_range,
                    .mpe = track.mpe_output};
    out.keep_near(track.midi_destination.instruments);
    if (replaced_) {
        // The notes of a track the edit removed end where they were sent.
        track.playing.notes.end_all(out);
        return;
    }
    // With MIDI effects its notes go to those first, and what they make is sent from there.
    const bool effects = !track.note_effects.empty();
    if (std::exchange(track.playing.with_effects, effects) != effects) {
        track.playing.notes.end_all(out); // which started another way
        track.playing.notes_in = {};
    }
    if (!effects) {
        track.notes_before.begin_block();
        play_notes(track, track.playing.notes, track.midi_destination, out);
        return;
    }
    const MadeNotes made =
        track.made_ahead ? *std::exchange(track.made_ahead, std::nullopt) : make_notes(track);
    TrackNotes& made_notes = track.playing.notes;
    made_notes.begin_block(track.midi_destination, out);
    if (made.anew) {
        made_notes.end_all_of(NoteSource::clips, out);
    }
    for (const LiveMidiEvent& event : made.notes) {
        if (!event.message.is_note()) {
            made_notes.control(NoteSource::clips, event.message, event.frame, out);
        } else if (starts_note(event)) {
            made_notes.note_on(NoteSource::clips, event.message.data1, event.message.data2,
                               event.frame, out, event.tune, event.ticks);
        } else {
            made_notes.note_off(NoteSource::clips, event.message.data1, event.frame, out,
                                release_of(event));
        }
    }
}

void RenderGraph::silence_midi(std::span<MidiBuffer* const> ports,
                               std::span<const TrackInstrument> instruments) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        track.playing.notes.end_all(NoteOutputs{.ports = ports,
                                                .instruments = instruments,
                                                .pitch_gates = track.pitch_gate_voices});
        track.playing.notes_in = {};
        track.note_effects.clear();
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
    for (const auto& layer : layer_notes_) {
        end_layer_notes(*layer, instruments, 0);
        layer->effects.clear();
        layer->taken.clear();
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
            if (!lane.of_sound) { // which is there already
                std::fill_n(lane.scratch.data(), count, 0.0);
            }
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
                if (lane.line == index && lane.of_notes == of_notes && lane.at_once == at_once
                    && !lane.of_sound) {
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
                for (const auto& [line, level] : {std::pair{lines.velocity, &voice.velocity},
                                                  std::pair{lines.pressure, &voice.pressure},
                                                  std::pair{lines.slide, &voice.slide}}) {
                    if (double* const volts = scratch(line, true, at_once)) {
                        for (std::size_t n = 0; n < count; ++n) {
                            volts[n] += (*level)[n] * node.settings.velocity_max_volts;
                        }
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

void RenderGraph::apply_main_volume(std::span<double* const> sounds, std::size_t frames) noexcept EVENFLOW_REALTIME
{
    const DestinationBlock volume = destinations_.at(main_.volume);
    for (std::size_t n = 0; n < frames; ++n) {
        const double gain = volume.at(n);
        for (double* const sound : sounds) {
            sound[n] *= gain;
        }
    }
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

RenderGraph::RenderGraph(std::size_t tracks, std::size_t cv_lines, std::size_t hardware,
                         double sample_rate)
    : tracks_(tracks),
      cv_lines_(cv_lines),
      hardware_(hardware),
      sample_rate_(sample_rate > 0.0 ? sample_rate : 48000.0)
{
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
                             std::optional<Tick> asked, double velocity) noexcept
    EVENFLOW_REALTIME
{
    TrackNode* const node = find(track);
    if (node == nullptr) {
        return;
    }
    for (const ClipNode& pressed : node->clips) {
        if (pressed.id == clip) {
            if (down) {
                node->playing.player.press(pressed, asked, velocity);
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

void RenderGraph::launch_scene(SceneId scene, std::optional<Tick> asked, double velocity) noexcept
    EVENFLOW_REALTIME
{
    launch_row(scene, std::nullopt, asked, velocity);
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

void RenderGraph::launch_group(TrackId group, SceneId scene, std::optional<Tick> asked,
                               double velocity) noexcept EVENFLOW_REALTIME
{
    launch_row(scene, group, asked, velocity);
}

void RenderGraph::launch_row(SceneId scene, std::optional<TrackId> group,
                             std::optional<Tick> asked, double velocity) noexcept
    EVENFLOW_REALTIME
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
                                            group || clock_source_.exists() ? std::nullopt : node.tempo,
                                            velocity);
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
        const std::size_t through = track->input_latency + track->chain.latency().reported;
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

void TrackNode::send_sound_as_volts(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (sound_lines.empty()) {
        return;
    }
    for (CvLane& lane : cv_lanes) {
        if (!lane.of_sound) {
            continue;
        }
        for (std::size_t n = 0; n < frames; ++n) {
            const double sample = block.sounds ? block.out_left[n] : 0.0;
            lane.scratch[n] = std::isfinite(sample) ? sample * CvLevelDevice::sound_volts : 0.0;
        }
    }
    if (block.sounds) { // a voltage that stands is nothing for a loudspeaker
        std::fill_n(block.out_left.data(), frames, 0.0);
        std::fill_n(block.out_right.data(), frames, 0.0);
    }
}

void TrackNode::take_over_from(TrackNode& old, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    playing = std::move(old.playing);
    if (!note_effects.empty() && !old.note_effects.empty()) {
        note_effects.take_over_from(old.note_effects);
    }
    strip.take_over_from(old.strip);
    for (SendNode& send : sends) { // a new one is heard as far as the track is
        send.strip.take_over_from(old.strip);
    }
    old.playing.player = {};
    old.playing.previews = {};
    old.playing.notes = {};
    old.playing.notes_in = {};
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
                && before.at_once == lane.at_once && before.of_sound == lane.of_sound) {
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
        cue.gain.set_target(0.0, 0); // it comes in while the old one fades out
        return;
    }
    cue.gain = old.cue.gain;
    cue.delay.take_over_from(old.cue.delay);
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
    for (TriggerNode& node : triggers_) {
        for (const TriggerNode& old : previous.triggers_) {
            if (old.trigger == node.trigger) {
                node.down = old.down;
            }
        }
    }
    for (PadNode& node : pads_) {
        for (PadNode& old : previous.pads_) {
            if (old.mapping.id == node.mapping.id && old.held.size() == node.held.size()) {
                std::ranges::copy(old.held, node.held.begin());
            }
        }
    }
    // Mostly the same ones in the same order, so each search starts after the one found last.
    for (std::size_t next = 0; ControllerNode& node : controllers_) {
        const std::size_t count = previous.controllers_.size();
        for (std::size_t n = 0; n < count; ++n) {
            const std::size_t place = (next + n) % count;
            const ControllerNode& old = previous.controllers_[place];
            if (old.mapping.id == node.mapping.id) {
                if (old.mapping.destination == node.mapping.destination) {
                    node.take_over_from(old);
                    keep_move(node.place, node.number);
                }
                next = place + 1;
                break;
            }
        }
    }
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
    for (const auto& layer : layer_notes_) {
        const auto old = std::ranges::find(previous.layer_notes_, layer->layer,
                                           [](const auto& each) { return each->layer; });
        if (old != previous.layer_notes_.end()) {
            layer->effects.take_over_from((*old)->effects);
            layer->taken.take_over_from((*old)->taken);
            layer->sounding = std::exchange((*old)->sounding, {});
            layer->fresh = (*old)->fresh;
        }
    }
    for (const auto& old : previous.layer_notes_) {
        // Taken out: the old graph ends their notes in the Instruments.
        const auto heard = std::ranges::find(heard_notes_, NotesInput{old->layer},
                                             [](const auto& each) { return each->input; });
        if (heard != heard_notes_.end()) {
            (*heard)->ended |= old->sounding;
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
