// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the tuner plays an oscillator with and hears it by (TUN-3, TUN-13): it holds CV
// outputs at voltages of its own, whatever the graph puts there, and keeps what comes in on
// one input channel.

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/spsc_queue.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace evenflow::engine {

class OscillatorLink {
public:
    // The outputs of all the voices of a pitch and gate device: pitch, gate and velocity.
    static constexpr std::size_t max_outputs = 48;

    // ---- UI thread --------------------------------------------------------------
    // Holds `outputs` at 0 V from the next block on, and hears `input`. False, doing
    // nothing, while it is running, or with too many outputs.
    bool begin(std::vector<CvOutput> outputs, std::uint32_t input);
    // The voltage of an output, by its place in begin()'s, through its calibration (CV-35).
    // False, leaving it as it was, if that is beyond its span (CV-4).
    bool set(std::size_t output, double volts) noexcept;
    // Leaves the outputs to the graph again, with the next block.
    void end() noexcept;
    // False once ended: by end(), by *Stop all sound*, or as the device stopped or its
    // outputs changed.
    [[nodiscard]] bool running() const noexcept
    {
        return state_.load(std::memory_order_acquire) == State::running;
    }
    // Adds what came in since the last call to `heard`. False if some of it was lost, as it
    // was not called for too long.
    bool take(std::vector<float>& heard);

    // While no block runs.
    void reset() noexcept;

    // ---- Audio thread -----------------------------------------------------------
    // Last in each block of the device. `stops` ends it.
    void process(const AudioBlock& block, bool stops) noexcept EVENFLOW_REALTIME;

private:
    enum class State : std::uint8_t { idle, running, ending };
    struct Held {
        std::uint32_t channel = 0;
        std::atomic<float> sample{0.0f};
    };
    // Over a second at the highest sample rate.
    using Heard = SpscQueue<float, std::size_t{1} << 18>;

    std::atomic<State> state_{State::idle};
    std::vector<CvOutput> outputs_; // the UI thread's alone
    // The audio thread's while it is running, and the UI thread's otherwise.
    std::array<Held, max_outputs> held_;
    std::size_t count_ = 0;
    std::uint32_t input_ = 0;
    std::unique_ptr<Heard> heard_; // from the first begin() on
    std::atomic<bool> lost_{false};
};

} // namespace evenflow::engine
