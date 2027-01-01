// SPDX-License-Identifier: AGPL-3.0-or-later

// What the saturator and the distortion do to the sound (FX-9, SAT-1, SAT-2, DST-1 to DST-3),
// measured by themselves at every rate (TEST-27).

#include "effect_measurements.hpp"

#include "../../engine/src/oversampler.hpp"
#include "../../engine/src/shaper.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;

namespace {

using S = SaturatorSetting;
using D = DistortionSetting;

double level(const std::vector<double>& signal, std::size_t from)
{
    double sum = 0.0;
    for (std::size_t n = from; n < signal.size(); ++n) {
        sum += signal[n] * signal[n];
    }
    return std::sqrt(sum / static_cast<double>(signal.size() - from));
}

// The loudest that a tone comes back as between its harmonics, up to 20 kHz, against the tone
// that went in. Over a second, with a window whose sides are far down.
double folded_back_db(const std::vector<double>& signal, double hz, double rate)
{
    const auto frames = static_cast<std::size_t>(rate);
    const std::size_t from = signal.size() - frames;
    const auto at = [&](double frequency) {
        std::complex<double> sum;
        std::complex<double> turn = 1.0;
        const std::complex<double> step =
            std::polar(1.0, -2.0 * std::numbers::pi * frequency / rate);
        for (std::size_t n = 0; n < frames; ++n) {
            const double x = 2.0 * std::numbers::pi * static_cast<double>(n) / rate;
            const double window = 0.355768 - 0.487396 * std::cos(x) + 0.144232 * std::cos(2.0 * x)
                                  - 0.012604 * std::cos(3.0 * x); // Nuttall's
            sum += signal[from + n] * window * turn;
            turn *= step;
        }
        return std::abs(sum) * 2.0 / (0.355768 * static_cast<double>(frames));
    };
    // Where harmonics land that fold back about the rate: all but these are nothing.
    double most = 0.0;
    for (int harmonic = 2; harmonic * hz < 9.0 * rate; ++harmonic) {
        const double places = std::remainder(harmonic * hz, rate);
        const double landed = std::abs(places);
        const double nearest = std::abs(std::remainder(landed, hz));
        if (harmonic * hz > 0.5 * rate && landed < 20000.0 && landed > 20.0 && nearest > 6.0) {
            most = std::max(most, at(landed));
        }
    }
    return decibels(most);
}

} // namespace

TEST_CASE("Oversampling there and back is the sound itself, as late as it says",
          "[engine][FX-9][TEST-27]")
{
    for (const double rate : measured_rates) {
        for (std::size_t doublings = 1; doublings <= 3; ++doublings) {
            Oversampler both(doublings, false);
            for (const double hz : {997.0, 10000.0, 19000.0}) {
                both.reset();
                const std::vector<double> in = sine(hz, rate, 4000);
                double most = 0.0;
                for (std::size_t n = 0; n < in.size(); ++n) {
                    std::array<Both, Oversampler::most> samples{};
                    both.up({in[n], -0.5 * in[n]}, samples);
                    const Both out = both.down(samples);
                    if (n > 1000) {
                        const double late = in[n - both.latency()];
                        most = std::max({most, std::abs(out[0] - late),
                                         std::abs(out[1] + 0.5 * late)});
                    }
                }
                INFO(hz << " Hz at " << rate << ", " << both.times() << " times");
                CHECK(most < 1.0e-3);
            }
        }
    }
}

TEST_CASE("Each curve is what its integral says, goes through 0 as steeply as the sound, and "
          "stays within 1",
          "[engine][SAT-1][DST-1]")
{
    for (std::size_t curve = 0; curve < ShapeCurve::count; ++curve) {
        INFO("curve " << curve);
        CHECK(shape_of(curve, 0.0) == Approx(0.0).margin(1e-12));
        CHECK(shape_of(curve, 1.0e-4) == Approx(1.0e-4).epsilon(0.001));
        CHECK(shape_of(curve, -1.0e-4) == Approx(-1.0e-4).epsilon(0.001));
        double off = 0.0;
        double most = 0.0;
        for (double x = -40.0; x < 40.0; x += 0.0371) {
            const double slope =
                (shape_integral(curve, x + 1e-5) - shape_integral(curve, x - 1e-5)) / 2e-5;
            off = std::max(off, std::abs(slope - shape_of(curve, x)));
            most = std::max(most, std::abs(shape_of(curve, x)));
        }
        CHECK(off < 1.0e-4);
        CHECK(most <= 1.0);
        CHECK(most > 0.95);
    }
}

