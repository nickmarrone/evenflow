// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>

#include <evenflow/engine/audio_file.hpp>

#include <evenflow/engine/reverse.hpp>

#include <evenflow/engine/resample.hpp>

#include "block_renderer.hpp"
#include "program_memory.hpp"
#include "graph_builder.hpp"
#include "render_graph.hpp"
#include "scene_player.hpp"
#include "sound_takes.hpp"
#include "stretch_engine.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace evenflow::engine {

namespace {

// The first tick of the block from that frame on, less than a millisecond later; the one after
// the block if it has no more.
Tick tick_from(const TransportBlock& block, std::uint32_t frame) noexcept EVENFLOW_REALTIME
{
    const TickPosition there = block.rate().advance(block.start(), frame);
    return std::max(block.first_tick(), there.tick + (there.fraction > 0 ? 1 : 0));
}
// How many blocks the outputs stay closed once all is emptied (TR-14): a plugin is told
// with the next block, and may answer a block or two later.
constexpr int blocks_to_empty = 4;
} // namespace

Engine::Engine()
    : block_renderer_(std::make_unique<BlockRenderer>(performance_)),
      scenes_(std::make_unique<ScenePlayer>()),
      live_midi_(std::make_unique<LiveMidi>())
{
}

Engine::Engine(PerformanceMonitor::Clock clock)
    : performance_(clock),
      block_renderer_(std::make_unique<BlockRenderer>(performance_)),
      scenes_(std::make_unique<ScenePlayer>()),
      live_midi_(std::make_unique<LiveMidi>())
{
}

// What is held of a clip, and the sound that it is of.
struct HeldStart {
    std::shared_ptr<const AudioData> audio;
    std::unique_ptr<const HeldSpans> held; // goes first
};

Engine::~Engine() = default;

void Engine::prepare(const AudioFormat& format)
{
    ++times_prepared_;
    const double rate = std::round(format.sample_rate);
    // `!(a && b)` also refuses NaN.
    if (!(rate >= 1.0 && rate <= static_cast<double>(std::numeric_limits<std::uint32_t>::max()))) {
        throw std::invalid_argument("Engine::prepare: the sample rate must be a positive whole number");
    }
    if (format.realtime) {
        bring_in_program();
    }
    guest_.store(nullptr, std::memory_order_seq_cst);
    device_runs_.fetch_add(1, std::memory_order_acq_rel);
    format_ = format;
    recorder_.end_all(); // which no block does now
    transport_.prepare(static_cast<std::uint32_t>(rate));
    midi_silenced_ = false;
    live_midi_->prepare(format.midi_input_ports);
    midi_delays_.assign(format.midi_output_ports, MidiDelay{});
    midi_clocks_.assign(format.midi_output_ports, MidiClock{});
    rest_outputs_.assign(format.output_channels, nullptr);
    rest_inputs_.assign(format.input_channels, nullptr);
    heard_inputs_.assign(format.input_channels, nullptr);
    round_trip_test_.reset();
    answer_test_.reset();
    oscillator_link_.reset();
    rest_midi_in_.assign(format.midi_input_ports, MidiBuffer{});
    rest_midi_out_.assign(format.midi_output_ports, MidiBuffer{});
    rest_midi_inputs_.clear();
    for (const MidiBuffer& port : rest_midi_in_) {
        rest_midi_inputs_.push_back(&port);
    }
    rest_midi_outputs_.clear();
    for (MidiBuffer& port : rest_midi_out_) {
        rest_midi_outputs_.push_back(&port);
    }
    clock_source_ = {}; // it is prepared for when it is there
    clock_delay_ = MidiDelay{};
    released_.store(false, std::memory_order_release);
    const auto new_rate = static_cast<std::uint32_t>(rate);
    const bool rate_changed = new_rate != device_rate_;
    device_rate_ = new_rate;
    waits_for_disk_ = format.waits_for_disk;
    metronome_.prepare(static_cast<std::uint32_t>(rate));
    performance_.prepare(rate);
    fade_frames_ =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(rate * fade_seconds)));
    seconds_per_frame_ = 1.0 / rate;
    preview_frames_ = static_cast<std::uint32_t>(
        std::max(1.0, std::min(std::round(rate * preview_seconds), 4.0e9)));
    ramp_frames_ = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::lround(rate * mixer_ramp_seconds)));
    // A longer block is rendered in parts the Sandbox takes in one go.
    const std::size_t capacity =
        std::clamp<std::uint32_t>(format.max_block_frames, 1, Sandbox::max_block_frames);
    const bool capacity_changed = capacity != left_.size();
    device_block_frames_ = std::max<std::size_t>(format.max_block_frames, 1);
    recorder_.prepare(device_block_frames_);
    left_.assign(capacity, 0.0);
    right_.assign(capacity, 0.0);
    click_.assign(capacity, 0.0);
    cue_left_.assign(capacity, 0.0);
    cue_right_.assign(capacity, 0.0);
    preview_left_.assign(capacity, 0.0);
    preview_right_.assign(capacity, 0.0);
    silence_ = {};
    // No block runs now, so the graphs can make room for the new capacity. What
    // the last device was still to play is not for this one.
    graphs_.for_each_held([&](RenderGraph& graph) {
        graph.reserve_block(capacity, device_block_frames_);
        graph.clear_delays();
    });
    // The render threads start, or more of them, if more are asked for.
    block_renderer_->prepare({.sample_rate = rate,
                              .block_frames = format.max_block_frames,
                              .realtime = format.realtime,
                              .fade_frames = fade_frames_,
                              .ramp_frames = ramp_frames_});
    plugins_.play_in_time(
        format.realtime
            ? std::chrono::nanoseconds(std::llround(
                  1.0e9 * static_cast<double>(std::max(format.max_block_frames, 1U)) / rate))
            : std::chrono::nanoseconds::zero());
    meter_slot_frames_ = LevelMeter::slot_frames_for(rate);
    // Plugins are activated for the rate and block size too.
    if ((rate_changed || capacity_changed) && compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::set_render_threads(std::size_t threads)
{
    block_renderer_->set_render_threads(threads);
}

void Engine::listen_to_band(DeviceId device, std::optional<std::size_t> band) noexcept
{
    block_renderer_->listen_to_band(band ? device : DeviceId{}, band.value_or(0));
}

void Engine::listen_to_sidechain(DeviceId device) noexcept
{
    listened_ = device;
    block_renderer_->listen_to(device);
}

std::size_t Engine::render_threads() const noexcept
{
    return block_renderer_->render_threads();
}

void Engine::process(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    // Before released_ is read, as end_recording_without_device() reads them the other way.
    in_block_.store(true, std::memory_order_seq_cst);
    process_device_block(block);
    device_frame_ += block.frames;
    device_frames_.store(device_frame_, std::memory_order_release); // all is told of them
    in_block_.store(false, std::memory_order_release);
}

void Engine::process_device_block(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    // Each MIDI port starts the block with nothing to send.
    for (MidiBuffer* port : block.midi_outputs) {
        port->clear();
    }
    if (released_.load(std::memory_order_seq_cst)) {
        (void)recorder_.close();
        // The engine has stopped: nothing is played and every output, CV
        // included, is at 0 at once (CV-7). Notes still sounding end first,
        // once (MID-11).
        if (!midi_silenced_) {
            midi_silenced_ = true;
            const std::size_t ports = std::min(midi_delays_.size(), block.midi_outputs.size());
            const RenderGraph* const newest = graphs_.playing();
            const auto instruments = newest != nullptr ? newest->instruments()
                                                       : std::span<const TrackInstrument>{};
            graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
                graph.silence_midi(block.midi_outputs, instruments);
            });
            for (std::size_t port = 0; port < ports; ++port) {
                midi_clocks_[port].finish(*block.midi_outputs[port]);
                midi_delays_[port].finish(*block.midi_outputs[port]);
            }
        }
        for (float* output : block.outputs) {
            std::fill_n(output, block.frames, 0.0f);
        }
        return;
    }
    if (AudioCallback* const guest = guest_.load(std::memory_order_seq_cst)) {
        guest->process(block);
        return;
    }
    // A block that overruns is counted and nothing more (RT-4).
    const std::int64_t begin = performance_.begin_block();
    const std::uint64_t xruns = performance_.xruns();
    device_lost_some_ = xruns != std::exchange(seen_xruns_, xruns);
    // What there was no block for since the one before.
    const double since = static_cast<double>(begin - std::exchange(block_began_, begin)) * 1.0e-9
                         * device_rate_;
    const double lost = since - static_cast<double>(std::exchange(frames_before_, block.frames));
    device_lost_ = device_lost_some_ && lost > 0.0
                       ? static_cast<std::uint32_t>(std::min(lost, 60.0 * device_rate_))
                       : 0;
    recorder_.sounds().begin_block(block.frames);
    const bool rests = rests_.load(std::memory_order_relaxed);
    rest_.set_target(rests ? 0.0 : 1.0, fade_frames_);
    if (rests) {
        transport_.stop_at_once();
        process_block({.inputs = {},
                       .outputs = block.outputs,
                       .frames = block.frames,
                       .midi_outputs = block.midi_outputs,
                       .midi_inputs = {}});
    } else {
        input_meters_.measure(block.inputs, block.frames);
        answer_due_ = answer_test_.hear(block, played_);
        const bool clicks = answer_due_ && clicks_;
        if (const auto tested = round_trip_test_.input()) {
            round_trip_test_.hear(block);
            const std::size_t inputs = std::min(heard_inputs_.size(), block.inputs.size());
            for (std::size_t n = 0; n < inputs; ++n) {
                heard_inputs_[n] = n != *tested ? block.inputs[n] : nullptr;
            }
            process_block({.inputs = std::span(heard_inputs_).first(inputs),
                           .outputs = block.outputs,
                           .frames = block.frames,
                           .midi_outputs = block.midi_outputs,
                           .midi_inputs = block.midi_inputs});
            round_trip_test_.play(block, played_);
        } else {
            process_block(block);
        }
        if (clicks) {
            click(block);
        }
    }
    oscillator_link_.process(block, rests || std::exchange(silenced_, false));
    recorder_.sounds().write(block.inputs, device_frame_, block.frames, device_lost_some_,
                             device_lost_, fade_frames_);
    if (RenderGraph* const graph = graphs_.playing()) {
        recorder_.sounds().stop_listening(*graph);
    }
    block_renderer_->work_ahead(graphs_);
    performance_.end_block(begin, block.frames);
}

void Engine::click(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    constexpr float level = 0.5F;
    const std::uint32_t frames = std::min(block.frames, std::max(1U, device_rate_ / 1000));
    const auto add = [&](std::uint32_t channel) noexcept EVENFLOW_REALTIME {
        for (std::uint32_t n = 0; channel < block.outputs.size() && n < frames; ++n) {
            block.outputs[channel][n] += level;
        }
    };
    add(clicks_->left);
    if (clicks_->right) {
        add(*clicks_->right);
    }
}

const IncomingClock* Engine::follow_clock(const AudioBlock& block,
                                          const RenderGraph* graph) noexcept EVENFLOW_REALTIME
{
    const ClockSource source = graph != nullptr ? graph->clock_source() : ClockSource{};
    const CvClockInputs* const modular = source.is_modular() ? graph->cv_clock() : nullptr;
    clock_messages_.clear();
    if (source != clock_source_) {
        clock_source_ = source;
        cv_clock_gates_.prepare(device_rate_);
        incoming_clock_.prepare(
            device_rate_,
            modular != nullptr
                ? std::optional(IncomingClock::Modular{.pulses = modular->source.pulses,
                                                       .has_run = modular->run.has_value(),
                                                       .starts = modular->source.starts})
                : std::nullopt);
        // What waits of the other source's is not for this one.
        clock_delay_.finish(clock_messages_);
        clock_messages_.clear();
    }
    if (!source.exists()) {
        return nullptr;
    }
    if (modular != nullptr) {
        cv_clock_gates_.hear(*modular, block.inputs, block.frames, clock_messages_);
    } else if (*source.midi_input < block.midi_inputs.size()) {
        for (const MidiEvent& event : block.midi_inputs[*source.midi_input]->events()) {
            if (event.frame < block.frames && event.message.is_clock_message()) {
                clock_messages_.push(event.frame, event.message);
            }
        }
    }
    const std::int64_t offset = graph->clock_offset();
    clock_delay_.process(clock_messages_, block.frames,
                         static_cast<std::size_t>(std::max<std::int64_t>(0, offset)));
    // It cannot have come before it did, but it can count as if it had.
    incoming_clock_.process(clock_messages_.events(), block.frames,
                            static_cast<double>(std::max<std::int64_t>(0, -offset)));
    return &incoming_clock_;
}

