// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The Classic Filter (CLF-1 to CLF-20): a filter after one of some well-known circuits, and over
// to another without a click.

#include "classic_circuits.hpp"
#include "oversampled_effect.hpp"
#include "remembered.hpp"

#include <array>
#include <cstddef>

namespace evenflow::engine {

class ClassicFilterShape {
public:
    static constexpr std::size_t quality = ClassicFilterSetting::quality;
    static constexpr std::size_t mix = ClassicFilterSetting::mix;

    ClassicFilterShape(double sample_rate, std::size_t times);

    void begin(BuiltInEffect::Settings settings, std::size_t n) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Both next(Both in) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Both after(Both in) noexcept EVENFLOW_REALTIME { return in; }
    void rest() noexcept EVENFLOW_REALTIME;

private:
    [[nodiscard]] Both through(std::size_t character, Both in) noexcept EVENFLOW_REALTIME;
    void rest(std::size_t character) noexcept EVENFLOW_REALTIME;
    // The tangent that the circuits go by.
    [[nodiscard]] double tangent(double hz) const noexcept EVENFLOW_REALTIME;
    // How much of `sings_from` the resonance feeds back.
    [[nodiscard]] Both feedback(double percent, double sings_from) const noexcept
        EVENFLOW_REALTIME;

    double rate_;
    std::size_t fade_; // in samples
    FourPoles ladder_{FourPoles::Kind::ladder};
    FourPoles smooth_{FourPoles::Kind::smooth};
    FourPoles four_stage_{FourPoles::Kind::four_stage};
    TwoPoles twin_high_{};
    TwoPoles twin_low_{};
    TwoPoles sweep_{};
    Light light_;
    OnePole gate_first_{};
    OnePole gate_second_{};
    DiodePoles diodes_{};
    RoughPoles howl_{RoughPoles::Kind::howl};
    RoughPoles raw_{RoughPoles::Kind::raw};
    RoughPoles grit_{RoughPoles::Kind::grit};
    OnePole grit_offset_{};

    std::size_t now_ = 0;
    std::size_t former_ = 0;
    std::size_t fade_left_ = 0;
    bool started_ = false;
    Both heard_{}; // how loud it comes in, falling

    double g_ = 0.0;
    double low_cut_g_ = 0.0;
    double resonance_ = 0.0;
    double low_cut_resonance_ = 0.0;
    double damping_ = 1.0; // of Sweep
    double grit_damping_ = 1.0;
    double offset_g_;
    double low_share_ = 1.0;
    double high_share_ = 0.0;
    double open_ = 1.0;
    double decay_ = 0.25; // seconds
    double drive_ = 1.0;
    double compensation_ = 0.0;
    GainRamp band_{};
    GainRamp pass_band_{}; // how much of the band and the high pass Howl, Raw and Grit give
    GainRamp pass_high_{};
    GainRamp diode_peak_{}; // how much of the way the peak of Diode Ladder is moved up
    double band_share_ = 0.0;
    double high_pass_share_ = 0.0;
    GainRamp gate_level_{};   // how much of the Low Pass Gate's level, and of its filters
    GainRamp gate_filter_{};
    GainRamp gate_steeper_{}; // the second of them
    Remembered tangent_{};
    Remembered low_cut_tangent_{};
    Remembered drive_gain_{};
    Remembered sweep_damping_{};
    Remembered grit_resonance_{};
};

using ClassicFilterEffect = OversampledEffect<ClassicFilterShape>;

} // namespace evenflow::engine
