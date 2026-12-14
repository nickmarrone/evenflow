// SPDX-License-Identifier: AGPL-3.0-or-later

#include "render_graph.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <string>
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

std::optional<double>
RenderGraph::modulated_setting(const EffectSettingDestination& setting) const noexcept
{
    const std::optional<double> value = modulated(setting);
    const auto in_decibels = [&setting](const TrackNode& node) {
        const auto effect = std::ranges::find(node.effects, setting.device, &EffectNode::id);
        return effect != node.effects.end()
               && effect->type->settings[setting.setting].type == EffectSetting::Type::decibels;
    };
    if (value && (in_decibels(main_) || std::ranges::any_of(tracks_, in_decibels))) {
        return gain_to_db(*value);
    }
    return value;
}

void RenderGraph::set_mixer(const Project& project) noexcept
{
    const auto set_effects = [](TrackNode& node, const Track& track) {
        for (EffectNode& effect : node.effects) {
            if (const auto* const device = track.device<EffectDevice>(effect.id)) {
                effect.set(*device);
            }
        }
    };
    set_effects(main_, project.main());
    for (TrackNode& node : tracks_) {
        for (const Track& track : project.tracks()) {
            if (track.id == node.id) {
                set_effects(node, track);
                node.mixer.gain.store(db_to_gain(track.mixer.volume_db),
                                      std::memory_order_relaxed);
                node.mixer.pan.store(track.mixer.pan, std::memory_order_relaxed);
                node.mixer.mute.store(track.mixer.mute, std::memory_order_relaxed);
                node.mixer.solo.store(track.mixer.solo, std::memory_order_relaxed);
                for (SendNode& send : node.sends) {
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
    main_gain_.store(db_to_gain(project.main_volume_db()), std::memory_order_relaxed);
}

bool RenderGraph::has_sends_of(const Project& project) const noexcept
{
    return std::ranges::all_of(project.tracks(), [this](const Track& track) {
        const TrackNode* const node = find(track.id);
        return node == nullptr || std::ranges::all_of(track.sends, [&](const Send& send) {
            return send.level_db == MixerStrip::min_volume_db
                   || std::ranges::find(node->sends, send.to, &SendNode::to) != node->sends.end();
        });
    });
}

bool RenderGraph::any_solo() const noexcept EVENFLOW_REALTIME
{
    return std::any_of(tracks_.begin(), tracks_.end(), [](const TrackNode& track) {
        return track.mixer.solo.load(std::memory_order_relaxed);
    });
}

void RenderGraph::follow_solo() noexcept EVENFLOW_REALTIME
{
    // A Group comes before what it holds. So forwards, what a soloed track holds is
    // heard; and backwards, what holds one is.
    for (TrackNode& track : tracks_) {
        track.block.in_solo = track.mixer.solo.load(std::memory_order_relaxed)
                              || (track.group != nullptr && track.group->block.in_solo);
    }
    for (std::size_t n = tracks_.size(); n-- > 0;) {
        const TrackNode& track = tracks_[n];
        if (track.group != nullptr && track.block.in_solo) {
            track.group->block.in_solo = true;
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
        for (const SendNode& send : find(found[n])->sends) {
            if (!send.closes_loop && std::ranges::find(found, send.to) == found.end()) {
                found.push_back(send.to);
            }
        }
    }
    return false;
}

void RenderGraph::find_loops()
{
    // Only Returns take in Sends. Their Sends are added one by one, in the order of
    // the Returns, each unless it closes a loop with those before it.
    for (TrackNode& track : tracks_) {
        for (SendNode& send : track.sends) {
            send.closes_loop = track.kind == TrackKind::return_track;
        }
    }
    for (TrackNode& track : tracks_) {
        for (SendNode& send : track.sends) {
            send.closes_loop = send.closes_loop && leads_to(send.to, track.id);
        }
    }
}

void RenderGraph::compensate_latency()
{
    // What a Group holds comes after it, so from the last track on, all that goes
    // into one is known when its turn comes. A Return that sends to a later one
    // takes another pass.
    const auto arrive = [](std::size_t& into, std::size_t late) {
        const bool later = late > into;
        into = std::max(into, late);
        return later;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t n = tracks_.size(); n-- > 0;) {
            TrackNode& track = tracks_[n];
            const std::size_t late = track.input_latency + track.reported_latency();
            TrackNode& output = track.group != nullptr ? *track.group : main_;
            changed = arrive(output.input_latency, late) || changed;
            for (const SendNode& send : track.sends) {
                if (!send.closes_loop) {
                    changed = arrive(find(send.to)->input_latency, late) || changed;
                }
            }
        }
    }
    const std::size_t on_main = main_.reported_latency();
    // A MIDI port can only send earlier than the audio if the audio waits (SYNC-3).
    for (const MidiOutputNode& port : midi_outputs_) {
        const auto ahead = static_cast<std::size_t>(port.offset < 0 ? -port.offset : 0);
        if (port.used && ahead > on_main) {
            main_.input_latency = std::max(main_.input_latency, ahead - on_main);
        }
    }
    latency_ = main_.input_latency + on_main;
    for (MidiOutputNode& port : midi_outputs_) {
        port.delay = static_cast<std::size_t>(
            std::max<std::int64_t>(0, static_cast<std::int64_t>(latency_) + port.offset));
    }
    for (TrackNode& track : tracks_) {
        const std::size_t late = (track.group != nullptr ? *track.group : main_).input_latency;
        track.delay.prepare(late - track.input_latency - track.running_latency());
        // Its strip comes after the delay, and a plugin's parameters act on what
        // goes into it.
        for (const DestinationValues::Index strip : {track.volume, track.pan, track.mute}) {
            destinations_.set_lateness(strip, late);
        }
        for (SendNode& send : track.sends) {
            if (!send.closes_loop) {
                const std::size_t there = find(send.to)->input_latency;
                send.delay.prepare(there - track.input_latency - track.running_latency());
                destinations_.set_lateness(send.level, there);
            }
        }
        compensate_parameters(track, track.input_latency);
    }
    main_.delay.prepare(on_main - main_.running_latency());
    compensate_parameters(main_, main_.input_latency);
    click_delay_.prepare(latency_);
    for (const CvLevelNode& node : cv_levels_) {
        destinations_.set_lateness(node.level, latency_);
    }
    // The lines that are dynamic by now are those that devices send to.
    for (CvLine& line : cv_lines_) {
        if (line.dynamic) {
            line.delay.prepare(latency_);
        }
    }
}

void RenderGraph::compensate_parameters(const TrackNode& node, std::size_t late)
{
    auto effect = node.effects.begin();
    const auto compensate_effects = [&](std::size_t plugins_before) {
        for (; effect != node.effects.end() && effect->plugins_before == plugins_before;
             ++effect) {
            for (const DestinationValues::Index setting : effect->settings) {
                destinations_.set_lateness(setting, late);
            }
        }
    };
    for (std::size_t n = 0; n < node.plugins.size(); ++n) {
        const PluginNode& plugin = node.plugins[n];
        compensate_effects(n);
        for (const PluginParameters::Modulated& parameter : plugin.modulated) {
            destinations_.set_lateness(parameter.destination, late);
        }
        late += plugin.runs() ? plugin.latency : 0;
    }
    compensate_effects(node.plugins.size());
}

void RenderGraph::clear_delays() noexcept
{
    for (TrackNode& track : tracks_) {
        track.delay.clear();
        for (SendNode& send : track.sends) {
            send.delay.clear();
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

void RenderGraph::reserve_block(std::size_t frames)
{
    const auto reserve_effects = [frames](TrackNode& node) {
        for (EffectNode& effect : node.effects) {
            effect.reserve_block(frames);
        }
    };
    reserve_effects(main_);
    for (TrackNode& track : tracks_) {
        reserve_effects(track);
        if (track.block.out_left.size() < frames) {
            track.block.out_left.assign(frames, 0.0);
            track.block.out_right.assign(frames, 0.0);
            track.block.left_gains.assign(frames, 0.0);
            track.block.right_gains.assign(frames, 0.0);
            track.block.moved.assign(frames, 0.0);
            track.block.audibles.assign(frames, 0.0);
            track.block.early_left.assign(frames, 0.0);
            track.block.early_right.assign(frames, 0.0);
            for (SendNode& send : track.sends) {
                send.left.assign(frames, 0.0);
                send.right.assign(frames, 0.0);
            }
        }
        if (track.pitch_gate != nullptr) {
            for (PitchGateNode::Rendered& voice : track.pitch_gate->rendered) {
                for (auto* const buffer :
                     {&voice.pitch_volts, &voice.pitch, &voice.gate, &voice.velocity}) {
                    buffer->resize(std::max(frames, buffer->size()));
                }
            }
        }
    }
    if (main_.block.out_left.size() < frames) {
        main_.block.out_left.assign(frames, 0.0);
        main_.block.out_right.assign(frames, 0.0);
    }
    destinations_.reserve_block(frames);
    // Every line's: an edit can leave modulation fading out on one (RT-1).
    for (CvLine& line : cv_lines_) {
        if (line.scratch.size() < frames) {
            line.scratch.assign(frames, 0.0);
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

void RenderGraph::render_voices(std::size_t first, std::size_t frames,
                                double seconds_per_frame) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        if (track.pitch_gate == nullptr) {
            continue;
        }
        PitchGateNode& node = *track.pitch_gate;
        const auto retrigger = static_cast<std::uint32_t>(
            std::llround(node.settings.retrigger_ms * 1.0e-3 / seconds_per_frame));
        const std::span<PitchGateVoice> voices = node.voices.voices();
        for (std::size_t v = 0; v < voices.size(); ++v) {
            PitchGateNode::Rendered& out = node.rendered[v];
            voices[v].render(static_cast<std::uint32_t>(first), frames, node.settings, retrigger,
                             out.pitch_volts.data(), out.gate.data(), out.velocity.data());
            for (std::size_t n = 0; n < frames; ++n) {
                out.pitch[n] = std::clamp(out.pitch_volts[n] / VoiceSource::pitch_octaves, -1.0, 1.0);
            }
            destinations_.set_output(out.pitch_source, out.pitch.data());
            destinations_.set_output(out.gate_source, out.gate.data());
            destinations_.set_output(out.velocity_source, out.velocity.data());
        }
    }
}

void RenderGraph::set_device_bases(const TrackNode& node) noexcept EVENFLOW_REALTIME
{
    for (const EffectNode& effect : node.effects) {
        effect.set_bases(destinations_);
    }
    for (const PluginNode& plugin : node.plugins) {
        if (plugin.plugin != nullptr) {
            plugin.plugin->parameters().set_bases(plugin.modulated, destinations_);
        }
    }
}

void RenderGraph::run_modulation(const TransportBlock& transport, std::size_t first,
                                 std::size_t frames, double seconds_per_frame,
                                 std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    // The graph that replaced this one plays the voices on; here they stay where
    // they were, for what fades out.
    if (!replaced_) {
        render_voices(first, frames, seconds_per_frame);
    }
    for (const TrackNode& track : tracks_) {
        destinations_.set_base(track.volume, track.mixer.gain.load(std::memory_order_relaxed));
        destinations_.set_base(track.pan, track.mixer.pan.load(std::memory_order_relaxed));
        destinations_.set_base(track.mute,
                               track.mixer.mute.load(std::memory_order_relaxed) ? 1.0 : 0.0);
        for (const SendNode& send : track.sends) {
            destinations_.set_base(send.level, send.gain.load(std::memory_order_relaxed));
        }
        set_device_bases(track);
    }
    set_device_bases(main_);
    const TickRate rate = transport.rate();
    const TickPosition at =
        transport.playing() ? rate.advance(transport.start(), static_cast<std::int64_t>(first))
                            : transport.start();
    destinations_.run(frames,
                      {.seconds_per_frame = seconds_per_frame,
                       .ticks_per_frame = rate.ticks_per_sample(),
                       .tick = at.tick,
                       .into_tick = static_cast<double>(at.fraction)
                                    / static_cast<double>(rate.fraction_denominator()),
                       .playing = transport.playing(),
                       .starts = transport.starts() && first == 0},
                      ramp_frames);
}

void RenderGraph::mix_tracks(std::size_t stage, const MixBus& bus, std::size_t frames,
                             bool any_solo, std::size_t fade_frames, std::size_t ramp_frames,
                             double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    // Each track on a thread of its own: its clips, its strip, its meter, into
    // its own buffers (RT-3).
    auto render_track = [&](TrackNode& track) noexcept EVENFLOW_REALTIME {
        TrackBlock& block = track.block;
        block.strip = TrackBlock::Strip::silent;
        block.sounds = true;
        GainRamp& moved = track.playing.moved;
        block.moving = !moved.settled();
        if (block.moving) {
            for (std::size_t n = 0; n < frames; ++n) {
                block.moved[n] = moved.next();
            }
        }
        // What the strip asks for, this block.
        const DestinationBlock volume = destinations_.at(track.volume);
        const DestinationBlock pan = destinations_.at(track.pan);
        const DestinationBlock mute = destinations_.at(track.mute);
        const auto heard_at = [&](std::size_t frame) noexcept EVENFLOW_REALTIME {
            return track.leaving || silenced(mute.at(frame) >= 0.5, block.in_solo, any_solo)
                       ? 0.0
                       : 1.0;
        };
        const std::size_t audible_frames = track.leaving ? fade_frames : ramp_frames;
        GainRamp& audible = track.playing.audible;
        audible.set_target(heard_at(0), audible_frames);
        // Whether the mute, or a ramp after it, changes anything within the block.
        const bool audible_moves = !audible.settled() || !mute.steady;

        track.playing.meter.configure(bus.meter_slot_frames);
        double* const out_left = block.out_left.data();
        double* const out_right = block.out_right.data();
        if (track.block.chain == PluginChain::sent) {
            // The chain's output (PLG-11), exact in 64 bits.
            track.take_output(out_left, out_right, frames);
        } else if (track.block.chain == PluginChain::silent) {
            std::fill_n(out_left, frames, 0.0);
            std::fill_n(out_right, frames, 0.0);
        } else if (!track.has_sound() && !track.effects_ring() && track.delay.drained()
                   && !track.sends_wait()) {
            // A track with nothing to play, and nothing held back, adds nothing
            // (SIG-3); its gains still move on with the clock, and its meter falls
            // silent.
            block.sounds = false;
            track.skip_sound(frames, fade_frames);
            for (EffectNode& effect : track.effects) {
                effect.skip(destinations_, frames, fade_frames);
            }
            track.delay.skip(frames);
            if (mute.steady) {
                audible.advance(frames);
            } else {
                for (std::size_t n = 0; n < frames; ++n) {
                    audible.set_target(heard_at(n), audible_frames);
                    (void)audible.next();
                }
            }
            track.playing.meter.add_silence(frames);
            track.playing.level.publish(track.playing.meter.take());
            return;
        } else {
            track.render_sound(frames, fade_frames, ticks_per_frame);
        }
        track.run_effects(EffectNode::after_runs, destinations_, out_left, out_right, frames,
                          fade_frames);
        block.tap_left = out_left;
        block.tap_right = out_right;
        if (!track.delay.passes_through()) {
            std::copy_n(out_left, frames, block.early_left.data());
            std::copy_n(out_right, frames, block.early_right.data());
            block.tap_left = block.early_left.data();
            block.tap_right = block.early_right.data();
            track.delay.process({out_left, out_right}, frames, fade_frames);
        }

        // The strip's gains, the volume's times the pan's, sample by sample while
        // any of them moves (MOD-13), and the level the track adds, in 64 bits
        // (SIG-4). The sum it goes into applies them (add_inputs()), and the Sends
        // what they need of them.
        block.audible_moves = audible_moves;
        block.audible = audible.value();
        if (!audible_moves && audible.value() == 0.0) {
            // Silenced: the track plays on, unheard.
            track.playing.meter.add_silence(frames);
        } else if (!audible_moves && volume.steady && pan.steady) {
            const PanGains sides = pan_gains(pan.value);
            const double left_gain = sides.left * volume.value;
            const double right_gain = sides.right * volume.value;
            block.strip = TrackBlock::Strip::steady;
            block.left_gain = left_gain;
            block.right_gain = right_gain;
            track.playing.meter.add_each(
                frames,
                [=](std::size_t at) noexcept EVENFLOW_REALTIME { return left_gain * out_left[at]; },
                [=](std::size_t at) noexcept EVENFLOW_REALTIME {
                    return right_gain * out_right[at];
                });
        } else {
            block.strip = TrackBlock::Strip::moving;
            double* const left_gains = block.left_gains.data();
            double* const right_gains = block.right_gains.data();
            if (pan.steady) {
                const PanGains sides = pan_gains(pan.value);
                std::fill_n(left_gains, frames, sides.left);
                std::fill_n(right_gains, frames, sides.right);
            } else {
                for (std::size_t n = 0; n < frames; ++n) {
                    const PanGains sides = pan_gains(pan.values[n]);
                    left_gains[n] = sides.left;
                    right_gains[n] = sides.right;
                }
            }
            const auto scale = [=](auto gain) noexcept EVENFLOW_REALTIME {
                for (std::size_t n = 0; n < frames; ++n) {
                    const double by = gain(n);
                    left_gains[n] *= by;
                    right_gains[n] *= by;
                }
            };
            if (volume.steady) {
                scale([&](std::size_t) noexcept EVENFLOW_REALTIME { return volume.value; });
            } else {
                scale([&](std::size_t n) noexcept EVENFLOW_REALTIME { return volume.values[n]; });
            }
            if (audible_moves) {
                scale([&](std::size_t n) noexcept EVENFLOW_REALTIME {
                    audible.set_target(heard_at(n), audible_frames);
                    block.audibles[n] = audible.next();
                    return block.audibles[n];
                });
            }
            track.playing.meter.add_each(
                frames,
                [=](std::size_t at) noexcept EVENFLOW_REALTIME {
                    return left_gains[at] * out_left[at];
                },
                [=](std::size_t at) noexcept EVENFLOW_REALTIME {
                    return right_gains[at] * out_right[at];
                });
        }
        track.playing.level.publish(track.playing.meter.take());
    };
    for_each_track(bus, tracks_, stage, render_track);
}

bool RenderGraph::prepare_plugins(std::size_t stage, const MixBus& bus, std::size_t frames,
                                  std::size_t fade_frames, double ticks_per_frame) noexcept
    EVENFLOW_REALTIME
{
    // The clips of every track with plugins render first, in parallel (RT-3).
    // They play on whatever becomes of their sound, so the track is where it
    // should be when its chain plays again. A MIDI Track's play nothing here:
    // its Instrument gets silence. A Group's chain gets what the Group takes in.
    bool any = false;
    for (TrackNode& track : tracks_) {
        if (track.place.stage != stage) {
            continue;
        }
        track.block.chain = PluginChain::none;
        track.block.chain_tail = nullptr;
        any = any || track.has_chain();
    }
    if (!any) {
        return false;
    }
    auto render_clips = [&](TrackNode& track) noexcept EVENFLOW_REALTIME {
        if (track.has_chain()) {
            track.render_sound(frames, fade_frames, ticks_per_frame);
            track.run_effects(0, destinations_, track.block.out_left.data(),
                              track.block.out_right.data(), frames, fade_frames);
        }
    };
    for_each_track(bus, tracks_, stage, render_clips);

    // A chain with a plugin that is missing (PLG-50) or crashed (PLG-12) cannot
    // play; the others are sent in the rounds that follow.
    for (TrackNode& track : tracks_) {
        if (track.place.stage != stage || !track.has_chain()) {
            continue;
        }
        track.block.chain = track.can_play() ? PluginChain::sent : PluginChain::silent;
    }
    return true;
}

bool RenderGraph::send_plugins(std::size_t stage, std::uint32_t round, BlockSandboxes& sandboxes,
                               std::size_t first, std::size_t frames,
                               std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    bool more = false;
    for (TrackNode& track : tracks_) {
        if (track.place.stage == stage) {
            more = send_chain(track, round, sandboxes, first, frames, fade_frames) || more;
        }
    }
    return more;
}

bool RenderGraph::send_chain(TrackNode& node, std::uint32_t round, BlockSandboxes& sandboxes,
                             std::size_t first, std::size_t frames,
                             std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    const auto first_frame = static_cast<std::uint32_t>(first);
    const auto frame_count = static_cast<std::uint32_t>(frames);
    InstrumentNotes* const notes = node.instrument_notes.get();
    if (!node.has_chain()) {
        return false;
    }
    if (node.block.chain == PluginChain::silent) {
        // Decided before the first round: the notes it would have been sent go.
        if (round == 0 && notes != nullptr) {
            notes->skip(first_frame, frame_count);
        }
        return false;
    }
    if (node.block.chain != PluginChain::sent || round >= node.plugin_runs) {
        return false;
    }
    // This round's run: the Sandbox of its plugins, which all share one.
    const PluginNode* head_node = nullptr;
    for (const PluginNode& plugin : node.plugins) {
        if (plugin.runs() && plugin.run == round) {
            head_node = &plugin;
            break;
        }
    }
    Sandbox* const sandbox =
        head_node != nullptr ? sandboxes.open(head_node->plugin->sandbox()) : nullptr;
    if (sandbox == nullptr) {
        // Its Sandbox is late: the chain plays silence from here on in the
        // block, and what its notes would have been are dropped (PLG-12).
        node.block.chain = PluginChain::silent;
        if (round == 0 && notes != nullptr) {
            notes->skip(first_frame, frame_count);
        }
        return false;
    }
    // Effects of ours between this run and the one before take that one's output into
    // the node's block (the round's wait said it is done).
    const bool after_effects =
        round != 0 && std::any_of(node.effects.begin(), node.effects.end(), [&](const auto& effect) {
            return effect.before_run == round;
        });
    if (after_effects) {
        double* const left = node.block.out_left.data();
        double* const right = node.block.out_right.data();
        node.take_output(left, right, frames);
        node.run_effects(round, destinations_, left, right, frames, fade_frames);
    }
    // The run's first plugin takes the sound in the node's block, or the notes,
    // in round 0 or after such effects, and else the output of the run before; each
    // next one the output of the one before (TRK-1). Plugins that are
    // switched off or still loading are not in it: what reaches them goes
    // on to the next, unchanged (TRK-3).
    bool head = true;
    for (const PluginNode& plugin : node.plugins) {
        if (!plugin.runs() || plugin.run != round) {
            continue;
        }
        const SandboxSlot slot = plugin.plugin->slot();
        sandbox->add_to_block(slot, !head);
        if (head) {
            float* left = sandbox->input(slot, 0);
            float* right = sandbox->input(slot, 1);
            if (round == 0 || after_effects) {
                if (notes != nullptr && plugin.is_instrument) {
                    notes->send(*sandbox, slot, first_frame, frame_count);
                }
                for (std::size_t n = 0; n < frames; ++n) {
                    left[n] = static_cast<float>(node.block.out_left[n]);
                    right[n] = static_cast<float>(node.block.out_right[n]);
                }
            } else {
                // The run before is done (the round's wait said so), and its
                // output is floats: copied as they are, to the bit.
                const HostedPlugin& before = *node.block.chain_tail;
                std::copy_n(before.sandbox().output(before.slot(), 0), frames, left);
                std::copy_n(before.sandbox().output(before.slot(), 1), frames, right);
            }
            head = false;
        }
        plugin.plugin->parameters().send(*sandbox, slot, plugin.modulated, destinations_, frames);
        node.block.chain_tail = plugin.plugin.get();
    }
    return round + 1 < node.plugin_runs;
}

void TrackNode::take_output(double* left, double* right, std::size_t frames) const noexcept
    EVENFLOW_REALTIME
{
    // Floats, exact in 64 bits (PLG-11).
    const HostedPlugin& last = *block.chain_tail;
    std::copy_n(last.sandbox().output(last.slot(), 0), frames, left);
    std::copy_n(last.sandbox().output(last.slot(), 1), frames, right);
}

void TrackNode::run_effects(std::uint32_t run, const DestinationValues& values, double* left,
                            double* right, std::size_t frames,
                            std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    for (EffectNode& effect : effects) {
        if (effect.before_run == run) {
            effect.process(values, left, right, frames, fade_frames);
        }
    }
}

bool TrackNode::has_sound() const noexcept EVENFLOW_REALTIME
{
    switch (kind) {
    case TrackKind::group: return takes_in_sound(*this);
    case TrackKind::return_track:
        for (const SendNode* send = place.first_send; send != nullptr; send = send->next) {
            if (send->sounds()) {
                return true;
            }
        }
        return false;
    case TrackKind::audio:
    case TrackKind::midi: break;
    }
    return !playing.player.idle();
}

void TrackNode::skip_sound(std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    for (SendNode* send = place.first_send; send != nullptr; send = send->next) {
        send->skip(frames, fade_frames);
    }
}

void TrackNode::render_sound(std::size_t frames, std::size_t fade_frames,
                             double ticks_per_frame) noexcept EVENFLOW_REALTIME
{
    double* const left = block.out_left.data();
    double* const right = block.out_right.data();
    std::fill_n(left, frames, 0.0);
    std::fill_n(right, frames, 0.0);
    switch (kind) {
    case TrackKind::group: add_inputs(*this, left, right, frames); break;
    case TrackKind::return_track:
        for (SendNode* send = place.first_send; send != nullptr; send = send->next) {
            send->add_to(left, right, frames, fade_frames);
        }
        break;
    case TrackKind::audio:
    case TrackKind::midi:
        playing.player.render_audio(clips, left, right, frames, fade_frames, ticks_per_frame);
        break;
    }
}

void TrackNode::plugins_late(std::uint32_t round, const Sandbox& sandbox) noexcept
    EVENFLOW_REALTIME
{
    const bool ran_in_it = std::any_of(plugins.begin(), plugins.end(), [&](const PluginNode& node) {
        return node.runs() && node.run == round && &node.plugin->sandbox() == &sandbox;
    });
    if (block.chain == PluginChain::sent && ran_in_it) {
        block.chain = PluginChain::silent;
    }
}

void RenderGraph::plugins_late(std::size_t stage, std::uint32_t round,
                               const Sandbox& sandbox) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        if (track.place.stage == stage) {
            track.plugins_late(round, sandbox);
        }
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

bool RenderGraph::prepare_main(const MixBus& bus, std::size_t frames,
                               std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    main_.block.chain = PluginChain::none;
    main_.block.chain_tail = nullptr;
    if (!main_.has_chain()) {
        return false;
    }
    double* const left = main_.block.out_left.data();
    double* const right = main_.block.out_right.data();
    std::copy_n(bus.left, frames, left);
    std::copy_n(bus.right, frames, right);
    // As on a track, these play on whatever becomes of their sound.
    main_.run_effects(0, destinations_, left, right, frames, fade_frames);
    main_.block.chain = main_.can_play() ? PluginChain::sent : PluginChain::silent;
    return main_.block.chain == PluginChain::sent;
}

bool RenderGraph::send_main(std::uint32_t round, BlockSandboxes& sandboxes, std::size_t first,
                            std::size_t frames, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    return send_chain(main_, round, sandboxes, first, frames, fade_frames);
}

void RenderGraph::main_late(std::uint32_t round, const Sandbox& sandbox) noexcept
    EVENFLOW_REALTIME
{
    main_.plugins_late(round, sandbox);
}

void RenderGraph::finish_main(const MixBus& bus, std::size_t frames,
                              std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    switch (main_.block.chain) {
    case PluginChain::none: break;
    case PluginChain::sent: main_.take_output(bus.left, bus.right, frames); break;
    case PluginChain::silent:
        std::fill_n(bus.left, frames, 0.0);
        std::fill_n(bus.right, frames, 0.0);
        break;
    }
    main_.run_effects(EffectNode::after_runs, destinations_, bus.left, bus.right, frames,
                      fade_frames);
    main_.delay.process({bus.left, bus.right}, frames, fade_frames);
}

void RenderGraph::render_midi(const TransportBlock& block, std::span<const LiveMidiEvent> live,
                              TrackId selected, std::span<MidiBuffer* const> ports) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        InstrumentNotes* const notes = track.instrument_notes.get();
        if (notes != nullptr) {
            notes->begin_block();
        }
        PitchGateVoices* const voices =
            track.pitch_gate != nullptr ? &track.pitch_gate->voices : nullptr;
        if (voices != nullptr) {
            voices->begin_block();
        }
        // An Instrument on its way out fades with its notes held: ending them
        // would cut off one that has no release.
        const NoteOutputs out{.ports = ports,
                              .instrument = track.leaving ? nullptr : notes,
                              .pitch_gate = voices};
        if (replaced_) {
            // The notes of a track the edit removed end where they were sent.
            track.playing.notes.end_all(out);
            continue;
        }
        const bool monitored = track.midi_monitor == MidiMonitor::on
                               || (track.midi_monitor == MidiMonitor::automatic
                                   && track.id == selected);
        const HeardMidi heard = monitored ? track.midi_input : HeardMidi{};
        if (!(heard == track.playing.hearing)) {
            // The end of a note it has started hearing may not come any more.
            track.playing.notes.end_all_of(NoteSource::input, out);
            track.playing.hearing = heard;
        }
        BlockNotes sent(track.playing.notes, track.playing.previews, LiveNotes(live, heard),
                        track.midi_destination, out);
        if (track.kind == TrackKind::midi) {
            track.playing.player.render_midi(block, track.clips, sent);
        }
        sent.finish(block.frames());
    }
}

void RenderGraph::silence_midi(std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        PitchGateVoices* const voices =
            track.pitch_gate != nullptr ? &track.pitch_gate->voices : nullptr;
        track.playing.notes.end_all(NoteOutputs{
            .ports = ports, .instrument = track.instrument_notes.get(), .pitch_gate = voices});
        if (track.kind == TrackKind::midi) {
            track.playing.player = {};
        }
        track.playing.previews = {};
        if (voices != nullptr) {
            voices->silence();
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
    // The pulse in progress runs up to frame `until`, leaving the frame before
    // the next pulse low.
    std::size_t at = first;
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
        run_to(start, true);
        playing.high_left = width_frames(period_frames, seconds_per_frame);
    }
    // A pulse on the very next frame, in the next chunk or block, needs the last
    // frame here low: a faster tempo can bring it on before this one's width is up.
    const std::int64_t next = transport.rate().samples_until(transport.start(), pulse);
    run_to(end, next == static_cast<std::int64_t>(end));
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
    const auto scratch = [this](std::ptrdiff_t line) -> double* {
        return line == PitchGateNode::no_line
                   ? nullptr
                   : cv_lines_[static_cast<std::size_t>(line)].scratch.data();
    };
    for (TrackNode& track : tracks_) {
        for (ClockNode& clock : track.clocks) {
            clock.render(transport, first, count, seconds_per_frame, scratch(clock.line),
                         scratch(clock.reset_line), scratch(clock.run_line));
        }
        if (track.pitch_gate == nullptr) {
            continue;
        }
        const PitchGateNode& node = *track.pitch_gate;
        for (std::size_t v = 0; v < node.rendered.size(); ++v) {
            const PitchGateNode::VoiceLines& lines = node.lines[v];
            const PitchGateNode::Rendered& voice = node.rendered[v];
            if (double* const volts = scratch(lines.pitch)) {
                const DestinationBlock added = destinations_.at(voice.added_pitch);
                for (std::size_t n = 0; n < count; ++n) {
                    volts[n] += voice.pitch_volts[n] + added.at(n) / 12.0;
                }
            }
            if (double* const volts = scratch(lines.gate)) {
                for (std::size_t n = 0; n < count; ++n) {
                    volts[n] += voice.gate[n] * node.settings.gate_volts;
                }
            }
            if (double* const volts = scratch(lines.velocity)) {
                for (std::size_t n = 0; n < count; ++n) {
                    volts[n] += voice.velocity[n] * node.settings.velocity_max_volts;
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
        }
        std::size_t& left = line.playing.clip_hold;
        left = clipped_any ? hold : left - std::min(left, count);
        line.playing.dynamic_clipping.publish(left > 0);
    }
}

void RenderGraph::apply_main_volume(double* left, double* right, std::size_t frames,
                                    std::size_t ramp_frames) noexcept EVENFLOW_REALTIME
{
    main_ramp_.set_target(main_gain_.load(std::memory_order_relaxed), ramp_frames);
    for (std::size_t n = 0; n < frames; ++n) {
        const double gain = main_ramp_.next();
        left[n] *= gain;
        right[n] *= gain;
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

RenderGraph::RenderGraph(const Project& project, const AudioSelector& select,
                         std::span<const CvOutput> cv_outputs,
                         std::span<const MidiOutputPort> midi_ports,
                         std::span<const MidiInputPort> midi_inputs, double sample_rate,
                         const PluginResolver& resolve, const StretcherSelector& stretchers)
    : tracks_(project.tracks().size()),
      cv_lines_(cv_outputs.size()),
      time_signature_(project.time_signature()),
      project_step_(project.launch_quantization().step(project.time_signature().ticks_per_bar()))
{
    for (const Scene& scene : project.scenes()) {
        scenes_.push_back(SceneNode{.id = scene.id, .entries = {}});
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
            clock_source_ = midi_input_delays_.size();
            clock_offset_ = frames_of(port.offset_ms);
        }
        midi_input_delays_.push_back(
            static_cast<std::size_t>(std::max<std::int64_t>(0, frames_of(port.offset_ms))));
    }
    for (std::size_t n = 0; n < cv_outputs.size(); ++n) {
        const CvOutput& output = cv_outputs[n];
        CvLine& line = cv_lines_[n];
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
    // Appends a plugin to the chain of a track, or of Main.
    const auto add_to_chain = [&](TrackNode& node, const PluginDevice& device) {
        const bool is_instrument = device.role == PluginRole::instrument;
        ResolvedPlugin resolved = resolve ? resolve(device) : ResolvedPlugin{};
        node.plugins.push_back(PluginNode{.id = device.id,
                                          .plugin = std::move(resolved.plugin),
                                          .is_instrument = is_instrument,
                                          .enabled = device.enabled,
                                          .loading = resolved.loading,
                                          .crashed = resolved.crashed,
                                          .latency = resolved.latency});
        HostedPlugin* const plugin = node.plugins.back().plugin.get();
        if (plugin == nullptr) {
            return;
        }
        node.plugins.back().modulated =
            plugin->parameters().add_destinations(device.id, project.amounts(), destinations_);
        if (is_instrument) {
            node.instrument_notes = std::make_unique<InstrumentNotes>(*plugin);
            node.midi_destination = MidiDestination{.instrument = plugin};
        }
    };
    const auto add_effect_to = [&](TrackNode& node, const EffectDevice& device) {
        node.effects.emplace_back(device, sample_rate, destinations_);
        node.effects.back().plugins_before = node.plugins.size();
    };
    // Bar quantization follows the Project's time signature (TR-5, TR-10).
    const Tick ticks_per_bar = project.time_signature().ticks_per_bar();
    std::size_t next = 0;
    for (const Track& track : project.tracks()) {
        TrackNode& node = tracks_[next++];
        node.id = track.id;
        node.volume = destinations_.add(TrackVolumeDestination{track.id},
                                        DestinationRange::volume());
        node.pan = destinations_.add(TrackPanDestination{track.id}, DestinationRange::pan());
        node.mute = destinations_.add(TrackMuteDestination{track.id}, DestinationRange::mute());
        // One that is at -inf and stays there is not there at all (SEND-7).
        std::vector<TrackId> sent_to;
        for (const Send& send : track.sends) {
            const ModulationDestination level = SendLevelDestination{track.id, send.to};
            if (send.level_db > MixerStrip::min_volume_db
                || std::ranges::find(project.amounts(), level, &ModulationAmount::destination)
                       != project.amounts().end()) {
                sent_to.push_back(send.to);
            }
        }
        node.sends = std::vector<SendNode>(sent_to.size());
        for (std::size_t n = 0; n < sent_to.size(); ++n) {
            node.sends[n].to = sent_to[n];
            node.sends[n].values = &destinations_;
            node.sends[n].level = destinations_.add(SendLevelDestination{track.id, sent_to[n]},
                                                    DestinationRange::send_level());
        }
        node.kind = track.kind;
        // It comes earlier in the Project, so it is compiled by now.
        node.group = track.group ? find(*track.group) : nullptr;
        // A MIDI Track without an Instrument has no audio to put through an effect.
        const bool has_audio = track.kind != TrackKind::midi || track.instrument() != nullptr;
        // The chain, in order. Every kind of Device is compiled here: one that
        // is missing does not build.
        const auto add_plugin = [&](const PluginDevice& device) {
            if (has_audio) {
                add_to_chain(node, device);
            }
        };
        const auto add_effect = [&](const EffectDevice& device) {
            if (has_audio) {
                add_effect_to(node, device);
            }
        };
        // It plays the track's notes in place of a plugin Instrument (CV-10).
        const auto add_pitch_gate = [&](const PitchGateDevice& device) {
            node.pitch_gate = std::make_unique<PitchGateNode>(device);
            for (const PitchGateVoiceOutputs& voice : device.voices) {
                node.pitch_gate->lines.push_back({.pitch = dynamic_line_of(voice.pitch),
                                                  .gate = dynamic_line_of(voice.gate),
                                                  .velocity = dynamic_line_of(voice.velocity)});
                const std::size_t v = node.pitch_gate->rendered.size();
                const auto source = [&](VoiceOutput output) {
                    return destinations_.add_source(
                        VoiceSource{.device = device.id, .voice = v, .output = output});
                };
                PitchGateNode::Rendered rendered;
                rendered.pitch_source = source(VoiceOutput::pitch);
                rendered.gate_source = source(VoiceOutput::gate);
                rendered.velocity_source = source(VoiceOutput::velocity);
                rendered.added_pitch = destinations_.add(VoicePitchDestination{device.id, v},
                                                         DestinationRange::voice_pitch());
                node.pitch_gate->rendered.push_back(std::move(rendered));
            }
            node.midi_destination = MidiDestination{.pitch_gate = true};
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
            cv_levels_.push_back({.id = device.id, .line = index, .level = level});
        };
        const auto add_clock = [&](const ClockDevice& device) {
            node.clocks.push_back(ClockNode{.id = device.id, .settings = device});
            ClockNode& clock = node.clocks.back();
            clock.line = dynamic_line_of(device.output);
            clock.reset_line = dynamic_line_of(device.reset_output);
            clock.run_line = dynamic_line_of(device.run_output);
        };
        for (const Device& device : track.devices) {
            std::visit(Overloaded{add_plugin, add_pitch_gate, add_cv_level, add_clock, add_effect},
                       device);
        }
        node.number_runs();
        // With an Instrument, the notes are for it alone (TRK-12).
        if (track.midi_output && track.instrument() == nullptr && track.pitch_gate() == nullptr) {
            // Where the track's output port is among the device's, if it is.
            const auto port = std::ranges::find(midi_ports, track.midi_output->port,
                                                &MidiOutputPort::name);
            if (port != midi_ports.end()) {
                node.midi_destination = MidiDestination{
                    .port = static_cast<std::int32_t>(port - midi_ports.begin()),
                    .channel = static_cast<std::uint8_t>(track.midi_output->channel - 1)};
                midi_outputs_[static_cast<std::size_t>(port - midi_ports.begin())].used = true;
            }
        }
        for (std::size_t port = 0; port < midi_inputs.size(); ++port) {
            if (midi_inputs[port].track
                && (!track.midi_input.port || *track.midi_input.port == midi_inputs[port].name)) {
                node.midi_input.ports |= std::uint64_t{1} << port;
            }
        }
        if (track.midi_input.channel) {
            node.midi_input.channel = static_cast<std::uint8_t>(*track.midi_input.channel - 1);
        }
        node.midi_monitor = track.midi_input.monitor;
        for (std::size_t scene = 0; scene < track.slots.size(); ++scene) {
            const Slot& slot = track.slots[scene];
            if (scene < scenes_.size()) {
                const bool filled = slot.midi_clip.has_value() || slot.clip.has_value();
                scenes_[scene].entries.push_back(SceneEntry{
                    .track = next - 1, .clip = filled ? node.clips.size() : SceneEntry::stop});
            }
            if (slot.midi_clip) {
                const MidiClip& clip = *slot.midi_clip;
                const LaunchQuantization quantization =
                    clip.launch_quantization.value_or(project.launch_quantization());
                node.clips.push_back(ClipNode{
                    .id = clip.id,
                    .active = clip.active,
                    .launch_step = quantization.step(ticks_per_bar),
                    .content = MidiClipNode{
                        .notes = clip.notes,
                        .start = clip.start,
                        .region_end = clip.region_end(),
                        .loop = clip.loop && clip.loop_end() > clip.loop_begin(),
                        .loop_begin = clip.loop_begin(),
                        .loop_end = clip.loop_end()}});
            }
            if (slot.clip) {
                const LaunchQuantization quantization =
                    slot.clip->launch_quantization.value_or(project.launch_quantization());
                const AudioClip& clip = *slot.clip;
                if (clip.offline()) {
                    // A clip whose media is away plays silence (AUD-50): a
                    // clip like any other, so it launches, stops and is
                    // replaced as one, over a shared buffer of silence made
                    // here, not on the audio thread (RT-1).
                    const std::shared_ptr<const AudioData>& silence = offline_silence();
                    node.clips.push_back(ClipNode{
                        .id = clip.id,
                        .active = clip.active,
                        .launch_step = quantization.step(ticks_per_bar),
                        .content = AudioClipNode{.audio = silence,
                                                 .settings = {.start = 0,
                                                              .end = silence->frames(),
                                                              .gain = 1.0,
                                                              .declick = false,
                                                              .stretch = nullptr},
                                                 .plan = nullptr}});
                    continue;
                }
                // The clip's region is in frames of its file; the audio the
                // graph plays may be at another rate.
                const auto audio = select(clip.audio);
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
                    plan = std::make_shared<const StretchPlan>(StretchPlan{
                        .stretchers = clip.stretch_mode == StretchMode::high_quality && stretchers
                                          ? stretchers(track.id,
                                                       {.scale = clip.sounding_pitch_scale(),
                                                        .preserve_formants =
                                                            clip.sounding_pitch_scale() != 1.0
                                                            && clip.preserve_formants})
                                          : nullptr,
                        .map = AnchorMap(clip.anchors,
                                         static_cast<double>(played.sample_rate())
                                             / static_cast<double>(clip.audio->sample_rate()),
                                         frames_per_tick(played.sample_rate(), clip.source_tempo)),
                        .start_tick = static_cast<double>(clip.start_tick),
                        .end_tick = static_cast<double>(end),
                        .loop = loops,
                        .loop_start_tick = static_cast<double>(loop_start),
                        .loop_end_tick = static_cast<double>(loop_start + loop_length),
                        .pitch_scale = clip.sounding_pitch_scale()});
                }
                node.clips.push_back(ClipNode{
                    .id = clip.id,
                    .active = clip.active,
                    .launch_step = quantization.step(ticks_per_bar),
                    .content =
                        AudioClipNode{.audio = audio,
                                      .settings = {.start = frames_here(clip.start),
                                                   .end = frames_here(clip.region_end()),
                                                   .gain = db_to_gain(clip.gain_db),
                                                   .declick = clip.declick,
                                                   .stretch = plan.get()},
                                      .plan = plan}});
            }
        }
    }
    main_.id = main_track;
    for (const Device& device : project.main().devices) {
        if (const auto* const plugin = std::get_if<PluginDevice>(&device)) {
            add_to_chain(main_, *plugin);
        } else if (const auto* const effect = std::get_if<EffectDevice>(&device)) {
            add_effect_to(main_, *effect);
        }
    }
    main_.number_runs();
    find_loops();
    compensate_latency();
    // Every Destination is known by now, and every voice that is a Source; the
    // Amounts come last.
    for (const Lfo& lfo : project.modulators()) {
        destinations_.add_lfo(lfo, ticks_per_bar);
    }
    for (const Track& track : project.tracks()) {
        for (const Lfo& lfo : track.modulators) {
            destinations_.add_lfo(lfo, ticks_per_bar);
        }
    }
    destinations_.connect(project.amounts());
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
}

void RenderGraph::follow_modulated_levels() noexcept EVENFLOW_REALTIME
{
    for (const CvLevelNode& node : cv_levels_) {
        if (!destinations_.unmodulated(node.level)) {
            cv_lines_[node.line].dynamic = true;
        }
    }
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
            node->playing.player.launch(launched, asked, launched.launch_step);
        }
    }
}

void RenderGraph::stop_track(TrackId track, std::optional<Tick> asked) noexcept EVENFLOW_REALTIME
{
    for (TrackNode& node : tracks_) {
        if (node.is_or_is_in(track)) {
            node.playing.player.stop(asked, project_step_);
        }
    }
}

void RenderGraph::launch_scene(SceneId scene, std::optional<Tick> asked) noexcept
    EVENFLOW_REALTIME
{
    launch_row(scene, std::nullopt, asked);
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
                track.playing.player.stop(asked, project_step_);
            } else {
                track.playing.player.launch(track.clips[entry.clip], asked, project_step_);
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

void TrackNode::number_runs()
{
    const Sandbox* in = nullptr;
    auto effect = effects.begin(); // the first that no run is known to come after
    for (std::size_t n = 0; n < plugins.size(); ++n) {
        PluginNode& plugin = plugins[n];
        if (plugin.skipped()) {
            continue;
        }
        // Before one that is missing, the chain plays silence: no run comes.
        for (; effect != effects.end() && effect->plugins_before <= n; ++effect) {
            effect->before_run = plugin_runs;
            in = nullptr;
        }
        if (!plugin.runs()) {
            continue;
        }
        if (in != &plugin.plugin->sandbox()) {
            ++plugin_runs;
        }
        in = &plugin.plugin->sandbox();
        plugin.run = plugin_runs - 1;
    }
}

void TrackNode::take_over_from(TrackNode& old, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    playing = std::move(old.playing);
    old.playing.player = {};
    old.playing.previews = {};
    old.playing.notes = {};
    old.playing.hearing = {};
    old.gone_on = true;
    if (old.output() != output()) {
        // Into another sum: from the one it was in, over a fade (RT-2). A move that
        // was still fading is done at once.
        playing.former_output = old.output();
        playing.moved = {};
        playing.moved.set_target(0.0, 0);
        playing.moved.set_target(1.0, fade_frames);
    }
    playing.player.follow(clips, fade_frames);
    take_over_each(plugins, old.plugins);
    take_over_each(clocks, old.clocks);
    if (pitch_gate && old.pitch_gate) {
        pitch_gate->voices.take_over_from(old.pitch_gate->voices);
    }
    if (instrument_notes && old.instrument_notes
        && instrument_notes->play(old.midi_destination.instrument)) {
        *instrument_notes = *old.instrument_notes;
    }
    // The instances are this graph's to run now. If none of them is, and an
    // Instrument was playing, that fades out in the old graph.
    bool shared = false;
    for (const PluginNode& plugin : plugins) {
        for (const PluginNode& before : old.plugins) {
            shared = shared || (before.plugin && before.plugin == plugin.plugin);
        }
    }
    old.leaving = old.instrument_notes && !shared;
    old.plugins_live = old.leaving;
    // What was held back still sounds: here, or where the track fades out.
    if (old.leaving) {
        return;
    }
    delay.take_over_from(old.delay);
    for (EffectNode& effect : effects) {
        const auto before = std::ranges::find(old.effects, effect.id, &EffectNode::id);
        if (before != old.effects.end()) {
            effect.take_over_from(*before);
        } else {
            effect.come_in();
        }
    }
    for (SendNode& send : sends) {
        const auto before = std::ranges::find(old.sends, send.to, &SendNode::to);
        if (before != old.sends.end()) {
            send.take_over_from(*before);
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

void TrackNode::publish_clips() noexcept EVENFLOW_REALTIME
{
    const auto published = [](std::optional<ClipId> clip) noexcept EVENFLOW_REALTIME {
        return clip ? static_cast<std::uint64_t>(*clip) : 0;
    };
    playing.clip.publish(published(playing.player.playing()));
    playing.progress.publish(playing.player.progress(clips));
    playing.pending.publish(published(playing.player.pending()));
}

void RenderGraph::take_over_from(RenderGraph& previous, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    for (TrackNode& track : tracks_) {
        if (TrackNode* old = previous.find(track.id)) {
            track.take_over_from(*old, fade_frames);
        }
    }
    main_.take_over_from(previous.main_, fade_frames);
    click_delay_.take_over_from(previous.click_delay_);
    main_ramp_ = previous.main_ramp_;
    destinations_.take_over_from(previous.destinations_);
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
    // the strip what comes after them, an Instrument, a Group's effects, what Sends
    // still bring a Return, or sound that is late.
    for (TrackNode& old : previous.tracks()) {
        const bool sounds_on = old.instrument_notes || previous.main_.input_latency != 0
                               || old.kind == TrackKind::return_track || old.effects_ring()
                               || (old.kind == TrackKind::group && old.has_chain());
        if (sounds_on && find(old.id) == nullptr) {
            old.leaving = true;
        }
        old.playing.player.fade_out(fade_frames);
    }
    previous.replaced_ = true;
}

} // namespace evenflow::engine
