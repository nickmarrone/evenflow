// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/note_expression.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// One MIDI message, as the three bytes that go on the wire: a status byte and two
// data bytes. For a channel message the status byte has the kind in its high
// nibble and the channel in its low one; the others here are those of the MIDI
// clock (SYNC-1).
struct MidiMessage {
    std::uint8_t status = 0;
    std::uint8_t data1 = 0;
    std::uint8_t data2 = 0;
    // Of a key's own message, within the engine: which expression of its note this is (MPE-2),
    // and its value in steps of step_of(). On the wire there is only Pressure, as `data2`.
    NoteExpressionKind expression_kind = NoteExpressionKind::pressure;
    std::int16_t expression_steps = 0;

    // `channel` counts from 0 (the wire's own numbering); the Project's
    // channels count from 1.
    [[nodiscard]] static constexpr MidiMessage note_on(std::uint8_t channel, std::uint8_t pitch,
                                                       std::uint8_t velocity) noexcept
    {
        return {static_cast<std::uint8_t>(0x90U | (channel & 0x0FU)), pitch, velocity};
    }
    [[nodiscard]] static constexpr MidiMessage note_off(std::uint8_t channel, std::uint8_t pitch,
                                                        std::uint8_t velocity = 64) noexcept
    {
        return {static_cast<std::uint8_t>(0x80U | (channel & 0x0FU)), pitch, velocity};
    }

    // `value` is 0 to 16 383, 8 192 being no bend.
    static constexpr int no_bend = 8'192;
    [[nodiscard]] static constexpr MidiMessage pitch_bend(std::uint8_t channel, int value) noexcept
    {
        return {static_cast<std::uint8_t>(0xE0U | (channel & 0x0FU)),
                static_cast<std::uint8_t>(value % 128), static_cast<std::uint8_t>(value / 128 % 128)};
    }
    [[nodiscard]] static constexpr MidiMessage control_change(std::uint8_t channel,
                                                              std::uint8_t controller,
                                                              std::uint8_t value) noexcept
    {
        return {static_cast<std::uint8_t>(0xB0U | (channel & 0x0FU)), controller, value};
    }
    [[nodiscard]] static constexpr MidiMessage channel_pressure(std::uint8_t channel,
                                                                std::uint8_t value) noexcept
    {
        return {static_cast<std::uint8_t>(0xD0U | (channel & 0x0FU)), value, 0};
    }
    [[nodiscard]] static constexpr MidiMessage note_expression(std::uint8_t channel,
                                                               const NoteExpression& of) noexcept
    {
        const double steps = of.value / step_of(of.kind);
        MidiMessage message{static_cast<std::uint8_t>(0xA0U | (channel & 0x0FU)), of.pitch, 0};
        if (of.kind == NoteExpressionKind::pressure) {
            message.data2 = static_cast<std::uint8_t>(of.value * 127.0 + 0.5);
        }
        message.expression_kind = of.kind;
        message.expression_steps =
            static_cast<std::int16_t>(steps < 0.0 ? steps - 0.5 : steps + 0.5);
        return message;
    }
    [[nodiscard]] static constexpr MidiMessage program_change(std::uint8_t channel,
                                                              std::uint8_t program) noexcept
    {
        return {static_cast<std::uint8_t>(0xC0U | (channel & 0x0FU)), program, 0};
    }

    [[nodiscard]] static constexpr MidiMessage clock() noexcept { return {0xF8, 0, 0}; }
    [[nodiscard]] static constexpr MidiMessage start() noexcept { return {0xFA, 0, 0}; }
    [[nodiscard]] static constexpr MidiMessage continue_playing() noexcept { return {0xFB, 0, 0}; }
    [[nodiscard]] static constexpr MidiMessage stop() noexcept { return {0xFC, 0, 0}; }
    // `sixteenths` (>= 0) after the beginning. The message has room for 16 384 of
    // them, 1 024 bars of 4/4; from there it counts from 0 again, so that a
    // follower keeps its place in the bar.
    [[nodiscard]] static constexpr MidiMessage song_position(std::int64_t sixteenths) noexcept
    {
        return {0xF2, static_cast<std::uint8_t>(sixteenths % 128),
                static_cast<std::uint8_t>(sixteenths / 128 % 128)};
    }

    // How many of the three bytes the message uses on the wire: program change
    // and channel pressure have one data byte, the other channel messages and
    // Song Position two, and the rest of the clock's messages none.
    [[nodiscard]] constexpr std::size_t size() const noexcept
    {
        if (status >= 0xF8U) {
            return 1;
        }
        const std::uint8_t kind = status & 0xF0U;
        return kind == 0xC0U || kind == 0xD0U ? 2 : 3;
    }

