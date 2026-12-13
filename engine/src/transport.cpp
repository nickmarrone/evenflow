// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/transport.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {

namespace {

// Further off the incoming clock than this, in seconds, the transport catches up
// or waits, until it is as close as `close`.
constexpr double too_far = 0.001;
constexpr double close = 0.0001;
// It makes up what it is off in about this time, in seconds, playing no more than
// so much faster or slower.
constexpr double make_up_seconds = 0.25;
constexpr double most_change = 0.1;

// `ticks` to the nearest whole number of clocks.
Tick nearest_clocks(double ticks) noexcept EVENFLOW_REALTIME
{
    constexpr auto per_clock = static_cast<double>(IncomingClock::ticks_per_clock);
    return static_cast<Tick>(std::round(ticks / per_clock)) * IncomingClock::ticks_per_clock;
}

} // namespace

bool Transport::play() noexcept
{
    return commands_.try_push(Command::play);
}

bool Transport::play_for_launch() noexcept
{
    return commands_.try_push(Command::play_for_launch);
}

bool Transport::stop() noexcept
{
    return commands_.try_push(Command::stop);
}

void Transport::set_tempo(Tempo tempo) noexcept
{
    requested_tempo_.store(tempo.hundredths_of_bpm(), std::memory_order_relaxed);
}

TransportState Transport::state() const noexcept
{
    return TransportState{
        .playing = published_playing_.load(std::memory_order_relaxed),
        .tick = published_tick_.load(std::memory_order_relaxed),
        .tempo = Tempo::from_hundredths_of_bpm(published_tempo_.load(std::memory_order_relaxed)),
        .clock_lost = published_clock_lost_.load(std::memory_order_relaxed),
    };
}

void Transport::prepare(std::uint32_t sample_rate) noexcept
{
    const TickRate rate(sample_rate, rate_.tempo());
    // The same fraction of a tick over the new denominator, rounded down.
    position_.fraction =
        position_.fraction * rate.fraction_denominator() / rate_.fraction_denominator();
    rate_ = rate;
    // Another device brings another clock.
    in_time_ = false;
    launch_waits_ = false;
    clock_lost_ = false;
    publish(rate_.tempo());
}

TransportBlock Transport::process(std::uint32_t frames, const IncomingClock* clock) noexcept
    EVENFLOW_REALTIME
{
    events_ = {};
    const std::optional<Tempo> followed = clock != nullptr ? clock->tempo() : std::nullopt;
    const Tempo tempo = followed.value_or(
        Tempo::from_hundredths_of_bpm(requested_tempo_.load(std::memory_order_relaxed)));
    rate_ = TickRate(rate_.sample_rate(), tempo);

    while (const auto command = commands_.try_pop()) {
        apply(*command, clock);
    }
    if (clock != nullptr) {
        obey(*clock);
    }
    if (playing_ || clock == nullptr) {
        launch_waits_ = false;
    } else if (launch_waits_ && clock->running()) {
        start_playing(clock);
    }
    rate_ = TickRate(rate_.sample_rate(), keep_in_time(clock, tempo, frames));

    const TickPosition start = position_;
    const Tick first_tick = next_tick_;
    events_.starts = playing_ && starts_;
    events_.launches_wait = launch_waits_;
    if (playing_ && frames > 0) {
        // The block holds every tick up to and including its last sample's.
        next_tick_ = rate_.advance(start, frames - 1).tick + 1;
        position_ = rate_.advance(start, frames);
        starts_ = false;
    }
    publish(tempo);
    return TransportBlock(playing_, start, rate_, frames, first_tick, next_tick_, events_);
}

void Transport::apply(Command command, const IncomingClock* clock) noexcept EVENFLOW_REALTIME
{
    switch (command) {
    case Command::play:
        start_playing(clock);
        break;
    case Command::play_for_launch:
        if (clock == nullptr) {
            start_playing(clock);
        } else {
            launch_waits_ = !playing_;
        }
        break;
    case Command::stop:
        launch_waits_ = false;
        if (playing_) {
            halt();
        } else {
            place({});
        }
        break;
    }
}

