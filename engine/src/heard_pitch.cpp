// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/heard_pitch.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>
#include <vector>

namespace evenflow::engine {
namespace {

// A sound beside itself some frames later: 1 where it is the same again, less the more it
// differs. A sound with a period is the same after each whole number of them, so the longer
// the lag at which that is looked for, the more exactly it tells the period.
class Likeness {
public:
    explicit Likeness(std::span<const float> sound) : sound_(sound) {}

    // Over the first `count` frames.
    [[nodiscard]] double at(std::size_t lag, std::size_t count) const noexcept
    {
        constexpr std::size_t lanes = 8;
        std::array<float, lanes> apart{};
        std::array<float, lanes> both{};
        const float* const a = sound_.data();
        const float* const b = sound_.data() + lag;
        double sum_apart = 0.0;
        double sum_both = 0.0;
        for (std::size_t n = 0; n < count;) {
            // Short runs, so that single precision holds the sums.
            const std::size_t end = std::min(count, n + 1024);
            for (; n + lanes <= end; n += lanes) {
                for (std::size_t lane = 0; lane < lanes; ++lane) {
                    const float x = a[n + lane];
                    const float y = b[n + lane];
                    apart[lane] += (x - y) * (x - y);
                    both[lane] += x * x + y * y;
                }
            }
            for (; n < end; ++n) {
                apart[0] += (a[n] - b[n]) * (a[n] - b[n]);
                both[0] += a[n] * a[n] + b[n] * b[n];
            }
            for (std::size_t lane = 0; lane < lanes; ++lane) {
                sum_apart += static_cast<double>(std::exchange(apart[lane], 0.0f));
                sum_both += static_cast<double>(std::exchange(both[lane], 0.0f));
            }
        }
        return sum_both > 0.0 ? 1.0 - 2.0 * sum_apart / sum_both : 0.0;
    }

    struct Peak {
        double lag = 0.0;
        double height = -1.0;
    };
    // The peak nearest to `about`, looked for at most `reach` frames away.
    [[nodiscard]] Peak peak_near(double about, std::size_t reach, std::size_t count) const
    {
        constexpr std::size_t side = 12; // of the interpolation
        const auto middle = static_cast<std::size_t>(std::max(1.0, std::round(about)));
        const std::size_t room = sound_.size() - count; // the longest lag
        const std::size_t first = middle > reach + side ? middle - reach - side : 0;
        const std::size_t last = std::min(room, middle + reach + side);
        std::vector<double> values;
        for (std::size_t lag = first; lag <= last; ++lag) {
            values.push_back(at(lag, count));
        }
        const std::size_t from = middle > reach ? middle - reach : 0;
        const std::size_t to = std::min(last, middle + reach);
        std::size_t best = from;
        for (std::size_t lag = from; lag <= to; ++lag) {
            if (values[lag - first] > values[best - first]) {
                best = lag;
            }
        }
        // Between the frames, as a sound without anything above half the sample rate goes.
        const auto between = [&](double lag) {
            double sum = 0.0;
            double weights = 0.0;
            for (std::size_t n = 0; n < values.size(); ++n) {
                const double off = lag - static_cast<double>(first + n);
                if (std::abs(off) >= static_cast<double>(side)) {
                    continue;
                }
                const double turn = std::numbers::pi * off;
                const double weight = (std::abs(off) < 1e-9 ? 1.0 : std::sin(turn) / turn)
                                      * (0.5 + 0.5 * std::cos(turn / static_cast<double>(side)));
                sum += weight * values[n];
                weights += weight;
            }
            return sum / weights;
        };
        double low = static_cast<double>(best) - 1.0;
        double high = static_cast<double>(best) + 1.0;
        for (int turn = 0; turn < 40; ++turn) {
            const double third = (high - low) / 3.0;
            if (between(low + third) < between(high - third)) {
                low += third;
            } else {
                high -= third;
            }
        }
        const double lag = (low + high) / 2.0;
        return {lag, between(lag)};
    }

