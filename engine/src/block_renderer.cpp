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

// Takes chains from Chain::begin() to where they can finish(), in rounds:
// `for_each(body)` calls `body` with each of them. In a round every chain hands its
// next run of plugins to their Sandbox, and every Sandbox with work in it is begun and
// handed its blocks before any is waited for, so they run at once. Then each is waited
// for against one deadline for all the rounds, `wait.left` from the first submit; the
// chains are told of one that misses it. `wait` is then what is left for further
// chains in the block.
//
// So a block costs the rounds of the longest chain, one for each run, never a block of
// latency. The set of Sandboxes is gathered in a fixed array as the chains ask for
// them: nothing here allocates (RT-1).
template <class ForEach>
void run_rounds(BlockSandboxes& sandboxes, PluginWait& wait, ForEach&& for_each) noexcept
    EVENFLOW_REALTIME
{
    using Clock = std::chrono::steady_clock;
    Clock::time_point deadline{};
    const auto left = [&]() noexcept EVENFLOW_REALTIME {
        return std::max(std::chrono::duration_cast<std::chrono::nanoseconds>(deadline
                                                                             - Clock::now()),
                        std::chrono::nanoseconds::zero());
    };
    for (bool more = true, first = true; more; first = false) {
        sandboxes.begin_round();
        more = false;
        for_each([&](Chain& chain) noexcept EVENFLOW_REALTIME {
            more = chain.send_next(sandboxes) || more;
        });
        for (BlockSandboxes::Turn& turn : sandboxes.turns()) {
            if (turn.open) {
                turn.sandbox->submit();
            }
        }
        if (first) {
            deadline = Clock::now() + wait.left;
        }
        bool any_late = false;
        for (BlockSandboxes::Turn& turn : sandboxes.turns()) {
            if (turn.open && !turn.sandbox->wait(left())) {
                // Silence from the chains that ran in it, not a stalled block (PLG-12).
                turn.late = true;
                any_late = true;
                for_each([&](Chain& chain) noexcept EVENFLOW_REALTIME {
                    chain.late(*turn.sandbox);
                });
            }
        }
        if (any_late) {
            deadline = std::max(deadline, Clock::now() + wait.after_late);
            wait.after_late = std::chrono::nanoseconds::zero();
        }
    }
    wait.left = left();
}

} // namespace

