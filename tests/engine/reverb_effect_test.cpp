// SPDX-License-Identifier: AGPL-3.0-or-later

// What the reverb does to the sound (RVB-1..7, FX-4..6), measured by itself
// (TEST-6).

#include "effect_measurements.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <limits>
#include <numbers>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Approx;

namespace {

using Setting = ReverbSetting;

[[nodiscard]] std::size_t seconds(double rate, double s)
{
    return static_cast<std::size_t>(std::lround(rate * s));
}

[[nodiscard]] StereoSignal impulse(std::size_t frames)
{
    StereoSignal signal{std::vector<double>(frames, 0.0), std::vector<double>(frames, 0.0)};
    signal.left[0] = 1.0;
    signal.right[0] = 1.0;
    return signal;
}

// A reverb with nothing but its tail: no pre-delay, no early reflections, all
// wet.
[[nodiscard]] MeasuredEffect tail_only(double rate)
{
    MeasuredEffect reverb(EffectKind::reverb, rate);
    reverb.set(Setting::pre_delay, 0.0);
    reverb.set(Setting::early, -std::numeric_limits<double>::infinity());
    return reverb;
}

// A band of an octave around `hz`: two band-passes of Q sqrt(2) in a row
// (Bristow-Johnson's cookbook, with a peak of 0 dB).
[[nodiscard]] std::vector<double> octave_band(const std::vector<double>& signal, double hz,
                                              double rate)
{
    const double w = 2.0 * std::numbers::pi * hz / rate;
    const double alpha = std::sin(w) / (2.0 * std::numbers::sqrt2);
    const double a0 = 1.0 + alpha;
    const double b0 = alpha / a0;
    const double b2 = -alpha / a0;
    const double a1 = -2.0 * std::cos(w) / a0;
    const double a2 = (1.0 - alpha) / a0;
    std::vector<double> out = signal;
    for (int pass = 0; pass < 2; ++pass) {
        double x1 = 0.0;
        double x2 = 0.0;
        double y1 = 0.0;
        double y2 = 0.0;
        for (double& sample : out) {
            const double x = sample;
            const double y = b0 * x + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1;
            x1 = x;
            y2 = y1;
            y1 = y;
            sample = y;
        }
    }
    return out;
}

// The least-squares slope of `values` against their places, from `from` to `to`.
[[nodiscard]] double slope(const std::vector<double>& values, std::size_t from, std::size_t to)
{
    double sx = 0.0;
    double sy = 0.0;
    double sxx = 0.0;
    double sxy = 0.0;
    const auto count = static_cast<double>(to - from);
    for (std::size_t n = from; n < to; ++n) {
        const auto x = static_cast<double>(n);
        sx += x;
        sy += values[n];
        sxx += x * x;
        sxy += x * values[n];
    }
    return (count * sxy - sx * sy) / (count * sxx - sx * sx);
}

// The time an impulse response takes to fall by 60 dB, from Schroeder's
// backward integral of its energy (Schroeder, 1965), between -5 and -25 dB.
[[nodiscard]] double decay_time(const std::vector<double>& response, double rate)
{
    std::vector<double> curve(response.size());
    double energy = 0.0;
    for (std::size_t n = response.size(); n-- > 0;) {
        energy += response[n] * response[n];
        curve[n] = energy;
    }
    const double total = curve.front();
    std::size_t from = 0;
    while (from < curve.size() && 10.0 * std::log10(curve[from] / total) > -5.0) {
        ++from;
    }
    std::size_t to = from;
    while (to < curve.size() && 10.0 * std::log10(curve[to] / total) > -25.0) {
        ++to;
    }
    REQUIRE(to < curve.size());
    std::vector<double> db(curve.size());
    for (std::size_t n = from; n < to; ++n) {
        db[n] = 10.0 * std::log10(curve[n] / total);
    }
    return -60.0 / (slope(db, from, to) * rate);
}

[[nodiscard]] double correlation(const std::vector<double>& a, const std::vector<double>& b)
{
    double ab = 0.0;
    double aa = 0.0;
    double bb = 0.0;
    for (std::size_t n = 0; n < a.size(); ++n) {
        ab += a[n] * b[n];
        aa += a[n] * a[n];
        bb += b[n] * b[n];
    }
    return ab / std::sqrt(aa * bb);
}

[[nodiscard]] double rms(const std::vector<double>& signal, std::size_t from, std::size_t to)
{
    double energy = 0.0;
    for (std::size_t n = from; n < to; ++n) {
        energy += signal[n] * signal[n];
    }
    return std::sqrt(energy / static_cast<double>(to - from));
}

// A radix-2 FFT in place.
void fft(std::vector<std::complex<double>>& values)
{
    const std::size_t size = values.size();
    for (std::size_t i = 1, j = 0; i < size; ++i) {
        std::size_t bit = size >> 1;
        for (; (j & bit) != 0; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(values[i], values[j]);
        }
    }
    for (std::size_t length = 2; length <= size; length <<= 1) {
        const std::complex<double> turn =
            std::polar(1.0, -2.0 * std::numbers::pi / static_cast<double>(length));
        for (std::size_t start = 0; start < size; start += length) {
            std::complex<double> w = 1.0;
            for (std::size_t k = 0; k < length / 2; ++k) {
                const std::complex<double> even = values[start + k];
                const std::complex<double> odd = values[start + k + length / 2] * w;
                values[start + k] = even + odd;
                values[start + k + length / 2] = even - odd;
                w *= turn;
            }
        }
    }
}

// How fast each partial of `response` decays after `after` seconds: the slope
// of its level, frame by frame of a short-time spectrum, as the time to fall by
// 60 dB, for each bin from `low` to `high` Hz.
struct PartialDecay {
    double hz;
    double seconds;
};
[[nodiscard]] std::vector<PartialDecay> partial_decays(const std::vector<double>& response,
                                                       double rate, double after, double until,
                                                       double low, double high)
{
    constexpr std::size_t window = 2048;
    constexpr std::size_t hop = 512;
    const std::size_t first = seconds(rate, after);
    const std::size_t last = std::min(seconds(rate, until), response.size()) - window;
    std::vector<std::vector<double>> levels; // [frame][bin]
    for (std::size_t start = first; start <= last; start += hop) {
        std::vector<std::complex<double>> values(window);
        for (std::size_t n = 0; n < window; ++n) {
            const double hann =
                0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(n) / window);
            values[n] = hann * response[start + n];
        }
        fft(values);
        std::vector<double> level(window / 2);
        for (std::size_t bin = 0; bin < window / 2; ++bin) {
            level[bin] = 10.0 * std::log10(std::norm(values[bin]) + 1e-300);
        }
        levels.push_back(std::move(level));
    }
    std::vector<PartialDecay> decays;
    const double frames_per_second = rate / static_cast<double>(hop);
    for (std::size_t bin = 1; bin < window / 2; ++bin) {
        const double hz = static_cast<double>(bin) * rate / window;
        if (hz < low || hz > high) {
            continue;
        }
        std::vector<double> track(levels.size());
        for (std::size_t frame = 0; frame < levels.size(); ++frame) {
            track[frame] = levels[frame][bin];
        }
        const double per_frame = slope(track, 0, track.size());
        decays.push_back(
            {.hz = hz, .seconds = per_frame >= 0.0 ? std::numeric_limits<double>::infinity()
                                                   : -60.0 / (per_frame * frames_per_second)});
    }
    return decays;
}

