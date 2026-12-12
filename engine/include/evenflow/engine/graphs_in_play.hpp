// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The render graphs that make sound, and how an edit's graph gets to the audio
// thread and back (ADR 0007, RT-2).
//
// The UI thread offers a graph. The audio thread takes it at the start of a
// block, and the new graph goes on from where the old one is. The old one sounds
// on while what the edit removed fades out, and then goes back to the UI thread,
// which frees it: the audio thread neither allocates nor frees (RT-1).
//
// So several graphs can sound in one block: the one in play, and those being
// replaced. for_each() visits them all, so that no caller forgets the second
// kind.
//
// `Graph` is RenderGraph. It needs only take_over_from(Graph& previous,
// std::size_t fade_frames), noexcept and safe on the audio thread.

#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <memory>

namespace evenflow::engine {

template <class Graph>
class GraphsInPlay {
public:
    // How many replaced graphs can fade out at once. An edit made while that many
    // do waits for the first of them to finish, a few milliseconds at most.
    static constexpr std::size_t replaced_capacity = 8;

    GraphsInPlay() = default;
    GraphsInPlay(const GraphsInPlay&) = delete;
    GraphsInPlay& operator=(const GraphsInPlay&) = delete;
    // Frees every graph. No block runs any more.
    ~GraphsInPlay()
    {
        for_each_held([](Graph& graph) { delete &graph; });
        reclaim();
    }

    // UI thread.

    // Hands `graph` over, to be taken at the next block. One offered before and
    // not taken yet was never seen by the audio thread, and is freed here.
    void offer(std::unique_ptr<Graph> graph)
    {
        delete offered_.exchange(graph.release(), std::memory_order_acq_rel);
    }
    // Frees the graphs that the audio thread is done with.
    void reclaim() noexcept
    {
        while (const auto graph = done_.try_pop()) {
            delete *graph;
        }
    }
    // The graph the audio thread plays, or null. Only reclaim() frees graphs, so
    // it stays valid until this thread calls that, even if it is replaced.
    [[nodiscard]] Graph* seen_playing() const noexcept
    {
        return seen_playing_.load(std::memory_order_acquire);
    }
    // Visits the graph offered and the one that plays, for a change that needs no
    // new graph and only stores to atomics. The offered one comes first: if it is
    // taken in between it is found again as the one playing, so the graph that
    // plays from here on never misses the change.
    template <class Visit>
    void for_each_latest(Visit visit) const
    {
        if (Graph* offered = offered_.load(std::memory_order_acquire)) {
            visit(*offered);
        }
        if (Graph* playing = seen_playing()) {
            visit(*playing);
        }
    }
    // Visits every graph there is, while no block runs.
    template <class Visit>
    void for_each_held(Visit visit)
    {
        if (Graph* offered = offered_.load(std::memory_order_acquire)) {
            visit(*offered);
        }
        visit_sounding(visit);
    }

    // Audio thread.

    // At the start of a block: plays the graph offered, if any, from where the
    // one in play is. What the edit removed has `fade_frames` frames to fade out.
    void take_offered(std::size_t fade_frames) noexcept EVENFLOW_REALTIME
    {
        if (offered_.load(std::memory_order_relaxed) == nullptr) {
            return;
        }
        Replaced* const place =
            std::find_if(replaced_.begin(), replaced_.end(),
                         [](const Replaced& replaced) { return replaced.graph == nullptr; });
        if (playing_ != nullptr && place == replaced_.end()) {
            return; // at a later block
        }
        Graph* const next = offered_.exchange(nullptr, std::memory_order_acq_rel);
        if (next == nullptr) {
            return;
        }
        if (playing_ != nullptr) {
            next->take_over_from(*playing_, fade_frames);
            *place = Replaced{.graph = playing_, .frames_left = fade_frames};
        }
        playing_ = next;
        seen_playing_.store(next, std::memory_order_release);
    }
    // The graph in play, or null before the first.
    [[nodiscard]] Graph* playing() const noexcept EVENFLOW_REALTIME { return playing_; }
    // Visits every graph that sounds: the one in play, then those being replaced.
    template <class Visit>
    void for_each(Visit visit) noexcept EVENFLOW_REALTIME
    {
        visit_sounding(visit);
    }
    // After `frames` frames of every graph are rendered: hands those whose fades
    // are over back to the UI thread.
    void rendered(std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        for (Replaced& replaced : replaced_) {
            if (replaced.graph == nullptr) {
                continue;
            }
            replaced.frames_left -= std::min(replaced.frames_left, frames);
            // Kept for another block if there is no room to hand it back.
            if (replaced.frames_left == 0 && done_.try_push(replaced.graph)) {
                replaced.graph = nullptr;
            }
        }
    }

private:
    struct Replaced {
        Graph* graph = nullptr;
        std::size_t frames_left = 0;
    };

    // Not marked EVENFLOW_REALTIME, as the UI thread's visits may allocate.
    template <class Visit>
    void visit_sounding(Visit& visit) const
    {
        if (playing_ != nullptr) {
            visit(*playing_);
        }
        for (const Replaced& replaced : replaced_) {
            if (replaced.graph != nullptr) {
                visit(*replaced.graph);
            }
        }
    }

    std::atomic<Graph*> offered_{nullptr};      // UI thread to audio thread
    std::atomic<Graph*> seen_playing_{nullptr}; // `playing_`, for the UI thread
    SpscQueue<Graph*, 32> done_;                // audio thread to UI thread
    // Audio thread, and the UI thread while no block runs.
    Graph* playing_ = nullptr;
    std::array<Replaced, replaced_capacity> replaced_{};
};

} // namespace evenflow::engine
