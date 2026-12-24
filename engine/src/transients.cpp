// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/transients.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <numeric>
#include <optional>

namespace evenflow::engine {
namespace {

// The bands meet at these frequencies.
constexpr std::array<double, 3> crossovers{200.0, 1'500.0, 6'000.0};
constexpr std::size_t band_count = crossovers.size() + 1;
using Bands = std::array<double, band_count>;

// Levels are measured in steps of a 1500th of a second. All below is counted in them.
constexpr std::uint32_t steps_per_second = 1'500;
constexpr std::int64_t before_steps = 45; // 30 ms
constexpr std::int64_t after_steps = 15;  // 10 ms
// How many steps a level is averaged over: low sounds take longer to show theirs.
constexpr std::array<std::int64_t, band_count> averaged{9, 6, 3, 3};
// How far the level has to rise, as a factor of the energy: a decay's own noise wavers more in
// a narrow band.
constexpr Bands least_rise{10.0, 6.0, 3.0, 2.5};
// A sound begins where it has this much of its rise.
constexpr double begun = 0.1;
// -90 dB: what is below it is silence.
constexpr double silence = 1e-9;
// Rises of several bands this near to each other are one transient.
constexpr std::int64_t together = 15; // 10 ms

// Splits a signal in two at a frequency: 12 dB an octave each way.
class Split {
public:
    Split(double frequency, double sample_rate)
        : g_(std::tan(std::numbers::pi * std::min(frequency / sample_rate, 0.45))),
          a_(1.0 / (1.0 + g_ * (g_ + std::numbers::sqrt2)))
    {
    }
    struct Parts {
        double low;
        double high;
    };
    Parts next(double in) noexcept
    {
        const double high = (in - (g_ + std::numbers::sqrt2) * band_ - low_) * a_;
        const double band = g_ * high + band_;
        const double low = g_ * band + low_;
        band_ = g_ * high + band;
        low_ = g_ * band + low;
        return {.low = low, .high = high};
    }

private:
    double g_;
    double a_;
    double band_ = 0.0;
    double low_ = 0.0;
};

// The energy of every step in each band, of the last few steps.
class Levels {
public:
    void add(const Bands& energy) noexcept
    {
        for (std::size_t band = 0; band < band_count; ++band) {
            steps_[index(end_)][band] = energy[band];
            double sum = 0.0;
            for (std::int64_t back = 0; back < averaged[band]; ++back) {
                sum += end_ >= back ? steps_[index(end_ - back)][band] : 0.0;
            }
            averages_[index(end_)][band] = sum / static_cast<double>(averaged[band]);
        }
        ++end_;
    }
    [[nodiscard]] std::int64_t end() const noexcept { return end_; }
    [[nodiscard]] double step(std::int64_t at, std::size_t band) const noexcept
    {
        return at < 0 ? 0.0 : steps_[index(at)][band];
    }
    // The average of the last step, of all bands together.
    [[nodiscard]] double level() const noexcept
    {
        const Bands& last = averages_[index(end_ - 1)];
        return std::accumulate(last.begin(), last.end(), 0.0);
    }
    // The highest average that ends in the steps [from, to).
    [[nodiscard]] double highest(std::int64_t from, std::int64_t to,
                                 std::size_t band) const noexcept
    {
        double most = 0.0;
        for (std::int64_t at = std::max<std::int64_t>(from, 0); at < to; ++at) {
            most = std::max(most, averages_[index(at)][band]);
        }
        return most;
    }

private:
    static constexpr std::size_t kept = 256;
    static std::size_t index(std::int64_t at) noexcept
    {
        return static_cast<std::size_t>(at) % kept;
    }
    std::array<Bands, kept> steps_{};
    std::array<Bands, kept> averages_{};
    std::int64_t end_ = 0;
};

// A rise in one band.
struct Rise {
    std::int64_t begins = 0;
    double energy = 0.0;
};

// Looks for the rises of one band, a step after the other.
class RiseFinder {
public:
    explicit RiseFinder(std::size_t band) : band_(band) {}

