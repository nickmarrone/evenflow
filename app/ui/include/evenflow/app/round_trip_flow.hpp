// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/round_trip.hpp>

#include <evenflow/engine/engine.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// *Measure round trip* (LAT-7) as the user steps through it: they join an output to an
// input with a cable, the test sound goes out three times, and if all three come back
// alike the difference from what the device tells can be made the correction. UI thread.
class RoundTripFlow {
public:
    static constexpr int times = 3;

    enum class Step {
        before,    // the user chooses, and joins the two
        listening, // the sound is on its way
        found,     // correction_ms() has what came of it
        nothing,   // the sound did not come back
        differs,   // it came back later once than another time
        stopped,   // the transport was started, or the audio changed
        refused,   // it could not begin: the transport plays, or a channel cannot be used
    };
    // What the device tells of the way into an input channel (AudioSession::round_trip()).
    using Told = std::function<std::optional<RoundTrip>(std::uint32_t input)>;

    RoundTripFlow(engine::Engine& engine, Told told);
    ~RoundTripFlow();
    RoundTripFlow(const RoundTripFlow&) = delete;
    RoundTripFlow& operator=(const RoundTripFlow&) = delete;
    RoundTripFlow(RoundTripFlow&&) = delete;
    RoundTripFlow& operator=(RoundTripFlow&&) = delete;

    // Sends the first sound, from output channel to input channel.
    void begin(std::uint32_t output, std::uint32_t input);
    // Back to before(), and ends the sound that is on its way.
    void cancel();
    // Goes on once a sound has been listened for: call it regularly. True if the step or the
    // number of sounds changed.
    bool poll();

    [[nodiscard]] Step step() const noexcept { return step_; }
    // Which of the sounds is on its way, from 1.
    [[nodiscard]] int number() const noexcept { return static_cast<int>(measured_.size()) + 1; }
    // Once found: what the device tells, without a correction, and what was measured.
    [[nodiscard]] const RoundTrip& told() const noexcept { return trip_; }
    [[nodiscard]] std::int64_t measured_frames() const noexcept;
    // How much later it came back than told.
    [[nodiscard]] std::int64_t difference_frames() const noexcept;
    [[nodiscard]] double correction_ms() const noexcept;

private:
    void send();

    engine::Engine& engine_;
    Told told_;
    Step step_ = Step::before;
    std::uint32_t output_ = 0;
    std::uint32_t input_ = 0;
    RoundTrip trip_;
    std::vector<std::uint32_t> measured_;
};

} // namespace evenflow::app
