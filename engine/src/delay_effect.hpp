// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The delay (DLY-1..6): two delay lines with fractional Hermite reads, Glide
// or Fade time changes, optional ping-pong crossing, feedback with low and high
// cuts and a soft limit, Freeze, and Mix (FX-4). It rings out when switched off
// (FX-6) and stops costing CPU once its tail is under -120 dBFS (FX-5).

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/mixer.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

class DelayEffect final : public BuiltInEffect {
public:
    explicit DelayEffect(double sample_rate);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override;
    void switched(bool on) noexcept EVENFLOW_REALTIME override { switched_on_ = on; }
    void reset() noexcept EVENFLOW_REALTIME override;

private:
    // A second-order state-variable filter in TPT form (Zavalishin, The Art of
    // VA Filter Design), stable while its cutoff moves.
    struct Filter {
        double ic1 = 0.0;
        double ic2 = 0.0;
    };

    // How the delay time moves to a new value (DLY-2), per side.
    struct TimeState {
        double glide = 0.0;  // current time in samples, Glide
        double active = 0.0; // old head, Fade, or settled time
        double next = 0.0;   // new head while Fade crosses
        std::size_t fade_pos = 0;
        bool fading = false;
    };

    struct Values {
        double synced = 1.0;
        double linked = 1.0;
        double left_note = 6.0;
        double right_note = 6.0;
        double left_time = 250.0;
        double right_time = 250.0;
        double offset = 0.0;
        double change = 0.0;
        double ping_pong = 0.0;
        double feedback = 40.0;
        double low_cut = 0.0;
        double low_cut_frequency = 100.0;
        double high_cut = 0.0;
        double high_cut_frequency = 8000.0;
        double freeze = 0.0;
        double mix = 100.0;
    };

    void load(Values& values, Settings settings, std::size_t frame) const noexcept
        EVENFLOW_REALTIME;
    void load_steady(Values& values, Settings settings) const noexcept EVENFLOW_REALTIME;
    void targets(const Values& values, double ticks_per_frame,
                 std::array<double, 2>& out) const noexcept
        EVENFLOW_REALTIME;
    void initialize(const Values& values, double ticks_per_frame) noexcept EVENFLOW_REALTIME;
    // The time a side has, or is fading to.
    [[nodiscard]] double settling_time(std::size_t side) const noexcept EVENFLOW_REALTIME;
    void set_fade_mode(bool fade) noexcept EVENFLOW_REALTIME;
    void set_freeze(bool freeze) noexcept EVENFLOW_REALTIME;
    // Sets out for what the switches and the times say.
    void go_by(const Values& values, double ticks_per_frame) noexcept EVENFLOW_REALTIME;
    // The sides as much changed over as Ping Pong is on.
    [[nodiscard]] std::array<double, 2> crossed(const std::array<double, 2>& sound,
                                                double ping_pong) const noexcept
        EVENFLOW_REALTIME;
    // Puts a frame into the lines, and goes on to the next.
    void write(const std::array<double, 2>& sound) noexcept EVENFLOW_REALTIME;
    // What a side wrote so many frames ago.
    [[nodiscard]] double sample_back(std::size_t side, std::size_t frames) const noexcept
        EVENFLOW_REALTIME;
    void forget_sound() noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double read_delay(std::size_t side, double delay) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] double read_integer(std::size_t side, double delay) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] double shape_filters(std::size_t side, double input, double low_mix,
                                       double high_mix, bool low_active, bool high_active,
                                       double low_g, double high_g) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double soft_limit(double input) const noexcept EVENFLOW_REALTIME;
    void advance_time(std::size_t side, double target, std::size_t frames) noexcept
        EVENFLOW_REALTIME;

    // The most feedback it may have while it is switched off (FX-6).
    [[nodiscard]] double dying_feedback() const noexcept EVENFLOW_REALTIME;

    double sample_rate_ = 48000.0;
    double max_delay_samples_ = 0.0;
    double min_delay_samples_ = 1.0;
    std::size_t ring_size_ = 1;
    std::size_t mask_ = 0;
    std::size_t fade_frames_ = 1;
    std::size_t control_fade_frames_ = 1;
    std::size_t settle_frames_ = 1;
    double glide_alpha_ = 0.0;
    double limiter_knee_ = 0.5;

    std::array<std::vector<double>, 2> line_;
    std::size_t position_ = 0;
    // How many of the frames before `position_` were written since the lines were
    // last forgotten. Those before them count as silence: clearing seven seconds
    // would take too long for one block.
    std::size_t known_ = 0;
    std::uint64_t now_ = 0;
    bool initialized_ = false;
    bool fade_mode_ = false;
    bool freeze_on_ = false;
    bool switched_on_ = true;
    std::array<TimeState, 2> times_{};
    std::array<double, 2> frozen_time_{};
    std::array<double, 2> targets_{};

    GainRamp ping_pong_share_{};
    GainRamp low_cut_mix_{};
    GainRamp high_cut_mix_{};
    GainRamp freeze_share_{};
    GainRamp input_open_{};
    GainRamp dying_share_{}; // 1 while it is switched off
    std::array<Filter, 2> low_{};
    std::array<Filter, 2> high_{};
    std::array<bool, 2> low_running_{};
    std::array<bool, 2> high_running_{};
    std::array<bool, 2> has_loud_{};
    std::array<std::uint64_t, 2> last_loud_{};
};

} // namespace evenflow::engine
