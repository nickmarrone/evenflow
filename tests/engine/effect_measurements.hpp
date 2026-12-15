// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The harness that measures what the effects that come with Evenflow do (TEST-6):
// it runs one by itself over a test signal, in 64 bits, in blocks of changing
// length as an engine may, and compares what comes out with the numbers of the
// spec. It needs no engine, device or window, so it runs everywhere CI does.

#include <evenflow/engine/built_in_effect.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/effects.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

namespace evenflow::test {

// The rates every effect is measured at.
inline constexpr double measured_rates[] = {44100.0, 48000.0, 96000.0};

struct StereoSignal {
    std::vector<double> left;
    std::vector<double> right;

    bool operator==(const StereoSignal&) const = default;
};

// Test signals, one side each.
inline std::vector<double> sine(double hz, double rate, std::size_t frames, double amplitude = 1.0)
{
    std::vector<double> signal(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        signal[n] =
            amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(n) / rate);
    }
    return signal;
}
inline std::vector<double> noise(std::uint32_t seed, std::size_t frames, double amplitude = 0.5)
{
    std::mt19937 source(seed);
    std::vector<double> signal(frames);
    for (double& sample : signal) {
        sample = amplitude * (static_cast<double>(source()) / 2147483648.0 - 1.0);
    }
    return signal;
}

// One effect with its settings, as the document has them: a level in decibels.
class MeasuredEffect {
public:
    explicit MeasuredEffect(engine::EffectKind kind, double rate, std::uint64_t seed = 1)
        : type_(engine::effect_type(kind)),
          sample_rate_(rate),
          values_(type_.initial()),
          effect_(engine::make_built_in_effect(kind, rate, seed))
    {
    }

    // Sets one, as a switch or a list is set. The effect takes the first values it
    // runs with at once.
    void set(std::size_t setting, double value) { values_.at(setting) = value; }
    // Moves one, frame by frame from the next run() on, as modulation does.
    void move(std::size_t setting, std::function<double(std::size_t)> value)
    {
        moving_[setting] = std::move(value);
    }

    // The transport the effect sees, 120 BPM and playing until set otherwise.
    void set_tempo(double bpm) { tempo_ = engine::Tempo::from_bpm(bpm); }
    void set_playing(bool playing) { playing_ = playing; }
    [[nodiscard]] engine::BuiltInEffect& effect() noexcept { return *effect_; }

    [[nodiscard]] StereoSignal run(StereoSignal signal)
    {
        static constexpr std::size_t blocks[] = {64, 1, 480, 17, 256};
        const std::size_t frames = signal.left.size();
        const auto rate = static_cast<std::uint32_t>(std::lround(sample_rate_));
        std::size_t next = 0;
        for (std::size_t at = 0; at < frames;) {
            const std::size_t count =
                std::min(blocks[next++ % std::size(blocks)], frames - at);
            const engine::TickRate tick_rate(rate, tempo_);
            const engine::ModulationTime time{
                .seconds_per_frame = 1.0 / sample_rate_,
                .ticks_per_frame = tick_rate.ticks_per_sample(),
                .tick = position_.tick,
                .into_tick = static_cast<double>(position_.fraction)
                             / static_cast<double>(tick_rate.fraction_denominator()),
                .playing = playing_,
                .starts = !started_ && playing_};
            std::vector<engine::DestinationBlock> settings(values_.size());
            std::map<std::size_t, std::vector<double>> each;
            for (std::size_t s = 0; s < settings.size(); ++s) {
                const engine::EffectSetting& setting = type_.settings[s];
                settings[s].value = setting.base_of(values_[s]);
                if (const auto moved = moving_.find(s); moved != moving_.end()) {
                    std::vector<double>& values = each[s];
                    for (std::size_t n = 0; n < count; ++n) {
                        values.push_back(setting.base_of(moved->second(at + n)));
                    }
                    settings[s].steady = false;
                    settings[s].values = values.data();
                }
            }
            effect_->process(settings, time, signal.left.data() + at,
                             signal.right.data() + at, count);
            if (playing_) {
                position_ = tick_rate.advance(position_, static_cast<std::int64_t>(count));
            }
            started_ = true;
            at += count;
        }
        return signal;
    }

private:
    const engine::EffectType& type_;
    double sample_rate_;
    std::vector<double> values_;
    std::map<std::size_t, std::function<double(std::size_t)>> moving_;
    std::unique_ptr<engine::BuiltInEffect> effect_;
    engine::Tempo tempo_{};
    engine::TickPosition position_{};
    bool playing_ = true;
    bool started_ = false;
};

// What comes of a sine of `hz` in `signal`: its amplitude, and where it is in its
// cycle, 0 for the sine above.
struct Tone {
    double amplitude = 0.0;
    double phase = 0.0; // radians
};
inline Tone tone(const std::vector<double>& signal, double hz, double rate)
{
    // Over whole cycles, so that nothing but the sine itself is left of it.
    const double cycles = std::floor(static_cast<double>(signal.size()) * hz / rate);
    const auto frames = static_cast<std::size_t>(std::llround(cycles * rate / hz));
    std::complex<double> sum;
    for (std::size_t n = 0; n < frames; ++n) {
        sum += signal[n]
               * std::polar(1.0, -2.0 * std::numbers::pi * hz * static_cast<double>(n) / rate);
    }
    sum *= std::complex<double>(0.0, 2.0 / static_cast<double>(frames));
    return {.amplitude = std::abs(sum), .phase = std::arg(sum)};
}
inline double decibels(double gain)
{
    return 20.0 * std::log10(gain);
}

// The largest step between two samples in a row.
inline double largest_step(const std::vector<double>& signal)
{
    double largest = 0.0;
    for (std::size_t n = 1; n < signal.size(); ++n) {
        largest = std::max(largest, std::abs(signal[n] - signal[n - 1]));
    }
    return largest;
}

} // namespace evenflow::test
