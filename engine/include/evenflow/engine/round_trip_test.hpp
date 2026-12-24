// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Measures how long a sound takes from an output of the audio device, through a cable, to
// one of its inputs (LAT-7): a short burst of noise at -12 dBFS goes out, what comes in is
// kept, and where the burst is found in that says how many frames it took.

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/realtime.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

// How many frames after its start `sound` is found in `heard`, whichever way up it comes
// back, or nothing if it is not there: what is there is too faint, or too unlike it.
// `heard` is longer than `sound`.
[[nodiscard]] std::optional<std::uint32_t> find_sound(std::span<const float> sound,
                                                      std::span<const float> heard);

class RoundTripTest {
public:
    static constexpr double level = 0.251188643150958; // -12 dBFS
    static constexpr double wait_seconds = 2.0;

    enum class State : std::uint8_t {
        idle,
        running,
        done,    // frames() has what came of it
        stopped, // cancelled, or the transport started
    };

    // ---- UI thread --------------------------------------------------------------
    // Sends the sound with the next block. False, doing nothing, while it is running.
    bool begin(std::uint32_t output, std::uint32_t input, double sample_rate);
    // Ends it with the next block.
    void cancel() noexcept;
    [[nodiscard]] State state() const noexcept { return state_.load(std::memory_order_acquire); }
    // Once done: how long the sound took, or nothing if it did not come back in time. Not
    // quick: it searches all that came in.
    [[nodiscard]] std::optional<std::uint32_t> frames() const;
    // While no block runs.
    void reset() noexcept { state_.store(State::idle, std::memory_order_release); }

    // ---- Audio thread -----------------------------------------------------------
    // The input it listens to, while it is running: no track is to hear that.
    [[nodiscard]] std::optional<std::uint32_t> input() const noexcept EVENFLOW_REALTIME;
    // First and last in each block of the device. The sound is added to what is on its
    // output. `stops` ends it.
    void hear(const AudioBlock& block) noexcept EVENFLOW_REALTIME;
    void play(const AudioBlock& block, bool stops) noexcept EVENFLOW_REALTIME;

private:
    std::atomic<State> state_{State::idle};
    std::atomic<bool> cancelled_{false};
    // The audio thread's while it is running, and the UI thread's otherwise.
    std::uint32_t output_ = 0;
    std::uint32_t input_ = 0;
    std::vector<float> sound_;
    std::vector<float> heard_;
    std::size_t at_ = 0; // frames since it began
};

} // namespace evenflow::engine
