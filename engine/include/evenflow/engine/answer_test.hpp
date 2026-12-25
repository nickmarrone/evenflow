// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Measures how long gear takes to answer (HWD-8): something is sent to it, and what comes in
// on its inputs is listened to until it stands out from the noise that was there before.

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/realtime.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

// Where in `heard` an answer begins, of which the first `before` frames are from before
// anything was sent; or nothing if there is none, or none that can be told from the noise.
[[nodiscard]] std::optional<std::uint32_t> find_answer(std::span<const float> heard,
                                                       std::size_t before);

class AnswerTest {
public:
    static constexpr double quiet_seconds = 0.25; // listened to before
    static constexpr double wait_seconds = 1.0;

    enum class State : std::uint8_t {
        idle,
        running,
        done,    // frames() has what came of it
        stopped, // cancelled, or the transport started
    };

    // ---- UI thread --------------------------------------------------------------
    // Listens to a channel of the device, or to a pair, from the next block on. False, doing
    // nothing, while it is running.
    bool begin(std::uint32_t left, std::optional<std::uint32_t> right, double sample_rate);
    // Ends it with the next block.
    void cancel() noexcept { cancelled_.store(true, std::memory_order_relaxed); }
    [[nodiscard]] State state() const noexcept { return state_.load(std::memory_order_acquire); }
    // Once done: after how many frames the answer came, or nothing if it did not.
    [[nodiscard]] std::optional<std::uint32_t> frames() const;
    // While no block runs.
    void reset() noexcept { state_.store(State::idle, std::memory_order_release); }

    // ---- Audio thread -----------------------------------------------------------
    // First in each block of the device: listens to it, and says whether what is asked is to
    // be sent at the block's start. `stops` ends it.
    [[nodiscard]] bool hear(const AudioBlock& block, bool stops) noexcept EVENFLOW_REALTIME;

private:
    std::atomic<State> state_{State::idle};
    std::atomic<bool> cancelled_{false};
    // The audio thread's while it is running, and the UI thread's otherwise.
    std::uint32_t left_ = 0;
    std::optional<std::uint32_t> right_;
    std::vector<float> heard_; // the louder side of each frame
    std::size_t quiet_ = 0;    // for how many frames nothing is sent
    std::size_t at_ = 0;       // frames since it began
    std::size_t sent_ = 0;     // at which of them it was sent, once it was
};

} // namespace evenflow::engine