// How far the partials of a tail stand out: the spectrum of 1.4 s of it at a
// time, with its decay taken out, and in each narrow band of it the mean of the
// squared energy over the square of the mean energy. Noise, in which none stands
// out, has 2; the fewer partials carry the sound, the more (RVB-9).
[[nodiscard]] double standing_out(const std::vector<double>& tail, double rate, double decay,
                                  double from, double until, double low, double high)
{
    constexpr std::size_t window = 65536;
    constexpr std::size_t band = 48;
    const auto bin_of = [&](double hz) { return static_cast<std::size_t>(hz * window / rate); };
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t start = seconds(rate, from); start + window <= seconds(rate, until);
         start += window / 2) {
        std::vector<std::complex<double>> values(window);
        for (std::size_t n = 0; n < window; ++n) {
            const auto at = static_cast<double>(n);
            values[n] = tail[start + n] * std::pow(10.0, 3.0 * at / (rate * decay))
                        * (0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * at / window));
        }
        fft(values);
        for (std::size_t bin = bin_of(low); bin + band <= bin_of(high); bin += band) {
            double energy = 0.0;
            double squared = 0.0;
            for (std::size_t n = bin; n < bin + band; ++n) {
                const double e = std::norm(values[n]);
                energy += e;
                squared += e * e;
            }
            sum += squared * static_cast<double>(band) / (energy * energy);
            ++count;
        }
    }
    return sum / static_cast<double>(count);
}

