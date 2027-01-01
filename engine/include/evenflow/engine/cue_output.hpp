// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <atomic>
#include <cstddef>

namespace evenflow::engine {

// What the headphones hear (CUE-3): between only what is cued and only what Main puts out,
// at a volume of its own. Where that goes is DeviceConnections::cue.
//
// The UI thread changes both through lock-free atomics, as it does the metronome's settings.
class CueOutput {
public:
    CueOutput() = default;
    CueOutput(const CueOutput&) = delete;
    CueOutput& operator=(const CueOutput&) = delete;
    CueOutput(CueOutput&&) = delete;
    CueOutput& operator=(CueOutput&&) = delete;
    ~CueOutput() = default;

    // ---- Any thread -----------------------------------------------------------

    // In dB, within a strip's limits (MixerStrip); clamped. NaN is ignored.
    void set_volume_db(double volume_db) noexcept;
    [[nodiscard]] double volume_db() const noexcept
    {
        return volume_db_.load(std::memory_order_relaxed);
    }

    // From 0, only what is cued, to 1, only Main; clamped. NaN is ignored.
    void set_mix(double mix) noexcept;
    [[nodiscard]] double mix() const noexcept { return mix_.load(std::memory_order_relaxed); }

    // ---- Audio thread --------------------------------------------------------

    // Turns the `frames` frames of what is cued into what the headphones hear, with what Main
    // puts out, and with what goes there beside them, whatever the mix: the metronome's click
    // and the browser's preview (BRW-8). A change of the settings takes `ramp_frames` frames.
    void render(double* left, double* right, const double* main_left, const double* main_right,
                const double* beside_left, const double* beside_right, std::size_t frames,
                std::size_t ramp_frames) noexcept
        EVENFLOW_REALTIME;

private:
    std::atomic<double> volume_db_{0.0};
    std::atomic<double> gain_{1.0}; // the same, linear
    std::atomic<double> mix_{0.0};
    static_assert(std::atomic<double>::is_always_lock_free);

    // Audio thread only.
    GainRamp cued_;
    GainRamp main_;
    GainRamp volume_;
};

} // namespace evenflow::engine
