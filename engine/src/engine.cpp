// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>

#include <evenflow/engine/audio_file.hpp>

#include <evenflow/engine/reverse.hpp>

#include <evenflow/engine/resample.hpp>

#include "block_renderer.hpp"
#include "program_memory.hpp"
#include "render_graph.hpp"
#include "scene_player.hpp"
#include "sound_takes.hpp"
#include "stretch_engine.hpp"

#include <algorithm>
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
// How many blocks the outputs stay closed once all is emptied (TR-14): a plugin is told
// with the next block, and may answer a block or two later.
constexpr int blocks_to_empty = 4;
} // namespace

Engine::Engine()
    : sounds_(std::make_unique<SoundTakes>()),
      block_renderer_(std::make_unique<BlockRenderer>(performance_)),
      scenes_(std::make_unique<ScenePlayer>()),
      live_midi_(std::make_unique<LiveMidi>())
{
}

Engine::Engine(PerformanceMonitor::Clock clock)
    : performance_(clock),
      sounds_(std::make_unique<SoundTakes>()),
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
    close_recording(); // which no block does now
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
    sounds_->prepare(device_block_frames_);
    left_.assign(capacity, 0.0);
    right_.assign(capacity, 0.0);
    click_.assign(capacity, 0.0);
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
    told_until_.store(device_frame_, std::memory_order_release);
    in_block_.store(false, std::memory_order_release);
}