void Engine::process_block(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    graphs_.take_offered(fade_frames_);
    RenderGraph* const current = graphs_.playing();
    if (current != nullptr) {
        current->set_waits_for_disk(waits_for_disk_);
    }
    const Presses presses = hear_triggers(block);
    const bool silences =
        silence_requested_.exchange(false, std::memory_order_acq_rel) || presses.silences;
    if (silences) {
        transport_.stop_at_once();
        preview_.silence();
        silenced_ = true;
    }
    if (presses.plays) {
        transport_.play_at(*presses.plays);
    }
    if (presses.launches && !presses.plays) {
        transport_.play_for_launch_at(*presses.launches);
    }
    const bool plays = transport_.playing();
    if (presses.stops && !plays) {
        transport_.stop_at_once(); // a count-in, or a wait for the clock
    }
    if (jump_is_ready()) {
        transport_.jump_now();
    }
    // Unless a track was armed when a recording began, the range does nothing then (REC-22).
    const bool armed = any_armed();
    const bool goes_round = recorder_.goes_round(armed);
    transport_.set_loop(current != nullptr && goes_round
                            ? current->loop()
                            : std::nullopt);
    transport_.set_song(current != nullptr ? &current->song() : nullptr);
    transport_.set_count_in(
        recorder_.count_in(armed, current != nullptr && current->recording_waits()));
    // The transport runs whether or not anything plays (TR-1).
    const IncomingClock* const clock = follow_clock(block, current);
    const SharedBeat* const shared =
        clock == nullptr ? tempo_sync_.hear(block.frames, device_rate_, bar_) : nullptr;
    transport_.share(shared);
    TransportBlock transport = transport_.process(block.frames, clock);
    bar_ = transport.meter().signature.ticks_per_bar();
    if (shared != nullptr) {
        tempo_sync_.tell(transport_);
        if (const auto tempo = transport_.took_tempo()) {
            // It becomes the Project's as a Scene's does.
            (void)scene_changes_.try_push(SceneChange{.tempo = tempo, .time_signature = {}});
        }
    }

    played_ = transport.playing();
    const std::optional<std::uint32_t> stops =
        transport.playing() ? presses.stops : std::nullopt;

    if (test_problem_requested_.exchange(false, std::memory_order_acq_rel)) {
        post_problem({ProblemKind::test, 0, 0});
    }
    if (transport.loses_clock()) {
        post_problem({ProblemKind::lost_sync, 0, 0});
    }

    if (transport.halts()) {
        scenes_->reset();
    }
    if (current != nullptr) {
        for (TrackNode& track : current->tracks()) {
            track.playing.player.follow_transport(transport);
        }
    }
    apply_commands(transport);
    apply_pads(block, transport);
    if (hears_controls_.load(std::memory_order_relaxed)) {
        report_controls(block);
    }
    if (silences) {
        begin_silence();
    }
    while (const auto clear = clears_.try_pop()) {
        if (current != nullptr) {
            current->clear_sound(clear->track, clear->device, fade_frames_);
        }
    }
    // A Scene's tempo and time signature come on the sample its clips start on (GRID-45): a
    // block is at one tempo, so there it ends, and what is left is another. So it does where a
    // Scene's Next Action happens, that the tracks have one such thing in a block to do.
    const std::span<const SceneNode> scenes =
        current != nullptr ? current->scenes() : std::span<const SceneNode>{};
    scenes_->follow(transport, scenes);
    std::uint32_t from = 0;
    std::optional<ScenePlayer::Turn> begun; // by itself, as the part began
    const auto render = [&]() noexcept EVENFLOW_REALTIME {
        if (const auto turn = begun ? begun : scenes_->next_turn(transport, scenes);
            current != nullptr && turn && turn->by_itself
            && turn->kind != ScenePlayer::Turn::Kind::play_on) {
            current->come(turn->scene, turn->tick);
        }
        begun.reset();
        render_part(block, from, transport);
        scenes_->passed(transport.frames());
        from += transport.frames();
    };
    // More than there can be, but for Scenes of a few samples, which are late then.
    constexpr int max_turns = 8;
    if (Transport::count_in_ends(transport)) {
        transport = transport_.end_count_in(transport);
        if (transport.frames() > 0) {
            render();
        }
        transport = transport_.process_rest(block.frames - from);
        if (current != nullptr) {
            for (TrackNode& track : current->tracks()) {
                track.playing.player.follow_transport(transport);
            }
        }
        scenes_->follow(transport, scenes);
    }
    for (int n = 0; n < max_turns;) {
        const std::optional<ScenePlayer::Turn> turn = scenes_->turn_in(transport, scenes);
        const std::optional<Tick> change = next_change(transport);
        std::optional<Tick> stops_at = stop_at_;
        if (stops && transport.playing()) {
            // Its tick in this part: in the one before, time may have run otherwise.
            const Tick tick = tick_from(transport, *stops > from ? *stops - from : 0);
            stops_at = stops_at ? std::min(*stops_at, tick) : tick;
        }
        if (current != nullptr && stops_at_places_.load(std::memory_order_relaxed)) {
            const auto stop = current->next_stop(transport_.came_from());
            if (stop && (!stops_at || *stop < *stops_at)) {
                stops_at = stop;
            }
        }
        // To a place, from the boundary on (TLN-15).
        if (const auto leaves = transport_.leaves_in(transport);
            leaves && (!turn || turn->tick >= *leaves) && (!change || *change >= *leaves)
            && (!stops_at || !transport.contains(*stops_at) || *stops_at >= *leaves)) {
            const bool sounds = transport.sample_offset(*leaves) > 0;
            transport = transport_.end_before(transport, *leaves);
            if (sounds) {
                render();
            }
            transport_.arrive();
            transport = transport_.process_rest(block.frames - from);
            if (current != nullptr) {
                for (TrackNode& track : current->tracks()) {
                    track.playing.player.follow_transport(transport);
                }
            }
            scenes_->follow(transport, scenes);
            continue; // it goes only once
        }
        // Where the loop range ends it goes on at its start (TR-19), whose tick sounds in
        // place of the end's.
        if (const auto& loop = transport.loop();
            loop && transport.playing() && transport.contains(loop->end)
            && (!turn || turn->tick >= loop->end) && (!change || *change >= loop->end)
            && (!stops_at || *stops_at >= loop->end)) {
            const bool sounds = transport.sample_offset(loop->end) > 0;
            transport = transport_.end_before(transport, loop->end);
            if (sounds) {
                render();
            }
            transport_.go_round();
            recorder_.went_round(loop->end);
            transport = transport_.process_rest(block.frames - from);
            if (current != nullptr) {
                for (TrackNode& track : current->tracks()) {
                    track.playing.player.follow_transport(transport);
                }
            }
            scenes_->follow(transport, scenes);
            continue; // a range is longer than a few samples
        }
        if (stops_at && transport.playing() && transport.contains(*stops_at)
            && (!turn || turn->tick >= *stops_at) && (!change || *change >= *stops_at)) {
            const bool sounds = transport.sample_offset(*stops_at) > 0;
            transport = transport_.end_before(transport, *stops_at);
            if (sounds) {
                render();
            }
            transport_.stop_here();
            transport = transport_.process_rest(block.frames - from);
            scenes_->reset();
            if (current != nullptr) {
                for (TrackNode& track : current->tracks()) {
                    track.playing.player.follow_transport(transport);
                }
            }
            break;
        }
        // Where the song has another tempo or time signature, another part begins too (TMP-3).
        if (change && (!turn || *change <= turn->tick)) {
            transport = transport_.end_before(transport, *change);
            render();
            transport = transport_.process_rest(block.frames - from);
            for (TrackNode& track : current->tracks()) {
                track.playing.player.follow_meter(transport);
            }
            continue; // one of these is longer than a few samples
        }
        if (!turn) {
            break;
        }
        ++n;
        const std::uint32_t before = transport.sample_offset(turn->tick);
        const bool sets = turn->scene != nullptr
                          && (turn->scene->tempo || turn->scene->time_signature);
        const bool tells = turn->by_itself && turn->kind != ScenePlayer::Turn::Kind::play_on;
        if (!sets && !tells) {
            scenes_->take(*turn, before, scenes);
            continue;
        }
        transport = transport_.end_before(transport, turn->tick);
        if (before > 0) {
            render();
        }
        if (sets) {
            change_to_scene(*turn->scene);
        }
        scenes_->take(*turn, 0, scenes);
        transport = transport_.process_rest(block.frames - from);
        if (current != nullptr) {
            for (TrackNode& track : current->tracks()) {
                track.playing.player.follow_meter(transport);
            }
        }
        if (tells) {
            begun = turn;
        }
    }
    if (stops && transport.playing()) {
        transport_.stop_at_once(); // after the block's last tick: with the next
    }
    render();
    preparing_.left -= block.frames;
    preparing_.disk_left -= block.frames;
    go_on_clearing();
}

bool Engine::any_armed() const noexcept EVENFLOW_REALTIME
{
    RenderGraph* const graph = graphs_.playing();
    return graph != nullptr
           && (graph->has_tapes()
               || std::ranges::any_of(graph->tracks(), [](const TrackNode& track) {
                      return track.armed.load(std::memory_order_relaxed);
                  }));
}

std::optional<Tick> Engine::next_change(const TransportBlock& block) const noexcept
    EVENFLOW_REALTIME
{
    std::optional<Tick> next = transport_.next_change(block);
    if (const LoopRange* const range = recorder_.punch_range(graphs_.playing());
        range != nullptr && block.playing()) {
        for (const Tick edge : {range->start, range->end}) {
            if (edge > block.first_tick() && edge < block.end_tick() && (!next || edge < *next)) {
                next = edge;
            }
        }
    }
    return next;
}

bool Engine::jump_is_ready() noexcept EVENFLOW_REALTIME
{
    if (!transport_.jump_waits()) {
        return false;
    }
    RenderGraph* const graph = graphs_.playing();
    if (graph == nullptr) {
        return true;
    }
    // A stretched clip that is not quite ready is made so when it starts, but the disk cannot
    // be waited for then.
    const bool late = preparing_.left <= 0;
    const bool disk_late = preparing_.disk_left <= 0;
    return std::ranges::all_of(graph->tracks(), [&](const TrackNode& track) noexcept
                                                    EVENFLOW_REALTIME {
        return (late || track.playing.player.is_prepared())
               && (disk_late || track.playing.player.has_sound_there());
    });
}

void Engine::prepare_place(const TransportBlock& transport) noexcept EVENFLOW_REALTIME
{
    // What the Timeline has where the transport is to go, or stands, is got ready (TR-15).
    // What a stretched clip needs for that is spread over the blocks before: the more there
    // are, over the more of them.
    constexpr std::int64_t frames_for_each = 768;
    constexpr double most_seconds = 0.5;
    RenderGraph& graph = *graphs_.playing();
    const SongRate rate = transport.along();
    const auto most_frames = static_cast<std::int64_t>(most_seconds * rate.sample_rate());
    std::optional<Tick> target; // which stays while the exact place may differ by a sample
    std::optional<TickPosition> at;
    std::int64_t lead = -1; // unless it is known when it goes there
    if (const auto jump = transport_.jump_waits()) {
        target = *jump;
        at = TickPosition{.tick = *jump};
    } else if (!transport.playing()) {
        at = transport.start();
        target = at->tick;
    } else {
        const auto leaves = transport_.leaves_at();
        const auto& loop = transport.loop();
        if (leaves || loop) {
            const Tick end = leaves ? *leaves : loop->end;
            const Tick start = leaves ? *transport_.goes_to() : loop->start;
            const std::int64_t left = rate.samples_until(transport.start(), end);
            lead = std::max<std::int64_t>(left - transport.frames(), 0);
            if (lead < most_frames) {
                target = start;
                at = rate.advance(transport.start(), left);
                at->tick += start - end;
            }
        }
    }
    const Tempo tempo = transport.rate().tempo();
    const bool anew =
        target != preparing_.at || (!transport.playing() && tempo != preparing_.tempo);
    if (anew && at && lead < 0) {
        const Tick tick = at->tick + (at->fraction > 0 ? 1 : 0);
        const auto count =
            std::ranges::count_if(graph.tracks(), [tick](const TrackNode& track) noexcept
                                                      EVENFLOW_REALTIME {
                return track.playing.player.takes_time_at(tick, track.all_clips());
            });
        preparing_.left =
            std::min(static_cast<std::int64_t>(count) * frames_for_each, most_frames);
        const bool from_disk =
            std::ranges::any_of(graph.tracks(), [tick](const TrackNode& track) noexcept
                                                    EVENFLOW_REALTIME {
                return track.playing.player.plays_from_disk_at(tick, track.all_clips());
            });
        preparing_.disk_left = from_disk ? most_frames : 0;
    }
    preparing_.at = target;
    preparing_.tempo = tempo;
    if (lead < 0) {
        lead = std::max<std::int64_t>(preparing_.left, 0);
    }
    for (TrackNode& track : graph.tracks()) {
        if (!track.playing.player.prepare_back(transport, track.all_clips())) {
            track.playing.player.prepare_at(at, rate, transport.loop(),
                                            static_cast<std::size_t>(lead), anew,
                                            track.all_clips());
        }
    }
}

