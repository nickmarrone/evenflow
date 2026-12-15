// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The three-band EQ (EQ-1..4): a Linkwitz-Riley crossover split at two
// frequencies, with a gain and a kill switch on each band. With equal gains
// the bands sum flat; with neutral settings it leaves the sound alone bit for
// bit (FX-3). The filters are trapezoidal state-variable sections (Zavalishin,
// "The Art of VA Filter Design"), which stay well behaved while the split
// frequencies move.

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/mixer.hpp>

#include <algorithm>
#include <array>
#include <cstddef>

namespace evenflow::engine {

class EqEffect final : public BuiltInEffect {
public:
    explicit EqEffect(double sample_rate);

    void process(Settings settings, const ModulationTime& time, double* left, double* right,
                 std::size_t frames) noexcept EVENFLOW_REALTIME override;
    void skip(Settings settings, const ModulationTime& time,
              std::size_t frames) noexcept EVENFLOW_REALTIME override;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override;
    void reset() noexcept EVENFLOW_REALTIME override;

private:
    // One trapezoidal state-variable section.
    struct Svf {
        struct Coefficients {
            double a1 = 0.0;
            double a2 = 0.0;
            double a3 = 0.0;
            double k = 0.0; // 1 / Q
        };
        struct Outputs {
            double low = 0.0;
            double high = 0.0;
            double allpass = 0.0;
        };

        [[nodiscard]] static Coefficients coefficients(double g,
                                                       double k) noexcept EVENFLOW_REALTIME
        {
            const double a1 = 1.0 / (1.0 + g * (g + k));
            const double a2 = g * a1;
            const double a3 = g * a2;
            return {.a1 = a1, .a2 = a2, .a3 = a3, .k = k};
        }
        [[nodiscard]] Outputs process(double input,
                                      const Coefficients& c) noexcept EVENFLOW_REALTIME
        {
            const double v3 = input - state2_;
            const double v1 = c.a1 * state1_ + c.a2 * v3;
            const double v2 = state2_ + c.a2 * state1_ + c.a3 * v3;
            state1_ = 2.0 * v1 - state1_;
            state2_ = 2.0 * v2 - state2_;
            return {.low = v2,
                    .high = input - c.k * v1 - v2,
                    .allpass = input - 2.0 * c.k * v1};
        }
        void reset() noexcept EVENFLOW_REALTIME
        {
            state1_ = 0.0;
            state2_ = 0.0;
        }
        [[nodiscard]] double largest_state() const noexcept EVENFLOW_REALTIME
        {
            const double a = state1_ < 0.0 ? -state1_ : state1_;
            const double b = state2_ < 0.0 ? -state2_ : state2_;
            return a > b ? a : b;
        }

    private:
        double state1_ = 0.0;
        double state2_ = 0.0;
    };

    // A Linkwitz-Riley crossover of one slope, stereo: 24 dB/oct is two
    // cascaded 2nd-order Butterworth sections (Q = 1/sqrt(2)) and a 2nd-order
    // allpass; 48 dB/oct is two cascaded 4th-order Butterworth filters
    // (Q = 0.5412 and 1.3066) and their 4th-order allpass. The low band is
    // LP(f1) through AP(f2), the mid HP(f1) through LP(f2), and the high
    // HP(f1) through HP(f2), so the bands are phase-matched and sum flat.
    template <std::size_t Sections, std::size_t AllpassSections>
    struct Crossover {
        struct State {
            std::array<Svf, Sections> low1;
            std::array<Svf, Sections> high1;
            std::array<Svf, AllpassSections> allpass2;
            std::array<Svf, Sections> low2;
            std::array<Svf, Sections> high2;