// How strongly the level of `signal`, taken every 10 ms, repeats after some time
// between 60 ms and 3 s: 1 is exactly, and noise comes to about 0.1.
[[nodiscard]] double rhythm(const std::vector<double>& signal, double rate, double from)
{
    const std::size_t hop = seconds(rate, 0.01);
    std::vector<double> level;
    double mean = 0.0;
    for (std::size_t n = seconds(rate, from); n + hop <= signal.size(); n += hop) {
        level.push_back(std::log(rms(signal, n, n + hop)));
        mean += level.back();
    }
    mean /= static_cast<double>(level.size());
    double whole = 0.0;
    for (double& value : level) {
        value -= mean;
        whole += value * value;
    }
    double most = 0.0;
    for (std::size_t lag = 6; lag < 300; ++lag) {
        double sum = 0.0;
        for (std::size_t n = 0; n + lag < level.size(); ++n) {
            sum += level[n] * level[n + lag];
        }
        most = std::max(most, sum / whole);
    }
    return most;
}

} // namespace

TEST_CASE("The reverb comes with Evenflow, rings out and comes 30 % wet on a Return",
          "[engine][FX-4][FX-6]")
{
    const EffectType& type = effect_type(EffectKind::reverb);
    CHECK(type.key == "reverb");
    CHECK(type.rings_out);
    CHECK(type.mix_off_return == 30.0);
    CHECK_FALSE(type.sidechain);
    CHECK(type.settings[Setting::pre_delay].initial == 10.0);
    CHECK(type.settings[Setting::decay].initial == 2.0);
    CHECK(type.settings[Setting::early].initial == 0.0);
    CHECK(type.settings[Setting::low_cut].initial == 20.0);
    CHECK(type.settings[Setting::high_cut].initial == 20000.0);
    CHECK(type.settings.size() == Setting::count);
}

TEST_CASE("The reverb's tail falls by 60 dB at 1 kHz in Decay, within 10 %",
          "[engine][RVB-1][TEST-6]")
{
    SECTION("At every rate")
    {
        for (const double rate : measured_rates) {
            CAPTURE(rate);
            MeasuredEffect reverb = tail_only(rate);
            const StereoSignal out = reverb.run(impulse(seconds(rate, 2.5)));
            CHECK(decay_time(octave_band(out.left, 1000.0, rate), rate) == Approx(2.0).epsilon(0.1));
            CHECK(decay_time(octave_band(out.right, 1000.0, rate), rate)
                  == Approx(2.0).epsilon(0.1));
        }
    }
    SECTION("At short and long Decays and every Size")
    {
        const double rate = 48000.0;
        for (const double decay : {0.3, 1.0, 6.0}) {
            for (const double size : {0.0, 50.0, 100.0}) {
                CAPTURE(decay, size);
                MeasuredEffect reverb = tail_only(rate);
                reverb.set(Setting::decay, decay);
                reverb.set(Setting::size, size);
                const StereoSignal out = reverb.run(impulse(seconds(rate, decay * 1.2 + 0.6)));
                CHECK(decay_time(octave_band(out.left, 1000.0, rate), rate)
                      == Approx(decay).epsilon(0.1));
            }
        }
    }
}

TEST_CASE("The reverb's damping makes the lows and the highs decay faster",
          "[engine][RVB-3][TEST-6]")
{
    const double rate = 48000.0;
    MeasuredEffect damped = tail_only(rate);
    damped.set(Setting::damping_low, 4.0);
    damped.set(Setting::damping_low_frequency, 300.0);
    damped.set(Setting::damping_high, 4.0);
    damped.set(Setting::damping_high_frequency, 3000.0);
    const StereoSignal out = damped.run(impulse(seconds(rate, 2.0)));
    const double middle = decay_time(octave_band(out.left, 1000.0, rate), rate);
    CHECK(middle == Approx(2.0).epsilon(0.1));
    CHECK(decay_time(octave_band(out.left, 100.0, rate), rate) < middle / 2.0);
    CHECK(decay_time(octave_band(out.left, 8000.0, rate), rate) < middle / 2.0);
}

TEST_CASE("A mono input comes out of the reverb as two sides that hardly correlate",
          "[engine][RVB-5][TEST-6]")
{
    const double rate = 48000.0;
    MeasuredEffect reverb(EffectKind::reverb, rate);
    SECTION("An impulse")
    {
        const StereoSignal out = reverb.run(impulse(seconds(rate, 3.0)));
        CHECK(std::abs(correlation(out.left, out.right)) < 0.2);
    }
    SECTION("A burst of noise")
    {
        std::vector<double> burst = noise(7, seconds(rate, 3.0));
        std::fill(burst.begin() + static_cast<std::ptrdiff_t>(seconds(rate, 0.5)), burst.end(),
                  0.0);
        const StereoSignal out = reverb.run({burst, burst});
        CHECK(std::abs(correlation(out.left, out.right)) < 0.2);
    }
    SECTION("At Width 0 % both sides are the same")
    {
        reverb.set(Setting::width, 0.0);
        const StereoSignal out = reverb.run(impulse(seconds(rate, 0.5)));
        for (std::size_t n = 0; n < out.left.size(); ++n) {
            REQUIRE(out.left[n] == Approx(out.right[n]).margin(1e-12));
        }
    }
}

