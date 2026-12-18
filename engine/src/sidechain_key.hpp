// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What an effect that comes with Evenflow listens to (SIDE-1..4, CMP-6), frame by
// frame: its sidechain's source mixed with its own input by its sidechain mix, then,
// for the compressor, a low cut and a high cut. Each cut is a second-order
// Butterworth filter (12 dB per octave) in TPT form (Zavalishin, The Art of VA Filter
// Design), stable while its frequency moves, and fades in and out over about 10 ms
// when switched *(proposed)*. What it hears it writes back where the source was, for
// Listen to play.

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <optional>

namespace evenflow::engine {

class SidechainKey {
public:
    // Where its settings are among the effect's: the sidechain mix, and, if it has
    // them, the cuts.
    struct Settings {
        std::size_t mix = 0;
        struct Cut {
            std::size_t on = 0;
            std::size_t frequency = 0;
        };
        std::optional<Cut> low_cut{};
        std::optional<Cut> high_cut{};
    };

    SidechainKey(double sample_rate, Settings settings) noexcept;

    // Audio thread, before a block: BuiltInEffect::listen_to_side().
    void listen_to(double* left, double* right, bool from_source) noexcept EVENFLOW_REALTIME
    {
        left_ = left;
        right_ = right;
        from_source_ = from_source && left != nullptr;
    }
    // What it hears at frame `n` of the block, of which the effect's own input is
    // `own`.
    [[nodiscard]] std::array<double, 2> at(BuiltInEffect::Settings settings, std::size_t n,
                                           double own_left,
                                           double own_right) noexcept EVENFLOW_REALTIME;
    // It hears silence over a block in which the effect plays none: the cuts take
    // it in too.
    void skip(std::size_t frames) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME;
    void reset() noexcept EVENFLOW_REALTIME;

private:
    struct Filter {
        double g = -1.0; // for frequency(), worked out when that changes
        double frequency = 0.0;
        std::array<double, 2> ic1{};
        std::array<double, 2> ic2{};
        GainRamp on{};
    };
    // One frame through a cut, both sides: low pass for a high cut, high pass for a low
    // cut.
    void cut(Filter& filter, const Settings::Cut& where, BuiltInEffect::Settings settings,
             std::size_t n, bool high_pass, std::array<double, 2>& frame) noexcept
        EVENFLOW_REALTIME;

    double sample_rate_;
    std::size_t fade_frames_;
    Settings settings_;
    Filter low_cut_{};
    Filter high_cut_{};
    double* left_ = nullptr;
    double* right_ = nullptr;
    bool from_source_ = false;
};

} // namespace evenflow::engine
