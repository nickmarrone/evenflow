// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The notes on their way from a MIDI Track's player to its Instrument in the
// Sandbox (PLG-24). The player writes a device block's notes; the graph then
// sends them with each part of the block the Sandbox takes, on their frames,
// each note's on and off under one id.
//
// A note the plugin was told to start it is also told to end, whatever happens
// on the way:
//
// - The queue keeps room for the end of every note it holds the start of, so
//   when it is full it leaves out new notes whole. Full, it and the ends owed
//   from before still fit in what a Sandbox takes in a block.
// - A part of a block the Sandbox does not take (it is late, PLG-12) loses the
//   notes that start in it, whole. The ends it would have carried of notes the
//   plugin is playing are owed, and go first in the next part it takes.

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/plugin_host.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// Audio thread only, once made. Holds no memory of its own elsewhere, so
// taking over another's state allocates nothing.
class InstrumentNotes {
public:
    explicit InstrumentNotes(const HostedPlugin& plugin) noexcept : plugin_(&plugin) {}

    // Whether these are the notes of that plugin instance. Only compared,
    // never dereferenced.
    [[nodiscard]] bool play(const HostedPlugin* plugin) const noexcept { return plugin == plugin_; }

    // A device block begins. What was not sent of the last one counts as not
    // taken.
    void begin_block() noexcept EVENFLOW_REALTIME;
    // A note starts or ends on `frame` of the device block; frames come in
    // order. A pitch that sounds ends before it starts again.
    void note_on(std::uint8_t pitch, std::uint8_t velocity, std::uint32_t frame) noexcept
        EVENFLOW_REALTIME;
    void note_off(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME;

    // Sends the notes of the `frames` frames of the device block from `first`
    // on to the plugin in `slot`, which add_to_block() has put in the Sandbox's
    // block.
    void send(Sandbox& sandbox, SandboxSlot slot, std::uint32_t first,
              std::uint32_t frames) noexcept EVENFLOW_REALTIME;
    // The Sandbox does not take that part of the block.
    void skip(std::uint32_t first, std::uint32_t frames) noexcept EVENFLOW_REALTIME;

private:
    static constexpr std::size_t pitches = MidiNote::max_pitch + 1U;
    static constexpr std::size_t capacity = Sandbox::event_capacity - pitches;
    static_assert(Sandbox::event_capacity >= 2 * pitches);
    static constexpr std::int32_t no_note = -1;

    struct Event {
        std::uint32_t frame = 0;
        std::int32_t id = no_note;
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0; // 0: it ends
    };

    static constexpr std::array<std::int32_t, pitches> make_no_notes() noexcept
    {
        std::array<std::int32_t, pitches> notes{};
        for (std::int32_t& id : notes) {
            id = no_note;
        }
        return notes;
    }

    // The next queued event, if it falls before frame `end`.
    [[nodiscard]] const Event* take(std::uint64_t end) noexcept EVENFLOW_REALTIME;
    // The same as skip(), for events before frame `end`.
    void skip_to(std::uint64_t end) noexcept EVENFLOW_REALTIME;

    const HostedPlugin* plugin_;
    // This device block's notes, and how far they have been sent. Always
    // size_ + open_count_ <= capacity.
    std::array<Event, capacity> events_{};
    std::size_t size_ = 0;
    std::size_t next_ = 0;
    // The notes queued to start and not yet to end, by pitch.
    std::array<std::int32_t, pitches> open_ = make_no_notes();
    std::size_t open_count_ = 0;
    // The notes the plugin plays, by pitch, and which of them it must still
    // be told to end.
    std::array<std::int32_t, pitches> playing_ = make_no_notes();
    std::array<bool, pitches> owed_{};
    std::int32_t next_id_ = 0;
};

} // namespace evenflow::engine