void Engine::begin_silence() noexcept EVENFLOW_REALTIME
{
    // Whatever was asked for before it is not to come after it.
    deferred_count_ = 0;
    scenes_->reset();
    if (RenderGraph* const graph = graphs_.playing()) {
        graph->cancel(std::nullopt);
    }
    notes_end_ = true;
    silence_.begin(fade_frames_);
}

void Engine::end_notes(std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME
{
    RenderGraph* const current = graphs_.playing();
    const auto instruments =
        current != nullptr ? current->instruments() : std::span<const TrackInstrument>{};
    graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        graph.silence_midi(ports, instruments);
    });
    // For what a synthesizer still holds, whoever sent it: All Notes Off, All Sound Off.
    for (MidiBuffer* const port : ports) {
        for (std::uint8_t channel = 0; channel < 16; ++channel) {
            const auto status = static_cast<std::uint8_t>(0xB0U | channel);
            port->push(0, MidiMessage{status, 123, 0});
            port->push(0, MidiMessage{status, 120, 0});
        }
    }
}

void Engine::silence_outputs(const AudioBlock& block, std::size_t first,
                             std::size_t frames) noexcept EVENFLOW_REALTIME
{
    if (!rest_.settled() || rest_.value() != 1.0) {
        for (std::size_t n = first; n < first + frames; ++n) {
            const auto share = static_cast<float>(rest_.next());
            for (float* const output : block.outputs) {
                output[n] *= share;
            }
        }
    }
    if (silence_.open()) {
        return;
    }
    for (std::size_t n = first; n < first + frames; ++n) {
        const auto share = static_cast<float>(silence_.next());
        for (float* const output : block.outputs) {
            output[n] *= share;
        }
    }
}

void Engine::go_on_clearing() noexcept EVENFLOW_REALTIME
{
    if (silence_.end_block(blocks_to_empty, fade_frames_)) {
        graphs_.for_each(
            [](RenderGraph& graph) noexcept EVENFLOW_REALTIME { graph.forget_all_sound(); });
    }
    if (RenderGraph* const graph = graphs_.playing()) {
        graph->go_on_clearing(fade_frames_);
    }
}

void Engine::change_to_scene(const SceneNode& scene) noexcept EVENFLOW_REALTIME
{
    // While a clock is followed, a Scene's tempo is ignored (GRID-47).
    SceneChange made{.tempo = scene.tempo, .time_signature = scene.time_signature};
    if (!transport_.change(made.tempo, made.time_signature)) {
        made.tempo.reset();
    }
    if (const RenderGraph* const graph = graphs_.playing();
        graph != nullptr && graph->song().changes_signature()) {
        made.time_signature.reset();
    }
    if (made.tempo || made.time_signature) {
        (void)scene_changes_.try_push(made);
    }
}

std::optional<SceneChange> Engine::take_scene_change() noexcept
{
    const std::optional<SceneChange> change = scene_changes_.try_pop();
    if (change && change->tempo) {
        known_tempo_ = *change->tempo;
    }
    if (change && change->time_signature) {
        known_signature_ = *change->time_signature;
    }
    return change;
}

void Engine::render_part(const AudioBlock& block, std::uint32_t from,
                         const TransportBlock& transport) noexcept EVENFLOW_REALTIME
{
    part_from_ = from;
    if (from == 0) {
        render_block({.inputs = block.inputs,
                      .outputs = block.outputs,
                      .frames = transport.frames(),
                      .midi_outputs = block.midi_outputs,
                      .midi_inputs = block.midi_inputs},
                     transport);
        return;
    }
    const std::size_t outputs = std::min(rest_outputs_.size(), block.outputs.size());
    for (std::size_t n = 0; n < outputs; ++n) {
        rest_outputs_[n] = block.outputs[n] + from;
    }
    const std::size_t channels = std::min(rest_inputs_.size(), block.inputs.size());
    for (std::size_t n = 0; n < channels; ++n) {
        rest_inputs_[n] = block.inputs[n] != nullptr ? block.inputs[n] + from : nullptr;
    }
    const std::size_t ins = std::min(rest_midi_in_.size(), block.midi_inputs.size());
    for (std::size_t n = 0; n < ins; ++n) {
        rest_midi_in_[n].clear();
        for (const MidiEvent& event : block.midi_inputs[n]->events()) {
            if (event.frame >= from) {
                rest_midi_in_[n].push(event.frame - from, event.message, event.source);
            }
        }
    }
    const std::size_t outs = std::min(rest_midi_out_.size(), block.midi_outputs.size());
    for (std::size_t n = 0; n < outs; ++n) {
        rest_midi_out_[n].clear();
    }
    render_block({.inputs = std::span(rest_inputs_).first(channels),
                  .outputs = std::span(rest_outputs_).first(outputs),
                  .frames = transport.frames(),
                  .midi_outputs = std::span(rest_midi_outputs_).first(outs),
                  .midi_inputs = std::span(rest_midi_inputs_).first(ins)},
                 transport);
    for (std::size_t n = 0; n < outs; ++n) {
        for (const MidiEvent& event : rest_midi_out_[n].events()) {
            block.midi_outputs[n]->push(event.frame + from, event.message, event.source);
        }
    }
}

void Engine::render_block(const AudioBlock& block, const TransportBlock& transport) noexcept
    EVENFLOW_REALTIME
{
    RenderGraph* const current = graphs_.playing();
    apply_previews();
    apply_bends();
    apply_retriggers();
    if (current != nullptr) {
        for (TrackNode& track : current->tracks()) {
            track.playing.player.begin_block(transport, track.all_clips(),
                                             device_frame_ + part_from_);
        }
        recorder_.follow(*current, transport, recorded_part());
        const bool rest = recorder_.replaces();
        for (TrackNode& track : current->tracks()) {
            // What is on its Timeline makes room for what is recorded there (REC-15).
            track.block.clips_rest =
                rest && track.playing.notes_recorded && !track.playing.player.with_grid();
        }
        recorder_.sounds().listen(*current, part_from_);
        block_renderer_->rest_listening(recorder_.sounds().records_main());
    }
    apply_hands(transport); // which that tells of
    if (current != nullptr) {
        prepare_place(transport);
    }
    for (std::size_t port = 0; port < live_midi_->ports(); ++port) {
        live_midi_->set_delay(port, current != nullptr ? current->midi_input_delay(port) : 0);
        if (current != nullptr) {
            live_midi_->set_mpe(port, current->midi_input_mpe(port));
        }
    }
    live_midi_->begin_block(block.midi_inputs, block.frames);
    apply_controllers(transport, block.frames);
    const std::size_t ports = std::min(midi_delays_.size(), block.midi_outputs.size());
    for (std::size_t port = 0; port < ports; ++port) {
        midi_clocks_[port].process(transport, current != nullptr && current->sends_clock(port),
                                   *block.midi_outputs[port]);
    }
    const TrackId selected{selected_track_.load(std::memory_order_relaxed)};
    // The MIDI Tracks' notes of this block's ticks, on their frames, and those
    // that came in, on the frames they are due (SYNC-6). A
    // graph being replaced ends the notes of tracks the edit removed.
    const auto instruments =
        current != nullptr ? current->instruments() : std::span<const TrackInstrument>{};
    graphs_.for_each([](RenderGraph& graph) noexcept EVENFLOW_REALTIME { graph.begin_midi(); });
    if (std::exchange(notes_end_, false)) {
        end_notes(block.midi_outputs);
    }
    graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        graph.render_midi(transport, live_midi_->events(), selected, block.midi_outputs,
                          instruments, block_renderer_->pool());
    });
    if (current != nullptr) {
        // Before tell_notes(): what is played goes by that.
        recorder_.tell_places(*current, transport, recorded_part());
    }

    const std::size_t capacity = left_.size();
    main_meter_.configure(meter_slot_frames_);
    // Read once a block, so one block never splits between outputs.
    const std::int32_t click_channel = metronome_.output();
    const MainOutputs main = main_outputs_.load(std::memory_order_relaxed);
    const MainOutputs cue = cue_outputs_.load(std::memory_order_relaxed);
    const bool cues = cue != no_outputs;
    for (std::size_t done = 0; done < block.frames;) {
        const std::size_t count =
            capacity == 0 ? std::size_t{block.frames} - done
                          : std::min(capacity, std::size_t{block.frames} - done);
        if (capacity != 0) {
            std::size_t late = block_renderer_->render(graphs_, transport, block.inputs, done,
                                                       count, left_.data(), right_.data());
            for (; late != 0; --late) {
                post_problem({ProblemKind::sandbox_late, 0, 0});
            }
            if (cues) {
                std::fill_n(cue_left_.begin(), count, 0.0);
                std::fill_n(cue_right_.begin(), count, 0.0);
                graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
                    graph.add_cued(cue_left_.data(), cue_right_.data(), count, fade_frames_,
                                   ramp_frames_);
                });
            }
            graphs_.rendered(count);
            metronome_.render(transport, done, count, click_.data());
            if (current != nullptr) {
                current->delay_click(click_.data(), count, fade_frames_);
            }
            // Main's volume (MIX-7) scales what Main carries, the metronome
            // included when it goes there.
            preview_.render(transport, done, count,
                            current != nullptr ? current->latency() : 0, fade_frames_,
                            preview_left_.data(), preview_right_.data());
            const bool clicks = click_channel == Metronome::main_output
                                || (click_channel == Metronome::cue_output && !cues);
            if (current != nullptr) {
                std::array<double*, 5> sounds{left_.data(), right_.data()};
                std::size_t scaled = 2;
                if (clicks) {
                    sounds[scaled++] = click_.data();
                }
                if (!cues) {
                    sounds[scaled++] = preview_left_.data();
                    sounds[scaled++] = preview_right_.data();
                }
                current->apply_main_volume(std::span<double* const>(sounds).first(scaled), count);
            }
            // A track that records Main has it without the metronome (TRK-33) and the preview
            // (BRW-8).
            recorder_.sounds().take_main(left_.data(), right_.data(), part_from_ + done, count);
            if (clicks) {
                for (std::size_t n = 0; n < count; ++n) {
                    left_[n] += click_[n];
                    right_[n] += click_[n];
                }
            }
            if (cues) {
                if (click_channel == Metronome::cue_output) {
                    for (std::size_t n = 0; n < count; ++n) {
                        preview_left_[n] += click_[n];
                        preview_right_[n] += click_[n];
                    }
                }
                cue_output_.render(cue_left_.data(), cue_right_.data(), left_.data(),
                                   right_.data(), preview_left_.data(), preview_right_.data(),
                                   count, ramp_frames_);
            } else {
                for (std::size_t n = 0; n < count; ++n) {
                    left_[n] += preview_left_[n];
                    right_[n] += preview_right_[n];
                }
            }
            // What modulation waited for Main's sound, and the CV levels, below.
            graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
                graph.finish_modulation(&graph == current ? left_.data() : nullptr,
                                        &graph == current ? right_.data() : nullptr);
            });
            // Main's level is of what its fader leaves (MIX-5).
            main_meter_.add(left_.data(), right_.data(), count);
        }
        for (std::size_t c = 0; c < block.outputs.size(); ++c) {
            float* output = block.outputs[c] + done;
            if (main.contains(static_cast<std::uint32_t>(c)) && capacity != 0) {
                const double* sum = c == main.left ? left_.data() : right_.data();
                // The metronome, if it has this channel to itself, joins what
                // Main puts there.
                const bool click = static_cast<std::int32_t>(c) == click_channel;
                for (std::size_t n = 0; n < count; ++n) {
                    output[n] = static_cast<float>(click ? sum[n] + click_[n] : sum[n]);
                }
            } else if (capacity != 0 && static_cast<std::int32_t>(c) == click_channel) {
                for (std::size_t n = 0; n < count; ++n) {
                    output[n] = static_cast<float>(click_[n]);
                }
            } else {
                std::fill_n(output, count, 0.0f);
            }
        }
        // The tracks' own hardware outputs add to what is there (TRK-21).
        if (current != nullptr && capacity != 0) {
            current->add_hardware(block.outputs, done, count);
            for (const TrackOutput& output : track_outputs_) {
                if (output.left < block.outputs.size() && output.right < block.outputs.size()) {
                    if (output.track == main_track) {
                        float* const left = block.outputs[output.left] + done;
                        float* const right = block.outputs[output.right] + done;
                        for (std::size_t n = 0; n < count; ++n) {
                            left[n] = static_cast<float>(left_[n]);
                            right[n] = static_cast<float>(right_[n]);
                        }
                        continue;
                    }
                    current->add_track(output.track, block.outputs[output.left] + done,
                                       block.outputs[output.right] + done, count,
                                       output.before_strip);
                }
            }
        }
        // So does what the headphones hear (CUE-1).
        if (cues && capacity != 0) {
            for (const auto& [channel, sound] :
                 {std::pair{cue.left, &cue_left_}, std::pair{cue.right, &cue_right_}}) {
                if (channel < block.outputs.size()) {
                    float* const output = block.outputs[channel] + done;
                    for (std::size_t n = 0; n < count; ++n) {
                        output[n] = static_cast<float>(static_cast<double>(output[n])
                                                       + (*sound)[n]);
                    }
                }
            }
        }
        silence_outputs(block, done, count);
        // CV outputs carry only their voltage, whatever else was written there
        // (CV-1, CV-5): the same value on every frame, unfiltered, or on a
        // dynamic line the voltage of each frame.
        if (current != nullptr) {
            for (const CvLine& line : current->cv_lines()) {
                if (line.channel < block.outputs.size() && !line.dynamic) {
                    std::fill_n(block.outputs[line.channel] + done, count, line.sample);
                }
            }
            if (capacity != 0) {
                current->render_cv(transport, block.outputs, done, count, seconds_per_frame_);
                current->feed_scope(count);
                current->feed_tapes(static_cast<std::int64_t>(recorded_part().frame() + done));
                recorder_.sounds().take_voltages(*current, part_from_ + done, count);
            }
        }
        done += count;
    }
    // The modulation has run, and with it every note of the block is known.
    if (current != nullptr) {
        recorder_.tell_notes(*current, live_midi_->events(), recorded_part());
        current->send_hardware(block.midi_outputs.first(ports));
    }
    // They leave with the audio of the same time (LAT-1), give or take what the
    // user set for the port (SYNC-3).
    for (std::size_t port = 0; port < ports; ++port) {
        midi_delays_[port].process(
            *block.midi_outputs[port], block.frames,
            current != nullptr ? current->midi_output_delay(port) : 0,
            current != nullptr ? current->midi_source_delays() : std::span<const MidiSourceDelay>{});
    }
    while (const auto answer = answers_to_send_.try_pop()) {
        if (answer->port < block.midi_outputs.size()) {
            (void)block.midi_outputs[answer->port]->push(0, answer->message);
        }
    }
    if (current != nullptr) {
        for (CvLine& line : current->cv_lines()) {
            if (line.is_clipping() && !line.playing.reported) {
                line.playing.reported = true;
                post_problem({ProblemKind::cv_clipping, line.channel, 0});
            }
        }
        // A plugin that cannot play (PLG-50), and a Device that began to put out a
        // broken signal (SIG-5), once.
        const auto report = [&](Chain& chain) noexcept EVENFLOW_REALTIME {
            while (const std::optional<DeviceId> plugin = chain.take_missing()) {
                post_problem({ProblemKind::missing_plugin, static_cast<std::uint32_t>(*plugin), 0});
            }
            while (const std::optional<DeviceId> device = chain.take_broken()) {
                post_problem({ProblemKind::broken_device, static_cast<std::uint32_t>(*device), 0});
            }
        };
        for (TrackNode& track : current->tracks()) {
            report(track.chain);
            if (track.playing.player.take_lacking()) {
                post_problem({ProblemKind::slow_disk, static_cast<std::uint32_t>(track.id), 0});
            }
            for (SendNode& send : track.sends) {
                if (send.take_broken()) {
                    post_problem({ProblemKind::broken_loop, static_cast<std::uint32_t>(track.id),
                                  static_cast<std::int64_t>(send.to)});
                }
            }
        }
        report(current->main().chain);
    }

    if (capacity != 0) {
        main_level_.publish(main_meter_.take());
    }
    if (current != nullptr) {
        for (TrackNode& track : current->tracks()) {
            track.publish_clips();
        }
    }
}

