// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The compressor (CMP-1..5, CMP-7, FX-3, FX-4, FX-7). A feed-forward
// compressor with its gain computer in decibels (Giannoulis, Massberg and
// Reiss, JAES 60(6), 2012), peak or RMS detection, decoupled attack and release
// in decibels, auto release, manual or auto make-up, look-ahead with a running
// maximum, exact neutral and Mix. It listens to its own input, or to its sidechain
// (CMP-6) through a low and a high cut (sidechain_key.hpp).

#include <evenflow/engine/built_in_effect.hpp>

#include "sidechain_key.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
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
    [[nodiscard]] std::size_t latency() const noexcept override { return latency_frames_; }
    [[nodiscard]] std::optional<EffectReading> reading() const noexcept EVENFLOW_REALTIME override
    {
        return reading_;
    }

private:
    using Frame = std::array<double, 2>;

    // What a costly function gave for what it was last asked. Most settings stay as they
    // are from frame to frame, and so does what follows from them.
    class Remembered {
    public:
        template <typename Function>
        [[nodiscard]] double of(double asked, const Function& function) noexcept
            EVENFLOW_REALTIME
        {
            if (!(asked == asked_)) { // never NaN's
                asked_ = asked;
                given_ = function(asked);
            }
            return given_;
        }

    private:
        double asked_ = std::numeric_limits<double>::quiet_NaN();
        double given_ = 0.0;
    };

    [[nodiscard]] std::size_t latency_for(double place) const noexcept EVENFLOW_REALTIME;
    // Goes over to another look-ahead (FX-7), over a fade once it has started.
    void aim_latency(double place) noexcept EVENFLOW_REALTIME;
    // The longest delay that is heard: either of the two while it goes over.
    [[nodiscard]] std::size_t longest_latency() const noexcept EVENFLOW_REALTIME;
    // Delays one frame of the input by the look-ahead.
    [[nodiscard]] Frame delayed(const Frame& in) noexcept EVENFLOW_REALTIME;
    void forget_dynamics() noexcept EVENFLOW_REALTIME;
    void forget_sound() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double window_max(double value) noexcept EVENFLOW_REALTIME;
    void aim_switches(Settings settings, std::size_t frame) noexcept EVENFLOW_REALTIME;

    double sample_rate_ = 48000.0;
    std::size_t max_latency_ = 0;
    std::size_t latency_frames_ = 0;
    std::size_t fade_frames_ = 1;
    bool started_ = false;

    // The last frames of the input, as many as the longest look-ahead needs, whatever
    // it is set to: another one then has its sound at once.
    std::vector<Frame> delay_{};
    std::size_t write_ = 0;
    std::size_t quiet_run_ = 0; // how many of the last ones are silent, at most all
    // While it goes over to `latency_frames_`: from which, and how much is left.
    std::size_t former_latency_ = 0;
    std::size_t latency_fade_left_ = 0;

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
