// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_random.hpp>

#include <evenflow/engine/cv_level.hpp>

#include "cv_settings.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>

namespace evenflow::engine {

namespace {

constexpr auto ports_in = detail::cv_ports<CvRandom::inputs>(
    std::array<std::size_t, 3>{CvRandom::algorithm, CvRandom::synced, CvRandom::length},
    std::array<std::size_t, 1>{CvRandom::reset}, std::array<std::size_t, 1>{CvRandom::draw});

constexpr std::size_t own_settings = CvRandom::density + 1;
static_assert(own_settings + detail::first_own_setting == RandomSetting::gate);

// Spread out, so that no two seeds, sequences or kinds meet.
constexpr std::uint64_t sequence_spread = 0x9e3779b97f4a7c15U;
constexpr std::uint64_t kind_spread = 0xd1342543de82ef95U;

// Turbulence's drift and the three on top of it, whose kinds of values are their numbers.
constexpr std::size_t layers = 4;
constexpr std::uint64_t held_kind = 16;
constexpr std::uint64_t walk_kind = 17;
constexpr std::uint64_t start_kind = 18;
constexpr std::uint64_t bell_kind = 19; // and the two after it
constexpr std::uint64_t shuffle_kind = 22;
constexpr std::uint64_t pattern_kind = 23;
constexpr std::uint64_t changed_kind = 24;
constexpr std::uint64_t change_kind = 25;
constexpr std::uint64_t burst_kind = 26;
constexpr std::uint64_t density_kind = 27;
constexpr std::uint64_t orbit_kind = 28;

constexpr std::int64_t jumps_in_a_burst = 8;
// Chaos goes about once round in a step, in so many straight lines.
constexpr std::int64_t parts_of_a_circle = 64;

// The part of a step that the place is in.
std::int64_t part_of(double phase, std::int64_t parts) noexcept EVENFLOW_REALTIME
{
    return std::clamp<std::int64_t>(
        static_cast<std::int64_t>(phase * static_cast<double>(parts)), 0, parts - 1);
}

// The Lorenz system, by the classic Runge-Kutta method, on by one part of a circle, which takes
// it about 0.75 of its time.
template <typename Point>
Point circled(const Point& at) noexcept EVENFLOW_REALTIME
{
    constexpr double by = 0.75 / static_cast<double>(parts_of_a_circle);
    const auto way = [](const Point& p) noexcept EVENFLOW_REALTIME {
        return Point{10.0 * (p.y - p.x), p.x * (28.0 - p.z) - p.y, p.x * p.y - 8.0 / 3.0 * p.z};
    };
    const auto on = [](const Point& p, const Point& along, double times) noexcept
                        EVENFLOW_REALTIME {
        return Point{p.x + times * along.x, p.y + times * along.y, p.z + times * along.z};
    };
    const Point a = way(at);
    const Point b = way(on(at, a, 0.5 * by));
    const Point c = way(on(at, b, 0.5 * by));
    const Point d = way(on(at, c, by));
    return on(on(on(on(at, a, by / 6.0), b, by / 3.0), c, by / 3.0), d, by / 6.0);
}
constexpr double orbit_reaches = 20.0; // to either side

// How probable a chance from -1 to +1 is, from 0 to 1.
double chance_of(double drawn) noexcept EVENFLOW_REALTIME
{
    return 0.5 * (drawn + 1.0);
}

// From 0 to 1 without a corner at either end.
double eased(double into) noexcept EVENFLOW_REALTIME
{
    return into * into * (3.0 - 2.0 * into);
}

// What would pass an end is turned back from it (RND-4).
double turned_back(double value) noexcept EVENFLOW_REALTIME
{
    if (value > 1.0) {
        return 2.0 - value;
    }
    return value < -1.0 ? -2.0 - value : value;
}

} // namespace

CvRandom::CvRandom(const RandomModulator& random, std::uint64_t seed, CvRange range)
    : seed_(seed ^ (static_cast<std::uint64_t>(random.sequence) * sequence_spread)), range_(range)
{
}

std::vector<double> CvRandom::settings_of(const RandomModulator& random, double level_at,
                                          double bias_at)
{
    std::vector<double> all(inputs, 0.0);
    detail::put_settings(random, own_settings, all);
    all[level] = level_at;
    all[bias] = 0.5 * (bias_at + 1.0);
    return all;
}

CvPorts CvRandom::ports() const noexcept
{
    return {.inputs = ports_in, .outputs = {&range_, 1}};
}

void CvRandom::prepare(double sample_rate, std::size_t /*max_frames*/)
{
    sample_rate_ = sample_rate;
    trail_.prepare(sample_rate);
}

double CvRandom::value(std::uint64_t kind, std::uint64_t place) const noexcept EVENFLOW_REALTIME
{
    return random_value(seed_ ^ drawn_ ^ (kind * kind_spread), place);
}

double CvRandom::drift(const CvCycle& place, std::size_t layer) const noexcept EVENFLOW_REALTIME
{
    // Each layer is twice as fast as the one before.
    const auto times = std::uint64_t{1} << layer;
    const double along = place.phase * static_cast<double>(times);
    const double whole = std::min(std::floor(along), static_cast<double>(times - 1));
    const std::uint64_t step = static_cast<std::uint64_t>(place.cycle) * times
                               + static_cast<std::uint64_t>(whole);
    const double from = value(layer, step);
    return from + (value(layer, step + 1) - from) * eased(along - whole);
}

void CvRandom::walk_on(const RandomModulator& random, std::int64_t step) noexcept EVENFLOW_REALTIME
{
    if (walk_.started && walk_.step == step) {
        return;
    }
    const auto place = static_cast<std::uint64_t>(step);
    walk_.from = walk_.started ? walk_.to : value(start_kind, place);
    // The step size is a part of the whole range, which is 2.
    walk_.to =
        turned_back(walk_.from + 2.0 * random.step_size * value(walk_kind, place + 1));
    walk_.started = true;
    walk_.step = step;
}

// One of so many values over the whole range, each once in every round of them, and never the same
// twice on end. A place in the song has the same one always (RND-6).
double CvRandom::shuffled(int count, std::int64_t step) const noexcept EVENFLOW_REALTIME
{
    const auto many = static_cast<std::uint64_t>(std::max(2, count));
    const auto place = static_cast<std::uint64_t>(std::max<std::int64_t>(0, step));
    std::array<std::uint8_t, RandomModulator::max_values> order{};
    const auto deal = [&](std::uint64_t round) noexcept EVENFLOW_REALTIME {
        for (std::uint64_t n = 0; n < many; ++n) {
            order[n] = static_cast<std::uint8_t>(n);
        }
        for (std::uint64_t n = many - 1; n > 0; --n) {
            const double drawn =
                chance_of(value(shuffle_kind, round * RandomModulator::max_values + n));
            const auto other = static_cast<std::uint64_t>(drawn * static_cast<double>(n + 1));
            std::swap(order[n], order[std::min(other, n)]);
        }
    };
    // Two have only one order that never repeats a value.
    const std::uint64_t round = many == 2 ? 0 : place / many;
    std::uint8_t last = RandomModulator::max_values;
    if (round > 0) {
        deal(round - 1);
        last = order[many - 1];
    }
    deal(round);
    if (order[0] == last) {
        std::swap(order[0], order[1]); // of three or more, the last stays
    }
    return -1.0 + 2.0 * static_cast<double>(order[place % many]) / static_cast<double>(many - 1);
}

void CvRandom::step_on(const RandomModulator& random, std::int64_t step) noexcept EVENFLOW_REALTIME
{
    if (stepped_.known && stepped_.step == step) {
        return;
    }
    const bool follows = stepped_.known;
    const auto place = static_cast<std::uint64_t>(step);
    double next = stepped_.to;
    stepped_.bursts = false;
    if (random.algorithm == RandomAlgorithm::shuffle) {
        next = shuffled(random.values, step);
    } else if (random.algorithm == RandomAlgorithm::loop) {
        if (!pattern_.known) {
            pattern_ = {.known = true};
            for (std::size_t n = 0; n < pattern_.values.size(); ++n) {
                pattern_.values[n] = value(pattern_kind, n);
            }
        }
        // By its turns and not its place, so that it also changes where the song goes round.
        double& mine = pattern_.values[place % static_cast<std::uint64_t>(random.values)];
        if (chance_of(value(change_kind, pattern_.turns)) < random.change) {
            mine = value(changed_kind, pattern_.turns);
        }
        ++pattern_.turns;
        next = mine;
    } else {
        stepped_.bursts = chance_of(value(density_kind, place)) < random.density;
        if (stepped_.bursts) {
            next = value(burst_kind, place * jumps_in_a_burst + jumps_in_a_burst - 1);
        } else if (!follows) {
            next = value(start_kind, place);
        }
    }
    stepped_.from = follows ? stepped_.to : next;
    stepped_.to = next;
    stepped_.known = true;
    stepped_.step = step;
}

void CvRandom::circle_on(const CvCycle& place) noexcept EVENFLOW_REALTIME
{
    const std::int64_t part =
        place.cycle * parts_of_a_circle + part_of(place.phase, parts_of_a_circle);
    if (!orbit_.known) {
        const double side = value(orbit_kind, 0);
        orbit_.from = {side < 0.0 ? side - 8.0 : side + 8.0, 8.0 * value(orbit_kind, 1),
                       25.0 + 5.0 * value(orbit_kind, 2)};
        for (std::int64_t n = 0; n < 2 * parts_of_a_circle; ++n) { // onto its way
            orbit_.from = circled(orbit_.from);
        }
        orbit_.to = circled(orbit_.from);
        orbit_.known = true;
        orbit_.part = part;
    }
    // From another place in the song it goes on from where it is.
    if (part < orbit_.part || part - orbit_.part > parts_of_a_circle) {
        orbit_.part = part;
    }
    for (; orbit_.part < part; ++orbit_.part) {
        orbit_.from = orbit_.to;
        orbit_.to = circled(orbit_.to);
    }
}

double CvRandom::at(const RandomModulator& random, const CvCycle& place) const noexcept
    EVENFLOW_REALTIME
{
    switch (random.algorithm) {
    case RandomAlgorithm::drift: break;
    case RandomAlgorithm::wander:
        return walk_.from + (walk_.to - walk_.from) * eased(place.phase);
    case RandomAlgorithm::turbulence: {
        double sum = 0.0;
        double strength = 1.0;
        double whole = 0.0;
        for (std::size_t layer = 0; layer < layers; ++layer) {
            sum += strength * drift(place, layer);
            whole += strength;
            strength *= 0.5;
        }
        return sum / whole;
    }
    case RandomAlgorithm::shuffle:
    case RandomAlgorithm::loop:
        return place.phase < random.glide
                   ? stepped_.from + (stepped_.to - stepped_.from) * place.phase / random.glide
                   : stepped_.to;
    case RandomAlgorithm::bursts:
        return !stepped_.bursts
                   ? stepped_.to
                   : value(burst_kind, static_cast<std::uint64_t>(
                                           stepped_.step * jumps_in_a_burst
                                           + part_of(place.phase, jumps_in_a_burst)));
    case RandomAlgorithm::chaos: {
        const double along =
            place.phase * static_cast<double>(parts_of_a_circle)
            + static_cast<double>(place.cycle * parts_of_a_circle - orbit_.part);
        const double x =
            orbit_.from.x + (orbit_.to.x - orbit_.from.x) * std::clamp(along, 0.0, 1.0);
        return std::clamp(x / orbit_reaches, -1.0, 1.0);
    }
    case RandomAlgorithm::hold:
    case RandomAlgorithm::bell: {
        const auto of_step = [&](std::uint64_t n) noexcept EVENFLOW_REALTIME {
            return random.algorithm == RandomAlgorithm::hold
                       ? value(held_kind, n)
                       : (value(bell_kind, n) + value(bell_kind + 1, n) + value(bell_kind + 2, n))
                             / 3.0;
        };
        const auto step = static_cast<std::uint64_t>(place.cycle);
        const double held = of_step(step);
        // The very first step has nothing before it to come from.
        if (step == 0 || !(place.phase < random.glide)) {
            return held;
        }
        const double before = of_step(step - 1);
        return before + (held - before) * place.phase / random.glide;
    }
    }
    return drift(place, 0);
}

void CvRandom::run(CvStretch& stretch) noexcept EVENFLOW_REALTIME
{
    const RandomModulator& random = detail::settings_from(stretch, own_settings, settings_);
    const ModulationTime& time = stretch.time();
    trail_.move(stretch.elapsed());
    place_.move(pace_ * static_cast<double>(stretch.elapsed()));

    const bool wanders = random.algorithm == RandomAlgorithm::wander;
    const std::uint64_t drawn_before = drawn_;
    bool jumps = started_ && random.algorithm != before_;
    bool anew = false; // as when the Project is played again (RND-5)
    if (random.synced) {
        const CvCycle there = CvCycle::in_song(random.length, time);
        anew = time.starts;
        jumps = jumps || (started_ && !anew && place_.is_off(there));
        place_ = there;
    } else if (stretch.in(reset).rose) {
        anew = true;
        const double drawn = stretch.in(draw).from;
        drawn_ = drawn == 0.0 ? 0 : std::bit_cast<std::uint64_t>(drawn);
        place_ = {};
    }
    const bool by_turns = random.algorithm == RandomAlgorithm::shuffle
                          || random.algorithm == RandomAlgorithm::loop
                          || random.algorithm == RandomAlgorithm::bursts;
    const CvCycle here = place_.after(CvCycle::ahead);
    if (anew) {
        walk_ = {};
        stepped_ = {};
        orbit_ = {};
        // A gate starts the pattern of a Loop from its first value and leaves it as it has become.
        if (random.synced || drawn_ != drawn_before) {
            pattern_ = {};
        }
        trail_.forget();
        jumps = false;
    } else if (jumps && wanders) {
        // It goes on from there, once this step is over (RND-6).
        walk_ = {.started = true, .step = here.cycle, .from = trail_.now(), .to = trail_.now()};
        trail_.forget();
    }
    if (random.algorithm != before_ || reseeded_) {
        stepped_.known = false;
        pattern_.known = pattern_.known && !reseeded_;
        orbit_.known = orbit_.known && !reseeded_;
    }
    if (wanders) {
        walk_on(random, here.cycle);
    } else if (by_turns) {
        step_on(random, here.cycle);
    } else if (random.algorithm == RandomAlgorithm::chaos) {
        circle_on(here);
    }
    const double from = at(random, here);
    if ((jumps || (started_ && !anew && reseeded_)) && !wanders) {
        trail_.leave(from);
    }
    reseeded_ = false;

    // Synced, it stands still with the song.
    pace_ = !random.synced ? random.rate_hz / sample_rate_
            : time.playing ? time.ticks_per_frame
                                 / static_cast<double>(random.length.ticks(time.ticks_per_bar))
                           : 0.0;
    const auto next_part = [&](std::int64_t parts) noexcept EVENFLOW_REALTIME {
        return static_cast<double>(part_of(here.phase, parts) + 1) / static_cast<double>(parts);
    };
    const double corner =
        (moves_in_steps(random.algorithm) && here.phase < random.glide          ? random.glide
         : random.algorithm == RandomAlgorithm::chaos                  ? next_part(parts_of_a_circle)
         : random.algorithm == RandomAlgorithm::bursts && stepped_.bursts ? next_part(jumps_in_a_burst)
                                                                       : 1.0)
        - here.phase;
    CvCycle::cut_at(stretch, corner, pace_);
    trail_.cut(stretch);
    const RandomModulator& end = detail::settings_to(stretch, own_settings, settings_);
    if (!random.synced) {
        pace_ = 0.5 * (random.rate_hz + end.rate_hz) / sample_rate_;
    }
    const CvTrail::Ends ends = trail_.plan(
        stretch.length(), from, at(end, here.after(CvCycle::way(stretch, corner, pace_))));

    const CvReading by = stretch.in(level);
    const CvReading shift = stretch.in(bias);
    stretch.out(0, cv_levelled(ends.from, by.from, shift.from, range_,
                            CvMakes::both_ways),
                cv_levelled(ends.to, by.to, shift.to, range_,
                            CvMakes::both_ways));
    before_ = random.algorithm;
    started_ = true;
}

void CvRandom::take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME
{
    const auto& was = static_cast<const CvRandom&>(previous);
    started_ = was.started_;
    drawn_ = was.drawn_;
    reseeded_ = was.reseeded_ || was.seed_ != seed_;
    before_ = was.before_;
    place_ = was.place_;
    pace_ = was.pace_;
    walk_ = was.walk_;
    stepped_ = was.stepped_;
    pattern_ = was.pattern_;
    orbit_ = was.orbit_;
    trail_ = was.trail_;
}

} // namespace evenflow::engine
