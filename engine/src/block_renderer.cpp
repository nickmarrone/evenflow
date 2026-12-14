// SPDX-License-Identifier: AGPL-3.0-or-later

#include "block_renderer.hpp"

#include <evenflow/engine/level_meter.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "mix_routes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace evenflow::engine {

namespace {

// How long a block still waits for its plugins.
struct PluginWait {
    // For all the rounds to come, in every stage.
    std::chrono::nanoseconds left;
    // Once a Sandbox has used that up by being late, the rounds after it get this
    // instead, so that their plugins play all the same (PLG-12). Only once in a
    // block, so the whole wait stays bounded however many are late (RT-1).
    std::chrono::nanoseconds after_late;
};

// Plays chains of plugins round by round (see render_graph.hpp): `send(round)`
// hands every chain's run of the round to its Sandbox and returns whether a
// later round has work; every Sandbox with work in a round is begun and handed
// its blocks before any is waited for, so they run at once. Then each is waited
// for against one deadline for all the rounds, `wait.left` from the first submit;
// `late(round, sandbox)` is told of one that misses it. `wait` is then what is
// left for further chains in the block.
//
// A chain in one Sandbox is done in the first round; one across Sandboxes takes a
// round for each run of consecutive plugins in one Sandbox, so a block costs the
// longest chain's rounds, never a block of latency. The set of Sandboxes is
// gathered in a fixed array as the chains ask for them: nothing here allocates
// (RT-1).
template <class Send, class Late>
void run_rounds(BlockSandboxes& sandboxes, PluginWait& wait, Send&& send, Late&& late) noexcept
    EVENFLOW_REALTIME
{
    using Clock = std::chrono::steady_clock;
    Clock::time_point deadline{};
    const auto left = [&]() noexcept EVENFLOW_REALTIME {
        return std::max(std::chrono::duration_cast<std::chrono::nanoseconds>(deadline
                                                                             - Clock::now()),
                        std::chrono::nanoseconds::zero());
    };
    for (std::uint32_t round = 0;; ++round) {
        sandboxes.begin_round();
        const bool more = send(round);
        for (BlockSandboxes::Turn& turn : sandboxes.turns()) {
            if (turn.open) {
                turn.sandbox->submit();
            }
        }
        if (round == 0) {
            deadline = Clock::now() + wait.left;
        }
        bool any_late = false;
        for (BlockSandboxes::Turn& turn : sandboxes.turns()) {
            if (turn.open && !turn.sandbox->wait(left())) {
                // Silence from the chains that ran in it, not a stalled block (PLG-12).
                turn.late = true;
                any_late = true;
                late(round, *turn.sandbox);
            }
        }
        if (any_late) {
            deadline = std::max(deadline, Clock::now() + wait.after_late);
            wait.after_late = std::chrono::nanoseconds::zero();
        }
        if (!more) {
            wait.left = left();
            return;
        }
    }
}

} // namespace

void BlockRenderer::prepare(const Format& format)
{
    if (pool_ != nullptr) {
        pool_->wait_for_left(); // the last device's last block may have left some
    }
    const double rate = format.sample_rate;
    seconds_per_frame_ = 1.0 / rate;
    fade_frames_ = format.fade_frames;
    ramp_frames_ = format.ramp_frames;
    meter_slot_frames_ = LevelMeter::slot_frames_for(rate);
    // The threads start, or more of them, if more are asked for.
    const std::size_t threads = asked_threads_ != 0 ? asked_threads_ : default_render_threads();
    if (pool_ == nullptr || pool_->threads() < threads) {
        pool_.reset();
        pool_ = std::make_unique<WorkerPool>(threads);
    }
    pool_->limit(threads);
    if (format.realtime) {
        pool_->make_realtime(std::chrono::nanoseconds(std::llround(
            1.0e9 * static_cast<double>(std::max(format.block_frames, 1U)) / rate)));
    }
}

void BlockRenderer::set_render_threads(std::size_t threads)
{
    asked_threads_ = std::min(threads, WorkerPool::max_threads);
    if (pool_ != nullptr) {
        pool_->limit(asked_threads_ != 0 ? asked_threads_ : default_render_threads());
    }
}

std::size_t BlockRenderer::render_threads() const noexcept
{
    return pool_ != nullptr ? pool_->active_threads() : 1;
}

void BlockRenderer::set_plugin_wait(std::optional<std::chrono::nanoseconds> wait) noexcept
{
    plugin_wait_.store(wait ? wait->count() : -1, std::memory_order_relaxed);
}