void Engine::process_device_block(const AudioBlock& block) noexcept EVENFLOW_REALTIME
{
    // Each MIDI port starts the block with nothing to send.
    for (MidiBuffer* port : block.midi_outputs) {
        port->clear();
    }
    if (released_.load(std::memory_order_seq_cst)) {
        if (!closed_.exchange(true, std::memory_order_acq_rel)) {
            close_recording();
        }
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
    sounds_->begin_block(block.frames);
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
    sounds_->write(block.inputs, device_frame_, block.frames, device_lost_some_, device_lost_,
                   fade_frames_);
    if (RenderGraph* const graph = graphs_.playing()) {
        sounds_->stop_listening(*graph);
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
    const bool silences = silence_requested_.exchange(false, std::memory_order_acq_rel);
    if (silences) {
        transport_.stop_at_once();
        silenced_ = true;
    }
    if (jump_is_ready()) {
        transport_.jump_now();
    }
    // Unless a track was armed when a recording began, the range does nothing then (REC-22).
    if (!records_from_) {
        records_round_ = any_armed();
    }
    transport_.set_loop(current != nullptr && (!records() || records_round_)
                            ? current->loop()
                            : std::nullopt);
    transport_.set_song(current != nullptr ? &current->song() : nullptr);
    transport_.set_count_in((records() && any_armed())
                                    || (current != nullptr && current->recording_waits())
                                ? count_in_.load(std::memory_order_relaxed)
                                                     : 0);
    // The transport runs whether or not anything plays (TR-1).
    TransportBlock transport = transport_.process(block.frames, follow_clock(block, current));

    played_ = transport.playing();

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
        // Where the loop range ends it goes on at its start (TR-19), whose tick sounds in
        // place of the end's.
        if (const auto& loop = transport.loop();
            loop && transport.playing() && transport.contains(loop->end)
            && (!turn || turn->tick >= loop->end) && (!change || *change >= loop->end)) {
            const bool sounds = transport.sample_offset(loop->end) > 0;
            transport = transport_.end_before(transport, loop->end);
            if (sounds) {
                render();
            }
            transport_.go_round();
            went_round_ = loop->end;
            transport = transport_.process_rest(block.frames - from);
            if (current != nullptr) {
                for (TrackNode& track : current->tracks()) {
                    track.playing.player.follow_transport(transport);
                }
            }
            scenes_->follow(transport, scenes);
            continue; // a range is longer than a few samples
        }
        if (stop_at_ && transport.playing() && transport.contains(*stop_at_)
            && (!turn || turn->tick >= *stop_at_) && (!change || *change >= *stop_at_)) {
            const bool sounds = transport.sample_offset(*stop_at_) > 0;
            transport = transport_.end_before(transport, *stop_at_);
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
    render();
    preparing_.left -= block.frames;
    preparing_.disk_left -= block.frames;
    go_on_clearing();
}

bool Engine::any_armed() const noexcept EVENFLOW_REALTIME
{
    RenderGraph* const graph = graphs_.playing();
    return graph != nullptr
           && std::ranges::any_of(graph->tracks(), [](const TrackNode& track) {
                  return track.armed.load(std::memory_order_relaxed);
              });
}

const LoopRange* Engine::punch_range() const noexcept EVENFLOW_REALTIME
{
    const RenderGraph* const graph = graphs_.playing();
    return graph != nullptr && records() && punches_.load(std::memory_order_relaxed)
               ? &graph->range()
               : nullptr;
}

std::optional<Tick> Engine::next_change(const TransportBlock& block) const noexcept
    EVENFLOW_REALTIME
{
    std::optional<Tick> next = transport_.next_change(block);
    if (const LoopRange* const range = punch_range(); range != nullptr && block.playing()) {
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
    } else if (const auto& loop = transport.loop()) {
        const std::int64_t left = rate.samples_until(transport.start(), loop->end);
        lead = std::max<std::int64_t>(left - transport.frames(), 0);
        if (lead < most_frames) {
            target = loop->start;
            at = rate.advance(transport.start(), left);
            at->tick -= loop->end - loop->start;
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
        tell_song(transport);
        record(transport);
        const bool rest =
            records_from_.has_value() && !outside_ && !adds_notes_.load(std::memory_order_relaxed);
        for (TrackNode& track : current->tracks()) {
            // What is on its Timeline makes room for what is recorded there (REC-15).
            track.block.clips_rest =
                rest && track.playing.notes_recorded && !track.playing.player.with_grid();
        }
        sounds_->listen(*current, part_from_);
        block_renderer_->rest_listening(sounds_->records_main());
    }
    apply_hands(transport); // which that tells of
    if (current != nullptr) {
        prepare_place(transport);
    }
    for (std::size_t port = 0; port < live_midi_->ports(); ++port) {
        live_midi_->set_delay(port, current != nullptr ? current->midi_input_delay(port) : 0);
    }
    live_midi_->begin_block(block.midi_inputs, block.frames);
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
                          instruments);
    });
    if (current != nullptr) {
        tell_places(*current, transport); // before tell_notes(): what is played goes by that
    }

    const std::size_t capacity = left_.size();
    main_meter_.configure(meter_slot_frames_);
    // Read once a block, so one block never splits between outputs.
    const std::int32_t click_channel = metronome_.output();
    const MainOutputs main = main_outputs();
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
            graphs_.rendered(count);
            metronome_.render(transport, done, count, click_.data());
            if (current != nullptr) {
                current->delay_click(click_.data(), count, fade_frames_);
            }
            // Main's volume (MIX-7) scales what Main carries, the metronome
            // included when it goes there.
            const bool clicks = click_channel < 0;
            if (current != nullptr) {
                current->apply_main_volume(left_.data(), right_.data(),
                                           clicks ? click_.data() : nullptr, count);
            }
            // A track that records Main has it without the metronome (TRK-33).
            sounds_->take_main(left_.data(), right_.data(), part_from_ + done, count);
            if (clicks) {
                for (std::size_t n = 0; n < count; ++n) {
                    left_[n] += click_[n];
                    right_[n] += click_[n];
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
            }
        }
        done += count;
    }
    // The modulation has run, and with it every note of the block is known.
    if (current != nullptr) {
        tell_notes(*current);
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
    closed_.store(false, std::memory_order_release);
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
    return {.format = released_.load(std::memory_order_relaxed) ? AudioFormat{.sample_rate = 0.0}
                                                                : format_,
            .main = main_outputs(),
            .cv_outputs = cv_outputs_,
            .hardware_outputs = hardware_outputs_,
            .hardware_inputs = hardware_inputs_,
            .cv_inputs = cv_inputs_,
            .midi_outputs = midi_outputs_,
            .outboards = outboards_,
            .render_threads = render_threads()};
}

void Engine::take_setup(const DeviceSetup& setup)
{
    set_outputs(setup.main, setup.cv_outputs, setup.hardware_outputs);
    set_hardware_inputs(setup.hardware_inputs, setup.cv_inputs);
    set_midi_outputs(setup.midi_outputs);
    set_outboards(setup.outboards);
    set_render_threads(setup.render_threads);
}

void Engine::set_cv_outputs(std::vector<CvOutput> outputs)
{
    set_outputs(main_outputs(), std::move(outputs), hardware_outputs_);
}

namespace {

// Refuses hardware inputs or outputs without a name, or with a name or a channel that is
// another's or a CV output's.
template <typename Hardware, typename Cv>
void require_channels(const std::vector<Hardware>& hardware, const std::vector<Cv>& cv,
                      const std::string& where)
{
    std::vector<std::uint32_t> taken;
    for (std::size_t n = 0; n < hardware.size(); ++n) {
        const Hardware& each = hardware[n];
        if (each.name.empty()) {
            throw std::invalid_argument(where + ": a hardware input or output has a name");
        }
        if (std::ranges::count(std::span(hardware).first(n), each.name, &Hardware::name) != 0) {
            throw std::invalid_argument(where + ": a name is used twice");
        }
        const std::optional<std::uint32_t> left = each.left;
        for (const std::optional<std::uint32_t> channel : {left, each.right}) {
            if (!channel) {
                continue;
            }
            if (std::ranges::find(taken, *channel) != taken.end()
                || std::ranges::find(cv, *channel, &Cv::channel) != cv.end()) {
                throw std::invalid_argument(where + ": a channel is another's or CV");
            }
            taken.push_back(*channel);
        }
    }
}

// The same of CV outputs or inputs that cannot be, by themselves.
template <typename Cv>
void require_cv(const std::vector<Cv>& all, const std::string& where)
{
    for (std::size_t n = 0; n < all.size(); ++n) {
        const Cv& each = all[n];
        // `!(a && b)` also refuses NaN.
        if (!(each.span_volts > 0.0 && std::isfinite(each.span_volts))) {
            throw std::invalid_argument(where + ": a span is a positive voltage");
        }
        if (!is_valid(each.calibration)) {
            throw std::invalid_argument(where + ": a calibration has a positive gain");
        }
        if (each.name.empty()) {
            throw std::invalid_argument(where + ": a CV output or input has a name");
        }
        for (std::size_t other = 0; other < n; ++other) {
            if (all[other].name == each.name || all[other].channel == each.channel) {
                throw std::invalid_argument(where + ": a name or a channel is used twice");
            }
        }
    }
}

} // namespace

void Engine::set_outputs(const MainOutputs& main, std::vector<CvOutput> outputs,
                         std::vector<HardwareOutput> hardware)
{
    if (main.left == main.right) {
        throw std::invalid_argument("Engine::set_outputs: Main needs two different outputs");
    }
    for (const CvOutput& output : outputs) {
        if (main.contains(output.channel)) {
            throw std::invalid_argument("Engine::set_outputs: a CV output is one of Main's");
        }
        if (output.test_volts && !std::isfinite(*output.test_volts)) {
            throw std::invalid_argument("Engine::set_outputs: a test level is a voltage");
        }
        if (!std::ranges::all_of(output.pitch_tables,
                                 [](const PitchTable& table) { return is_valid(table); })) {
            throw std::invalid_argument(
                "Engine::set_outputs: a pitch table has a name and points that rise");
        }
    }
    require_cv(outputs, "Engine::set_outputs");
    require_channels(hardware, outputs, "Engine::set_outputs");
    oscillator_link_.end(); // which may hold one that goes
    // Main first: until the graph compiled here plays, what is written to a CV
    // output covers Main, and Main has left the channels that become CV.
    main_outputs_.store(main, std::memory_order_relaxed);
    cv_outputs_ = std::move(outputs);
    hardware_outputs_ = std::move(hardware);
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::set_hardware_inputs(std::vector<HardwareInput> inputs, std::vector<CvInput> cv,
                                 std::optional<CvClockSource> clock)
{
    if (clock
        && (std::ranges::count(CvClockSource::pulse_choices, clock->pulses) == 0
            || !(std::abs(clock->offset_ms) <= max_midi_offset_ms))) {
        throw std::invalid_argument(
            "Engine::set_hardware_inputs: a clock has some of the numbers of pulses, and an "
            "offset within limits");
    }
    require_cv(cv, "Engine::set_hardware_inputs");
    require_channels(inputs, cv, "Engine::set_hardware_inputs");
    if (inputs == hardware_inputs_ && cv == cv_inputs_ && clock == cv_clock_) {
        return;
    }
    cv_inputs_ = std::move(cv);
    cv_clock_ = std::move(clock);
    const auto named = [this](const std::string& name) {
        const auto found = std::ranges::find(cv_inputs_, name, &CvInput::name);
        return found != cv_inputs_.end() ? std::optional(*found) : std::nullopt;
    };
    std::optional<CvClockInputs> followed;
    if (const auto pulses = cv_clock_ ? named(cv_clock_->clock) : std::nullopt) {
        followed = CvClockInputs{.clock = *pulses,
                                 .reset = named(cv_clock_->reset),
                                 .run = named(cv_clock_->run),
                                 .source = *cv_clock_};
    }
    if (followed != cv_clock_inputs_) {
        cv_clock_inputs_ = std::move(followed);
        ++cv_clocks_;
    }
    hardware_inputs_ = std::move(inputs);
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

void Engine::set_outboards(std::vector<Outboard> outboards)
{
    check_outboards(outboards,
                    std::llround(max_trip_seconds * std::max(static_cast<double>(device_rate_),
                                                             192'000.0)),
                    "Engine::set_outboards");
    if (outboards == outboards_) {
        return;
    }
    outboards_ = std::move(outboards);
    if (compiled_project_) {
        compile(*compiled_project_);
    }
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
            std::ranges::find(hardware_inputs_, input.hardware, &HardwareInput::name);
        return track.kind == TrackKind::audio && !input.hardware.empty()
               && from != hardware_inputs_.end()
               && (has(from->left) || (from->right && has(*from->right)))
               && (input.monitor != InputMonitor::off || is_armed(track.id));
    });
}

std::vector<Outboard> Engine::outboards_now() const
{
    std::vector<Outboard> early;
    std::ranges::copy_if(outboards_, std::back_inserter(early),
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
        std::ranges::find(cv_outputs_, output, &CvOutput::channel) != cv_outputs_.end();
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
    const auto to = std::ranges::find(hardware_outputs_, output, &HardwareOutput::name);
    return to != hardware_outputs_.end() && begin_test(input, TrackId{}, *to);
}

bool Engine::begin_test(const std::string& input, TrackId track,
                        std::optional<HardwareOutput> clicks)
{
    const auto from = std::ranges::find(hardware_inputs_, input, &HardwareInput::name);
    if (!prepared() || transport_.state().playing || from == hardware_inputs_.end()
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
        const auto found = std::ranges::find(cv_outputs_, name, &CvOutput::name);
        if (found == cv_outputs_.end()) {
            return false;
        }
        held.push_back(*found);
    }
    return oscillator_link_.begin(std::move(held), input);
}

namespace {

// The track of the Project with this id, or null.
const Track* find_track(const std::optional<Project>& project, TrackId id)
{
    if (!project) {
        return nullptr;
    }
    const auto found = std::ranges::find(project->tracks(), id, &Track::id);
    return found != project->tracks().end() ? &*found : nullptr;
}

} // namespace

bool Engine::can_arm(TrackId id) const
{
    const Track* const track = find_track(compiled_project_, id);
    if (track == nullptr || !track->can_record()) {
        return false;
    }
    const std::string& input = track->audio_input.hardware;
    return input.empty()
           || std::ranges::find(hardware_inputs_, input, &HardwareInput::name)
                  != hardware_inputs_.end();
}

void Engine::arm(TrackId track, bool armed)
{
    if (armed && !can_arm(track)) {
        throw std::invalid_argument("Engine::arm: the track has no input to record");
    }
    std::erase(armed_, track);
    if (armed) {
        armed_.push_back(track);
    }
    graphs_.for_each_latest([this](RenderGraph& graph) { graph.set_armed(armed_); });
    (void)follow_live();
}

bool Engine::plays_live(const Track& track) const
{
    if (track.kind == TrackKind::audio) {
        const AudioInput& input = track.audio_input;
        return !input.hardware.empty()
               && std::ranges::find(hardware_inputs_, input.hardware, &HardwareInput::name)
                      != hardware_inputs_.end()
               && (input.monitor == InputMonitor::on
                   || (input.monitor == InputMonitor::automatic && is_armed(track.id)));
    }
    if (track.kind != TrackKind::midi || track.midi_input.track) {
        return false;
    }
    const bool has_port = std::ranges::any_of(midi_inputs_, [&track](const MidiInputPort& port) {
        return port.track && (!track.midi_input.port || *track.midi_input.port == port.name);
    });
    const TrackId selected{selected_track_.load(std::memory_order_relaxed)};
    return has_port
           && (track.midi_input.monitor == InputMonitor::on
               || (track.midi_input.monitor == InputMonitor::automatic
                   && (track.id == selected || is_armed(track.id))));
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

std::optional<std::uint64_t> Engine::heard_late(TrackId id) const
{
    // Played ahead by all that it takes to be heard; what is left is what the clips wait.
    const Track* const track = find_track(compiled_project_, id);
    const auto start = starts_late_.find(id);
    if (track == nullptr || !track->placed_as_heard || start == starts_late_.end()
        || !plays_live(*track)) {
        return std::nullopt;
    }
    return start->second;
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

void Engine::disarm_all()
{
    armed_.clear();
    graphs_.for_each_latest([](RenderGraph& graph) { graph.set_armed({}); });
    (void)follow_live();
}

bool Engine::is_armed(TrackId track) const noexcept
{
    return std::ranges::find(armed_, track) != armed_.end();
}

void Engine::hold_cv_test_level(const std::string& name, std::optional<double> volts)
{
    const auto found = std::ranges::find(cv_outputs_, name, &CvOutput::name);
    if (found == cv_outputs_.end()) {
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

namespace {

// Refuses MIDI ports without a name, or with the same one.
template <typename Ports, typename NameOf>
void require_port_names(const Ports& ports, NameOf name_of, const std::string& caller)
{
    for (auto port = ports.begin(); port != ports.end(); ++port) {
        const std::string& name = std::invoke(name_of, *port);
        if (name.empty()) {
            throw std::invalid_argument(caller + ": a MIDI port has a name");
        }
        if (std::ranges::find(ports.begin(), port, name, name_of) != port) {
            throw std::invalid_argument(caller + ": a name is used twice");
        }
    }
}

template <class Port>
void require_offsets(const std::vector<Port>& ports, const std::string& caller)
{
    for (const Port& port : ports) {
        if (!(std::abs(port.offset_ms) <= max_midi_offset_ms)) { // NaN is refused too
            throw std::invalid_argument(caller + ": an offset is out of range");
        }
    }
}

} // namespace

void Engine::set_midi_outputs(std::vector<MidiOutputPort> ports)
{
    require_port_names(ports, &MidiOutputPort::name, "Engine::set_midi_outputs");
    require_offsets(ports, "Engine::set_midi_outputs");
    midi_outputs_ = std::move(ports);
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::set_midi_inputs(std::vector<MidiInputPort> ports)
{
    require_port_names(ports, &MidiInputPort::name, "Engine::set_midi_inputs");
    require_offsets(ports, "Engine::set_midi_inputs");
    if (ports.size() > max_midi_inputs) {
        throw std::invalid_argument("Engine::set_midi_inputs: too many MIDI input ports");
    }
    if (std::ranges::count(ports, true, &MidiInputPort::sync) > 1) {
        throw std::invalid_argument("Engine::set_midi_inputs: there is one clock source at most");
    }
    midi_inputs_ = std::move(ports);
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

bool Engine::follows_clock() const noexcept
{
    return cv_clock_inputs_ || std::ranges::any_of(midi_inputs_, &MidiInputPort::sync);
}

bool Engine::sends_clock() const noexcept
{
    return std::ranges::any_of(midi_outputs_, &MidiOutputPort::sync);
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
    outboards_early_ = outboards_now();
    click_output_ = metronome_.output();
    auto graph = std::make_unique<RenderGraph>(
        project,
        [this](const AudioClip& clip) {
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
        },
        cv_outputs_, midi_outputs_, midi_inputs_, device_rate_,
        [this](const PluginDevice& plugin) { return plugins_.resolve(plugin); },
        [this](TrackId track, const PitchSetting& pitch) { return stretchers_for(track, pitch); },
        hardware_outputs_, by_hand, hardware_inputs_, slots_, live_, cv_inputs_, outboards_early_,
        click_output_, outboards_);
    if (cv_clock_inputs_) {
        graph->follow_modular(*cv_clock_inputs_, cv_clocks_);
    }
    if (watched_ != ScopeSignals{}) {
        graph->watch(watched_, watched_number_, scope_);
    }
    graph->reserve_block(left_.size(), device_block_frames_);
    hold_starts(*graph);
    std::erase_if(armed_, [&](TrackId id) {
        const auto track = std::ranges::find(project.tracks(), id, &Track::id);
        return track == project.tracks().end() || !track->can_record();
    });
    graph->set_armed(armed_);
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
        compiled_project_ = project;
        compile(project);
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
            complete = !compiled_project_ || graph.has_sends_of(*compiled_project_);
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

void Engine::set_recording(bool on) noexcept
{
    if (!on) {
        record_requested_.store(0, std::memory_order_release);
        return;
    }
    if (records()) {
        return;
    }
    recording_overran_.store(false, std::memory_order_relaxed);
    recordings_ = std::max(recordings_ + 1, 1U);
    record_requested_.store(recordings_, std::memory_order_release);
}

void Engine::tell_song(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    using Kind = RecordedEvent::Kind;
    const auto keep = [this](RecordedEvent event) noexcept EVENFLOW_REALTIME {
        event.kept = true;
        if (!recorded_->try_push(event)) {
            song_from_.reset(); // it begins anew once there is room
            return false;
        }
        return true;
    };
    const bool wanted =
        std::ranges::any_of(graphs_.playing()->tracks(), [](const TrackNode& track) {
            return track.armed.load(std::memory_order_relaxed);
        });
    if (!wanted || !block.playing()) {
        if (song_from_) {
            (void)keep({.kind = Kind::ends, .tick = *song_from_, .frame = song_from_frame_});
        }
        song_from_.reset();
        return;
    }
    const Tick first = block.first_tick();
    const bool anew = song_from_ != first;
    if (anew) {
        if (song_from_) {
            (void)keep({.kind = Kind::breaks,
                        .tick = went_round_.value_or(*song_from_),
                        .frame = song_from_frame_,
                        .round = went_round_.has_value()});
        }
        (void)keep({.kind = Kind::begins,
                    .tick = first,
                    .tempo = block.rate().tempo(),
                    .frame = frame_of(block, first)});
    }
    if (device_lost_some_ && part_from_ == 0) {
        (void)keep({.kind = Kind::gap, .tick = first, .frame = frame_of(block, first),
                    .lost = device_lost_});
    }
    song_from_ = block.end_tick();
    song_from_frame_ = frame_of(block, block.end_tick());
    const auto pass = [&](Tick tick) noexcept EVENFLOW_REALTIME {
        return keep({.kind = Kind::passes,
                     .tick = tick,
                     .tempo = block.rate().tempo(),
                     .frame = frame_of(block, tick)});
    };
    if (goes_otherwise(song_speed_, block, anew) && !pass(first)) {
        return;
    }
    constexpr Tick beat = ticks_per_quarter_note;
    for (Tick next = (first + beat - 1) / beat * beat; next < block.end_tick(); next += beat) {
        if (!pass(next)) {
            return;
        }
    }
}

void Engine::record(const TransportBlock& block) noexcept EVENFLOW_REALTIME
{
    const std::optional<Tick> round = std::exchange(went_round_, std::nullopt);
    const std::uint32_t wanted = record_requested_.load(std::memory_order_acquire);
    using Kind = RecordedEvent::Kind;
    // Unless another was asked for meanwhile.
    const auto switch_off = [&]() noexcept EVENFLOW_REALTIME {
        std::uint32_t mine = wanted;
        (void)record_requested_.compare_exchange_strong(mine, 0, std::memory_order_acq_rel);
    };
    if (records_from_ && (wanted != records_for_ || !block.playing())) {
        tell({.kind = Kind::ends, .tick = *records_from_, .frame = records_from_frame_});
        records_from_.reset();
        outside_ = false;
        leave_sounds(records_from_frame_);
        recording_now_.store(false, std::memory_order_release);
        if (wanted == records_for_) {
            switch_off(); // the transport has stopped
            return;
        }
    }
    if (wanted == 0) {
        nears_from_.reset();
        ahead_from_.reset();
        return;
    }
    if (records_for_ != wanted) {
        records_for_ = wanted;
        recorded_all_ = true;
    }
    if (!block.playing()) {
        nears_from_.reset();
        come_nearer(block.count_in().has_value());
        return;
    }
    const Tick first = block.first_tick();
    if (const LoopRange* const range = punch_range();
        range != nullptr && (first < range->start || first >= range->end)) {
        if (records_from_ && !outside_) {
            tell({.kind = Kind::breaks, .tick = *records_from_, .frame = records_from_frame_});
            leave_sounds(records_from_frame_);
            outside_ = true;
            recording_now_.store(false, std::memory_order_release);
        }
        const bool near = first < range->start
                          && block.along().samples_until(block.start(), range->start)
                                 <= std::int64_t{seconds_ahead} * block.rate().sample_rate();
        if (near) {
            const bool begins = nears_from_ != first;
            if (begins) {
                tell({.kind = Kind::nears,
                      .tick = first,
                      .tempo = block.rate().tempo(),
                      .frame = frame_of(block, first)});
            }
            tell_places(block, goes_otherwise(recorded_speed_, block, begins));
            nears_from_ = block.end_tick();
        } else {
            nears_from_.reset();
        }
        come_nearer(near);
        return;
    }
    const bool anew = outside_ || records_from_ != first;
    if (anew) {
        if (records_from_ && !outside_) {
            tell({.kind = Kind::breaks,
                  .tick = round.value_or(*records_from_), // which no sample may have reached
                  .frame = records_from_frame_,
                  .round = round.has_value()});
        }
        // From standing after a count-in, or straight on.
        const bool ahead = ahead_from_ && (!nears_from_ || nears_from_ == first);
        tell({.kind = Kind::begins,
              .tick = first,
              .tempo = block.rate().tempo(),
              .frame = frame_of(block, first),
              .file_frame = ahead ? *ahead_from_ : 0,
              .ahead = ahead});
        outside_ = false;
    }
    nears_from_.reset();
    ahead_from_.reset();
    for (const TrackNode& track : graphs_.playing()->tracks()) {
        track.playing.player.record(block, track.all_clips(), track.id, anew,
                                    [this](const RecordedEvent& event) noexcept
                                        EVENFLOW_REALTIME { tell(event); });
    }
    if (const auto tempo = transport_.set_by_hand(); anew || tempo != recorded_tempo_) {
        recorded_tempo_ = tempo;
        tell({.kind = Kind::tempo, .tick = first, .tempo = tempo});
    }
    if (const auto signature = transport_.signature_set_by_hand();
        anew || signature != recorded_signature_) {
        recorded_signature_ = signature;
        tell({.kind = Kind::signature, .tick = first, .signature = signature});
    }
    record_sounds(block, anew);
    if (recorded_all_) {
        records_from_ = block.end_tick();
        records_from_frame_ = frame_of(block, block.end_tick());
        recording_now_.store(true, std::memory_order_release);
        recorded_until_.store(block.end_tick(), std::memory_order_release);
    } else {
        records_from_.reset();
        leave_sounds(frame_of(block, first));
        recording_now_.store(false, std::memory_order_release);
        recording_overran_.store(true, std::memory_order_release);
        switch_off();
    }
}

std::uint64_t Engine::frame_of(const TransportBlock& block, Tick tick) const noexcept
    EVENFLOW_REALTIME
{
    return device_frame_ + part_from_
           + static_cast<std::uint64_t>(block.rate().samples_until(block.start(), tick));
}

void Engine::leave_sounds(std::uint64_t frame) noexcept EVENFLOW_REALTIME
{
    for (SoundTake* const take : sounds_->active()) {
        if (take->state == SoundTake::State::records && take->goes_by_song()) {
            take->state = SoundTake::State::leaves;
            take->ends_at = frame + take->late;
        }
    }
}

void Engine::come_nearer(bool nears) noexcept EVENFLOW_REALTIME
{
    using State = SoundTake::State;
    if (!nears) {
        ahead_from_.reset();
    } else if (!ahead_from_) {
        ahead_from_ = device_frame_ + part_from_;
    }
    for (TrackNode& track : graphs_.playing()->tracks()) {
        track.playing.notes_recorded = false;
    }
    for (SoundTake* const take : sounds_->active()) {
        if (!take->goes_by_song()) {
            continue;
        }
        if (nears && take->state == State::waits) {
            take->state = State::nears;
            take->begins_at = device_frame_;
        } else if (!nears && take->state == State::nears) {
            // It came to nothing: there is to be another.
            take->state = State::leaves;
            take->ends_at = device_frame_;
        }
    }
}

bool Engine::goes_otherwise(ToldSpeed& told, const TransportBlock& block, bool anew) noexcept
    EVENFLOW_REALTIME
{
    const double speed = block.rate().ticks_per_sample();
    const bool same = speed == std::exchange(told.speed, speed);
    const bool was_steady = std::exchange(told.steady, anew || same);
    // In a ramp every block has a tempo of its own: there the beats do (REC-14).
    return !anew && same != was_steady;
}

void Engine::tell_places(const TransportBlock& block, bool here) noexcept EVENFLOW_REALTIME
{
    const auto tell_place = [&](Tick tick) noexcept EVENFLOW_REALTIME {
        tell({.kind = RecordedEvent::Kind::passes,
              .tick = tick,
              .tempo = block.rate().tempo(),
              .frame = frame_of(block, tick)});
    };
    if (here) {
        tell_place(block.first_tick());
    }
    constexpr Tick beat = ticks_per_quarter_note;
    for (Tick next = (block.first_tick() + beat - 1) / beat * beat; next < block.end_tick();
         next += beat) {
        tell_place(next);
    }
}

void Engine::record_sounds(const TransportBlock& block, bool anew) noexcept EVENFLOW_REALTIME
{
    using Kind = RecordedEvent::Kind;
    using State = SoundTake::State;
    const Tick first = block.first_tick();
    bool passes = goes_otherwise(recorded_speed_, block, anew);
    bool any = false;
    for (SoundTake* const take : sounds_->active()) {
        if (!take->goes_by_song()) {
            continue;
        }
        const bool stops = take->stop.load(std::memory_order_acquire);
        if ((take->state == State::waits || take->state == State::nears) && !stops) {
            const bool ahead = take->state == State::nears;
            take->begins_at = ahead ? take->begins_at : device_frame_;
            take->state = State::records;
            passes = passes || !anew;
            tell({.kind = Kind::sound_begins,
                  .tick = first,
                  .track = take->track,
                  .frame = frame_of(block, first),
                  .take = take->number,
                  .file_frame = take->begins_at,
                  .ahead = ahead});
        } else if (take->state == State::records && stops) {
            passes = passes || !anew;
            tell({.kind = Kind::sound_ends,
                  .tick = first,
                  .track = take->track,
                  .frame = frame_of(block, first),
                  .take = take->number});
            take->state = State::leaves;
            take->ends_at = frame_of(block, first) + take->late;
        }
        any = any || take->state == State::records;
    }
    for (TrackNode& track : graphs_.playing()->tracks()) {
        const bool takes =
            track.kind == TrackKind::midi && track.armed.load(std::memory_order_relaxed);
        const bool took = std::exchange(track.playing.notes_recorded, takes);
        any = any || takes;
        if (takes && (anew || !took)) {
            passes = passes || !anew;
            tell({.kind = Kind::notes_begin, .tick = first, .track = track.id});
        } else if (!takes && took) {
            passes = passes || !anew;
            tell({.kind = Kind::notes_end, .tick = first, .track = track.id});
        }
    }
    if (!any && !passes) {
        return;
    }
    if (device_lost_some_ && part_from_ == 0) {
        tell({.kind = Kind::gap, .tick = first, .frame = frame_of(block, first),
              .lost = device_lost_});
    }
    tell_places(block, passes);
}

void Engine::tell_places(RenderGraph& graph, const TransportBlock& transport) noexcept
    EVENFLOW_REALTIME
{
    const std::uint64_t here = device_frame_ + part_from_;
    for (TrackNode& track : graph.tracks()) {
        if (track.kind != TrackKind::midi) {
            continue;
        }
        const MidiPlayer& midi = track.playing.player.midi();
        const bool plays = track.armed.load(std::memory_order_relaxed) && transport.playing()
                           && track.playing.player.with_grid() && midi.is_playing();
        TrackPlaying::PlaceTold& told = track.playing.place_told;
        TrackPlaying::PlaceTold now{.frame = here};
        Tick at = transport.first_tick();
        if (plays) {
            now.clip = midi.playing_clip();
            now.anchor = midi.anchor();
            now.rate = transport.rate().ticks_per_sample();
            if (transport.contains(now.anchor.transport)) { // it starts or comes round in here
                at = now.anchor.transport;
                now.frame = here + transport.sample_offset(at);
            }
        }
        const bool same = told.clip == now.clip && told.anchor == now.anchor
                          && told.rate == now.rate;
        // And once a beat, so that nothing that is not a whole number adds up.
        if (same
            && (!plays || static_cast<double>(now.frame - told.frame) * now.rate
                              < static_cast<double>(ticks_per_quarter_note))) {
            continue;
        }
        told = now;
        tell({.kind = RecordedEvent::Kind::clip_place,
              .track = track.id,
              .clip = now.clip,
              .place = static_cast<double>(now.anchor.clip + (at - now.anchor.transport)),
              .value = now.rate,
              .frame = now.frame});
    }
}

void Engine::tell_notes(RenderGraph& graph) noexcept EVENFLOW_REALTIME
{
    using Kind = RecordedEvent::Kind;
    const std::uint64_t here = device_frame_ + part_from_;
    for (const TrackNode& track : graph.tracks()) {
        if (track.late_notes && !track.late_notes->made.empty()
            && (track.armed.load(std::memory_order_relaxed)
                || track.playing.player.records_into_slot())) {
            // What CV makes is as if it had been played (TOOL-52), at the time it was made for.
            for (const LiveMidiEvent& event : track.late_notes->tape.events()) {
                const std::uint64_t at = here + event.frame;
                tell({.kind = Kind::midi,
                      .track = track.id,
                      .frame = at - std::min<std::uint64_t>(at, track.input_latency),
                      .message = event.message});
            }
        }
        if (track.kind != TrackKind::midi
            || !(track.block.hears_notes || track.armed.load(std::memory_order_relaxed)
                 || track.playing.player.records_into_slot())) {
            continue;
        }
        if (track.notes_from != nullptr) {
            for (const LiveMidiEvent& event : track.notes_from->notes_sent.events()) {
                tell({.kind = Kind::midi,
                      .track = track.id,
                      .frame = here + event.frame,
                      .message = event.message});
            }
            continue;
        }
        for (const LiveMidiEvent& event : live_midi_->events()) {
            if (track.midi_input.hears(event)) {
                const std::uint64_t at = here + event.frame;
                const auto early = static_cast<std::uint64_t>(graph.midi_input_early(event.port));
                tell({.kind = Kind::midi,
                      .track = track.id,
                      .frame = at - std::min(at, early),
                      .message = event.message,
                      .from_port = true});
            }
        }
    }
}

void Engine::close_recording() noexcept EVENFLOW_REALTIME
{
    if (records_from_) {
        tell({.kind = RecordedEvent::Kind::ends,
              .tick = *records_from_,
              .frame = records_from_frame_,
              .device_gone = true});
        records_from_.reset();
        outside_ = false;
        recording_now_.store(false, std::memory_order_release);
        record_requested_.store(0, std::memory_order_release);
    }
    if (song_from_) {
        (void)recorded_->try_push({.kind = RecordedEvent::Kind::ends,
                                   .tick = *song_from_,
                                   .frame = song_from_frame_,
                                   .device_gone = true,
                                   .kept = true});
        song_from_.reset();
    }
    nears_from_.reset();
    ahead_from_.reset();
    if (RenderGraph* const graph = graphs_.playing()) {
        for (TrackNode& track : graph->tracks()) {
            track.playing.player.leave_recording();
        }
    }
    sounds_->end_all();
}

bool Engine::end_recording_without_device() noexcept
{
    if (!released_.load(std::memory_order_seq_cst) || in_block_.load(std::memory_order_seq_cst)
        || closed_.exchange(true, std::memory_order_acq_rel)) {
        return false;
    }
    close_recording();
    return true;
}

std::optional<Engine::BegunSound> Engine::record_sound(TrackId track,
                                                       std::shared_ptr<SoundRecorder> recorder,
                                                       std::shared_ptr<RecordedSound> sound,
                                                       std::uint64_t round_trip)
{
    std::unique_ptr<SoundTake> take =
        make_take(track, std::move(recorder), std::move(sound), round_trip);
    if (!take) {
        return std::nullopt;
    }
    const BegunSound begun{.take = take->number, .late = take->late};
    return sounds_->add(std::move(take)) ? std::optional(begun) : std::nullopt;
}

std::optional<Engine::BegunSound> Engine::remember_sound(TrackId track,
                                                         std::shared_ptr<SoundMemory> memory,
                                                         std::uint64_t round_trip)
{
    std::unique_ptr<SoundTake> take = make_take(track, nullptr, nullptr, round_trip);
    if (!take) {
        return std::nullopt;
    }
    take->memory = std::move(memory);
    const BegunSound begun{.take = take->number, .late = take->late};
    return sounds_->add(std::move(take)) ? std::optional(begun) : std::nullopt;
}

std::unique_ptr<SoundTake> Engine::make_take(TrackId track,
                                             std::shared_ptr<SoundRecorder> recorder,
                                             std::shared_ptr<RecordedSound> sound,
                                             std::uint64_t round_trip)
{
    const TakenIn from = taken_in(track);
    if (!from.hardware && !from.tracks && !from.main) {
        return nullptr;
    }
    auto take = std::make_unique<SoundTake>();
    take->number = ++sounds_begun_;
    take->track = track;
    take->recorder = std::move(recorder);
    take->sound = std::move(sound);
    take->input = from.hardware;
    take->takes_tracks = from.tracks;
    take->takes_main = from.main;
    take->late = compensated_latency_ + (from.hardware ? round_trip : 0);
    if (from.hardware && outboard_of(*from.hardware) != nullptr) {
        // What it was played by left so early that it is in its place (LAT-10).
        take->late = compensated_latency_ - main_takes_;
    }
    if (from.hardware) {
        take->late = heard_late(track).value_or(take->late);
    }
    for (std::vector<float>& side : take->whole) {
        side.assign(device_block_frames_, 0.0F);
    }
    if (from.tracks) {
        const std::size_t behind =
            static_cast<std::size_t>(take->late) - std::min<std::size_t>(take->late, from.tracks_late);
        for (std::vector<float>& side : take->brought) {
            side.assign(device_block_frames_, 0.0F);
        }
        for (std::vector<float>& side : take->held) {
            side.assign(behind, 0.0F);
        }
    }
    return take;
}

std::vector<std::shared_ptr<SlotRecording>>
Engine::record_into_slots(std::span<const IntoSlot> slots)
{
    std::vector<std::shared_ptr<SlotRecording>> begun;
    if (slots.empty() || !compiled_project_ || device_rate_ == 0) {
        return begun;
    }
    slot_groups_ = std::max(slot_groups_ + 1, 1U);
    std::vector<std::unique_ptr<SoundTake>> takes;
    for (const IntoSlot& slot : slots) {
        std::unique_ptr<SoundTake> take;
        if (slot.sound != nullptr) {
            take = make_take(slot.track, slot.recorder, slot.sound, slot.round_trip);
            if (!take) {
                return {};
            }
        }
        begun.push_back(std::make_shared<SlotRecording>(
            SlotRecording::Wanted{.track = slot.track,
                                  .clip = slot.clip,
                                  .group = slot_groups_,
                                  .length = slot.length,
                                  .channels = slot.sound != nullptr ? slot.sound->channels() : 0},
            device_rate_, take ? take->late : 0, device_block_frames_));
        if (take) {
            take->slot = begun.back();
            takes.push_back(std::move(take));
        }
    }
    // The play command goes first, as a launch's does.
    bool begins = transport_.play_for_launch();
    for (std::unique_ptr<SoundTake>& take : takes) {
        begins = begins && sounds_->add(std::move(take));
    }
    if (!begins) {
        for (const std::shared_ptr<SlotRecording>& recording : begun) {
            recording->drop(); // no graph has it, and its sound ends
        }
        return {};
    }
    slots_.insert(slots_.end(), begun.begin(), begun.end());
    compile(*compiled_project_);
    return begun;
}

bool Engine::end_slots(std::uint32_t group) noexcept
{
    return commands_.try_push(
        ClipCommand{.kind = ClipCommand::Kind::end_recordings, .group = group});
}

void Engine::set_slot_notes(SlotRecording& recording, std::vector<MidiNote> notes,
                            std::vector<ControllerCurve> controllers)
{
    recording.notes = std::move(notes);
    recording.controllers = std::move(controllers);
    if (compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::stop_slot(SlotRecording& recording) noexcept
{
    recording.stop();
}

void Engine::forget_slot(const std::shared_ptr<SlotRecording>& recording)
{
    if (std::erase(slots_, recording) > 0 && compiled_project_) {
        compile(*compiled_project_);
    }
}

void Engine::stop_sound(std::uint32_t take) noexcept
{
    sounds_->stop(take);
    sounds_->reclaim();
}

bool Engine::records_main() const noexcept
{
    return sounds_->has_main();
}

bool Engine::records_sound(TrackId track) const noexcept
{
    if (sounds_->has(track)) {
        return true;
    }
    // Of a MIDI Track, its notes.
    const Track* const found = find_track(compiled_project_, track);
    return records() && is_armed(track) && found != nullptr && found->kind == TrackKind::midi;
}

TakenIn Engine::taken_in(TrackId track) const noexcept
{
    std::optional<TakenIn> taken; // of the newest graph
    graphs_.for_each_latest([&](const RenderGraph& graph) {
        if (!taken) {
            taken = graph.taken_in(track);
        }
    });
    return taken.value_or(TakenIn{});
}

std::uint32_t Engine::taken_channels(TrackId track) const noexcept
{
    const TakenIn from = taken_in(track);
    return from.tracks || from.main || (from.hardware && from.hardware->right) ? 2U
           : from.hardware                                        ? 1U
                                                                  : 0U;
}

std::vector<std::uint32_t> Engine::taken_hardware(TrackId track) const
{
    std::vector<std::uint32_t> channels;
    if (const auto hardware = taken_in(track).hardware) {
        channels.push_back(hardware->left);
        if (hardware->right) {
            channels.push_back(*hardware->right);
        }
    }
    return channels;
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
        if (track != nullptr && track->kind == TrackKind::midi && !sounds_->records_main()) {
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
        if (records_from_ && !outside_) {
            tell({.kind = move->holds ? RecordedEvent::Kind::moves : RecordedEvent::Kind::lets_go,
                  .tick = block.first_tick(),
                  .destination = control.destination,
                  .value = control.value});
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

} // namespace evenflow::engine
