// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_random.hpp>

#include <evenflow/engine/cv_level.hpp>

#include "cv_settings.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace evenflow::engine {

namespace {

constexpr auto ports_in = detail::cv_ports<CvRandom::inputs>(
    std::array<std::size_t, 3>{CvRandom::character, CvRandom::synced, CvRandom::length},
    std::array<std::size_t, 1>{CvRandom::reset}, std::array<std::size_t, 1>{CvRandom::draw});

constexpr std::size_t own_settings = CvRandom::step_size + 1;
static_assert(own_settings + detail::first_own_setting == RandomSetting::count);

// Spread out, so that no two seeds, sequences or kinds meet.
constexpr std::uint64_t sequence_spread = 0x9e3779b97f4a7c15U;
constexpr std::uint64_t kind_spread = 0xd1342543de82ef95U;

// Turbulence's drift and the three on top of it, whose kinds of values are their numbers.
constexpr std::size_t layers = 4;
constexpr std::uint64_t held_kind = 16;
constexpr std::uint64_t walk_kind = 17;
constexpr std::uint64_t start_kind = 18;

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

double CvRandom::at(const RandomModulator& random, const CvCycle& place) const noexcept
    EVENFLOW_REALTIME
{
    switch (random.character) {
    case RandomCharacter::drift: break;
    case RandomCharacter::wander:
        return walk_.from + (walk_.to - walk_.from) * eased(place.phase);
    case RandomCharacter::turbulence: {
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
    case RandomCharacter::hold: {
        const auto step = static_cast<std::uint64_t>(place.cycle);
        const double held = value(held_kind, step);
        // The very first step has nothing before it to come from.
        if (step == 0 || !(place.phase < random.glide)) {
            return held;
        }
        const double before = value(held_kind, step - 1);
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

    const bool wanders = random.character == RandomCharacter::wander;
    bool jumps = started_ && random.character != before_;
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
    const CvCycle here = place_.after(CvCycle::ahead);
    if (anew) {
        walk_ = {};
        trail_.forget();
        jumps = false;
    } else if (jumps && wanders) {
        // It goes on from there, once this step is over (RND-6).
        walk_ = {.started = true, .step = here.cycle, .from = trail_.now(), .to = trail_.now()};
        trail_.forget();
    }
    if (wanders) {
        walk_on(random, here.cycle);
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
    const bool glides = random.character == RandomCharacter::hold && here.phase < random.glide;
    const double corner = (glides ? random.glide : 1.0) - here.phase;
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
    before_ = random.character;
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
    trail_ = was.trail_;
}

} // namespace evenflow::engine
