// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The limiter (LIM-1 to LIM-3). What each frame has to be turned down is held for as long as it
// looks ahead, released, and then smoothed by two running means whose lengths together are no
// longer than that: so the gain has always come down by the time the frame is due, without a
// corner, and no sample can be above the ceiling. The means add whole numbers, so that nothing
// is left of what they once added.

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/mixer.hpp>

#include "peak_between_samples.hpp"
#include "remembered.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace evenflow::engine {

class LimiterEffect final : public BuiltInEffect {
public:
    LimiterEffect(double sample_rate, std::span<const double> settings);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override;
    void reset() noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] std::size_t latency() const noexcept override { return paths_[now_].latency; }
    [[nodiscard]] std::size_t fills_in() const noexcept override
    {
        return 2 * latency();
    }
    [[nodiscard]] std::optional<EffectReading> reading() const noexcept EVENFLOW_REALTIME override
    {
        return reading_;
    }

private:
    // One frame, louder by Gain, and what its sides have to be turned down, as the natural
    // logarithm of the ratio, which is known PeakBetweenSamples::delay frames later.
    struct Frame {
        std::array<double, 2> sound{};
        double ceiling = 1.0;
        std::array<double, 2> reduction{};
    };
    struct Release {
        double alpha = 0.0;       // of the time that is set
        double automatic = 0.0;   // how far it goes by itself
    };
    // The gain of one side.
    class Side {
    public:
        explicit Side(std::size_t longest);
        // `window`: how many frames may pass until the gain has come down.
        void start(std::size_t window) noexcept EVENFLOW_REALTIME;
        [[nodiscard]] double next(double reduction, const Release& release) noexcept
            EVENFLOW_REALTIME;
        // Goes on over silence, all of which it has had by then.
        void rest(const Release& release, std::size_t frames) noexcept EVENFLOW_REALTIME;
        void set_automatic(double sample_rate) noexcept;
        void take_over_from(const Side& other) noexcept EVENFLOW_REALTIME;

    private:
        [[nodiscard]] double released(const Release& release) const noexcept EVENFLOW_REALTIME;
        void fill(std::int64_t gain) noexcept EVENFLOW_REALTIME;

        // The largest reduction in the window: falling values, and when each came.
        std::vector<double> held_{};
        std::vector<std::uint64_t> held_at_{};
        std::size_t held_first_ = 0;
        std::size_t held_count_ = 0;
        std::uint64_t now_ = 0;
        std::size_t window_ = 1;

        double manual_ = 0.0; // what is still to be released
        double quick_ = 0.0;
        double slow_ = 0.0;
        double quick_alpha_ = 0.0;
        double slow_rise_ = 0.0;
        double slow_fall_ = 0.0;

        std::vector<std::int64_t> first_{}; // what each mean adds up
        std::vector<std::int64_t> second_{};
        std::size_t first_length_ = 1;
        std::size_t second_length_ = 1;
        std::size_t first_at_ = 0;
        std::size_t second_at_ = 0;
        std::int64_t first_sum_ = 0;
        std::int64_t second_sum_ = 0;
        double whole_ = 1.0; // the second sum of a gain of 1
    };
    // The limiter with one look-ahead.
    struct Path {
        std::size_t latency = 0;
        std::array<Side, 2> sides;
    };

    [[nodiscard]] std::size_t latency_for(double place) const noexcept EVENFLOW_REALTIME;
    void aim_latency(double place, const Release& release) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] const Frame& ago(std::size_t frames) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Release release_at(Settings settings, std::size_t n) noexcept EVENFLOW_REALTIME;
    // The frame that is due on one way, turned down.
    [[nodiscard]] std::array<double, 2> limited(Path& path, const Release& release,
                                                double& largest) noexcept EVENFLOW_REALTIME;

    double sample_rate_;
    std::size_t fade_frames_;
    std::vector<Frame> ring_{}; // the last frames, for either way and to begin a new one
    std::size_t at_ = 0;        // where the last one is
    std::size_t quiet_ = 0;     // how many of the last ones are silent, at most all
    bool rested_ = true;        // whether nothing but silence is in it, and no reduction
    std::array<PeakBetweenSamples, 2> peaks_{};
    // The sound so far, as late as `peaks_` tell of it.
    std::array<Path, 2> paths_;
    std::size_t now_ = 0;
    std::size_t path_fade_left_ = 0; // over from the other one
    bool started_ = false;

    GainRamp between_{};
    GainRamp automatic_{};
    Remembered gain_{};
    Remembered ceiling_{};
    Remembered release_{};
    EffectReading reading_{};
};

} // namespace evenflow::engine
