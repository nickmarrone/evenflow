// SPDX-License-Identifier: AGPL-3.0-or-later

#include "drum_loops.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <random>
#include <utility>

namespace evenflow::test {
namespace {

constexpr double two_pi = 2.0 * std::numbers::pi;

// Noise and chance that are the same in every standard library.
class Chance {
public:
    explicit Chance(std::uint32_t seed) : random_(seed) {}
    // -1 to 1.
    double next() { return static_cast<double>(random_()) / 2'147'483'647.5 - 1.0; }

private:
    std::mt19937 random_;
};

enum class Drum { kick, snare, closed_hat, open_hat, clap, tom, shaker, rim };

// One hit, `level` loud, from `frame` on.
void strike(std::vector<double>& out, std::size_t frame, Drum drum, double level, double rate,
            Chance& chance)
{
    const auto add = [&](double seconds, const std::function<double(double)>& sound) {
        const auto count = static_cast<std::size_t>(seconds * rate);
        for (std::size_t i = 0; i < count && frame + i < out.size(); ++i) {
            const double t = static_cast<double>(i) / rate;
            // Half a millisecond of attack, as a hit on a real drum has.
            const double attack = std::min(1.0, t / 0.0005);
            out[frame + i] += level * attack * sound(t);
        }
    };
    double held = 0.0;
    const auto bright = [&] { // noise without its low end
        const double now = chance.next();
        const double out_now = now - held;
        held = now;
        return 0.5 * out_now;
    };
    switch (drum) {
    case Drum::kick:
        add(0.4, [](double t) {
            const double phase = 48.0 * t + 0.03 * 130.0 * (1.0 - std::exp(-t / 0.03));
            return std::sin(two_pi * phase) * std::exp(-t / 0.12)
                   + 0.25 * std::sin(two_pi * 2'400.0 * t) * std::exp(-t / 0.002);
        });
        break;
    case Drum::snare:
        add(0.35, [&](double t) {
            return 0.5 * std::sin(two_pi * 190.0 * t) * std::exp(-t / 0.07)
                   + 0.6 * chance.next() * std::exp(-t / 0.06);
        });
        break;
    case Drum::closed_hat:
        add(0.08, [&](double t) { return bright() * std::exp(-t / 0.015); });
        break;
    case Drum::open_hat:
        add(0.5, [&](double t) { return bright() * std::exp(-t / 0.15); });
        break;
    case Drum::clap:
        // Several hands, whose first says where it is.
        add(0.3, [&](double t) {
            const double hands = t < 0.024 ? std::exp(-std::fmod(t, 0.008) / 0.003)
                                           : std::exp(-(t - 0.024) / 0.05);
            return 0.8 * chance.next() * hands;
        });
        break;
    case Drum::tom:
        add(0.5, [](double t) {
            return std::sin(two_pi * (110.0 * t + 1.2 * (1.0 - std::exp(-t / 0.05))))
                       * std::exp(-t / 0.18)
                   + 0.2 * std::sin(two_pi * 1'300.0 * t) * std::exp(-t / 0.003);
        });
        break;
    case Drum::shaker:
        add(0.07, [&](double t) {
            return bright() * std::min(1.0, t / 0.004) * std::exp(-t / 0.02);
        });
        break;
    case Drum::rim:
        add(0.05, [](double t) {
            return std::sin(two_pi * 1'700.0 * t) * std::exp(-t / 0.006);
        });
        break;
    }
}

struct Part {
    Drum drum;
    // Sixteenths of a bar: a digit is how loud, 9 the loudest and 4 dB less for each below;
    // '.' is none.
    std::string steps;
};
struct Pattern {
    std::string name;
    double bpm;
    std::vector<Part> parts;
    double swing = 0.0;    // of a sixteenth
    double by_hand_ms = 0; // how far hits stray
    double room = 0.0;
    double under = 0.0; // the level of a bass and a pad
};

DrumLoop play(const Pattern& pattern, std::uint32_t rate, int bars, std::uint32_t seed)
{
    Chance chance(seed);
    const double step = 60.0 / pattern.bpm / 4.0 * rate;
    const auto length = static_cast<std::size_t>(std::llround(step * 16 * bars));
    DrumLoop loop{.name = pattern.name, .sample_rate = rate, .channels = {}, .hits = {},
                  .bpm = pattern.bpm};
    std::vector<double> left(length);
    std::vector<double> right(length);
    std::vector<DrumHit> all;
    for (int at = 0; at < 16 * bars; ++at) {
        const double late = at % 2 == 1 ? pattern.swing * step : 0.0;
        for (std::size_t part = 0; part < pattern.parts.size(); ++part) {
            const char loud = pattern.parts[part].steps[static_cast<std::size_t>(at % 16)];
            if (loud == '.') {
                continue;
            }
            const double db = -4.0 * ('9' - loud) + chance.next();
            const double stray = pattern.by_hand_ms * 0.001 * rate * chance.next();
            const auto frame = static_cast<std::size_t>(
                std::max(0.0, std::round(at * step + late + stray)));
            const double level = 0.5 * std::pow(10.0, db / 20.0);
            // From the middle outwards, one part after the other.
            const double pan = 0.15 * static_cast<double>(part) * (part % 2 == 0 ? 1.0 : -1.0);
            std::vector<double> hit(length - std::min(frame, length));
            strike(hit, 0, pattern.parts[part].drum, level, rate, chance);
            for (std::size_t i = 0; i < hit.size(); ++i) {
                left[frame + i] += (1.0 - pan) * hit[i];
                right[frame + i] += (1.0 + pan) * hit[i];
            }
            all.push_back({.frame = frame, .level_db = db, .until = frame});
        }
    }
    if (pattern.room > 0.0) {
        // Echoes that get denser and duller: a small room.
        for (auto* channel : {&left, &right}) {
            for (const double ms : {23.7, 31.3, 41.1, 53.9}) {
                const auto delay = static_cast<std::size_t>(ms * 0.001 * rate);
                double dull = 0.0;
                std::vector<double> wet(length);
                for (std::size_t i = delay; i < length; ++i) {
                    dull += 0.4 * ((*channel)[i - delay] + 0.6 * wet[i - delay] - dull);
                    wet[i] = dull;
                }
                for (std::size_t i = 0; i < length; ++i) {
                    (*channel)[i] += pattern.room * wet[i];
                }
            }
        }
    }
    if (pattern.under > 0.0) {
        for (std::size_t i = 0; i < length; ++i) {
            const double t = static_cast<double>(i) / rate;
            const double swell = 0.6 + 0.4 * std::sin(two_pi * 0.2 * t);
            double pad = 0.0;
            for (const double hz : {220.0, 277.2, 329.6, 440.7}) {
                pad += 0.25 * std::sin(two_pi * hz * t) + 0.08 * std::sin(two_pi * 3.0 * hz * t);
            }
            const double bass = std::sin(two_pi * 55.0 * t);
            const double sound = pattern.under * (swell * pad + bass);
            left[i] += sound;
            right[i] += sound;
        }
    }
    // What sounds within 10 ms is heard as one hit.
    std::ranges::sort(all, {}, &DrumHit::frame);
    for (const DrumHit& hit : all) {
        if (!loop.hits.empty()
            && static_cast<double>(hit.frame - loop.hits.back().frame) < 0.01 * rate) {
            loop.hits.back().level_db = std::max(loop.hits.back().level_db, hit.level_db);
            loop.hits.back().until = hit.frame;
        } else {
            loop.hits.push_back(hit);
        }
    }
    for (const auto* channel : {&left, &right}) {
        std::vector<float>& out = loop.channels.emplace_back(length);
        std::ranges::transform(*channel, out.begin(),
                               [](double sample) { return static_cast<float>(sample); });
    }
    return loop;
}

} // namespace

std::vector<DrumLoop> drum_loops()
{
    using enum Drum;
    const std::vector<Pattern> patterns{
        {"four on the floor", 124.0,
         {{kick, "9...9...9...9..."}, {clap, "....8.......8..."}, {open_hat, "..7...7...7...7."},
          {closed_hat, "5.4.5.4.5.4.5.4."}}},
        {"boom bap", 88.0,
         {{kick, "9......7..9....."}, {snare, "....9..4....9..3"},
          {closed_hat, "7.5.7.5.7.5.7.55"}}, 0.25, 3.0},
        {"drum and bass", 174.0,
         {{kick, "9.........9....."}, {snare, "....9..3.4..9..."},
          {closed_hat, "6.6.6.6.6.6.6.6."}}},
        {"trap", 70.0,
         {{kick, "9.....8...9....."}, {snare, "........9......."},
          {closed_hat, "6464646466666464"}}},
        {"tom fill", 110.0,
         {{kick, "9.......9......."}, {snare, "....9..........."}, {tom, "........8.7.8787"},
          {shaker, "6.5.6.5.6.5.6.5."}}, 0.0, 4.0},
        {"by hand in a room", 96.0,
         {{kick, "9.....7.9......."}, {snare, "....9.3.....9..4"},
          {closed_hat, "7.4.6.4.7.4.6.4."}}, 0.1, 5.0, 0.18},
        {"over a bass and a pad", 118.0,
         {{kick, "9...9...9...9..."}, {snare, "....9.......9..."},
          {closed_hat, "7575757575757575"}}, 0.0, 0.0, 0.0, 0.08},
        {"sticks and shaker", 104.0,
         {{rim, "9..7..9...7.9..."}, {shaker, "8686868686868686"}, {kick, "9.......9......."}},
         0.18, 2.0},
        {"quiet hits between", 100.0,
         {{kick, "9.......9......."}, {snare, "..2.9.23..2.9.32"}, {closed_hat, "4...4...4...4..."}}},
    };
    std::vector<DrumLoop> loops;
    std::uint32_t seed = 1;
    for (const Pattern& pattern : patterns) {
        for (const std::uint32_t rate : {44'100U, 48'000U, 96'000U}) {
            loops.push_back(play(pattern, rate, rate == 48'000U ? 8 : 4, ++seed));
        }
    }
    return loops;
}

} // namespace evenflow::test
