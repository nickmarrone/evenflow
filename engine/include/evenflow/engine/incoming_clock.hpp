// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the clock source, a MIDI input port, says the transport should do (SYNC-10
// to SYNC-13): its Start, Stop, Continue and Song Position, its tempo, and where
// in the music it is at any moment, which is told by counting its clocks.

#include <evenflow/engine/clock_tempo.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstdint>
#include <optional>
#include <span>

namespace evenflow::engine {

class IncomingClock {
public:
    static constexpr Tick ticks_per_clock = ticks_per_quarter_note / 24;

    // Playing begins at `tick`, on frame `frame` of the block.
    struct Start {
        std::uint32_t frame = 0;
        Tick tick = 0;
    };
    // `after` ticks, of any sign, after `tick`.
    struct Position {
        Tick tick = 0;
        double after = 0.0;
    };

    // Forgets everything. `sample_rate` > 0.
    void prepare(double sample_rate) noexcept EVENFLOW_REALTIME;

    // Audio thread, once a block of `frames` frames, with what the port brings in
    // it, in the order of their frames. Every clock counts as `ahead` frames (>= 0)
    // earlier than it came (SYNC-3).
    void process(std::span<const MidiEvent> messages, std::uint32_t frames, double ahead) noexcept
        EVENFLOW_REALTIME;

    // Nothing until there have been enough clocks to tell.
    [[nodiscard]] std::optional<Tempo> tempo() const noexcept EVENFLOW_REALTIME
    {
        return tempo_.tempo();
    }
    // Whether the source plays: its clocks come, the last no more than a second ago,
    // since its Start or Continue.
    [[nodiscard]] bool running() const noexcept EVENFLOW_REALTIME
    {
        return running_ && arriving();
    }
    // Whether there was a clock in the last second.
    [[nodiscard]] bool arriving() const noexcept EVENFLOW_REALTIME
    {
        return clocked_ && static_cast<double>(now_ - last_clock_) <= sample_rate_;
    }
    // Where the source is at the block's first sample. While it is not running,
    // its clocks still count, but from no particular place. Nothing while no
    // clocks arrive, or their tempo is unknown.
    [[nodiscard]] std::optional<Position> position() const noexcept EVENFLOW_REALTIME;

    // What happened in the block.
    //
    // The source stopped, or starts again from the beginning.
    [[nodiscard]] bool stops() const noexcept EVENFLOW_REALTIME { return stops_; }
    // Its first clock after Start or Continue, which is when playing begins.
    [[nodiscard]] std::optional<Start> starts() const noexcept EVENFLOW_REALTIME { return starts_; }
    // While not running, it named the place where it will start.
    [[nodiscard]] std::optional<Tick> places() const noexcept EVENFLOW_REALTIME { return places_; }
    // It went elsewhere while running: position() is there already.
    [[nodiscard]] bool moves() const noexcept EVENFLOW_REALTIME { return moves_; }

private:
    void clock(std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    void place(Tick tick) noexcept EVENFLOW_REALTIME;

    double sample_rate_ = 48'000.0;
    ClockTempo tempo_;
    double ahead_ = 0.0;
    std::int64_t now_ = 0;  // the block's first frame, counted from prepare()
    std::int64_t next_ = 0; // the next block's

    bool running_ = false; // between its first clock and its Stop
    bool armed_ = false;   // Start or Continue came, and no clock since
    bool clocked_ = false; // a clock came
    std::int64_t last_clock_ = 0; // the latest clock's frame
    Tick at_ = 0;          // what the latest clock stands for
    Tick song_ = 0;        // what the next one stands for while running, or will when it is

    bool stops_ = false;
    bool moves_ = false;
    std::optional<Start> starts_;
    std::optional<Tick> places_;
};

} // namespace evenflow::engine