    [[nodiscard]] constexpr bool is_note_on() const noexcept { return (status & 0xF0U) == 0x90U; }
    [[nodiscard]] constexpr bool is_note_off() const noexcept { return (status & 0xF0U) == 0x80U; }
    [[nodiscard]] constexpr bool is_note() const noexcept { return is_note_on() || is_note_off(); }
    [[nodiscard]] constexpr bool is_note_expression() const noexcept
    {
        return (status & 0xF0U) == 0xA0U;
    }
    [[nodiscard]] constexpr NoteExpression note_expression() const noexcept
    {
        return {expression_kind, data1, expression_steps * step_of(expression_kind)};
    }
    [[nodiscard]] constexpr bool is_control_change() const noexcept
    {
        return (status & 0xF0U) == 0xB0U;
    }
    [[nodiscard]] constexpr bool is_program_change() const noexcept
    {
        return (status & 0xF0U) == 0xC0U;
    }
    [[nodiscard]] constexpr bool is_channel_pressure() const noexcept
    {
        return (status & 0xF0U) == 0xD0U;
    }
    [[nodiscard]] constexpr bool is_pitch_bend() const noexcept { return (status & 0xF0U) == 0xE0U; }
    // What a controller sends beside notes (MID-41), for the whole channel.
    [[nodiscard]] constexpr bool is_controller() const noexcept
    {
        return is_control_change() || is_program_change() || is_channel_pressure()
               || is_pitch_bend();
    }
    // The control changes with a meaning here: the sustain pedal (MID-42), down from 64 on,
    // and the one that puts every controller back.
    static constexpr std::uint8_t sustain_pedal = 64;
    static constexpr std::uint8_t reset_controllers = 121;
    // Of a pitch bend: -1 to +1 of its range.
    [[nodiscard]] constexpr double bend() const noexcept
    {
        const int from_none = data1 + 128 * data2 - no_bend;
        return from_none / (from_none < 0 ? 8'192.0 : 8'191.0);
    }
    // The same message on another channel, from 0.
    [[nodiscard]] constexpr MidiMessage on_channel(std::uint8_t to) const noexcept
    {
        MidiMessage there = *this;
        there.status = static_cast<std::uint8_t>((status & 0xF0U) | (to & 0x0FU));
        return there;
    }
    [[nodiscard]] constexpr bool is_channel_message() const noexcept { return status < 0xF0U; }
    // Whether a clock source sends it (SYNC-12): clock, Start, Continue, Stop or
    // Song Position.
    [[nodiscard]] constexpr bool is_clock_message() const noexcept
    {
        return status == 0xF2U || status == 0xF8U || (status >= 0xFAU && status <= 0xFCU);
    }
    [[nodiscard]] constexpr std::uint8_t channel() const noexcept { return status & 0x0FU; }

    friend constexpr bool operator==(const MidiMessage&, const MidiMessage&) noexcept = default;
};

// A message and the frame of the block it leaves on (SYNC-6): counted from the
// block's first frame.
struct MidiEvent {
    std::uint32_t frame = 0;
    MidiMessage message;
    // On the way to a hardware port, whose it is: the low bits of the TrackId of the
    // track that sent it, so it can wait for that track's delay (TRK-30). 0 for none,
    // and always 0 once it leaves.
    std::uint32_t source = 0;

    friend constexpr bool operator==(const MidiEvent&, const MidiEvent&) noexcept = default;
};

// The MIDI one port carries for one block: events in time order. The device
// owns the buffer and allocates it before the first block. The engine clears an
// output port's at the start of every block and fills it; the device does so
// for an input port. Neither allocates (RT-1). An event that does not fit is
// dropped and counted, never waited for.
//
// Events with the same frame stay in the order they were pushed, so a note off
// pushed before a note on of the same pitch also leaves before it.
class MidiBuffer {
public:
    // Events one block may hold: more than a block of any size can send.
    static constexpr std::size_t default_capacity = 2048;

    explicit MidiBuffer(std::size_t capacity = default_capacity) : events_(capacity) {}

    // Audio thread. Forgets the events of the last block.
    void clear() noexcept EVENFLOW_REALTIME
    {
        size_ = 0;
        dropped_ = 0;
    }

    // Audio thread. Adds an event after those at or before `frame`. Returns
    // false, changing nothing, if the buffer is full.
    bool push(std::uint32_t frame, MidiMessage message, std::uint32_t source = 0) noexcept
        EVENFLOW_REALTIME
    {
        if (size_ == events_.size()) {
            ++dropped_;
            return false;
        }
        std::size_t at = size_;
        while (at > 0 && events_[at - 1].frame > frame) {
            events_[at] = events_[at - 1];
            --at;
        }
        events_[at] = MidiEvent{.frame = frame, .message = message, .source = source};
        ++size_;
        return true;
    }

    // The events pushed since the last clear(), in time order.
    [[nodiscard]] std::span<const MidiEvent> events() const noexcept EVENFLOW_REALTIME
    {
        return std::span<const MidiEvent>(events_.data(), size_);
    }
    [[nodiscard]] std::size_t size() const noexcept EVENFLOW_REALTIME { return size_; }
    [[nodiscard]] std::size_t capacity() const noexcept { return events_.size(); }
    // How many events since the last clear() found the buffer full.
    [[nodiscard]] std::size_t dropped() const noexcept { return dropped_; }

private:
    std::vector<MidiEvent> events_;
    std::size_t size_ = 0;
    std::size_t dropped_ = 0;
};

} // namespace evenflow::engine