            void reset() noexcept EVENFLOW_REALTIME
            {
                for (Svf& section : low1) {
                    section.reset();
                }
                for (Svf& section : high1) {
                    section.reset();
                }
                for (Svf& section : allpass2) {
                    section.reset();
                }
                for (Svf& section : low2) {
                    section.reset();
                }
                for (Svf& section : high2) {
                    section.reset();
                }
            }
            [[nodiscard]] double largest_state() const noexcept EVENFLOW_REALTIME
            {
                double largest = 0.0;
                for (const Svf& section : low1) {
                    largest = std::max(largest, section.largest_state());
                }
                for (const Svf& section : high1) {
                    largest = std::max(largest, section.largest_state());
                }
                for (const Svf& section : allpass2) {
                    largest = std::max(largest, section.largest_state());
                }
                for (const Svf& section : low2) {
                    largest = std::max(largest, section.largest_state());
                }
                for (const Svf& section : high2) {
                    largest = std::max(largest, section.largest_state());
                }
                return largest;
            }
        };
        struct Coefficients {
            std::array<Svf::Coefficients, Sections> f1;
            std::array<Svf::Coefficients, Sections> f2;
        };
        struct Bands {
            double low = 0.0;
            double mid = 0.0;
            double high = 0.0;
        };

        [[nodiscard]] static constexpr std::array<double, Sections>
        damping() noexcept EVENFLOW_REALTIME
        {
            if constexpr (Sections == 2) {
                return {1.4142135623730951, 1.4142135623730951};
            } else {
                return {1.8477590650225735, 0.7653668647301795, 1.8477590650225735,
                        0.7653668647301795};
            }
        }
        [[nodiscard]] static Coefficients make_coefficients(
            double g1, double g2) noexcept EVENFLOW_REALTIME
        {
            Coefficients made;
            const auto k = damping();
            for (std::size_t n = 0; n < Sections; ++n) {
                made.f1[n] = Svf::coefficients(g1, k[n]);
                made.f2[n] = Svf::coefficients(g2, k[n]);
            }
            return made;
        }
        [[nodiscard]] static Bands process(State& state, const Coefficients& c,
                                           double input) noexcept EVENFLOW_REALTIME
        {
            double low = input;
            for (std::size_t n = 0; n < Sections; ++n) {
                low = state.low1[n].process(low, c.f1[n]).low;
            }
            for (std::size_t n = 0; n < AllpassSections; ++n) {
                low = state.allpass2[n].process(low, c.f2[n]).allpass;
            }
            double high_from_first = input;
            for (std::size_t n = 0; n < Sections; ++n) {
                high_from_first = state.high1[n].process(high_from_first, c.f1[n]).high;
            }
            double mid = high_from_first;
            for (std::size_t n = 0; n < Sections; ++n) {
                mid = state.low2[n].process(mid, c.f2[n]).low;
            }
            double high = high_from_first;
            for (std::size_t n = 0; n < Sections; ++n) {
                high = state.high2[n].process(high, c.f2[n]).high;
            }
            return {.low = low, .mid = mid, .high = high};
        }
    };

    using Crossover24 = Crossover<2, 1>;
    using Crossover48 = Crossover<4, 2>;

    [[nodiscard]] double g_at(double hz) const noexcept EVENFLOW_REALTIME;
    void aim_kills(Settings settings, std::size_t frame) noexcept EVENFLOW_REALTIME;
    void aim_slope(Settings settings, std::size_t frame) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool neutral_at(Settings settings,
                                  std::size_t frame) const noexcept EVENFLOW_REALTIME;
    void reset_filters() noexcept EVENFLOW_REALTIME;

    double sample_rate_ = 0.0;
    std::size_t fade_frames_ = 1;
    std::array<Crossover24::State, 2> states24_;
    std::array<Crossover48::State, 2> states48_;
    std::array<GainRamp, 3> kill_;
    GainRamp slope_;     // 0 for 24 dB/oct, 1 for 48 dB/oct
    GainRamp processed_; // 0 for neutral pass-through, 1 for the crossover
    std::array<double, 3> last_gain_{{1.0, 1.0, 1.0}};
    bool active24_ = false;
    bool active48_ = false;
    bool resting_ = false;
};

} // namespace evenflow::engine
