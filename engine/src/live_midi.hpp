// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What comes in on the device's MIDI input ports, as the MIDI Tracks hear it
// (MID-40, TRK-10).

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_delay.hpp>
#include <evenflow/engine/mpe_input.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// A message that came in, and the port it came in on.
struct LiveMidiEvent {
    std::uint32_t frame = 0;
    std::uint8_t port = 0;
    MidiMessage message;
    double tune = 0.0; // of a note that starts: how far above its pitch, in semitones (TOOL-53)
    double ticks = 0.0; // of a clip's note that starts: how long it is; 0 for one played live
};

// What a MIDI Track hears of the input ports: a bit for each port it listens
// to, the first port's the lowest, and the channel from 0, as on the wire, or
// every channel. Without a port it hears nothing. Or another MIDI Track's notes
// (TRK-26), which come as if on the first port.
struct HeardMidi {
    static constexpr std::uint8_t every_channel = 0xFF;

    std::uint64_t ports = 0;
    std::uint8_t channel = every_channel;
    TrackId track{}; // none if it hears the ports

    [[nodiscard]] constexpr bool hears(const LiveMidiEvent& event) const noexcept
    {
        return ((ports >> event.port) & 1U) != 0
               && (channel == every_channel || channel == event.message.channel());
    }

    friend constexpr bool operator==(const HeardMidi&, const HeardMidi&) noexcept = default;
};

// The messages of every input port of one block, in the order of their frames.
class LiveMidi {
public:
    // Off the audio thread, while no block runs: makes room for `ports` ports'
    // full buffers (MidiBuffer::default_capacity).
    void prepare(std::size_t ports);

    // Audio thread, before begin_block(): the messages of input port `port` count
    // as `frames` frames later than they are from now on (SYNC-3).
    void set_delay(std::size_t port, std::size_t frames) noexcept EVENFLOW_REALTIME
    {
        ports_[port].frames = frames;
    }
    // The same, and off the audio thread: whether the port is set to MPE (MPE-1). What a
    // controller said of itself counts until this changes.
    void set_mpe(std::size_t port, bool mpe) noexcept EVENFLOW_REALTIME
    {
        if (ports_[port].set_to_mpe != mpe) {
            ports_[port].set_to_mpe = mpe;
            ports_[port].notes = MpeInput(mpe);
        }
    }
    // How many ports there is room for.
    [[nodiscard]] std::size_t ports() const noexcept EVENFLOW_REALTIME { return ports_.size(); }

    // Audio thread, at the start of a block of `frames` frames: takes what the
    // ports bring. Messages with the same frame keep the order of their ports.
    void begin_block(std::span<const MidiBuffer* const> ports, std::uint32_t frames) noexcept
        EVENFLOW_REALTIME;

    [[nodiscard]] std::span<const LiveMidiEvent> events() const noexcept EVENFLOW_REALTIME
    {
        return std::span<const LiveMidiEvent>(events_.data(), size_);
    }

    // Audio thread: takes out those for which `gone` says so.
    template <typename Gone>
    void take_out(const Gone& gone) noexcept EVENFLOW_REALTIME
    {
        std::size_t kept = 0;
        for (std::size_t n = 0; n < size_; ++n) {
            if (!gone(events_[n])) {
                events_[kept++] = events_[n];
            }
        }
        size_ = kept;
    }

private:
    // One message may end every note, or start one with all of its expression.
    static constexpr std::size_t spare = 256;

    void add(const LiveMidiEvent& event) noexcept EVENFLOW_REALTIME
    {
        if (size_ < events_.size()) {
            events_[size_++] = event;
        }
    }

    std::vector<LiveMidiEvent> events_;
    std::size_t size_ = 0;
    struct Port {
        std::size_t frames = 0; // its delay
        MidiDelay delay;
        MidiBuffer due; // what counts as arriving in this block
        std::size_t taken = 0; // how far into it the merge has come
        bool set_to_mpe = false;
        MpeInput notes{};
    };
    std::vector<Port> ports_;
};

} // namespace evenflow::engine
