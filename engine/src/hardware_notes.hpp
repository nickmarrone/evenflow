// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The notes of the Hardware Instruments (HWD-1) on their way to the MIDI output ports.
//
// A Hardware Instrument plays in its track's chain, which any thread may render, so it
// writes what it sends into a PortNotes of its own. Once the block is rendered,
// HardwareNotes puts those into the ports' buffers, one after the other.
//
// It knows which notes sound at which Device, so that each is ended, once, where it
// started: also when the Device is switched off or taken away, or sends elsewhere now.

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// What a Hardware Instrument sends in a block of the device, in time order.
class PortNotes {
public:
    // Off the audio thread; allocates.
    PortNotes();

    void begin_block() noexcept EVENFLOW_REALTIME { size_ = 0; }
    // On any channel: it leaves on the Device's. What has no room is left out.
    void push(std::uint32_t frame, const MidiMessage& message) noexcept EVENFLOW_REALTIME
    {
        if (size_ < events_.size()) {
            events_[size_++] = {.frame = frame, .message = message};
        }
    }
    [[nodiscard]] std::span<const MidiEvent> events() const noexcept EVENFLOW_REALTIME
    {
        return std::span(events_).first(size_);
    }

private:
    std::vector<MidiEvent> events_;
    std::size_t size_ = 0;
};

// Where a Hardware Instrument sends: a port of the device, by its place among them, and a
// channel from 0.
struct HardwareWay {
    DeviceId device{};
    std::size_t port = 0;
    std::uint8_t channel = 0;

    // What its events carry (MidiEvent::source), for a delay of their own.
    [[nodiscard]] std::uint32_t source() const noexcept EVENFLOW_REALTIME
    {
        return 0x8000'0000U | static_cast<std::uint32_t>(device);
    }
    friend bool operator==(const HardwareWay&, const HardwareWay&) = default;
};

// Audio thread only. Trivially copyable, so a newer render graph goes on from it.
class HardwareNotes {
public:
    // Before the send() calls of a block: ends the notes of all that is not among `ways`.
    void end_others(std::span<const HardwareWay> ways, std::span<MidiBuffer* const> ports) noexcept
        EVENFLOW_REALTIME;
    void send(const HardwareWay& way, std::span<const MidiEvent> events,
              std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME;
    // All Notes Off, and none of its notes sounds any more.
    void clear(const HardwareWay& way, std::span<MidiBuffer* const> ports) noexcept
        EVENFLOW_REALTIME;
    void end_all(std::span<MidiBuffer* const> ports) noexcept EVENFLOW_REALTIME
    {
        end_others({}, ports);
    }

private:
    struct Held {
        HardwareWay way;
        std::uint8_t pitch = 0;
        std::uint8_t times = 0; // more than one plays it
    };
    static constexpr std::size_t max_held = 512;

    std::array<Held, max_held> held_{};
    std::size_t count_ = 0;
};

} // namespace evenflow::engine