void Engine::release() noexcept
{
    recorder_.reopen();
    released_.store(true, std::memory_order_seq_cst);
    guest_.store(nullptr, std::memory_order_seq_cst);
    device_runs_.fetch_add(1, std::memory_order_acq_rel);
    oscillator_link_.end();
}

void Engine::take_device_back() noexcept
{
    guest_.store(nullptr, std::memory_order_seq_cst);
    while (in_block_.load(std::memory_order_seq_cst)) {
        std::this_thread::yield();
    }
}

Engine::DeviceSetup Engine::device_setup() const
{
    DeviceConnections connections = connections_;
    connections.midi_inputs.clear();
    connections.clock.reset();
    connections.cue.reset();
    return {.format = released_.load(std::memory_order_relaxed) ? AudioFormat{.sample_rate = 0.0}
                                                                : format_,
            .connections = std::move(connections),
            .render_threads = render_threads()};
}

void Engine::take_setup(const DeviceSetup& setup)
{
    connect(setup.connections);
    set_render_threads(setup.render_threads);
}

void Engine::connect(DeviceConnections connections)
{
    check_connections(connections,
                      std::llround(max_trip_seconds
                                   * std::max(static_cast<double>(device_rate_), 192'000.0)));
    if (connections == connections_) {
        return;
    }
    if (connections.main != connections_.main || connections.cv_outputs != connections_.cv_outputs
        || connections.hardware_outputs != connections_.hardware_outputs) {
        oscillator_link_.end(); // which may hold one that goes
    }
    // Main first: until the graph compiled here plays, what is written to a CV
    // output covers Main, and Main has left the channels that become CV.
    main_outputs_.store(connections.main, std::memory_order_relaxed);
    cue_outputs_.store(connections.cue.value_or(no_outputs), std::memory_order_relaxed);
    connections_ = std::move(connections);
    std::optional<CvClockInputs> followed = clock_inputs(connections_);
    if (followed != cv_clock_inputs_) {
        cv_clock_inputs_ = std::move(followed);
        ++cv_clocks_;
    }
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

std::uint32_t Engine::watch(const ScopeSignals& signals)
{
    if (signals != watched_) {
        watched_ = signals;
        ++watched_number_;
        if (!scope_) {
            scope_ = std::make_shared<ScopeFeed>();
        }
        if (compiled_project_) {
            compile(*compiled_project_);
        }
    }
    return watched_number_;
}

bool Engine::read_scope(ScopePart& into)
{
    return scope_ && scope_->read(into);
}

bool Engine::leaves_early(const Outboard& outboard) const
{
    if (!outboard.in_time || !compiled_project_) {
        return false;
    }
    const auto has = [&outboard](std::uint32_t channel) {
        return std::ranges::count(outboard.inputs, channel) > 0;
    };
    return std::ranges::any_of(compiled_project_->tracks(), [&](const Track& track) {
        const AudioInput& input = track.audio_input;
        const auto from =
            std::ranges::find(connections_.hardware_inputs, input.hardware, &HardwareInput::name);
        return track.kind == TrackKind::audio && !input.hardware.empty()
               && from != connections_.hardware_inputs.end()
               && (has(from->left) || (from->right && has(*from->right)))
               && (input.monitor != InputMonitor::off || recorder_.is_armed(track.id));
    });
}

std::vector<Outboard> Engine::outboards_now() const
{
    std::vector<Outboard> early;
    std::ranges::copy_if(connections_.outboards, std::back_inserter(early),
                         [this](const Outboard& each) { return leaves_early(each); });
    return early;
}

const Outboard* Engine::outboard_of(const InputChannels& input) const
{
    const auto found = std::ranges::find_if(outboards_early_, [&input](const Outboard& each) {
        return std::ranges::count(each.inputs, input.left) > 0
               || (input.right && std::ranges::count(each.inputs, *input.right) > 0);
    });
    return found != outboards_early_.end() ? &*found : nullptr;
}

bool Engine::begin_round_trip_test(std::uint32_t output, std::uint32_t input)
{
    const bool is_cv =
        std::ranges::find(connections_.cv_outputs, output, &CvOutput::channel)
        != connections_.cv_outputs.end();
    if (!prepared() || transport_.state().playing || is_cv || output >= rest_outputs_.size()
        || input >= rest_inputs_.size()) {
        return false;
    }
    return round_trip_test_.begin(output, input, static_cast<double>(device_rate_));
}

bool Engine::begin_answer_test(TrackId track, const std::string& input)
{
    return begin_test(input, track, std::nullopt);
}

bool Engine::begin_click_test(const std::string& output, const std::string& input)
{
    const auto to = std::ranges::find(connections_.hardware_outputs, output, &HardwareOutput::name);
    return to != connections_.hardware_outputs.end() && begin_test(input, TrackId{}, *to);
}

bool Engine::begin_test(const std::string& input, TrackId track,
                        std::optional<HardwareOutput> clicks)
{
    const auto from = std::ranges::find(connections_.hardware_inputs, input, &HardwareInput::name);
    if (!prepared() || transport_.state().playing || from == connections_.hardware_inputs.end()
        || answer_test_.state() == AnswerTest::State::running) {
        return false;
    }
    answers_ = track;
    clicks_ = std::move(clicks);
    return answer_test_.begin(from->left, from->right, static_cast<double>(device_rate_));
}

bool Engine::begin_oscillator_link(const std::vector<std::string>& outputs, std::uint32_t input)
{
    if (!prepared() || input >= rest_inputs_.size()) {
        return false;
    }
    std::vector<CvOutput> held;
    for (const std::string& name : outputs) {
        const auto found = std::ranges::find(connections_.cv_outputs, name, &CvOutput::name);
        if (found == connections_.cv_outputs.end()) {
            return false;
        }
        held.push_back(*found);
    }
    return oscillator_link_.begin(std::move(held), input);
}

bool Engine::plays_live(const Track& track) const
{
    if (track.kind == TrackKind::audio) {
        const AudioInput& input = track.audio_input;
        return !input.hardware.empty()
               && std::ranges::find(connections_.hardware_inputs, input.hardware, &HardwareInput::name)
                      != connections_.hardware_inputs.end()
               && (input.monitor == InputMonitor::on
                   || (input.monitor == InputMonitor::automatic && recorder_.is_armed(track.id)));
    }
    if (track.kind != TrackKind::midi || track.midi_input.track) {
        return false;
    }
    const bool has_port = std::ranges::any_of(
        connections_.midi_inputs, [&track](const MidiInputPort& port) {
        return port.track && (!track.midi_input.port || *track.midi_input.port == port.name);
    });
    const TrackId selected{selected_track_.load(std::memory_order_relaxed)};
    return has_port
           && (track.midi_input.monitor == InputMonitor::on
               || (track.midi_input.monitor == InputMonitor::automatic
                   && (track.id == selected || recorder_.is_armed(track.id))));
}

std::vector<TrackId> Engine::live_now() const
{
    std::vector<TrackId> live;
    if (!compiled_project_) {
        return live;
    }
    const RenderGraph* const graph = graphs_.seen_playing();
    const bool runs = transport_.state().playing;
    for (const Track& track : compiled_project_->tracks()) {
        // Going back would need sound that is not there yet, so it waits until nothing plays.
        const auto sounds = [&] {
            const TrackNode* const node = graph != nullptr ? graph->find(track.id) : nullptr;
            return runs && node != nullptr && !node->playing.idle.read();
        };
        if (plays_live(track)
            || (std::ranges::find(live_, track.id) != live_.end() && sounds())) {
            live.push_back(track.id);
        }
    }
    return live;
}

std::span<const HeldBack> Engine::held_back(TrackId track) const
{
    const auto found = held_back_.find(track);
    return found != held_back_.end() ? std::span<const HeldBack>(found->second)
                                     : std::span<const HeldBack>{};
}

bool Engine::follow_live()
{
    std::vector<TrackId> live = live_now();
    const bool gear_changes =
        compiled_project_
        && (outboards_now() != outboards_early_
            || (!outboards_early_.empty() && metronome_.output() != click_output_));
    if (live == live_ && !gear_changes) {
        return false;
    }
    live_ = std::move(live);
    // With nothing that is late, nobody waits, live or not.
    if (compensated_latency_ == 0 && !gear_changes) {
        return false;
    }
    compile(*compiled_project_);
    return true;
}

void Engine::hold_cv_test_level(const std::string& name, std::optional<double> volts)
{
    const auto found = std::ranges::find(connections_.cv_outputs, name, &CvOutput::name);
    if (found == connections_.cv_outputs.end()) {
        throw std::invalid_argument("Engine::hold_cv_test_level: no such CV output");
    }
    if (volts && !std::isfinite(*volts)) {
        throw std::invalid_argument("Engine::hold_cv_test_level: a test level is a voltage");
    }
    found->test_volts = volts;
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

bool Engine::follows_clock() const noexcept
{
    return cv_clock_inputs_ || std::ranges::any_of(connections_.midi_inputs, &MidiInputPort::sync);
}

bool Engine::sends_clock() const noexcept
{
    return std::ranges::any_of(connections_.midi_outputs, &MidiOutputPort::sync);
}

void Engine::set_selected_track(std::optional<TrackId> track) noexcept
{
    selected_track_.store(static_cast<std::uint64_t>(track.value_or(TrackId{})),
                          std::memory_order_relaxed);
}

bool Engine::cv_clipping(std::uint32_t channel) const noexcept
{
    const RenderGraph* graph = graphs_.seen_playing();
    if (graph == nullptr) {
        return false;
    }
    for (const CvLine& line : graph->cv_lines()) {
        if (line.channel == channel) {
            return line.is_clipping();
        }
    }
    return false;
}

std::optional<double> Engine::cv_volts(std::uint32_t channel) const noexcept
{
    const RenderGraph* graph = graphs_.seen_playing();
    if (graph == nullptr) {
        return std::nullopt;
    }
    const auto& lines = graph->cv_lines();
    const auto found = std::ranges::find(lines, channel, &CvLine::channel);
    return found != lines.end() ? std::optional(found->volts_now()) : std::nullopt;
}

bool Engine::cv_level_clipping(DeviceId device) const noexcept
{
    const RenderGraph* graph = graphs_.seen_playing();
    if (graph == nullptr) {
        return false;
    }
    const auto& levels = graph->cv_levels();
    const auto found = std::ranges::find(levels, device, &CvLevelNode::id);
    return found != levels.end() && graph->cv_lines()[found->line].is_clipping();
}

bool Engine::poll_plugins()
{
    const bool changed = plugins_.collect_changes();
    // The slices of clips whose transients have been found since.
    const bool found = std::ranges::any_of(
        awaited_, [](const auto& each) { return each->complete(); });
    if (!compiled_project_ || (!changed && !found)) {
        return follow_live();
    }
    live_ = live_now();
    compile(*compiled_project_);
    return true;
}

void Engine::set_cued(TrackId track, bool cued)
{
    std::erase(cued_, track);
    if (cued) {
        cued_.push_back(track);
    }
    graphs_.for_each_latest([this](RenderGraph& graph) { graph.set_cued(cued_); });
}

bool Engine::is_cued(TrackId track) const noexcept
{
    return std::ranges::find(cued_, track) != cued_.end();
}

std::size_t Engine::output_latency(TrackId track) const
{
    const auto found = output_latencies_.find(track);
    return found != output_latencies_.end() ? found->second : 0;
}

bool Engine::wait_for_plugin_loads(std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        (void)poll_plugins();
        if (!plugins_.loading()) {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void Engine::update(const Project& project)
{
    if (project.any_frozen()) {
        update(project.as_played());
        return;
    }
    compiled_project_ = project;
    let_go_of_gone(project);
    live_ = live_now();
    compile(project);
    // Only what has changed: until the Project has what a Scene has just set, its old tempo and
    // time signature are not to come back (GRID-46).
    if (project.tempo() != known_tempo_) {
        update_tempo(project);
    }
    if (project.time_signature() != known_signature_) {
        known_signature_ = project.time_signature();
        transport_.set_time_signature(known_signature_);
    }
    // With no changes left there is nothing to hold them against (TMP-10).
    if (!project.tempo_map().changes_tempo()) {
        transport_.release_tempo();
    }
    if (!project.tempo_map().changes_signature()) {
        transport_.release_time_signature();
    }
}

void Engine::update_anew(const Project& project)
{
    compiles_anew_ = true;
    update(project);
    compiles_anew_ = false;
}

void Engine::update_tempo(const Project& project) noexcept
{
    known_tempo_ = project.tempo();
    transport_.set_tempo(known_tempo_);
}

std::shared_ptr<const AudioData>
Engine::at_device_rate(const std::shared_ptr<const AudioData>& audio)
{
    if (!audio || device_rate_ == 0 || audio->sample_rate() == device_rate_) {
        return audio;
    }
    if (Converted* const there = converted(audio, false)) {
        there->used = true;
        return there->audio;
    }
    converted_.push_back(Converted{
        .source = audio,
        .audio = std::make_shared<const AudioData>(resample(*audio, device_rate_)),
        .used = true});
    return converted_.back().audio;
}

Engine::Converted* Engine::converted(const std::shared_ptr<const AudioData>& audio, bool reversed)
{
    const auto found = std::ranges::find_if(converted_, [&](const Converted& entry) {
        return entry.source == audio && entry.reversed == reversed;
    });
    return found != converted_.end() ? &*found : nullptr;
}

std::shared_ptr<const AudioData>
Engine::backwards(const std::shared_ptr<const AudioData>& audio)
{
    Converted* there = converted(audio, true);
    if (there == nullptr || (device_rate_ != 0 && there->audio->sample_rate() != device_rate_)) {
        auto turned = std::make_shared<const AudioData>(reversed(*at_device_rate(audio)));
        there = converted(audio, true);
        if (there == nullptr) {
            there = &converted_.emplace_back(Converted{.source = audio, .audio = {}, .reversed = true});
        }
        there->audio = std::move(turned);
    }
    there->used = true;
    return there->audio;
}

void Engine::convert_clips(const Project& project)
{
    if (device_rate_ == 0) {
        return;
    }
    std::vector<std::shared_ptr<const AudioData>> sources;
    for_each_audio_clip(project.tracks(), [&](const AudioClip& clip) {
        const std::shared_ptr<const AudioData>& audio = clip.audio;
        if (audio && audio->sample_rate() != device_rate_
            && converted(audio, false) == nullptr
            && !(clip.reversed && converted(audio, true) != nullptr)
            && std::ranges::find(sources, audio) == sources.end()) {
            sources.push_back(audio);
        }
    });
    std::vector<std::shared_ptr<const AudioData>> results = resample_all(sources, device_rate_);
    for (std::size_t n = 0; n < sources.size(); ++n) {
        converted_.push_back(Converted{
            .source = std::move(sources[n]), .audio = std::move(results[n]), .used = false});
    }
}

std::shared_ptr<StretcherPool> Engine::stretchers_for(TrackId track, const PitchSetting& pitch)
{
    if (device_rate_ == 0) {
        return nullptr;
    }
    for (Stretchers& entry : stretchers_) {
        if (entry.track == track && entry.pool->pitch() == pitch) {
            if (entry.pool->sample_rate() != device_rate_) {
                entry.pool = std::make_shared<StretcherPool>(device_rate_, pitch);
            }
            entry.used = true;
            return entry.pool;
        }
    }
    return stretchers_
        .emplace_back(Stretchers{.track = track,
                                 .pool = std::make_shared<StretcherPool>(device_rate_, pitch),
                                 .used = true})
        .pool;
}

void Engine::hold_starts(RenderGraph& graph)
{
    if (device_rate_ == 0) {
        return;
    }
    constexpr double seconds = 2.0;
    const Pace pace(TickRate(device_rate_, known_tempo_).ticks_per_sample());
    const auto frames = static_cast<std::size_t>(seconds * device_rate_);
    std::vector<std::shared_ptr<const HeldStart>> starts;
    const auto hold = [&](const AudioClipNode& clip, const Into& into) {
        const DiskSound& sound = *clip.audio->disk();
        const FrameSpans spans = read_first(clip, into, frames, pace);
        auto held = std::make_unique<const HeldSpans>(&sound, spans);
        if (!*held) {
            try {
                for (const FrameSpan& span : spans) {
                    sound.hold_now(span.first, span.end);
                    // For the while until it is held for good; nobody lets go of it so soon.
                    sound.release(span.first, span.end);
                }
                held = std::make_unique<const HeldSpans>(&sound, spans);
            } catch (const AudioFileError&) {
                return; // it is silent, and the sound knows why
            }
        }
        starts.push_back(std::make_shared<const HeldStart>(clip.audio, std::move(held)));
    };
    const auto look_at = [&](const ClipNode& node) {
        const auto* const clip = std::get_if<AudioClipNode>(&node.content);
        if (clip == nullptr || clip->audio == nullptr || clip->audio->disk() == nullptr) {
            return;
        }
        hold(*clip, {});
        if (const StretchPlan* const plan = clip->settings.stretch; plan != nullptr && plan->loop) {
            hold(*clip, {.ticks = plan->loop_start_tick - plan->start_tick});
        }
    };
    for (const TrackNode& track : graph.tracks()) {
        // Of the Timeline, what comes is known before (TimelineFollower::look_ahead()).
        std::ranges::for_each(track.clips, look_at);
    }
    held_starts_ = std::move(starts); // what was held till now goes only then
}

void Engine::await_transients(const Project& project)
{
    awaited_.clear();
    const auto look = [this](const AudioClip* clip) {
        if (clip == nullptr || !clip->stretch || clip->stretch_mode != StretchMode::slices
            || clip->slices.cut_at != CutAt::transients || !clip->found_transients) {
            return;
        }
        // Offline, nothing is rendered without them (DSK-8 says the same of the sound).
        while (waits_for_disk_ && !clip->found_transients->complete()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!clip->found_transients->complete()) {
            awaited_.push_back(clip->found_transients);
        }
    };
    for (const Track& track : project.tracks()) {
        for (const Slot& slot : track.slots) {
            look(slot.clip.audio());
        }
        for (const TimelineClip& placed : track.timeline) {
            look(placed.clip.audio());
        }
    }
}

void Engine::compile(const Project& project)
{
    for (Converted& entry : converted_) {
        entry.used = false;
    }
    for (Stretchers& entry : stretchers_) {
        entry.used = false;
    }
    convert_clips(project);
    await_transients(project);
    // Loads that finished since are in this graph.
    (void)plugins_.collect_changes();
    block_renderer_->set_plugin_wait(plugins_.hosting().wait);
    plugins_.begin_compile(project.folder() / "state", device_rate_,
                           static_cast<std::uint32_t>(left_.size()));
    std::vector<ModulationDestination> by_hand;
    for (const HeldControl& control : held_) {
        if (control.alone) {
            by_hand.push_back(control.destination);
        }
    }
    for (const ControllerMapping& mapping : project.controller_mappings()) {
        const bool listens = std::ranges::any_of(
            connections_.midi_inputs, [&mapping](const MidiInputPort& port) {
                return port.remote && port.name == mapping.port;
            });
        if (listens && std::ranges::find(by_hand, mapping.destination) == by_hand.end()) {
            by_hand.push_back(mapping.destination); // with a place for its hand
        }
    }
    outboards_early_ = outboards_now();
    click_output_ = metronome_.output();
    const auto select = [this](const AudioClip& clip) {
        // What it played before may be there still, from the graph before.
        Converted* const other = converted(clip.audio, !clip.reversed);
        const AudioData* turned = other != nullptr ? other->audio.get() : nullptr;
        if (clip.reversed && turned == nullptr
            && clip.audio->sample_rate() == device_rate_) {
            turned = clip.audio.get(); // which is played as it is
        }
        return SelectedAudio{
            .audio = clip.reversed ? backwards(clip.audio) : at_device_rate(clip.audio),
            .turned = turned};
    };
    auto graph = build_graph(
        {.project = project,
         .device = connections_,
         .sample_rate = static_cast<double>(device_rate_),
         .early = outboards_early_,
         .click_output = click_output_,
         .select = select,
         .resolve = [this](const PluginDevice& plugin) { return plugins_.resolve(plugin); },
         .stretchers = [this](TrackId track,
                              const PitchSetting& pitch) { return stretchers_for(track, pitch); },
         .by_hand = by_hand,
         .recordings = recorder_.slots(),
         .live = live_});
    if (cv_clock_inputs_) {
        graph->follow_modular(*cv_clock_inputs_, cv_clocks_);
    }
    if (watched_ != ScopeSignals{}) {
        graph->watch(watched_, watched_number_, scope_);
    }
    graph->tape(recorder_.tapes_);
    graph->reserve_block(left_.size(), device_block_frames_);
    hold_starts(*graph);
    recorder_.follow_project(project, *graph);
    std::erase_if(cued_, [&project](TrackId id) {
        return std::ranges::find(project.tracks(), id, &Track::id) == project.tracks().end();
    });
    graph->set_cued(cued_);
    for (const HeldControl& control : held_) {
        graph->take_over(control.destination, control.value);
    }
    // Stretchers no clip plays through now go (the graphs still playing them
    // keep them alive until the audio thread is done).
    std::erase_if(stretchers_, [](const Stretchers& entry) { return !entry.used; });
    // Instances of plugins no longer in the Project unload once the graphs
    // still playing them are freed.
    plugins_.end_compile();
    // Copies of audio no clip holds any more are dropped (the graphs that
    // still play them keep them alive until the audio thread is done).
    std::erase_if(converted_, [](const Converted& entry) { return !entry.used; });
    reclaim();
    compensated_latency_ = graph->latency();
    main_takes_ = graph->main_takes();
    output_latencies_.clear();
    for (const TrackOutput& output : track_outputs_) {
        output_latencies_[output.track] = output.track == main_track
                                              ? graph->latency()
                                              : graph->output_latency(output.track);
    }
    starts_late_.clear();
    held_back_.clear();
    for (const Track& track : project.tracks()) {
        if (const TrackNode* const node = graph->find(track.id)) {
            starts_late_[track.id] = node->input_latency;
            if (node->live) {
                held_back_[track.id] = graph->held_back(*node);
            }
        }
    }
    if (compiles_anew_) {
        graph->begin_anew();
    }
    graphs_.offer(std::move(graph));
}

namespace {

// Whether an effect setting that is not a Destination and so fixes the compiled
// graph's latency changed (FX-7): such an edit needs a new graph.
template <typename Devices>
bool latency_setting_changed_in(const Devices& before, const Devices& after)
{
    // Those in Stacks too, at any depth.
    bool changed = false;
    for_each_device(before, [&](const Device& old_device) {
        const auto* const old_effect = std::get_if<EffectDevice>(&old_device);
        if (old_effect == nullptr || changed) {
            return;
        }
        const Device* const found = find_device(after, old_effect->id);
        const auto* const new_effect =
            found != nullptr ? std::get_if<EffectDevice>(found) : nullptr;
        if (new_effect == nullptr || new_effect->effect != old_effect->effect) {
            return;
        }
        const std::span<const EffectSetting> settings =
            effect_type(old_effect->effect).settings;
        for (std::size_t n = 0; n < settings.size() && n < old_effect->values.size()
                                   && n < new_effect->values.size();
             ++n) {
            if (!settings[n].modulated && old_effect->values[n] != new_effect->values[n]) {
                changed = true;
            }
        }
    });
    return changed;
}

bool latency_setting_changed(const Project& before, const Project& after)
{
    if (latency_setting_changed_in(before.main().devices, after.main().devices)) {
        return true;
    }
    for (const Track& track : before.tracks()) {
        const auto found = std::ranges::find(after.tracks(), track.id, &Track::id);
        if (found != after.tracks().end()
            && latency_setting_changed_in(track.devices, found->devices)) {
            return true;
        }
    }
    return false;
}

} // namespace

void Engine::update_mixer(const Project& project)
{
    // A setting that fixes a compiled graph's latency (FX-7) needs a new graph
    // rather than a new value on the one playing.
    if (compiled_project_ && latency_setting_changed(*compiled_project_, project)) {
        compiled_project_ = project.any_frozen() ? project.as_played() : project;
        compile(*compiled_project_);
        return;
    }
    // The copy a new device rate recompiles from (prepare()) keeps up too.
    if (compiled_project_) {
        compiled_project_->take_mixer_from(project);
    }
    // The first visited is the one that will play, if not yet.
    const RenderGraph* latest = nullptr;
    bool complete = true;
    graphs_.for_each_latest([&](RenderGraph& graph) {
        graph.set_mixer(project);
        if (latest == nullptr) {
            latest = &graph;
            complete = !compiled_project_
                       || (graph.has_sends_of(*compiled_project_)
                           && graph.has_sides_of(*compiled_project_));
        }
    });
    if (!complete) {
        compile(*compiled_project_);
    }
}

bool Engine::launch_clip(TrackId track, ClipId clip) noexcept
{
    // A launch while stopped starts the transport (TR-3), or waits for the clock
    // source to do so. The play command
    // goes first, so the audio thread sees it no later than the launch, or
    // at worst one block later (see deferred_).
    if (!transport_.play_for_launch()) {
        return false;
    }
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::launch, .track = track, .clip = clip});
}

bool Engine::press_clip(TrackId track, ClipId clip) noexcept
{
    if (!transport_.play_for_launch()) {
        return false;
    }
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::press, .track = track, .clip = clip});
}

bool Engine::release_clip(TrackId track, ClipId clip) noexcept
{
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::release, .track = track, .clip = clip});
}

bool Engine::launch_clip_from(TrackId track, ClipId clip, double place) noexcept
{
    if (!transport_.play_for_launch()) {
        return false;
    }
    return commands_.try_push(ClipCommand{.kind = ClipCommand::Kind::launch_from,
                                          .track = track,
                                          .clip = clip,
                                          .place = place});
}

bool Engine::nudge(TrackId track, int steps) noexcept
{
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::nudge, .track = track, .steps = steps});
}

