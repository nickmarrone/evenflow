// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/transport.hpp>

namespace evenflow::engine {

bool Transport::play() noexcept
{
    return commands_.try_push(Command::play);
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
    };
}

void Transport::prepare(std::uint32_t sample_rate) noexcept
{
    const TickRate rate(sample_rate, rate_.tempo());
    // The same fraction of a tick over the new denominator, rounded down.
    position_.fraction =
        position_.fraction * rate.fraction_denominator() / rate_.fraction_denominator();
    rate_ = rate;
    publish();
}

TransportBlock Transport::process(std::uint32_t frames, std::optional<Tempo> followed) noexcept
    EVENFLOW_REALTIME
{
    while (const auto command = commands_.try_pop()) {
        apply(*command);
    }
    const Tempo tempo = followed.value_or(
        Tempo::from_hundredths_of_bpm(requested_tempo_.load(std::memory_order_relaxed)));
    if (tempo != rate_.tempo()) {
        rate_ = TickRate(rate_.sample_rate(), tempo);
    }

    const TickPosition start = position_;
    const Tick first_tick = next_tick_;
    const bool starts = playing_ && starts_;
    if (playing_ && frames > 0) {
        // The block holds every tick up to and including its last sample's.
        next_tick_ = rate_.advance(start, frames - 1).tick + 1;
        position_ = rate_.advance(start, frames);
        starts_ = false;
    }
    publish();
    return TransportBlock(playing_, starts, start, rate_, frames, first_tick, next_tick_);
}

void Transport::apply(Command command) noexcept
{
    switch (command) {
    case Command::play:
        starts_ = starts_ || !playing_;
        playing_ = true;
        break;
    case Command::stop:
        if (playing_) {
            playing_ = false;
        } else {
            position_ = TickPosition{};
            next_tick_ = 0;
        }
        break;
    }
}

void Transport::publish() noexcept
{
    published_playing_.store(playing_, std::memory_order_relaxed);
    published_tick_.store(position_.tick, std::memory_order_relaxed);
    published_tempo_.store(rate_.tempo().hundredths_of_bpm(), std::memory_order_relaxed);
}

} // namespace evenflow::engine