TEST_CASE("The integrals of the curves are exact wherever they are looked up", "[engine][FX-9][PERF-22]")
{
    const double quarter = std::numbers::pi / 2.0;
    const auto soft = [](double x) { return std::log(std::cosh(x)); };
    const auto tape = [quarter](double x) {
        return (x * std::atan(quarter * x)
                - std::log(1.0 + quarter * quarter * x * x) / (2.0 * quarter)) / quarter;
    };
    const auto tube = [&](double x) { return x > 0.0 ? x + std::exp(-x) - 1.0 : soft(x); };
    double most = 0.0;
    // Between the places that are kept, beyond the last, and on both sides of it.
    for (double x = -12.0; x < 12.0; x += 0.000'937) {
        most = std::max({most, std::abs(shape_integral(ShapeCurve::soft, x) - soft(x)),
                         std::abs(shape_integral(ShapeCurve::tape, x) - tape(x)),
                         std::abs(shape_integral(ShapeCurve::tube, x) - tube(x))});
    }
    for (const double edge : {-8.0, 8.0}) {
        for (const double x : {std::nextafter(edge, 0.0), edge, std::nextafter(edge, 2.0 * edge)}) {
            most = std::max(most, std::abs(shape_integral(ShapeCurve::soft, x) - soft(x)));
        }
    }
    CHECK(most < 1.0e-10);
}

TEST_CASE("What folds back is 80 dB below a tone driven by 12 dB",
          "[engine][FX-9][SAT-1][DST-1][TEST-27]")
{
    for (const double rate : measured_rates) {
        const std::vector<double> tone = sine(997.0, rate, static_cast<std::size_t>(rate * 1.1));
        for (const std::size_t curve : {ShapeCurve::soft, ShapeCurve::hard, ShapeCurve::fold}) {
            MeasuredEffect saturator(EffectKind::saturator, rate);
            saturator.set(S::drive, 12.0);
            saturator.set(S::curve, static_cast<double>(curve));
            saturator.set(S::same_loudness, 0.0);
            const StereoSignal out = saturator.run({.left = tone, .right = tone});
            INFO("saturator at " << rate << " Hz, curve " << curve);
            CHECK(folded_back_db(out.left, 997.0, rate) < -80.0);
        }
        MeasuredEffect distortion(EffectKind::distortion, rate);
        distortion.set(D::drive, 12.0);
        const StereoSignal out = distortion.run({.left = tone, .right = tone});
        INFO("distortion at " << rate << " Hz");
        CHECK(folded_back_db(out.left, 997.0, rate) < -80.0);
    }
}

TEST_CASE("Without Mix, the saturator and the distortion put out what comes in, as late as "
          "their Quality is",
          "[engine][FX-9][FX-3][FX-4][FX-7][TEST-27]")
{
    const StereoSignal in{.left = noise(1, 6000), .right = noise(2, 6000)};
    for (const EffectKind kind : {EffectKind::saturator, EffectKind::distortion}) {
        const std::size_t quality = *effect_type(kind).setting("quality");
        const std::size_t mix = *effect_type(kind).setting("mix");
        for (std::size_t place = 0; place < EffectQuality::count; ++place) {
            MeasuredEffect effect(kind, 48000.0);
            effect.set(quality, static_cast<double>(place));
            effect.set(mix, 0.0);
            const std::size_t late = effect.latency();
            CHECK((late == 0) == (place == EffectQuality::live));
            CHECK(late < 100);
            const StereoSignal out = effect.run(in);
            CHECK(std::equal(in.left.begin(), in.left.end() - static_cast<std::ptrdiff_t>(late),
                             out.left.begin() + static_cast<std::ptrdiff_t>(late)));
            CHECK(std::equal(in.right.begin(), in.right.end() - static_cast<std::ptrdiff_t>(late),
                             out.right.begin() + static_cast<std::ptrdiff_t>(late)));
        }
    }
}