    // The period, known about, told as exactly as the sound is long: from twice as many
    // periods apart each time.
    [[nodiscard]] double period(double about) const
    {
        const auto longest = static_cast<double>(sound_.size() / 2);
        const double most = std::max(1.0, std::floor(longest / about));
        for (double periods = 1.0;;) {
            const auto reach = static_cast<std::size_t>(std::clamp(about / 4.0, 1.0, 4.0));
            about = peak_near(periods * about, reach, sound_.size() / 2).lag / periods;
            if (periods >= most) {
                return about;
            }
            periods = std::min(2.0 * periods, most);
        }
    }

    [[nodiscard]] std::size_t frames() const noexcept { return sound_.size(); }

private:
    std::span<const float> sound_;
};

// The shortest lag after which the sound is as good as the same again.
std::optional<double> first_period(const Likeness& sound, double sample_rate)
{
    const auto shortest =
        static_cast<std::size_t>(std::max(2.0, std::floor(sample_rate / HeardPitch::highest_hz / 1.1)));
    const std::size_t longest =
        std::min(static_cast<std::size_t>(std::ceil(1.05 * sample_rate / HeardPitch::lowest_hz)),
                 sound.frames() / 4);
    if (longest <= shortest + 2) {
        return std::nullopt;
    }
    const std::size_t count = std::min(sound.frames() / 2, 2 * longest);
    std::vector<double> values(longest + 1, 1.0);
    for (std::size_t lag = 1; lag <= longest; ++lag) {
        values[lag] = sound.at(lag, count);
    }
    // Every sound is like itself a moment later: that hill is not a period.
    std::size_t lag = 1;
    while (lag <= longest && values[lag] > 0.3) {
        ++lag;
    }
    std::vector<Likeness::Peak> peaks;
    double highest = 0.0;
    for (lag = std::max(lag, shortest); lag < longest; ++lag) {
        if (values[lag] < values[lag - 1] || values[lag] < values[lag + 1]
            || values[lag] < 0.2 || values[lag] < 0.5 * highest) {
            continue;
        }
        const Likeness::Peak peak = sound.peak_near(static_cast<double>(lag), 1, count);
        highest = std::max(highest, peak.height);
        peaks.push_back(peak);
    }
    // Noise is like itself nowhere.
    if (highest < 0.5) {
        return std::nullopt;
    }
    const auto found = std::ranges::find_if(
        peaks, [&](const Likeness::Peak& peak) { return peak.height >= 0.9 * highest; });
    return found->lag;
}

} // namespace

double cents_above(double hz, double wanted) noexcept
{
    return 1'200.0 * std::log2(hz / wanted);
}

std::optional<HeardPitch> hear_pitch(std::span<const float> sound, double sample_rate)
{
    if (sound.size() < 16) {
        return std::nullopt;
    }
    double mean = 0.0;
    for (const float sample : sound) {
        mean += static_cast<double>(sample);
    }
    mean /= static_cast<double>(sound.size());
    std::vector<float> centred(sound.size());
    double power = 0.0;
    for (std::size_t n = 0; n < sound.size(); ++n) {
        const double sample = static_cast<double>(sound[n]) - mean;
        centred[n] = static_cast<float>(sample);
        power += sample * sample;
    }
    power /= static_cast<double>(sound.size());
    if (!(power > std::pow(10.0, HeardPitch::least_db / 10.0))) {
        return std::nullopt;
    }
    const Likeness all{centred};
    const std::optional<double> about = first_period(all, sample_rate);
    if (!about) {
        return std::nullopt;
    }
    const double period = all.period(*about);
    HeardPitch heard{.hz = sample_rate / period, .moves_cents = 0.0};
    // Each quarter of it for itself, or as few as have two periods to set against two.
    const auto parts = std::clamp<std::size_t>(
        static_cast<std::size_t>(static_cast<double>(centred.size()) / (4.0 * period)), 1, 4);
    const std::size_t frames = centred.size() / parts;
    double least = period;
    double most = period;
    for (std::size_t part = 0; part < parts; ++part) {
        const double here =
            Likeness{std::span(centred).subspan(part * frames, frames)}.period(period);
        least = std::min(least, here);
        most = std::max(most, here);
    }
    heard.moves_cents = cents_above(most, least);
    return heard;
}

} // namespace evenflow::engine