void Transport::start_playing(const IncomingClock* clock) noexcept EVENFLOW_REALTIME
{
    launch_waits_ = false;
    if (playing_) {
        return;
    }
    playing_ = true;
    starts_ = true;
    in_time_ = false;
    if (clock == nullptr || !clock->running()) {
        return;
    }
    if (const auto source = clock->position()) {
        const double whole = std::floor(source->after);
        const std::int64_t denominator = rate_.fraction_denominator();
        place({.tick = source->tick + static_cast<Tick>(whole),
               .fraction = std::min(static_cast<std::int64_t>((source->after - whole)
                                                              * static_cast<double>(denominator)),
                                    denominator - 1)});
        in_time_ = true;
        apart_ = 0;
    }
}

void Transport::halt() noexcept EVENFLOW_REALTIME
{
    events_.halts = events_.halts || playing_;
    playing_ = false;
}

void Transport::place(TickPosition position) noexcept EVENFLOW_REALTIME
{
    position_ = position;
    next_tick_ = position.tick + (position.fraction > 0 ? 1 : 0);
}

void Transport::obey(const IncomingClock& clock) noexcept EVENFLOW_REALTIME
{
    if (clock.stops()) {
        halt();
    }
    if (const auto tick = clock.places(); tick && !playing_) {
        place({.tick = *tick});
    }
    if (const auto start = clock.starts()) {
        halt();
        playing_ = true;
        starts_ = true;
        events_.lead_in = start->frame;
        position_ = rate_.before(start->tick, start->frame);
        next_tick_ = start->tick;
        in_time_ = true;
        apart_ = 0;
        catching_up_ = false;
    } else if (clock.moves() && playing_) {
        if (const auto source = clock.position()) {
            events_.moved = nearest_clocks(behind(*source));
            position_.tick += events_.moved;
            next_tick_ += events_.moved;
            starts_ = true;
            in_time_ = true;
            apart_ = 0;
        }
    }
}

double Transport::behind(const IncomingClock::Position& source) const noexcept EVENFLOW_REALTIME
{
    return static_cast<double>(source.tick - position_.tick) + source.after
           - static_cast<double>(position_.fraction)
                 / static_cast<double>(rate_.fraction_denominator());
}

Tempo Transport::keep_in_time(const IncomingClock* clock, Tempo tempo,
                              std::uint32_t frames) noexcept EVENFLOW_REALTIME
{
    if (!playing_ || clock == nullptr) {
        in_time_ = false;
        clock_lost_ = false;
        return tempo;
    }
    if (!clock->arriving()) {
        // It plays on at the last tempo (SYNC-13).
        events_.loses_clock = in_time_;
        clock_lost_ = clock_lost_ || in_time_;
        in_time_ = false;
        return tempo;
    }
    clock_lost_ = false;
    const auto source = clock->position();
    if (!source) {
        return tempo;
    }
    double ticks = behind(*source);
    if (!in_time_) {
        apart_ = -nearest_clocks(ticks);
        in_time_ = true;
        catching_up_ = false;
    }
    ticks += static_cast<double>(apart_);
    const double rate = rate_.sample_rate();
    const double seconds = ticks / (rate_.ticks_per_sample() * rate);
    catching_up_ = std::abs(seconds) > (catching_up_ ? close : too_far);
    if (!catching_up_) {
        return tempo;
    }
    // A long block does not go past what it makes up.
    const double within = std::max(make_up_seconds, static_cast<double>(frames) / rate);
    return Tempo::from_bpm(tempo.bpm()
                           * (1.0 + std::clamp(seconds / within, -most_change, most_change)));
}

void Transport::publish(Tempo tempo) noexcept EVENFLOW_REALTIME
{
    published_playing_.store(playing_, std::memory_order_relaxed);
    published_clock_lost_.store(clock_lost_, std::memory_order_relaxed);
    published_tick_.store(std::max<Tick>(position_.tick, 0), std::memory_order_relaxed);
    published_tempo_.store(tempo.hundredths_of_bpm(), std::memory_order_relaxed);
}

} // namespace evenflow::engine
