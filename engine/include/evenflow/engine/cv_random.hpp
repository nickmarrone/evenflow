// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_cycle.hpp>
#include <evenflow/engine/cv_kept_settings.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/random_modulator.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

// The random Modulator as a CV module (RND-1 to RND-8, TOOL-71).
class CvRandom final : public CvModule {
public:
    enum Input : std::size_t {
        algorithm, rate, synced, length, glide, step_size, values, change, density,
        reset, // a gate: one that runs freely starts anew
        draw,  // the voltage as it does picks which values come: another, others
        level, bias,
        inputs
    };

    // `seed` and the settings' sequence pick its values.
    CvRandom(const RandomModulator& random, std::uint64_t seed, CvRange range);

    [[nodiscard]] static std::vector<double> settings_of(const RandomModulator& random,
                                                         double level = 1.0, double bias = 0.0);

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t /*max_frames*/) override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    // Wander's step, which goes by what came before it.
    struct Walk {
        bool started = false;
        std::int64_t step = 0;
        double from = 0.0;
        double to = 0.0;
    };

    // The step of Shuffle, Loop or Bursts: where it comes from and goes to.
    struct Stepped {
        bool known = false;
        std::int64_t step = 0;
        double from = 0.0;
        double to = 0.0;
        bool bursts = false; // it is one, which ends at `to`
    };
    // Loop's values, and how many times one was drawn or left.
    struct Pattern {
        bool known = false;
        std::uint64_t turns = 0;
        std::array<double, RandomModulator::max_values> values{};
    };
    // A point on the way of Chaos, and the next, at whole parts of a step.
    struct Orbit {
        struct Point {
            double x = 0.0;
            double y = 0.0;
            double z = 0.0;
        };
        bool known = false;
        std::int64_t part = 0;
        Point from{};
        Point to{};
    };

    // Values of a kind of their own for each `kind`.
    [[nodiscard]] double value(std::uint64_t kind, std::uint64_t place) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] double drift(const CvCycle& at, std::size_t layer) const noexcept
        EVENFLOW_REALTIME;
    [[nodiscard]] double shuffled(int values, std::int64_t step) const noexcept EVENFLOW_REALTIME;
    void step_on(const RandomModulator& random, std::int64_t step) noexcept EVENFLOW_REALTIME;
    void circle_on(const CvCycle& place) noexcept EVENFLOW_REALTIME;
    void walk_on(const RandomModulator& random, std::int64_t step) noexcept EVENFLOW_REALTIME;
    // The output there, from -1 to +1.
    [[nodiscard]] double at(const RandomModulator& random, const CvCycle& place) const noexcept
        EVENFLOW_REALTIME;

    std::uint64_t seed_;
    std::uint64_t drawn_ = 0; // by `draw`
    CvRange range_;
    CvKeptSettings<RandomModulator> settings_{};
    double sample_rate_ = 48000.0;

    bool started_ = false;
    bool reseeded_ = false; // by an edit, not yet heard
    RandomAlgorithm before_{};
    CvCycle place_{};   // a cycle is a step
    double pace_ = 0.0; // over the last stretch
    Walk walk_{};
    Stepped stepped_{};
    Pattern pattern_{};
    Orbit orbit_{};
    CvTrail trail_{}; // before Level and Bias, from -1 to +1
};

} // namespace evenflow::engine
