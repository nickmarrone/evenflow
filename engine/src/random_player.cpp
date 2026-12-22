// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/random_player.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {
namespace {

// Spread out, so that no two seeds, sequences, notes or kinds meet.
constexpr std::uint64_t sequence_spread = 0x9e3779b97f4a7c15U;
constexpr std::uint64_t kind_spread = 0xd1342543de82ef95U;

// The kinds of values, after the layers'.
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

std::uint64_t place_of(std::int64_t played) noexcept EVENFLOW_REALTIME
{
    return static_cast<std::uint64_t>(std::max<std::int64_t>(played, 0));
}

} // namespace

RandomPlayer::RandomPlayer(const RandomModulator& random, Tick ticks_per_bar,
                           std::uint64_t seed) noexcept
    : random_(random),
      seed_(seed ^ (static_cast<std::uint64_t>(random.sequence) * sequence_spread)),
      ticks_per_bar_(ticks_per_bar)
{
}

void RandomPlayer::start_block(const ModulationTime& time, std::size_t ramp_frames) noexcept
    EVENFLOW_REALTIME
{
    time_ = time;
    ticks_per_bar_ = time.ticks_per_bar;
    ramp_frames_ = ramp_frames;
    set_step();
    if (time.starts) {
        // From the start, as when the Project is played again (RND-5).
        running_ = {.note = running_.note};
    }
    if (random_.synced) {
        follow(time);
    }
    running_.leaving.set_target(0.0, ramp_frames);
}

void RandomPlayer::set_step() noexcept EVENFLOW_REALTIME
{
    if (random_.synced) {
        // It stands still with the transport.
        step_ = time_.playing ? time_.ticks_per_frame
                                    / static_cast<double>(random_.length.ticks(ticks_per_bar_))
                              : 0.0;
    } else {
        step_ = random_.rate_hz * time_.seconds_per_frame;
    }
}

void RandomPlayer::follow(const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    // A little ahead, so that rounding never makes a step a frame late.
    constexpr double ahead = 1.0e-9;
    constexpr double same = 1.0e-6;
    const std::int64_t played = running_.played;
    const double into = running_.into;
    const Tick length = random_.length.ticks(ticks_per_bar_);
    const Tick tick = std::max<Tick>(time.counted(random_.length.bars > 0), 0);
    running_.played = tick / length;
    running_.into =
        (static_cast<double>(tick % length) + time.into_tick) / static_cast<double>(length) + ahead;
    wrap();
    // Not where it was going: an edit put it there, or the transport moved.
    const double moved =
        static_cast<double>(running_.played - played) + (running_.into - into);
    if (running_.started && std::abs(moved) > same) {
        if (random_.character == RandomCharacter::wander) {
            stand_at(running_.output); // RND-6: it goes on from there
        } else {
            leave();
        }
    }
}

void RandomPlayer::wrap() noexcept EVENFLOW_REALTIME
{
    const double ended = std::floor(running_.into);
    running_.into -= ended;
    running_.played += static_cast<std::int64_t>(ended);
}

void RandomPlayer::leave() noexcept EVENFLOW_REALTIME
{
    running_.left_at = running_.output;
    running_.leaving = {};
    running_.leaving.set_target(1.0, 0);
}

void RandomPlayer::stand_at(double value) noexcept EVENFLOW_REALTIME
{
    running_.walking = true;
    running_.walk_step = running_.played;
    running_.walk_from = running_.walk_to = value;
    running_.leaving = {};
}

std::uint64_t RandomPlayer::series(std::uint64_t kind) const noexcept EVENFLOW_REALTIME
{
    return seed_ ^ running_.note ^ (kind * kind_spread);
}

double RandomPlayer::drift(std::size_t layer) noexcept EVENFLOW_REALTIME
{
    // Each layer is twice as fast as the one before.
    const auto times = std::uint64_t{1} << layer;
    const double along = running_.into * static_cast<double>(times);
    const double whole = std::min(std::floor(along), static_cast<double>(times - 1));
    const std::uint64_t place =
        place_of(running_.played) * times + static_cast<std::uint64_t>(whole);
    Between& between = between_[layer];
    if (!between.known || between.place != place) {
        between = {.place = place,
                   .known = true,
                   .from = random_value(series(layer), place),
                   .to = random_value(series(layer), place + 1)};
    }
    return between.from + (between.to - between.from) * eased(along - whole);
}