bool Engine::cancel_launches() noexcept
{
    return commands_.try_push(ClipCommand{.kind = ClipCommand::Kind::cancel_all});
}

bool Engine::cancel_launch(TrackId track) noexcept
{
    return commands_.try_push(ClipCommand{.kind = ClipCommand::Kind::cancel, .track = track});
}

bool Engine::cancel_scene_launch(SceneId scene) noexcept
{
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::cancel_scene, .scene = scene});
}

bool Engine::stop_all() noexcept
{
    return commands_.try_push(ClipCommand{.kind = ClipCommand::Kind::stop_all});
}

bool Engine::back_to_timeline(std::optional<TrackId> track) noexcept
{
    return commands_.try_push(
        track ? ClipCommand{.kind = ClipCommand::Kind::go_back, .track = *track}
              : ClipCommand{.kind = ClipCommand::Kind::go_back_all});
}

bool Engine::launch_scene(SceneId scene) noexcept
{
    if (!transport_.play_for_launch()) {
        return false;
    }
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::launch_scene, .scene = scene});
}

bool Engine::launch_group(TrackId group, SceneId scene) noexcept
{
    if (!transport_.play_for_launch()) {
        return false;
    }
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::launch_group, .track = group, .scene = scene});
}

bool Engine::stop_track(TrackId track) noexcept
{
    return commands_.try_push(ClipCommand{.kind = ClipCommand::Kind::stop, .track = track});
}

