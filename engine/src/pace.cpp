// SPDX-License-Identifier: AGPL-3.0-or-later

#include "pace.hpp"

#include <cmath>

namespace evenflow::engine {

Pace::Pace(const TickRate& rate, const TempoMap* song, const TickPosition& at,
           const std::optional<LoopRange>& loop) noexcept EVENFLOW_REALTIME
    : now_(rate.ticks_per_sample()), song_(song),
      tick_(static_cast<double>(at.tick)
            + static_cast<double>(at.fraction) / static_cast<double>(rate.fraction_denominator())),
      for_one_(now_ / static_cast<double>(rate.tempo().hundredths_of_bpm())), loop_(loop)
{
}

Pace::Place Pace::place_after(double frames) const noexcept EVENFLOW_REALTIME
{
    Place at{.tick = tick_, .speed = now_};
    if (song_ == nullptr) {
        at.ticks = frames * now_;
        return at;
    }
    while (true) {
        const auto whole = static_cast<Tick>(std::floor(at.tick));
        std::optional<Tick> next = song_->next_step(whole);
        const bool returns = loop_ && whole < loop_->end && (!next || *next >= loop_->end);
        if (returns) {
            next = loop_->end;
        }
        const double until =
            next ? (static_cast<double>(*next) - at.tick) / at.speed : frames + 1.0;
        if (until > frames) {
            at.tick += frames * at.speed;
            at.ticks += frames * at.speed;
            return at;
        }
        frames -= until;
        at.ticks += until * at.speed;
        at.tick = static_cast<double>(returns ? loop_->start : *next);
        at.speed = for_one_
                   * static_cast<double>(
                       song_->tempo_at(static_cast<Tick>(at.tick)).hundredths_of_bpm());
    }
}

Pace::Then Pace::after(double frames) const noexcept EVENFLOW_REALTIME
{
    const Place there = place_after(frames);
    return {.ticks = there.ticks, .speed = there.speed};
}

Pace Pace::further(std::size_t frames) const noexcept EVENFLOW_REALTIME
{
    Pace pace = *this;
    pace.tick_ += static_cast<double>(frames) * now_;
    return pace;
}

Pace Pace::later(std::size_t frames) const noexcept EVENFLOW_REALTIME
{
    if (song_ == nullptr) {
        return *this;
    }
    const Place there = place_after(static_cast<double>(frames));
    Pace pace = *this;
    pace.now_ = there.speed;
    pace.tick_ = there.tick;
    return pace;
}

} // namespace evenflow::engine
