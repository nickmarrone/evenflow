// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The compressor (CMP-1..5, CMP-7, FX-3, FX-4, FX-7). A feed-forward
// compressor with its gain computer in decibels (Giannoulis, Massberg and
// Reiss, JAES 60(6), 2012), peak or RMS detection, branching attack and
// release in decibels, auto release, manual or auto make-up, look-ahead with a
// running minimum, exact neutral and Mix. It listens to its own input.

#include <evenflow/engine/built_in_effect.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

class CompressorEffect final : public BuiltInEffect {
public:
    CompressorEffect(double sample_rate, std::span<const double> settings);

    void process(Settings settings, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override;
    void reset() noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::size_t latency() const noexcept override { return latency_frames_; }
    [[nodiscard]] std::optional<EffectReading> take_reading() noexcept override
    {
        return readings_.read();
    }

private:
    [[nodiscard]] std::size_t latency_for(double place) const noexcept EVENFLOW_REALTIME;
    void configure_latency(double place) noexcept EVENFLOW_REALTIME;
    void forget_sound() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double window_max(double value) noexcept EVENFLOW_REALTIME;
    void aim_switches(Settings settings, std::size_t frame) noexcept EVENFLOW_REALTIME;

    double sample_rate_ = 48000.0;
    std::size_t max_latency_ = 0;
    std::size_t latency_frames_ = 0;
    std::size_t fade_frames_ = 1;
    bool started_ = false;

    // The delayed input for the look-ahead and the dry side of Mix.
    std::vector<std::array<double, 2>> delay_{};
    std::size_t write_ = 0;
    std::size_t quiet_run_ = 0;

    // The running minimum (largest reduction) over the look-ahead window, as a
    // monotonic deque in fixed rings.
    std::vector<double> minimum_values_{};
    std::vector<std::uint64_t> minimum_indices_{};
    std::size_t minimum_head_ = 0;
    std::size_t minimum_count_ = 0;
    std::uint64_t sample_index_ = 0;

    // Detector and smoother state, in dB of reduction (positive).
    double rms_left_ = 0.0;
    double rms_right_ = 0.0;
    double reduction_ = 0.0;
    double auto_work_ = 0.0;
    double rms_alpha_ = 0.0;
    double auto_release_alpha_ = 0.0;

    // Switches and lists fade over about 10 ms (FX-2).
    GainRamp limit_mix_{};
    GainRamp detect_mix_{};
    GainRamp auto_release_mix_{};
    GainRamp makeup_auto_mix_{};
    GainRamp neutral_mix_{};

    PublishedEffectReading readings_{};
};

} // namespace evenflow::engine