    // Whether a sound begins at the step `at`, whose next after_steps are known.
    std::optional<Rise> next(const Levels& levels, std::int64_t at) noexcept
    {
        const double before = levels.highest(at - before_steps, at, band_);
        const double after = levels.highest(at, at + after_steps, band_);
        const bool rises = after + silence > least_rise[band_] * (before + silence);
        if (rises) {
            // The one that is seen best: the more of the sound before is over, the better.
            if (!best_ || after - before >= best_->energy) {
                best_ = Rise{.begins = at, .energy = after - before};
                before_ = before;
            }
            return std::nullopt;
        }
        if (!best_) {
            return std::nullopt;
        }
        Rise found = *best_;
        best_.reset();
        // It is seen from up to after_steps before it: where does it begin?
        const double level = before_ + begun * found.energy;
        const std::int64_t last = std::min(found.begins + after_steps, levels.end() - 1);
        for (std::int64_t step = std::max<std::int64_t>(found.begins - after_steps, 0);
             step <= last; ++step) {
            if (levels.step(step, band_) > level) {
                found.begins = step;
                break;
            }
        }
        return found;
    }

private:
    std::size_t band_;
    std::optional<Rise> best_;
    double before_ = 0.0;
};

} // namespace

std::vector<Transient> find_transients(const AudioData& audio)
{
    return find_transients(audio, audio.frames());
}

std::vector<Transient> find_transients(const AudioData& audio, std::size_t frames)
{
    const std::size_t channels = audio.channel_count();
    frames = std::min(frames, audio.frames());
    const double rate = audio.sample_rate();
    std::vector<std::array<Split, crossovers.size()>> splits(
        channels, {Split(crossovers[0], rate), Split(crossovers[1], rate),
                   Split(crossovers[2], rate)});
    const auto start_of = [&](std::int64_t step) {
        return static_cast<std::size_t>(static_cast<std::uint64_t>(step) * audio.sample_rate()
                                        / steps_per_second);
    };

    Levels levels;
    std::array<RiseFinder, band_count> finders{RiseFinder(0), RiseFinder(1), RiseFinder(2),
                                               RiseFinder(3)};
    // All rises, by where they begin; the bands find theirs at different times.
    std::vector<Rise> rises;
    const auto look_at = [&](std::int64_t at) {
        for (RiseFinder& finder : finders) {
            if (const auto rise = finder.next(levels, at)) {
                rises.push_back(*rise);
            }
        }
    };

    constexpr std::size_t block = 16'384;
    std::vector<std::vector<float>> samples(channels, std::vector<float>(block));
    std::vector<float*> into;
    for (std::vector<float>& channel : samples) {
        into.push_back(channel.data());
    }
    Bands energy{};
    double loudest = 0.0; // of all bands together
    std::size_t step_ends = start_of(1);
    std::size_t step_starts = 0;
    const auto end_step = [&] {
        for (double& each : energy) {
            each /= static_cast<double>(std::max<std::size_t>(step_ends - step_starts, 1));
        }
        levels.add(energy);
        loudest = std::max(loudest, levels.level());
        energy = {};
        step_starts = step_ends;
        step_ends = start_of(levels.end() + 1);
        if (levels.end() > after_steps) {
            look_at(levels.end() - 1 - after_steps);
        }
    };
    for (std::size_t first = 0; first < frames; first += block) {
        const std::size_t count = std::min(block, frames - first);
        audio.read(first, count, into);
        for (std::size_t i = 0; i < count; ++i) {
            if (first + i == step_ends) {
                end_step();
            }
            for (std::size_t c = 0; c < channels; ++c) {
                auto rest = static_cast<double>(samples[c][i]);
                for (std::size_t band = 0; band < crossovers.size(); ++band) {
                    const auto [low, high] = splits[c][band].next(rest);
                    energy[band] += low * low;
                    rest = high;
                }
                energy.back() += rest * rest;
            }
        }
    }
    for (std::int64_t after = 0; after <= 2 * after_steps; ++after) {
        end_step(); // silence, for what begins at the very end
    }

    std::ranges::sort(rises, {}, &Rise::begins);
    std::vector<Rise> joined;
    for (std::size_t from = 0; from < rises.size();) {
        std::size_t to = from;
        Rise whole{};
        double most = 0.0;
        for (; to < rises.size() && rises[to].begins - rises[from].begins <= together; ++to) {
            whole.energy += rises[to].energy;
            most = std::max(most, rises[to].energy);
        }
        // Where the first band begins that is a good part of it.
        whole.begins = std::ranges::find_if(rises.begin() + static_cast<std::ptrdiff_t>(from),
                                            rises.begin() + static_cast<std::ptrdiff_t>(to),
                                            [&](const Rise& rise) {
                                                return rise.energy >= begun * most;
                                            })
                           ->begins;
        joined.push_back(whole);
        from = to;
    }

    std::vector<Transient> found;
    for (const Rise& rise : joined) {
        const std::size_t frame = start_of(rise.begins);
        const auto strength = static_cast<float>(std::min(10.0 * std::log10(rise.energy / loudest), 0.0));
        if (frame < frames && strength >= weakest_transient_db(1.0)) {
            found.push_back({.frame = frame, .strength_db = strength});
        }
    }
    return found;
}

} // namespace evenflow::engine