void BlockRenderer::prepare(const Format& format)
{
    if (pool_ != nullptr) {
        pool_->wait_for_left(); // the last device's last block may have left some
    }
    const double rate = format.sample_rate;
    recent_transport_.clear();
    seconds_per_frame_ = 1.0 / rate;
    whole_frames_ = std::min<std::size_t>(format.block_frames, Sandbox::max_block_frames);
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
                                  const TransportBlock& transport,
                                  std::span<const float* const> inputs, std::size_t first,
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
                     .meter_slot_frames = meter_slot_frames_,
                     .inputs = {.channels = inputs, .first = first},
                     .whole_frames = whole_frames_};
    // How far stretched clips move on in their clips with each frame (AUD-10).
    Pace pace = Pace(transport.rate(), transport.song(), transport.start(),
                           transport.loop())
                          .further(first);
    // What modulates, and every value it moves, before anything uses one.
    // Solo is decided by the graph in play; a track that an edit removed fades
    // out in a replaced graph with the mute and solo it had.
    RenderGraph* const current = graphs.playing();
    if (current != nullptr) {
        pace.set_groove(current->groove_amount());
    }
    if (first == 0) {
        recent_transport_.add(transport);
    }
    const auto ago = static_cast<std::int64_t>(transport.frames()) - static_cast<std::int64_t>(first);
    bool any_solo = false;
    // The routes first: where the tracks render decides when modulation made from
    // their sound is there (RenderGraph::check_stages()).
    route_mix(graphs);
    const DeviceId listened{listening_rests_ ? 0 : listened_.load(std::memory_order_relaxed)};
    const DeviceId band_device{listening_rests_ ? 0
                                                : band_device_.load(std::memory_order_relaxed)};
    const std::optional<std::size_t> band_listened =
        band_device != DeviceId{}
            ? std::optional(band_listened_.load(std::memory_order_relaxed))
            : std::nullopt;
    graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        graph.listen_to(listened);
        graph.listen_to_band(band_device, band_listened);
        graph.run_modulation(transport, first, frames, seconds_per_frame_, ramp_frames_,
                             bus.inputs);
        graph.tell_transport(recent_transport_, ago, bus.inputs);
        graph.follow_monitors();
        const bool soloed = graph.read_solo();
        any_solo = any_solo || (soloed && &graph == current);
    });
    graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        graph.follow_solo(any_solo, fade_frames_, ramp_frames_);
    });
    performance_.end_phase(BlockPhase::modulation);

    // The plugins are waited for this long in the block, all together, and half as
    // long again if one of them is late.
    sandboxes_.begin_block(static_cast<std::uint32_t>(frames));
    const std::int64_t limit = plugin_wait_.load(std::memory_order_relaxed);
    const double half_block = 0.5e9 * static_cast<double>(frames) * seconds_per_frame_;
    const std::chrono::nanoseconds usual{limit >= 0 ? limit : std::llround(half_block)};
    PluginWait wait{.left = usual, .after_late = usual / 2};

    // A Group needs the sound of what is in it, so the tracks take their turns
    // (GRP-1). A graph being replaced plays on only what is fading out in it.
    using MixPass = RenderGraph::MixPass;
    for (std::size_t stage = 0; stage < mix_stages_; ++stage) {
        // Where a follower listens to a track before its strip, the tracks render one
        // pass at a time, and what waits for that is worked out in between (FOL-7).
        bool split = false;
        graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
            split = split || graph.splits(stage);
        });
        const auto pass = [&](MixPass from, MixPass to) noexcept EVENFLOW_REALTIME {
            graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
                graph.mix_tracks(stage, bus, first, frames, fade_frames_, pace, from,
                                 to);
            });
            graphs.for_each(
                [&](RenderGraph& graph) noexcept EVENFLOW_REALTIME { graph.reach(stage, to); });
        };
        if (split) {
            pass(MixPass::sound, MixPass::sound);
        }
        // The tracks with a chain that needs rounds go through those first.
        bool any = false;
        graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
            any = graph.begin_chains(stage, bus, first, frames, fade_frames_, pace)
                  || any;
        });
        if (any) {
            run_rounds(sandboxes_, wait, [&](auto body) noexcept EVENFLOW_REALTIME {
                graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
                    graph.for_each_chain(stage, body);
                });
            });
            performance_.end_phase(BlockPhase::plugins);
        }
        if (split) {
            pass(MixPass::chain, MixPass::chain);
            pass(MixPass::out, MixPass::out);
        } else {
            pass(MixPass::sound, MixPass::out);
        }
    }
    // What goes round a loop of Sends is heard in a block to come (SEND-6).
    bool loop_broke = false;
    graphs.for_each([&](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
        loop_broke = graph.close_loops(frames, fade_frames_) || loop_broke;
    });
    if (loop_broke) {
        graphs.for_each([](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
            graph.follow_broken_loops();
        });
        graphs.for_each([](RenderGraph& graph) noexcept EVENFLOW_REALTIME {
            graph.forget_broken_loops();
        });
    }
    // Main's effects need the whole sum, so they come after it (MIX-7).
    if (current != nullptr) {
        MainNode& main = current->main();
        add_inputs(main.place, left, right, frames);
        fill_sides(main.place, main.chain, frames, fade_frames_);
        current->reach_main(RenderGraph::MixPass::sound, left, right);
        current->let_main_rest(first, frames);
        main.chain.begin(current->chain_block(left, right, first, frames, fade_frames_));
        if (main.chain.needs_rounds()) {
            performance_.end_phase(BlockPhase::main);
            run_rounds(sandboxes_, wait, [&](auto body) noexcept EVENFLOW_REALTIME {
                body(main.chain);
            });
            performance_.end_phase(BlockPhase::plugins);
        }
        main.chain.finish();
        main.clearing.apply(left, right, frames);
        current->reach_main(RenderGraph::MixPass::chain, left, right);
        main.delay.process({left, right}, frames, fade_frames_);
        if (loop_broke) {
            // It was heard here as well (SIG-5).
            main.chain.reset();
            main.delay.clear();
        }
        // The tracks' own hardware outputs leave with Main, past its chain (TRK-20).
        current->sum_hardware(frames);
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
    mix_stages_ = connect_mix({sounding.data(), count}, fade_frames_);
    sounding[0]->routed_alone = count == 1;
    for (std::size_t n = 0; n < count; ++n) {
        sounding[n]->check_stages();
    }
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