void Engine::reclaim() noexcept
{
    graphs_.reclaim();
    if (!unsent_hands_.empty()) {
        send_hands();
    }
}

TrackPlayback Engine::playback(TrackId track) const noexcept
{
    const RenderGraph* graph = graphs_.seen_playing();
    const TrackNode* node = graph != nullptr ? graph->find(track) : nullptr;
    if (node == nullptr) {
        return {};
    }
    TrackPlayback playback;
    if (const std::uint64_t clip = node->playing.clip.read()) {
        playback.clip = ClipId{clip};
        playback.progress = node->playing.progress.read();
    }
    if (const std::uint64_t pending = node->playing.pending.read()) {
        playback.pending = ClipId{pending};
    }
    const auto ticks = [](std::uint64_t left) {
        return left > 0 ? std::optional(static_cast<Tick>(left - 1)) : std::nullopt;
    };
    playback.pending_left = ticks(node->playing.pending_left.read());
    playback.stop_left = ticks(node->playing.stop_left.read());
    playback.next_left = ticks(node->playing.next_left.read());
    playback.with_grid = node->playing.with_grid.read();
    playback.back_left = ticks(node->playing.back_left.read());
    return playback;
}

LevelReading Engine::layer_level(LayerId layer) noexcept
{
    RenderGraph* graph = graphs_.seen_playing();
    LayerNode* node = graph != nullptr ? graph->find_layer(layer) : nullptr;
    return node != nullptr ? node->level.read() : LevelReading{};
}

LevelReading Engine::device_level(DeviceId device) noexcept
{
    RenderGraph* graph = graphs_.seen_playing();
    Chain::DeviceLevel* found = graph != nullptr ? graph->find_level(device) : nullptr;
    return found != nullptr ? found->level.read() : LevelReading{};
}

LevelReading Engine::track_level(TrackId track) noexcept
{
    RenderGraph* graph = graphs_.seen_playing();
    TrackNode* node = graph != nullptr ? graph->find(track) : nullptr;
    return node != nullptr ? node->playing.level.read() : LevelReading{};
}

std::optional<double> Engine::modulated(const ModulationDestination& destination) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->modulated_setting(destination) : std::nullopt;
}

std::optional<double> Engine::driven_base(const ModulationDestination& destination) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->base_setting(destination) : std::nullopt;
}

std::optional<ModulationLateness> Engine::amount_lateness(AmountId amount) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->amount_lateness(amount) : std::nullopt;
}

std::optional<double> Engine::modulator_output(ModulatorId modulator) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->modulator_output(modulator) : std::nullopt;
}

std::optional<double> Engine::output_volts(const ModuleOutput& output) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->output_volts(output) : std::nullopt;
}

std::optional<std::size_t> Engine::gate_step(ModulatorId module, std::size_t row) noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->gate_step(module, row) : std::nullopt;
}

std::vector<double> Engine::voice_outputs(ModulatorId modulator)
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->voice_outputs(modulator) : std::vector<double>{};
}

std::optional<EffectReading> Engine::effect_readings(DeviceId device) noexcept
{
    RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->effect_readings(device) : std::nullopt;
}

std::optional<MidiEffectNotes> Engine::midi_effect_notes(DeviceId device) noexcept
{
    RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->midi_effect_notes(device) : std::nullopt;
}

GearLevels Engine::gear_levels(DeviceId device) noexcept
{
    RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->gear_levels(device) : GearLevels{};
}

std::optional<EffectSound> Engine::effect_sound(DeviceId device, EffectSignal where,
                                                std::span<float> into) noexcept
{
    RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr ? graph->effect_sound(device, where, into) : std::nullopt;
}

bool Engine::sidechain_is_late(DeviceId device) const noexcept
{
    const RenderGraph* const graph = graphs_.seen_playing();
    return graph != nullptr && graph->sidechain_is_late(device);
}

void Engine::post_problem(const Problem& problem) noexcept EVENFLOW_REALTIME
{
    if (!problems_.try_push(problem)) {
        dropped_problems_.fetch_add(1, std::memory_order_relaxed);
    }
}

void Engine::apply_commands(const TransportBlock& transport) noexcept EVENFLOW_REALTIME
{
    // While launches wait for the clock source, the tracks keep them.
    const bool playing = transport.playing() || transport.launches_wait();
    // Commands held from the last block: by now the transport plays if a
    // launch started it, or a Stop came after them and they are dropped.
    const std::size_t held = deferred_count_;
    deferred_count_ = 0;
    if (playing) {
        for (std::size_t i = 0; i < held; ++i) {
            apply(deferred_[i], transport);
        }
    } else {
        for (std::size_t i = 0; i < held; ++i) {
            apply_standing(deferred_[i]);
        }
    }
    while (const auto command = commands_.try_pop()) {
        if (playing) {
            apply(*command, transport);
        } else if (deferred_count_ < deferred_.size()) {
            // Kept in order for one block, stops included, so a stop sent
            // after a launch still wins.
            deferred_[deferred_count_++] = *command;
        }
    }
    if (RenderGraph* const graph = graphs_.playing()) {
        graph->begin_recordings(transport.playing() ? std::optional(transport.first_tick())
                                                    : std::nullopt,
                                playing);
    }
}

