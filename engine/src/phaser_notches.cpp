// SPDX-License-Identifier: AGPL-3.0-or-later

#include "phaser_notches.hpp"

#include "small_solve.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace evenflow::engine {

namespace {

constexpr std::size_t most = PhaserNotches::most_pairs;
using Row = std::array<double, most>;

// The logarithms of what Pairs has, so that they stay above 0.
struct Guess {
    Row pitch{};
    Row damping{};
};

// By how much the phase, halved, is off at each of the frequencies of the notches.
Row off_by(const Guess& guess, const Row& notches, std::size_t pairs, std::size_t count)
{
    Row off{};
    for (std::size_t n = 0; n < count; ++n) {
        off[n] = -(2.0 * static_cast<double>(n) + 1.0) * std::numbers::pi / 2.0;
        for (std::size_t pair = 0; pair < pairs; ++pair) {
            const double g = std::exp(guess.pitch[pair]);
            off[n] += std::atan2(std::exp(guess.damping[pair]) * g * notches[n],
                                 g * g - notches[n] * notches[n]);
        }
    }
    return off;
}

double most_of(const Row& row)
{
    double out = 0.0;
    for (const double value : row) {
        out = std::max(out, std::abs(value));
    }
    return out;
}

// Newton's steps, each the shortest that would do.
void find(Guess& guess, const Row& notches, std::size_t pairs, std::size_t count)
{
    Row off = off_by(guess, notches, pairs, count);
    for (int step = 0; step < 40 && most_of(off) > 1.0e-3; ++step) {
        std::array<Row, most> by_pitch{};
        std::array<Row, most> by_damping{};
        for (std::size_t n = 0; n < count; ++n) {
            for (std::size_t pair = 0; pair < pairs; ++pair) {
                const double g = std::exp(guess.pitch[pair]);
                const double y = std::exp(guess.damping[pair]) * g * notches[n];
                const double x = g * g - notches[n] * notches[n];
                const double size = x * x + y * y;
                by_pitch[n][pair] = (x * y - 2.0 * y * g * g) / size;
                by_damping[n][pair] = x * y / size;
            }
        }
        std::array<Row, most> a{};
        for (std::size_t row = 0; row < count; ++row) {
            for (std::size_t column = 0; column < count; ++column) {
                for (std::size_t pair = 0; pair < pairs; ++pair) {
                    a[row][column] += by_pitch[row][pair] * by_pitch[column][pair]
                                      + by_damping[row][pair] * by_damping[column][pair];
                }
            }
            a[row][row] += 1.0e-6;
        }
        const Row share = solved(a, off, count);
        Guess way{};
        for (std::size_t pair = 0; pair < pairs; ++pair) {
            for (std::size_t n = 0; n < count; ++n) {
                way.pitch[pair] -= by_pitch[n][pair] * share[n];
                way.damping[pair] -= by_damping[n][pair] * share[n];
            }
        }
        double scale =
            std::min(1.0, 0.5 / std::max({most_of(way.pitch), most_of(way.damping), 1.0e-9}));
        Guess next = guess;
        for (int shorter = 0; shorter < 6; ++shorter, scale *= 0.5) {
            for (std::size_t pair = 0; pair < pairs; ++pair) {
                next.pitch[pair] = guess.pitch[pair] + scale * way.pitch[pair];
                next.damping[pair] = guess.damping[pair] + scale * way.damping[pair];
            }
            if (most_of(off_by(next, notches, pairs, count)) < most_of(off)) {
                break;
            }
        }
        guess = next;
        off = off_by(guess, notches, pairs, count);
    }
}

} // namespace

PhaserNotches::PhaserNotches(double sample_rate)
{
    const double highest = 0.46 * sample_rate; // a little above 20 kHz at 44.1 kHz
    const auto pitch_of = [&](double hz) {
        return std::tan(std::numbers::pi * std::min(hz, highest) / sample_rate);
    };
    for (std::size_t pairs = 1; pairs <= most_pairs; ++pairs) {
        // Each place starts from the one below it, where the notches are nearly right.
        Guess guess{};
        guess.damping.fill(std::log(2.0));
        double former = 0.0;
        std::vector<Pairs>& table = tables_[pairs - 1];
        for (std::size_t place = 0; place <= places; ++place) {
            const double hz =
                lowest_hz * std::exp2(static_cast<double>(place) / static_cast<double>(per_octave));
            const double pitch = std::log(pitch_of(hz));
            Row notches{};
            std::size_t count = 0;
            for (std::size_t n = 0; n < pairs; ++n) {
                const double at = hz
                                  * std::tan((2.0 * static_cast<double>(n) + 1.0)
                                             * std::numbers::pi / (4.0 * static_cast<double>(pairs)));
                if (at < highest) {
                    notches[count++] = pitch_of(at);
                }
            }
            Pairs& out = table.emplace_back();
            for (std::size_t pair = 0; pair < pairs; ++pair) {
                // Not all alike, or no step could part them.
                guess.pitch[pair] +=
                    place == 0 ? pitch + 0.02 * static_cast<double>(pair) : pitch - former;
            }
            former = pitch;
            find(guess, notches, pairs, count);
            for (std::size_t pair = 0; pair < pairs; ++pair) {
                out.pitch[pair] = std::exp(guess.pitch[pair]);
                out.damping[pair] = std::exp(guess.damping[pair]);
            }
        }
    }
}

PhaserNotches::Pairs PhaserNotches::at(std::size_t pairs,
                                       double octaves) const noexcept EVENFLOW_REALTIME
{
    const std::vector<Pairs>& table = tables_[pairs - 1];
    const double at =
        std::clamp(octaves, 0.0, most_octaves) * static_cast<double>(per_octave);
    const auto place = std::min(static_cast<std::size_t>(at), places - 1);
    const double share = at - static_cast<double>(place);
    const Pairs& from = table[place];
    const Pairs& to = table[place + 1];
    Pairs out{};
    for (std::size_t pair = 0; pair < pairs; ++pair) {
        out.pitch[pair] = from.pitch[pair] + share * (to.pitch[pair] - from.pitch[pair]);
        out.damping[pair] = from.damping[pair] + share * (to.damping[pair] - from.damping[pair]);
    }
    return out;
}

} // namespace evenflow::engine