double RandomPlayer::wander() noexcept EVENFLOW_REALTIME
{
    Running& now = running_;
    const auto next_value = [&]() noexcept EVENFLOW_REALTIME {
        // The step size is a part of the whole range, which is 2.
        return turned_back(now.walk_from
                           + 2.0 * random_.step_size
                                 * random_value(series(walk_kind), place_of(now.walk_step) + 1));
    };
    if (!now.walking) {
        now.walking = true;
        now.walk_step = now.played;
        now.walk_from = random_value(series(start_kind), place_of(now.played));
        now.walk_to = next_value();
    } else if (now.played > now.walk_step) {
        now.walk_step = now.played;
        now.walk_from = now.walk_to;
        now.walk_to = next_value();
    }
    // Where rounding puts it at the end of the step before, it has only just begun
    // this one.
    const double into = now.played < now.walk_step ? 0.0 : now.into;
    return now.walk_from + (now.walk_to - now.walk_from) * eased(into);
}

double RandomPlayer::held() const noexcept EVENFLOW_REALTIME
{
    const std::uint64_t place = place_of(running_.played);
    const double value = random_value(series(held_kind), place);
    // The very first step has nothing before it to come from.
    if (place == 0 || !(running_.into < random_.glide)) {
        return value;
    }
    const double before = random_value(series(held_kind), place - 1);
    return before + (value - before) * running_.into / random_.glide;
}

double RandomPlayer::value() noexcept EVENFLOW_REALTIME
{
    switch (random_.character) {
    case RandomCharacter::drift: break;
    case RandomCharacter::wander: return wander();
    case RandomCharacter::turbulence: {
        double sum = 0.0;
        double strength = 1.0;
        double whole = 0.0;
        for (std::size_t layer = 0; layer < layers; ++layer) {
            sum += strength * drift(layer);
            whole += strength;
            strength *= 0.5;
        }
        return sum / whole;
    }
    case RandomCharacter::hold: return held();
    }
    return drift(0);
}

double RandomPlayer::next() noexcept EVENFLOW_REALTIME
{
    const double going_to = value();
    Running& now = running_;
    now.started = true;
    now.output = going_to + now.leaving.next() * (now.left_at - going_to);
    now.into += step_;
    wrap();
    return now.output;
}

void RandomPlayer::run(std::span<double> outputs) noexcept EVENFLOW_REALTIME
{
    for (double& output : outputs) {
        output = next();
    }
}

void RandomPlayer::change(const RandomModulator& random) noexcept EVENFLOW_REALTIME
{
    if (random == random_) {
        return;
    }
    const bool moves_otherwise = random.character != random_.character;
    const bool glides_otherwise = random.glide != random_.glide;
    random_ = random;
    set_step();
    if (!running_.started) {
        return;
    }
    if (moves_otherwise && random_.character == RandomCharacter::wander) {
        stand_at(running_.output);
    } else if (moves_otherwise
               || (glides_otherwise && random_.character == RandomCharacter::hold)) {
        leave();
        running_.leaving.set_target(0.0, ramp_frames_);
    }
}

void RandomPlayer::retrigger() noexcept EVENFLOW_REALTIME
{
    if (!random_.synced) {
        running_ = {.note = running_.note};
    }
}

void RandomPlayer::restart(std::uint64_t note) noexcept EVENFLOW_REALTIME
{
    running_ = {.note = note};
    between_ = {};
}

void RandomPlayer::take_over_from(const RandomPlayer& previous) noexcept EVENFLOW_REALTIME
{
    const RandomModulator& before = previous.random_;
    running_ = previous.running_;
    if (!running_.started) {
        return;
    }
    if (random_.character == RandomCharacter::wander) {
        // A new sequence or Step Size is heard from its next step on.
        if (before.character != random_.character) {
            stand_at(running_.output);
        }
    } else if (random_.character != before.character || random_.glide != before.glide
               || random_.synced != before.synced || seed_ != previous.seed_) {
        leave();
    }
}

} // namespace evenflow::engine