void Engine::apply_standing(const ClipCommand& command) noexcept EVENFLOW_REALTIME
{
    RenderGraph* const graph = graphs_.playing();
    if (graph == nullptr) {
        return;
    }
    switch (command.kind) {
    case ClipCommand::Kind::stop: graph->change_to(command.track, true); break;
    case ClipCommand::Kind::stop_all: graph->change_to(std::nullopt, true); break;
    case ClipCommand::Kind::go_back: graph->change_to(command.track, false); break;
    case ClipCommand::Kind::go_back_all: graph->change_to(std::nullopt, false); break;
    default: break; // the rest needs a transport that plays
    }
}

void Engine::apply(const ClipCommand& command, const TransportBlock& transport) noexcept
    EVENFLOW_REALTIME
{
    RenderGraph* const graph = graphs_.playing();
    if (graph == nullptr) {
        return;
    }
    const std::optional<Tick> asked =
        transport.playing() ? std::optional(transport.first_tick()) : std::nullopt;
    switch (command.kind) {
    case ClipCommand::Kind::launch: graph->launch_clip(command.track, command.clip, asked); break;
    case ClipCommand::Kind::launch_from:
        graph->launch_clip_from(command.track, command.clip, command.place, asked);
        break;
    case ClipCommand::Kind::nudge: graph->nudge(command.track, command.steps); break;
    case ClipCommand::Kind::cancel_all:
        scenes_->cancel();
        graph->cancel(std::nullopt);
        break;
    case ClipCommand::Kind::cancel: graph->cancel(command.track); break;
    case ClipCommand::Kind::cancel_scene:
        scenes_->cancel(command.scene);
        graph->cancel_scene(command.scene);
        break;
    case ClipCommand::Kind::stop_all:
        scenes_->stop_all(graph->launch_quantization());
        graph->stop_all(asked);
        break;
    case ClipCommand::Kind::press:
        graph->press_clip(command.track, command.clip, true, asked);
        break;
    case ClipCommand::Kind::release:
        graph->press_clip(command.track, command.clip, false, asked);
        break;
    case ClipCommand::Kind::stop: graph->stop_track(command.track, asked); break;
    case ClipCommand::Kind::launch_scene:
        scenes_->launch(command.scene, graph->launch_quantization());
        graph->launch_scene(command.scene, asked);
        break;
    case ClipCommand::Kind::end_recordings: graph->end_recordings(command.group, asked); break;
    case ClipCommand::Kind::launch_group:
        graph->launch_group(command.track, command.scene, asked);
        break;
    case ClipCommand::Kind::go_back:
    case ClipCommand::Kind::go_back_all:
        if (!asked) { // launches wait for the clock source, and the transport stands
            apply_standing(command);
            break;
        }
        graph->go_back(command.kind == ClipCommand::Kind::go_back ? std::optional(command.track)
                                                                  : std::nullopt,
                       asked);
        break;
    }
}

bool Engine::preview_note(TrackId track, std::uint8_t pitch, std::uint8_t velocity) noexcept
{
    if (pitch > MidiNote::max_pitch || velocity == 0) {
        return false;
    }
    return previews_.try_push(PreviewCommand{
        .track = track, .pitch = pitch, .velocity = std::min(velocity, MidiNote::max_velocity)});
}

void Engine::apply_previews() noexcept EVENFLOW_REALTIME
{
    // Taken whether or not there is a graph, so that none waits for ever.
    const auto play = [this](const PreviewCommand& command) noexcept EVENFLOW_REALTIME {
        RenderGraph* const graph = graphs_.playing();
        TrackNode* const track = graph != nullptr ? graph->find(command.track) : nullptr;
        if (track != nullptr && track->kind == TrackKind::midi && !recorder_.sounds().records_main()) {
            track->playing.previews.play(command.pitch, command.velocity, preview_frames_);
        }
    };
    if (std::exchange(answer_due_, false) && !clicks_) {
        play({.track = answers_, .pitch = 60, .velocity = 100});
    }
    while (const auto command = previews_.try_pop()) {
        play(*command);
    }
}

bool Engine::set_pitch_bend(TrackId track, double bend) noexcept
{
    if (!std::isfinite(bend)) {
        return false;
    }
    return bends_.try_push(BendCommand{.track = track, .bend = std::clamp(bend, -1.0, 1.0)});
}

void Engine::apply_bends() noexcept EVENFLOW_REALTIME
{
    while (const auto command = bends_.try_pop()) {
        RenderGraph* const graph = graphs_.playing();
        TrackNode* const track = graph != nullptr ? graph->find(command->track) : nullptr;
        if (track != nullptr) {
            for (const TrackVoices& each : track->pitch_gate_voices) {
                each.voices->set_bend(command->bend);
            }
        }
    }
}

bool Engine::retrigger(ModulatorId modulator, bool held) noexcept
{
    return retriggers_.try_push({.modulator = modulator, .held = held});
}

bool Engine::retrigger_lfo(ModulatorId lfo) noexcept
{
    return retrigger(lfo, true) && retrigger(lfo, false);
}

void Engine::apply_retriggers() noexcept EVENFLOW_REALTIME
{
    while (const auto press = retriggers_.try_pop()) {
        if (RenderGraph* const graph = graphs_.playing()) {
            graph->retrigger(press->modulator, press->held);
        }
    }
}

// ---- Controls taken over by hand (MOD-24, MOD-25) -------------------------------

namespace {

bool is_driven(const Project& project, const ModulationDestination& destination)
{
    return project.lane(destination) != nullptr || project.amounts_to(destination).range
           || project.has_clip_automation(destination);
}

} // namespace

void Engine::take_over(const ModulationDestination& destination, double value)
{
    if (std::isnan(value)) { // a volume may be at minus infinity
        return;
    }
    const auto held = std::ranges::find(held_, destination, &HeldControl::destination);
    if (held != held_.end()) {
        held->value = value;
        send_hand(*held, true);
        return;
    }
    const bool alone = compiled_project_ && !is_driven(*compiled_project_, destination);
    held_.push_back({.destination = destination, .value = value, .alone = alone});
    if (alone) {
        compile(*compiled_project_); // with a place for the hand
    }
    send_hand(held_.back(), true);
}

void Engine::release(const ModulationDestination& destination)
{
    const auto held = std::ranges::find(held_, destination, &HeldControl::destination);
    if (held != held_.end()) {
        const HeldControl control = *held;
        held_.erase(held);
        send_hand(control, false);
    }
}

void Engine::release_all()
{
    while (!held_.empty()) {
        release(ModulationDestination{held_.back().destination});
    }
    transport_.release_tempo();
    transport_.release_time_signature();
}

const HeldControl* Engine::held(const ModulationDestination& destination) const noexcept
{
    const auto held = std::ranges::find(held_, destination, &HeldControl::destination);
    return held != held_.end() ? &*held : nullptr;
}

void Engine::let_go_of_gone(const Project& project)
{
    for (HeldControl& control : held_) {
        control.alone = control.alone && !is_driven(project, control.destination);
    }
    std::erase_if(held_, [&](const HeldControl& control) {
        return control.alone ? !project.has(control.destination)
                             : !is_driven(project, control.destination);
    });
}

void Engine::send_hand(const HeldControl& control, bool holds)
{
    const auto waits = std::ranges::find_if(unsent_hands_, [&](const HandMove& move) {
        return move.control.destination == control.destination;
    });
    if (waits != unsent_hands_.end()) {
        *waits = {.control = control, .holds = holds};
    } else {
        unsent_hands_.push_back({.control = control, .holds = holds});
    }
    send_hands();
}

void Engine::send_hands()
{
    std::size_t sent = 0;
    while (sent < unsent_hands_.size() && hands_.try_push(unsent_hands_[sent])) {
        ++sent;
    }
    unsent_hands_.erase(unsent_hands_.begin(),
                        unsent_hands_.begin() + static_cast<std::ptrdiff_t>(sent));
}

void Engine::apply_hands(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    const auto glide = static_cast<std::size_t>(release_seconds * static_cast<double>(device_rate_));
    while (const auto move = hands_.try_pop()) {
        const HeldControl& control = move->control;
        if (move->unless_after != 0) {
            RenderGraph* const current = graphs_.playing();
            const bool moved_on =
                current != nullptr && current->last_move(control.destination) > move->unless_after;
            if (moved_on) {
                continue;
            }
        } else {
            recorder_.tell_hand(control, move->holds, block);
        }
        // In the graphs that fade out too.
        graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
            if (move->holds) {
                graph.take_over(control.destination, control.value);
            } else {
                graph.release(control.destination, glide);
            }
        });
    }
}

void Engine::apply_controllers(const TransportBlock& block, std::uint32_t frames) noexcept
    EVENFLOW_REALTIME
{
    RenderGraph* const current = graphs_.playing();
    if (current == nullptr || (current->controllers().empty() && current->triggers().empty()
                               && current->pads().empty())) {
        return;
    }
    const std::span<ControllerNode> nodes = current->controllers();
    const std::span<const TriggerNode> triggers = current->triggers();
    std::vector<std::size_t>& busy = current->busy_controllers();
    for (const std::size_t n : busy) {
        ControllerNode& node = nodes[n];
        if (const auto late = node.reader.wait(frames * seconds_per_frame_)) {
            turn(*current, node, *late, 0, 0, block);
        }
    }
    live_midi_->take_out([&](const LiveMidiEvent& event) noexcept EVENFLOW_REALTIME {
        bool mapped = std::ranges::any_of(
            triggers, [&event](const TriggerNode& node) noexcept EVENFLOW_REALTIME {
                return node.port == event.port && node.trigger.pressed(event.message);
            });
        bool passes_on = false;
        for (const PadNode& node : current->pads()) {
            if (node.port == event.port && node.mapping.hit(event.message)) {
                mapped = true;
                passes_on = passes_on || node.mapping.passes_on;
            }
        }
        for (const std::size_t n : current->controllers_hearing(event.message)) {
            ControllerNode& node = nodes[n];
            if (node.port != event.port) {
                continue;
            }
            const ControlReader::Heard heard =
                node.reader.hear(node.mapping.control, event.message);
            if (heard.mine) {
                node.quiet = 0.0;
                if (!std::exchange(node.busy, true)) {
                    busy.push_back(n); // there is room
                }
                node.heard = node.mapping.steps ? std::nullopt : heard.position;
            }
            mapped = mapped || heard.mine;
            passes_on = passes_on || (heard.mine && node.mapping.passes_on);
            if (heard.position) {
                const int steps =
                    node.mapping.steps ? steps_of(*node.mapping.steps, event.message.data2) : 0;
                turn(*current, node, *heard.position, steps, event.frame, block);
            }
        }
        return mapped && !passes_on;
    });
    for (const std::size_t n : busy) {
        ControllerNode& node = nodes[n];
        if (!node.told || !node.wait_told) { // what finds no room is told in the next block
            const bool told = controller_moves_.try_push(
                {.move = {.destination = node.mapping.destination, .value = node.value},
                 .number = node.told ? 0 : node.number,
                 .layered = node.layered,
                 .mapping = node.mapping.id,
                 .waits_at = node.waits_at});
            node.told = node.told || told;
            node.wait_told = node.wait_told || told;
        }
    }
    const std::span<ControllerPlace> places = current->controller_places();
    const auto show = [&](std::size_t n) noexcept EVENFLOW_REALTIME {
        ControllerNode& node = nodes[n];
        const std::optional<double> stands = current->stands_at(node.place);
        const double way = node.to - node.from;
        places[n].stands.store(stands && way != 0.0
                                   ? std::clamp((*stands - node.from) / way, 0.0, 1.0)
                                   : -1.0,
                               std::memory_order_relaxed);
        places[n].heard.store(node.heard.value_or(-1.0), std::memory_order_relaxed);
        places[n].moves.store(node.quiet < quiet_seconds, std::memory_order_relaxed);
    };
    for (const std::size_t n : busy) {
        show(n);
        ControllerNode& node = nodes[n];
        node.quiet += frames * seconds_per_frame_;
        // Until it has been shown not to move.
        node.busy = node.quiet - frames * seconds_per_frame_ < quiet_seconds || !node.told
                    || !node.wait_told || node.reader.waits();
    }
    std::erase_if(busy, [&](std::size_t n) noexcept EVENFLOW_REALTIME { return !nodes[n].busy; });
    // What the calm ones move may be moved by something else: a part of them in each block.
    constexpr std::size_t blocks_for_all = 8;
    constexpr std::size_t at_least = 16;
    std::size_t& next = current->next_calm_controller();
    for (std::size_t n = std::min(nodes.size(), at_least + nodes.size() / blocks_for_all); n > 0;
         --n) {
        next = next + 1 < nodes.size() ? next + 1 : 0;
        if (!nodes[next].busy) {
            show(next);
        }
    }
}