TEST_CASE("Half of a saturator that does next to nothing is in time with the sound",
          "[engine][SAT-1][FX-4][TEST-27]")
{
    // So softly that every curve is straight: were one side late, the highs would go.
    for (std::size_t place = 0; place < EffectQuality::count; ++place) {
        for (const double hz : {100.0, 5000.0, 15000.0}) {
            MeasuredEffect saturator(EffectKind::saturator, 48000.0);
            saturator.set(S::quality, static_cast<double>(place));
            saturator.set(S::same_loudness, 0.0);
            saturator.set(S::mix, 50.0);
            const std::vector<double> in = sine(hz, 48000.0, 24000, 0.001);
            const StereoSignal out = saturator.run({.left = in, .right = in});
            INFO(hz << " Hz, quality " << place);
            // At twice the rate the curve, averaged from sample to sample, takes a little
            // off the top.
            const double off = place == EffectQuality::twice ? 0.9 : 0.35;
            CHECK(decibels(level(out.left, 9600) / level(in, 9600)) == Approx(0.0).margin(off));
        }
    }
}

TEST_CASE("Same Loudness keeps the level, whatever the drive", "[engine][SAT-2][TEST-27]")
{
    const std::vector<double> in = sine(440.0, 48000.0, 24000, 0.25);
    for (const double curve : {0.0, 1.0, 2.0, 3.0}) {
        for (const double drive : {-12.0, 0.0, 12.0, 24.0, 36.0}) {
            MeasuredEffect saturator(EffectKind::saturator, 48000.0);
            saturator.set(S::drive, drive);
            saturator.set(S::curve, curve);
            const StereoSignal out = saturator.run({.left = in, .right = in});
            INFO("curve " << curve << ", " << drive << " dB");
            CHECK(decibels(level(out.left, 9600) / level(in, 9600)) == Approx(0.0).margin(0.2));
        }
    }
}

TEST_CASE("Colour drives the highs harder or the lows, and is undone where nothing is driven",
          "[engine][SAT-2][TEST-27]")
{
    const auto third_harmonic = [](double hz, double colour, double amplitude) {
        MeasuredEffect saturator(EffectKind::saturator, 48000.0);
        saturator.set(S::colour, colour);
        saturator.set(S::same_loudness, 0.0);
        const std::vector<double> in = sine(hz, 48000.0, 24000, amplitude);
        const StereoSignal out = saturator.run({.left = in, .right = in});
        const std::vector<double> late(out.left.begin() + 9600, out.left.end());
        return std::pair{tone(late, hz, 48000.0).amplitude / amplitude,
                         tone(late, 3.0 * hz, 48000.0).amplitude / amplitude};
    };
    CHECK(third_harmonic(5000.0, 80.0, 0.3).second > 2.0 * third_harmonic(5000.0, -80.0, 0.3).second);
    CHECK(third_harmonic(100.0, -80.0, 0.3).second > 2.0 * third_harmonic(100.0, 80.0, 0.3).second);
    for (const double hz : {100.0, 700.0, 5000.0}) {
        CHECK(decibels(third_harmonic(hz, 100.0, 0.001).first) == Approx(0.0).margin(0.1));
    }
}

TEST_CASE("Bias makes even harmonics, and no direct voltage is left", "[engine][SAT-1][TEST-27]")
{
    const std::vector<double> in = sine(200.0, 48000.0, 96000, 0.5);
    for (const double bias : {0.0, 60.0}) {
        MeasuredEffect saturator(EffectKind::saturator, 48000.0);
        saturator.set(S::bias, bias);
        const StereoSignal out = saturator.run({.left = in, .right = in});
        const std::vector<double> late(out.left.begin() + 48000, out.left.end());
        CHECK((tone(late, 400.0, 48000.0).amplitude > 0.01) == (bias != 0.0));
        double sum = 0.0;
        for (const double sample : late) {
            sum += sample;
        }
        CHECK(std::abs(sum / static_cast<double>(late.size())) < 1.0e-4);

        const std::vector<double> nothing(1000, 0.0);
        MeasuredEffect silent(EffectKind::saturator, 48000.0);
        silent.set(S::bias, bias);
        CHECK(level(silent.run({.left = nothing, .right = nothing}).left, 0) < 1.0e-9);
    }
}