TEST_CASE("No partial of the reverb's tail rings on longer than Decay says",
          "[engine][RVB-7][TEST-6]")
{
    const double rate = 48000.0;
    for (const double size : {0.0, 50.0, 100.0}) {
        CAPTURE(size);
        MeasuredEffect reverb = tail_only(rate);
        reverb.set(Setting::size, size);
        reverb.set(Setting::damping_high, 1.0); // so that Decay is the same everywhere
        const StereoSignal out = reverb.run(impulse(seconds(rate, 2.0)));
        double longest = 0.0;
        double at = 0.0;
        for (const PartialDecay& partial :
             partial_decays(out.left, rate, 0.1, 1.6, 100.0, 12000.0)) {
            if (partial.seconds > longest) {
                longest = partial.seconds;
                at = partial.hz;
            }
        }
        CAPTURE(longest, at);
        CHECK(longest <= 1.5 * 2.0);
    }
}

TEST_CASE("No partials stand out of the reverb's tail, however long it is",
          "[engine][RVB-9][TEST-6]")
{
    const double rate = 48000.0;
    const double size = GENERATE(0.0, 50.0, 100.0);
    CAPTURE(size);
    MeasuredEffect reverb = tail_only(rate);
    reverb.set(Setting::size, size);
    reverb.set(Setting::decay, 10.0);
    reverb.set(Setting::damping_high, 1.0); // so that Decay is the same everywhere
    const StereoSignal out = reverb.run(impulse(seconds(rate, 7.0)));
    for (const double low : {200.0, 400.0, 800.0, 1600.0, 3200.0}) {
        CAPTURE(low);
        CHECK(standing_out(out.left, rate, 10.0, 0.5, 7.0, low, 2.0 * low) < 3.5);
    }
}

TEST_CASE("A frozen reverb has no rhythm, and keeps its level", "[engine][RVB-9][RVB-6][TEST-6]")
{
    const double rate = 48000.0;
    const double size = GENERATE(0.0, 50.0, 100.0);
    CAPTURE(size);
    MeasuredEffect reverb = tail_only(rate);
    reverb.set(Setting::size, size);
    const std::size_t frozen_at = seconds(rate, 1.0);
    reverb.move(Setting::freeze,
                [frozen_at](std::size_t frame) { return frame >= frozen_at ? 1.0 : 0.0; });
    std::vector<double> saw(seconds(rate, 16.0), 0.0);
    double phase = 0.0;
    for (std::size_t n = 0; n < frozen_at; ++n) {
        phase = std::fmod(phase + 110.0 / rate, 1.0);
        saw[n] = phase - 0.5;
    }
    const StereoSignal out = reverb.run({saw, saw});
    CHECK(rhythm(out.left, rate, 2.0) < 0.25);
    const double early = rms(out.left, seconds(rate, 2.0), seconds(rate, 6.0));
    const double late = rms(out.left, seconds(rate, 12.0), seconds(rate, 16.0));
    CHECK(20.0 * std::log10(late / early) == Approx(0.0).margin(0.5));
}

TEST_CASE("The reverb's pre-delay holds everything back", "[engine][RVB-1][TEST-6]")
{
    const double rate = 48000.0;
    MeasuredEffect reverb(EffectKind::reverb, rate);
    reverb.set(Setting::pre_delay, 100.0);
    const StereoSignal out = reverb.run(impulse(seconds(rate, 0.3)));
    const std::size_t held = seconds(rate, 0.1);
    for (std::size_t n = 0; n < held; ++n) {
        REQUIRE(out.left[n] == 0.0);
        REQUIRE(out.right[n] == 0.0);
    }
    CHECK(rms(out.left, held, held + seconds(rate, 0.05)) > 1e-3);
}

