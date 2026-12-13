// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The tempo of an incoming MIDI clock (SYNC-10, SYNC-11): what it is although no
// clock arrives exactly on time, and what it changed to soon after it did.
//
// Clocks at a steady tempo arrive along a straight line, 24 to a quarter note,
// some a little early and some late. The line that fits the last few beats best
// tells the tempo far more finely than any single clock. A change of tempo shows
// as several clocks in a row on the same side of the line, further off than the
// jitter of the clocks explains: a new line then begins with those clocks, so the
// old tempo no longer counts. A change too small for that has left the line two
// beats later, since the line is no longer. The tempo told moves only when the
// line has moved by more than the jitter can explain, or is known far better.

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace evenflow::engine {

class ClockTempo {
public:
    // Forgets every clock and the tempo. `sample_rate` > 0.
    void prepare(double sample_rate) noexcept EVENFLOW_REALTIME;

    // Audio thread: a clock arrived at `frame`, counted from any moment; none is
    // earlier than the one before. After more than a second without a clock, the
    // line begins again and the tempo stays until it is known.
    void clock(std::int64_t frame) noexcept EVENFLOW_REALTIME;

    // The clocks to come are not in line with those so far, though the tempo may
    // well be the same: the line begins again and the tempo stays until it is known.
    void begin_again() noexcept EVENFLOW_REALTIME { count_ = 0; }

    // When the latest clock was due: where the line has it, once there is one. There
    // has been a clock.
    [[nodiscard]] double latest() const noexcept EVENFLOW_REALTIME { return latest_; }
    // The frames between clocks at the tempo told; 0 while there is none.
    [[nodiscard]] double period() const noexcept EVENFLOW_REALTIME { return period_; }

    // Nothing until there have been enough clocks to tell.
    [[nodiscard]] std::optional<Tempo> tempo() const noexcept EVENFLOW_REALTIME { return tempo_; }

private:
    static constexpr std::size_t most = 48;   // clocks the line is fitted to: two beats
    static constexpr std::size_t least = 4;   // clocks that make a line
    static constexpr std::size_t recent = 4;  // clocks in a row that tell of a change

    // The line through the first `points` clocks: clock n is at
    // middle + (n - centre) * period, in frames after the first one.
    struct Line {
        double centre = 0.0;
        double middle = 0.0;
        double period = 0.0;
        double squares = 0.0; // the sum of (n - centre) squared
    };
    [[nodiscard]] double arrival(std::size_t n) const noexcept EVENFLOW_REALTIME
    {
        return static_cast<double>(arrivals_[n] - arrivals_[0]);
    }
    // How far clock n is off the middle of its neighbours: its jitter and theirs,
    // whatever the tempo does.
    [[nodiscard]] double unevenness(std::size_t n) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] Line fit(std::size_t points) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool changed(const Line& line, std::size_t points) const noexcept
        EVENFLOW_REALTIME;

    double sample_rate_ = 48'000.0;
    std::array<std::int64_t, most> arrivals_{};
    std::size_t count_ = 0;
    double latest_ = 0.0;
    double jitter_ = 0.0; // the most unevenness lately, in frames
    double period_ = 0.0; // frames between the clocks of the tempo told; 0 if there is none
    double error_ = 0.0;  // how far off that period may have been, as a standard deviation
    std::optional<Tempo> tempo_;
};

} // namespace evenflow::engine
