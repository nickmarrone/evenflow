// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Renders a block of every graph that sounds into Main's sum: from the clips to
// what Main's effects leave of it. What happens to the sum after that (the
// metronome, Main's volume, the outputs) is the Engine's, and so are the graphs.
//
// This is where the steps of a block are put in order, which the graphs alone do
// not say (see render_graph.hpp for each step):
//  1. the modulation, for all that the rest reads;
//  2. the tracks, stage after stage (mix_routes.hpp): their clips, then their
//     Chains (chain.hpp), then their strips;
//  3. Main's Chain, on the whole sum.
// The Chains of a stage with plugins to run go through their steps together, in
// rounds, so that all their Sandboxes work at the same time.
// After a block, its threads use the time until the next to do the heavy steps
// that the stretched clips will need in it (ADR 0016). A step that is not begun by
// then is done in the block, and one that is not finished is waited for by its
// own track only.
// It has the threads that the tracks render on (RT-3), and waits for the
// Sandboxes: once for each round, and for all of them in the block against one
// limit (PLG-12).

#include <evenflow/engine/graphs_in_play.hpp>
#include <evenflow/engine/performance_monitor.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include "render_graph.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace evenflow::engine {

class BlockRenderer {
public:
    // The device it renders for, and how long gains take to change.
    struct Format {
        double sample_rate = 0.0;
        std::uint32_t block_frames = 0; // the device's longest block
        bool realtime = false;          // the threads keep a device's time
        std::size_t fade_frames = 1;
        std::size_t ramp_frames = 1;
    };

    // Tells `performance`, which outlives it, what a block's time goes on.
    explicit BlockRenderer(PerformanceMonitor& performance) : performance_(performance) {}

    // ---- UI thread ------------------------------------------------------------

    // Gets ready for a device, and starts the threads. No block is being rendered.
    void prepare(const Format& format);
    // Renders on at most this many threads, the audio thread included; 0 for
    // default_render_threads(). More than have been started start at prepare().
    void set_render_threads(std::size_t threads);
    // How many it uses now: 1 before prepare().
    [[nodiscard]] std::size_t render_threads() const noexcept;
    // Audio thread: for what goes side by side before render(); null before prepare().
    [[nodiscard]] WorkerPool* pool() const noexcept EVENFLOW_REALTIME { return pool_.get(); }
    // How long a block waits for its plugins, all together; nothing for half as long
    // as the block lasts. Once one is late, those after it get half of that again.
    void set_plugin_wait(std::optional<std::chrono::nanoseconds> wait) noexcept;
    // The Device whose sidechain is heard in place of its output (SIDE-4): none for
    // DeviceId{}.
    void listen_to(DeviceId device) noexcept
    {
        listened_.store(static_cast<std::uint64_t>(device), std::memory_order_relaxed);
    }
    // The band of a parametric EQ that is heard by itself (PEQ-8): none for
    // DeviceId{}.
    // Audio thread: nothing is listened to until this says otherwise (TRK-33).
    void rest_listening(bool rests) noexcept EVENFLOW_REALTIME { listening_rests_ = rests; }
    void listen_to_band(DeviceId device, std::size_t band) noexcept
    {
        band_listened_.store(band, std::memory_order_relaxed);
        band_device_.store(static_cast<std::uint64_t>(device), std::memory_order_relaxed);
    }

    // ---- Audio thread ---------------------------------------------------------

    // Renders `frames` frames of every graph of `graphs` into `left` and `right`,
    // Main's, whatever they held, and into the hardware outputs of the graph in play
    // (RenderGraph::sum_hardware()): those from frame `first` on of the device block that
    // `transport` is for, which came with `inputs`. `frames` is at most what the graphs have room for
    // (RenderGraph::reserve_block()). Plugins that are not done in time play
    // silence. Returns how many Sandboxes were late that were not before.
    [[nodiscard]] std::size_t render(GraphsInPlay<RenderGraph>& graphs,
                                     const TransportBlock& transport,
                                     std::span<const float* const> inputs, std::size_t first,
                                     std::size_t frames, double* left, double* right) noexcept
        EVENFLOW_REALTIME;

    // At the end of a block, once all of it is rendered: has the other threads
    // begin on the next, while this one returns to the device.
    void work_ahead(GraphsInPlay<RenderGraph>& graphs) noexcept EVENFLOW_REALTIME;

private:
    // The most steps left to the other threads after a block. Any more are done in
    // the next.
    static constexpr std::size_t most_steps_ahead = 1024;
    // Does one of them, on another thread.
    struct StepAhead {
        PerformanceMonitor& performance;
        std::array<Stretcher*, most_steps_ahead> steps{};
        void operator()(std::size_t index) const noexcept EVENFLOW_REALTIME;
    };

    // Makes the routes between the tracks of all the graphs, unless they are still
    // as they were (mix_routes.hpp).
    void route_mix(GraphsInPlay<RenderGraph>& graphs) noexcept EVENFLOW_REALTIME;
    // Counts the `frames` frames for every Sandbox that had work in them. Returns
    // how many missed them and had not been late before.
    [[nodiscard]] std::size_t count_late(std::size_t frames) noexcept EVENFLOW_REALTIME;

    PerformanceMonitor& performance_;
    StepAhead ahead_{performance_};    // what the pool was left, so it outlives that
    std::unique_ptr<WorkerPool> pool_; // none before prepare()
    std::size_t asked_threads_ = 0;    // 0: the default
    // In nanoseconds; -1 for half the block.
    std::atomic<std::int64_t> plugin_wait_{-1};
    std::atomic<std::uint64_t> listened_{0};
    bool listening_rests_ = false; // audio thread
    std::atomic<std::uint64_t> band_device_{0};
    std::atomic<std::size_t> band_listened_{0};

    double seconds_per_frame_ = 0.0;
    std::size_t whole_frames_ = 0; // of a device's block, as far as it is rendered in one go
    std::size_t fade_frames_ = 1;
    std::size_t ramp_frames_ = 1;
    std::size_t meter_slot_frames_ = 1;

    // Audio thread only.
    std::size_t mix_stages_ = 0; // how many stages the tracks render in
    BlockSandboxes sandboxes_;   // those with work in what is being rendered
    RecentTransport recent_transport_;
};

} // namespace evenflow::engine