TEST_CASE("The distortion cuts the lows, and turns its three bands up and down",
          "[engine][DST-1][TEST-27]")
{
    const auto gain_at = [](double hz, std::size_t setting, double value) {
        MeasuredEffect distortion(EffectKind::distortion, 48000.0);
        distortion.set(D::drive, 0.0);
        distortion.set(D::low_cut, 20.0);
        distortion.set(D::tightness, 0.0);
        distortion.set(D::output, 0.0);
        distortion.set(setting, value);
        const std::vector<double> in = sine(hz, 48000.0, 24000, 0.001);
        const StereoSignal out = distortion.run({.left = in, .right = in});
        return decibels(level(out.left, 9600) / level(in, 9600));
    };
    CHECK(gain_at(1000.0, D::low_cut, 1000.0) == Approx(-3.0).margin(0.3));
    CHECK(gain_at(80.0, D::tightness, 100.0) == Approx(-20.0).margin(1.0));
    CHECK(gain_at(50.0, D::low, 12.0) > 10.0);
    CHECK(gain_at(5000.0, D::low, 12.0) == Approx(0.0).margin(0.3));
    CHECK(gain_at(700.0, D::middle, -12.0) == Approx(-12.0).margin(0.3));
    CHECK(gain_at(12000.0, D::high, 12.0) > 10.0);
    CHECK(gain_at(1000.0, D::drive, 12.0) == Approx(12.0).margin(0.3));
    // Each loudspeaker lets neither the lowest nor the highest through.
    for (const double speaker : {1.0, 2.0, 3.0}) {
        CHECK(gain_at(30.0, D::speaker, speaker) < -12.0);
        CHECK(gain_at(12000.0, D::speaker, speaker) < -20.0);
        CHECK(gain_at(1000.0, D::speaker, speaker) > -8.0);
    }
}

TEST_CASE("Crush leaves as many steps as its bits, and as many samples as its rate",
          "[engine][DST-2][TEST-27]")
{
    MeasuredEffect distortion(EffectKind::distortion, 48000.0);
    distortion.set(D::drive, 0.0);
    distortion.set(D::output, 0.0);
    distortion.set(D::crush, 1.0);
    distortion.set(D::bits, 3.0);
    distortion.set(D::rate, 6000.0);
    const std::vector<double> in = sine(300.0, 48000.0, 24000, 0.9);
    const StereoSignal out = distortion.run({.left = in, .right = in});
    std::size_t changes = 0;
    bool in_steps = true;
    for (std::size_t n = 12000; n < out.left.size(); ++n) {
        changes += out.left[n] != out.left[n - 1] ? 1U : 0U;
        in_steps = in_steps && std::abs(std::remainder(out.left[n], 0.25)) < 1.0e-9;
    }
    CHECK(in_steps);
    CHECK(changes <= 1500); // one in eight
    CHECK(changes > 300);
}

TEST_CASE("Changing a curve, a loudspeaker or the quality makes no click",
          "[engine][SAT-1][DST-3][FX-2][FX-9][TEST-27]")
{
    const double rate = 48000.0;
    const std::vector<double> in = sine(100.0, rate, 9600, 0.2);
    const auto steepest = [](const std::vector<double>& signal, std::size_t from) {
        double most = 0.0;
        for (std::size_t n = std::max<std::size_t>(from, 1); n < signal.size(); ++n) {
            most = std::max(most, std::abs(signal[n] - signal[n - 1]));
        }
        return most;
    };
    for (const auto& [kind, setting, value] :
         {std::tuple{EffectKind::saturator, S::curve, 2.0},
          std::tuple{EffectKind::saturator, S::quality, 3.0},
          std::tuple{EffectKind::saturator, S::quality, 0.0},
          std::tuple{EffectKind::saturator, S::same_loudness, 0.0},
          std::tuple{EffectKind::distortion, D::speaker, 2.0},
          std::tuple{EffectKind::distortion, D::second_curve, 0.0}}) {
        MeasuredEffect effect(kind, rate);
        effect.set(0, 6.0); // Drive
        const double before = steepest(effect.run({.left = in, .right = in}).left, 4800);
        effect.set(setting, value);
        const double during = steepest(effect.run({.left = in, .right = in}).left, 0);
        const double after = steepest(effect.run({.left = in, .right = in}).left, 4800);
        INFO("setting " << setting << " to " << value);
        CHECK(during < 1.5 * std::max(before, after) + 0.002);
    }
}