std::size_t BlockRenderer::render(GraphsInPlay<RenderGraph>& graphs,
                                  const TransportBlock& transport, std::size_t first,
                                  std::size_t frames, double* left, double* right) noexcept
    EVENFLOW_REALTIME
{
    performance_.end_phase(BlockPhase::rest);
    if (pool_ != nullptr) {
        pool_->take_back();
    }
    std::fill_n(left, frames, 0.0);
    std::fill_n(right, frames, 0.0);

    const MixBus bus{.left = left,
                     .right = right,
                     .pool = pool_.get(),
                     .performance = performance_,
                     .meter_slot_frames = meter_slot_frames_};
    // How far stretched clips move on in their clips with each frame (AUD-10).
    const double ticks_per_frame = transport.rate().ticks_per_sample();
    // What modulates, and every value it moves, before anything uses one.
    graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        graph.run_modulation(transport, first, frames, seconds_per_frame_, ramp_frames_);
        graph.follow_solo();
    });
    performance_.end_phase(BlockPhase::modulation);
    // Solo is decided by the graph in play; a track that an edit removed fades
    // out in a replaced graph with the mute and solo it had.
    RenderGraph* const current = graphs.playing();
    const bool any_solo = current != nullptr && current->any_solo();

    // The plugins are waited for this long in the block, all together, and half as
    // long again if one of them is late.
    sandboxes_.begin_block(static_cast<std::uint32_t>(frames));
    const std::int64_t limit = plugin_wait_.load(std::memory_order_relaxed);
    const double half_block = 0.5e9 * static_cast<double>(frames) * seconds_per_frame_;
    const std::chrono::nanoseconds usual{limit >= 0 ? limit : std::llround(half_block)};
    PluginWait wait{.left = usual, .after_late = usual / 2};

    route_mix(graphs);
    // A Group needs the sound of what is in it, so the tracks take their turns
    // (GRP-1). A graph being replaced plays on only what is fading out in it.
    for (std::size_t stage = 0; stage < mix_stages_; ++stage) {
        // The tracks' clips render, and each chain is told whether it can play.
        bool any = false;
        graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
            any = graph.prepare_plugins(stage, bus, frames, fade_frames_, ticks_per_frame) || any;
        });
        if (any) {
            run_rounds(
                sandboxes_, wait,
                [&](std::uint32_t round) noexcept EVENFLOW_REALTIME {
                    bool more = false;
                    graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
                        more = graph.send_plugins(stage, round, sandboxes_, first, frames,
                                                  fade_frames_)
                               || more;
                    });
                    return more;
                },
                [&](std::uint32_t round, const Sandbox& late) noexcept EVENFLOW_REALTIME {
                    graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
                        graph.plugins_late(stage, round, late);
                    });
                });
            performance_.end_phase(BlockPhase::plugins);
        }
        graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
            graph.mix_tracks(stage, bus, frames, any_solo, fade_frames_, ramp_frames_,
                             ticks_per_frame);
        });
    }
    // Main's effects need the whole sum, so they come after it (MIX-7).
    if (current != nullptr) {
        add_inputs(current->main_node(), bus.left, bus.right, frames);
        if (current->prepare_main(bus, frames, fade_frames_)) {
            performance_.end_phase(BlockPhase::main);
            run_rounds(
                sandboxes_, wait,
                [&](std::uint32_t round) noexcept EVENFLOW_REALTIME {
                    return current->send_main(round, sandboxes_, first, frames, fade_frames_);
                },
                [&](std::uint32_t round, const Sandbox& late) noexcept EVENFLOW_REALTIME {
                    current->main_late(round, late);
                });
            performance_.end_phase(BlockPhase::plugins);
        }
        current->finish_main(bus, frames, fade_frames_);
        performance_.end_phase(BlockPhase::main);
    }
    if (pool_ != nullptr) {
        // The tracks have waited for theirs. This is for what a clip that has yet
        // to start left: its graph may go once this block is over.
        pool_->wait_for_left();
    }
    return count_late(frames);
}

void BlockRenderer::work_ahead(GraphsInPlay<RenderGraph>& graphs) noexcept EVENFLOW_REALTIME
{
    performance_.begin_ahead();
    if (pool_ == nullptr || pool_->active_threads() == 1) {
        return;
    }
    std::size_t count = 0;
    graphs.for_each([&](const RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        count += graph.steps_left(std::span(ahead_.steps).subspan(count));
    });
    if (count != 0) {
        pool_->leave(count, ahead_);
    }
}

void BlockRenderer::StepAhead::operator()(std::size_t index) const noexcept EVENFLOW_REALTIME
{
    steps[index]->do_step();
    performance.ended_ahead();
}

void BlockRenderer::route_mix(GraphsInPlay<RenderGraph>& graphs) noexcept EVENFLOW_REALTIME
{
    std::array<RenderGraph*, GraphsInPlay<RenderGraph>::replaced_capacity + 1> sounding{};
    std::size_t count = 0;
    graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        sounding[count++] = &graph;
    });
    if (count == 0 || (count == 1 && sounding[0]->routed_alone)) {
        return; // the routes within one graph never change
    }
    mix_stages_ = connect_mix({sounding.data(), count});
    sounding[0]->routed_alone = count == 1;
}

std::size_t BlockRenderer::count_late(std::size_t frames) noexcept EVENFLOW_REALTIME
{
    // Each Sandbox counts once as newly late, until it has caught up.
    std::size_t newly_late = 0;
    const double seconds = static_cast<double>(frames) * seconds_per_frame_;
    for (const BlockSandboxes::Turn& turn : sandboxes_.turns()) {
        turn.sandbox->count_block(turn.late, seconds);
        if (!turn.late) {
            turn.sandbox->set_late_reported(false);
        } else if (!turn.sandbox->late_reported()) {
            turn.sandbox->set_late_reported(true);
            ++newly_late;
        }
    }
    return newly_late;
}

} // namespace evenflow::engine