TEST_CASE("The reverb's Early sets the level of its first reflections",
          "[engine][RVB-2][TEST-6]")
{
    const double rate = 48000.0;
    const auto first = [&](double early) {
        MeasuredEffect reverb = tail_only(rate);
        reverb.set(Setting::early, early);
        const StereoSignal out = reverb.run(impulse(seconds(rate, 0.1)));
        return rms(out.left, 0, seconds(rate, 0.02));
    };
    const double none = first(-std::numeric_limits<double>::infinity());
    const double some = first(0.0);
    const double most = first(6.0);
    CHECK(some > 2.0 * none);
    CHECK(most > some * 1.5);
}

TEST_CASE("The reverb's cuts take the lows and the highs off its input",
          "[engine][RVB-4][TEST-6]")
{
    const double rate = 48000.0;
    const auto level = [&](double hz, std::size_t setting, double cut) {
        MeasuredEffect reverb(EffectKind::reverb, rate);
        reverb.set(setting, cut);
        const std::vector<double> tone = sine(hz, rate, seconds(rate, 1.0), 0.5);
        const StereoSignal out = reverb.run({tone, tone});
        return rms(out.left, seconds(rate, 0.5), out.left.size());
    };
    CHECK(level(100.0, Setting::low_cut, 1000.0) < 0.05 * level(100.0, Setting::low_cut, 20.0));
    CHECK(level(10000.0, Setting::high_cut, 1000.0)
          < 0.05 * level(10000.0, Setting::high_cut, 20000.0));
}

TEST_CASE("A frozen reverb holds its tail and takes in nothing new", "[engine][RVB-6][TEST-6]")
{
    const double rate = 48000.0;
    const std::size_t frames = seconds(rate, 4.0);
    const std::size_t frozen_at = seconds(rate, 0.6);
    const auto render = [&](bool more) {
        MeasuredEffect reverb(EffectKind::reverb, rate);
        reverb.set(Setting::decay, 0.5);
        reverb.move(Setting::freeze,
                    [frozen_at](std::size_t frame) { return frame >= frozen_at ? 1.0 : 0.0; });
        std::vector<double> input = noise(3, frames);
        for (std::size_t n = seconds(rate, 0.5); n < frames; ++n) {
            if (!more || n < frozen_at + seconds(rate, 0.02)) {
                input[n] = 0.0;
            }
        }
        StereoSignal out = reverb.run({input, input});
        CHECK(reverb.rings());
        return out;
    };
    const StereoSignal out = render(false);
    const double early = rms(out.left, seconds(rate, 1.0), seconds(rate, 1.5));
    const double late = rms(out.left, seconds(rate, 3.5), frames);
    CHECK(early > 1e-3);
    CHECK(20.0 * std::log10(late / early) == Approx(0.0).margin(0.5));
    // A sound that comes in while it is frozen changes nothing.
    CHECK(render(true) == out);
}

TEST_CASE("The reverb rings out, then costs nothing once its tail is under -120 dBFS",
          "[engine][FX-5][FX-6][TEST-6]")
{
    const double rate = 48000.0;
    MeasuredEffect reverb(EffectKind::reverb, rate);
    reverb.set(Setting::decay, 0.5);
    CHECK_FALSE(reverb.rings());
    StereoSignal out = reverb.run(impulse(seconds(rate, 0.1)));
    CHECK(reverb.rings());
    // It falls by 120 dB in a second, and then some: at most two more.
    std::size_t rung = 0;
    while (reverb.rings() && rung < seconds(rate, 3.0)) {
        out = reverb.run({std::vector<double>(480, 0.0), std::vector<double>(480, 0.0)});
        rung += 480;
    }
    CHECK_FALSE(reverb.rings());
    CHECK(rung > seconds(rate, 0.5));
    for (const double sample : out.left) {
        CHECK(std::abs(sample) < 1e-6);
    }
    // Skipped, then woken by a new sound, it starts from silence.
    reverb.skip(seconds(rate, 1.0));
    const StereoSignal again = reverb.run(impulse(seconds(rate, 0.3)));
    MeasuredEffect fresh(EffectKind::reverb, rate);
    fresh.set(Setting::decay, 0.5);
    const StereoSignal first = fresh.run(impulse(seconds(rate, 0.3)));
    CHECK(rms(again.left, 0, again.left.size())
          == Approx(rms(first.left, 0, first.left.size())).epsilon(0.05));
}

TEST_CASE("The reverb's Mix blends its input with its tail", "[engine][FX-4][TEST-6]")
{
    const double rate = 44100.0;
    const std::vector<double> input = noise(11, seconds(rate, 0.5));
    MeasuredEffect dry(EffectKind::reverb, rate);
    dry.set(Setting::mix, 0.0);
    CHECK(dry.run({input, input}) == StereoSignal{input, input});
}