std::optional<Engine::ControlPlace> Engine::control_place(ControllerMappingId mapping) noexcept
{
    RenderGraph* const graph = graphs_.seen_playing();
    if (graph == nullptr) {
        return std::nullopt;
    }
    const std::span<ControllerNode> nodes = graph->controllers();
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        if (nodes[n].mapping.id == mapping) {
            const ControllerPlace& place = graph->controller_places()[n];
            const auto known = [](const std::atomic<double>& value) {
                const double now = value.load(std::memory_order_relaxed);
                return now >= 0.0 ? std::optional(now) : std::nullopt;
            };
            return ControlPlace{.stands = known(place.stands),
                                .heard = known(place.heard),
                                .moves = place.moves.load(std::memory_order_relaxed)};
        }
    }
    return std::nullopt;
}

bool Engine::answer(std::string_view output, const MidiMessage& message)
{
    const auto port =
        std::ranges::find(connections_.midi_outputs, output, &MidiOutputPort::name);
    return port != connections_.midi_outputs.end()
           && answers_to_send_.try_push(
               {.port = static_cast<std::uint32_t>(port - connections_.midi_outputs.begin()),
                .message = message});
}

void Engine::turn(RenderGraph& current, ControllerNode& node, double position, int steps,
                  std::size_t frame, const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    const ControllerMapping& mapping = node.mapping;
    const double way = node.to - node.from;
    const auto setting = [&](double travel) noexcept EVENFLOW_REALTIME {
        // Its ends exactly as they were set.
        return travel == node.from ? mapping.minimum
               : travel == node.to ? mapping.maximum
                                   : node.range.setting_at(travel);
    };
    const std::optional<double> stands = current.stands_at(node.place);
    double travel = node.from + position * way;
    if (position == 1.0) {
        travel = node.to;
    }
    if (mapping.steps) {
        if (!stands || steps == 0) {
            return;
        }
        double size = mapping.step;
        if (node.range.steps > 1) {
            size = std::max(size, 1.0 / static_cast<double>(node.range.steps - 1));
        }
        // From outside what it covers it comes in without a jump, and goes no further out.
        travel = std::clamp(*stands + (way < 0.0 ? -size : size) * steps,
                            std::min({node.from, node.to, *stands}),
                            std::max({node.from, node.to, *stands}));
    } else if (mapping.control.kind != ControlKind::note
               && mapping.control.kind != ControlKind::program_change && stands && way != 0.0) {
        // Where it put the parameter itself, give or take what the document rounds.
        const double put = node.from + node.pick_up.put() * way;
        constexpr double rounding = 1e-4;
        const bool same = node.range.steps > 1
                              ? node.range.value_at(put) == node.range.value_at(*stands)
                              : std::abs(put - *stands) < rounding;
        const double value = same ? node.pick_up.put() : (*stands - node.from) / way;
        const std::optional<double> to = node.pick_up.move(mapping.pick_up, position, value);
        const bool waited = node.waits_at.has_value();
        node.waits_at.reset();
        if (node.pick_up.waits_at()) {
            node.waits_at = setting(travel);
        }
        node.wait_told = node.wait_told && !waited && !node.waits_at;
        if (!to) {
            return;
        }
        travel = *to == 1.0 ? node.to : node.from + *to * way;
    }
    node.value = setting(travel);
    node.number = ++controller_number_;
    current.keep_move(node.place, node.number);
    node.layered = current.layered(node.place);
    node.told = false;
    recorder_.tell_hand({.destination = mapping.destination, .value = node.value}, true, block);
    // In the graphs that fade out too.
    graphs_.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        graph.take_over_at(&graph == &current ? node.place : graph.place_of(mapping.destination),
                           travel, frame);
    });
}

template <class Function>
void Engine::for_each_hit(const AudioBlock& block, Function hit) noexcept EVENFLOW_REALTIME
{
    RenderGraph* const current = graphs_.playing();
    if (current == nullptr) {
        return;
    }
    const SceneId selected = selected_scene_.load(std::memory_order_relaxed);
    for (PadNode& node : current->pads()) {
        if (node.port >= block.midi_inputs.size()) {
            continue;
        }
        const auto from = std::ranges::find(node.scenes, node.mapping.scene.value_or(selected));
        const std::size_t first =
            from != node.scenes.end() ? static_cast<std::size_t>(from - node.scenes.begin()) : 0;
        const auto across = static_cast<std::size_t>(node.mapping.across);
        for (const MidiEvent& event : block.midi_inputs[node.port]->events()) {
            const std::optional<PadMapping::Hit> found =
                event.frame < block.frames ? node.mapping.hit(event.message) : std::nullopt;
            if (found) {
                hit(node, *found, first + found->pad / across, event.frame);
            }
        }
    }
}

void Engine::apply_pads(const AudioBlock& block, const TransportBlock& transport) noexcept
    EVENFLOW_REALTIME
{
    const bool playing = transport.playing() || transport.launches_wait();
    for_each_hit(block, [&](PadNode& node, const PadMapping::Hit& hit, std::size_t scene,
                            std::uint32_t frame) noexcept EVENFLOW_REALTIME {
        RenderGraph& graph = *graphs_.playing();
        const std::optional<Tick> asked =
            transport.playing() ? std::optional(tick_from(transport, frame)) : std::nullopt;
        std::optional<PadNode::Held>& held = node.held[hit.pad];
        if (held) { // it goes up, or did so unseen
            graph.press_clip(held->track, held->clip, false, asked);
            held.reset();
        }
        if (!hit.down || scene >= node.scenes.size()) {
            return;
        }
        const SceneId row = node.scenes[scene];
        if (!node.mapping.track) {
            if (playing) {
                scenes_->launch(row, graph.launch_quantization());
                graph.launch_scene(row, asked, hit.velocity);
                (void)pad_presses_.try_push({.scene = row});
            }
            return;
        }
        const auto across = static_cast<std::size_t>(node.mapping.across);
        const PadNode::Target& target = node.targets[scene * across + hit.pad % across];
        switch (target.kind) {
        case PadNode::Target::Kind::none: break;
        case PadNode::Target::Kind::empty:
            (void)pad_presses_.try_push({.track = target.track, .scene = row});
            break;
        case PadNode::Target::Kind::group:
            if (playing) {
                graph.launch_group(target.track, row, asked, hit.velocity);
            }
            break;
        case PadNode::Target::Kind::clip:
            if (playing) {
                graph.press_clip(target.track, target.clip, true, asked, hit.velocity);
                if (node.mapping.control.kind != ControlKind::program_change) {
                    held = {.track = target.track, .clip = target.clip};
                }
            }
            break;
        }
    });
}

std::vector<PadPress> Engine::take_pad_presses()
{
    std::vector<PadPress> pressed;
    while (const auto next = pad_presses_.try_pop()) {
        pressed.push_back(*next);
    }
    return pressed;
}

Engine::Presses Engine::hear_triggers(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    Presses heard;
    RenderGraph* const current = graphs_.playing();
    if (current == nullptr) {
        return heard;
    }
    bool runs = transport_.runs();
    for (TriggerNode& node : current->triggers()) {
        if (node.port >= block.midi_inputs.size()) {
            continue;
        }
        const ControlTrigger& trigger = node.trigger;
        const auto act = [&](bool down, std::uint32_t frame) noexcept EVENFLOW_REALTIME {
            (void)presses_.try_push({.trigger = trigger.id, .down = down});
            if (trigger.does == ControlTrigger::Does::stop_all_sound && down) {
                heard.silences = true;
            }
            const bool plays = trigger.follows ? down : !runs;
            if (trigger.does == ControlTrigger::Does::play_or_stop && (down || trigger.follows)
                && plays != runs) {
                runs = plays;
                // Of two in one block the last counts.
                const std::optional<std::uint32_t> other = plays ? heard.stops : heard.plays;
                heard.plays.reset();
                heard.stops.reset();
                if (!other) {
                    (plays ? heard.plays : heard.stops) = frame;
                }
            }
        };
        for (const MidiEvent& event : block.midi_inputs[node.port]->events()) {
            const std::optional<bool> down =
                event.frame < block.frames ? trigger.pressed(event.message) : std::nullopt;
            if (!down) {
                continue;
            }
            if (trigger.control.kind == ControlKind::program_change) {
                act(true, event.frame); // it is never let go
                if (!trigger.follows) {
                    act(false, event.frame);
                }
            } else if (*down != std::exchange(node.down, *down)) {
                act(*down, event.frame);
            }
        }
    }
    // A launch starts the transport too (TR-3).
    for_each_hit(block, [&](const PadNode& node, const PadMapping::Hit& hit, std::size_t scene,
                            std::uint32_t frame) noexcept EVENFLOW_REALTIME {
        if (!hit.down || scene >= node.scenes.size() || heard.launches) {
            return;
        }
        const auto across = static_cast<std::size_t>(node.mapping.across);
        using Kind = PadNode::Target::Kind;
        const Kind kind = node.mapping.track ? node.targets[scene * across + hit.pad % across].kind
                                             : Kind::group;
        if (kind == Kind::clip || kind == Kind::group) {
            heard.launches = frame;
        }
    });
    return heard;
}

std::vector<ControlPress> Engine::take_control_presses()
{
    std::vector<ControlPress> pressed;
    while (const auto next = presses_.try_pop()) {
        pressed.push_back(*next);
    }
    return pressed;
}

void Engine::report_controls(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    for (std::size_t port = 0; port < block.midi_inputs.size(); ++port) {
        for (const MidiEvent& event : block.midi_inputs[port]->events()) {
            // With no room left there is enough to tell the control by.
            (void)heard_controls_.try_push(
                {.port = static_cast<std::uint32_t>(port), .message = event.message});
        }
    }
}

std::vector<Engine::HeardControl> Engine::take_heard_controls()
{
    std::vector<HeardControl> heard;
    const std::vector<MidiInputPort>& ports = connections().midi_inputs;
    while (const auto next = heard_controls_.try_pop()) {
        if (hears_controls_.load(std::memory_order_relaxed) && next->port < ports.size()
            && ports[next->port].remote) {
            heard.push_back({.port = ports[next->port].name, .message = next->message});
        }
    }
    return heard;
}

std::vector<WaitingControl> Engine::waiting_controls() const
{
    std::vector<WaitingControl> waiting;
    for (const WaitingControl& each : waiting_) {
        const bool there =
            compiled_project_
            && std::ranges::any_of(compiled_project_->controller_mappings(),
                                   [&each](const ControllerMapping& mapping) {
                                       return mapping.pick_up != PickUpMode::jump && !mapping.steps
                                              && mapping.id == each.mapping
                                              && mapping.destination == each.destination;
                                   });
        if (there) {
            waiting.push_back(each);
        }
    }
    return waiting;
}

std::vector<ControlMove> Engine::take_control_moves()
{
    // What was given out is the parameter's own by now.
    for (const ControllerMove& each : std::exchange(moved_, {})) {
        unsent_hands_.push_back({.control = {.destination = each.move.destination},
                                 .holds = false,
                                 .unless_after = each.number});
    }
    send_hands();
    std::vector<ControllerMove> latest;
    while (const auto next = controller_moves_.try_pop()) {
        std::erase_if(waiting_, [&next](const WaitingControl& each) {
            return each.mapping == next->mapping;
        });
        if (next->waits_at) {
            waiting_.push_back({.mapping = next->mapping,
                                .destination = next->move.destination,
                                .at = *next->waits_at});
        }
        if (next->number == 0) {
            continue;
        }
        const auto same = std::ranges::find_if(latest, [&next](const ControllerMove& each) {
            return each.move.destination == next->move.destination;
        });
        if (same == latest.end()) {
            latest.push_back(*next);
        } else if (next->number > same->number) {
            *same = *next;
        }
    }
    std::vector<ControlMove> own;
    for (const ControllerMove& each : latest) {
        const ModulationDestination& destination = each.move.destination;
        if (!compiled_project_ || !compiled_project_->has(destination)) {
            continue;
        }
        const auto held = std::ranges::find(held_, destination, &HeldControl::destination);
        if (held != held_.end()) {
            held->value = each.move.value;
        } else if (each.layered || recorder_.state().now) {
            held_.push_back({.destination = destination,
                             .value = each.move.value,
                             .alone = !is_driven(*compiled_project_, destination)});
        } else {
            moved_.push_back(each);
            own.push_back(each.move);
        }
    }
    return own;
}

} // namespace evenflow::engine
