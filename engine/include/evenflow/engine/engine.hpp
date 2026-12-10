// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/spsc_queue.hpp>
#include <evenflow/engine/transport.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace evenflow::engine {

// The engine: everything that makes sound, driven block by block by an audio
// device (or the offline renderer) through the AudioCallback interface.
//
// It owns the Project's transport (TR-1), which advances with every block.
// So far nothing else plays, so every block is exact digital silence (SIG-3).
class Engine final : public AudioCallback {
public:
    // Throws std::invalid_argument unless format.sample_rate rounds to a whole
    // number of samples a second that fits in 32 bits: the transport's exact
    // time keeping needs one, and every supported rate is (IO-3).
    void prepare(const AudioFormat& format) override;
    // TODO(#88): mark with EVENFLOW_REALTIME.
    void process(const AudioBlock& block) noexcept override;
    void release() noexcept override;

    // The transport, for the UI to send commands to and read the state of.
    [[nodiscard]] Transport& transport() noexcept { return transport_; }

    // Problems that need the user (UI-22), oldest first. Only the audio thread
    // posts them; call this from one consumer thread only, normally the UI.
    [[nodiscard]] std::optional<Problem> pop_problem() noexcept { return problems_.try_pop(); }

    // How many problems were lost because the UI had not drained the queue.
    [[nodiscard]] std::uint64_t dropped_problems() const noexcept
    {
        return dropped_problems_.load(std::memory_order_relaxed);
    }

    // Asks the audio thread to post one ProblemKind::test problem, to check the
    // path from the engine to the status area. Any thread, real-time safe.
    void request_test_problem() noexcept
    {
        test_problem_requested_.store(true, std::memory_order_release);
    }

private:
    // Audio thread only. When the queue is full the problem is dropped and
    // counted, never waited for (RT-1).
    void post_problem(const Problem& problem) noexcept;

    static constexpr std::size_t problem_capacity = 256;

    Transport transport_;
    SpscQueue<Problem, problem_capacity> problems_;
    std::atomic<std::uint64_t> dropped_problems_{0};
    std::atomic<bool> test_problem_requested_{false};
};

} // namespace evenflow::engine
