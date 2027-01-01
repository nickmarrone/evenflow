// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The compressor (CMP-1..5, CMP-7, FX-3, FX-4, FX-7). A feed-forward
// compressor with its gain computer in decibels (Giannoulis, Massberg and
// Reiss, JAES 60(6), 2012), peak or RMS detection, decoupled attack and release
// in decibels, auto release, manual or auto make-up, look-ahead with a running
// maximum, exact neutral and Mix. It listens to its own input, or to its sidechain
// (CMP-6) through a low and a high cut (sidechain_key.hpp).

#include <evenflow/engine/built_in_effect.hpp>

#include "look_ahead_delay.hpp"
#include "remembered.hpp"
#include "sidechain_key.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

class CompressorEffect final : public BuiltInEffect {
public:
    CompressorEffect(double sample_rate, std::span<const double> settings);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override;
    void reset() noexcept EVENFLOW_REALTIME override;
    void hear_sidechain(double* left, double* right,
                        bool from_source) noexcept EVENFLOW_REALTIME override
    {
        key_.listen_to(left, right, from_source);
    }
    [[nodiscard]] std::size_t latency() const noexcept override { return delay_.latency(); }
    [[nodiscard]] std::size_t fills_in() const noexcept override
    {
        return 2 * latency();
    }
    [[nodiscard]] std::optional<EffectReading> reading() const noexcept EVENFLOW_REALTIME override
    {
        return reading_;
    }

private:
    void forget_dynamics() noexcept EVENFLOW_REALTIME;
    void forget_sound() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double window_max(double value) noexcept EVENFLOW_REALTIME;
    void aim_switches(Settings settings, std::size_t frame) noexcept EVENFLOW_REALTIME;

    double sample_rate_ = 48000.0;
    std::size_t fade_frames_ = 1;

    LookAheadDelay delay_;

    // The running maximum of the reduction over the look-ahead window, as a
    // monotonic deque in fixed rings.
    std::vector<double> window_values_{};
    std::vector<std::uint64_t> window_indices_{};
    std::size_t window_head_ = 0;
    std::size_t window_count_ = 0;
    std::uint64_t sample_index_ = 0;

    // Detector and smoother state, in dB of reduction (positive). The release comes
    // first and holds the peaks of the sound; the attack follows it. One of the two at
    // a time would settle below the curve on anything but a steady level.
    double rms_left_ = 0.0;
    double rms_right_ = 0.0;
    double released_ = 0.0;
    double reduction_ = 0.0;
    double auto_work_ = 0.0;
    double rms_alpha_ = 0.0;
    double auto_release_alpha_ = 0.0;

    Remembered attack_alpha_{};
    Remembered release_alpha_{};
    Remembered manual_makeup_{};
    Remembered auto_makeup_{};
    Remembered reduction_gain_{};

    // Switches and lists fade over about 10 ms (FX-2).
    GainRamp limit_mix_{};
    GainRamp detect_mix_{};
    GainRamp auto_release_mix_{};
    GainRamp makeup_auto_mix_{};
    GainRamp neutral_mix_{};

    EffectReading reading_{}; // of the last block
    // What the detector listens to (CMP-6).
    SidechainKey key_;
};

} // namespace evenflow::engine
