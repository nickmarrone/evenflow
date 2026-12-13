// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a MIDI Track plays: its clips as compiled, and the notes sounding from
// the one that plays (MID-10, MID-11).

#include "track_notes.hpp"

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

// A MIDI clip a MIDI Track can play (MID-10): its notes, and the ticks of the
// clip it plays, in ticks from the clip's start. Immutable once compiled.
struct MidiClipNode {
    ClipId id{};
    std::vector<MidiNote> notes; // valid_notes()
    // Where playback begins, and, without a loop, where it ends.
    Tick start = 0;
    Tick region_end = 0;
    // With a loop, playback runs from `start` to loop_end, then repeats from
    // loop_begin to loop_end.
    bool loop = false;
    Tick loop_begin = 0;
    Tick loop_end = 0;
    // An inactive clip does not play when launched (AUD-46).
    bool active = true;
    // Ticks between the boundaries a launch waits for (TR-11); 0 for at once.
    Tick launch_step = 0;

    // Where the part that plays ends: the loop's end, or the region's.
    [[nodiscard]] Tick segment_end() const noexcept { return loop ? loop_end : region_end; }
};

// What one MIDI Track plays: at most one clip at a time (GRID-2), the notes
// sounding from it, and a launch or stop waiting for its boundary (TR-12). A
// note that starts also ends, wherever the clip goes (MID-11): at its own end,
// the clip's end or loop point, a replacement, a stop, or an edit that removes
// the clip.
//
// It follows the transport's ticks, not the sample rate: each event is placed
// on the sample of its tick in the block (TR-6, SYNC-6). The clip it plays is
// found by id in the track's current list of clips every block, so a newer
// graph (RT-2) carries the player over as it is.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class MidiPlayer {
public:
    // At once (at the start of the next block): plays the clip from its start
    // marker, and the clip playing until now ends its notes. Drops the
    // pending action.
    void launch(ClipId clip) noexcept EVENFLOW_REALTIME;
    // At once: ends the clip playing and its notes. Drops the pending action.
    void stop() noexcept EVENFLOW_REALTIME;
    // Launches or stops on tick `boundary`, in place of the pending action.
    void launch_at(ClipId clip, Tick boundary) noexcept EVENFLOW_REALTIME;
    void stop_at(Tick boundary) noexcept EVENFLOW_REALTIME;

    // Plays the ticks of `block` (a stopped transport ends every note), putting
    // each note's start and end on its frame in `out` (SYNC-6, PLG-24). `clips`
    // are the track's clips.
    void render(const TransportBlock& block, std::span<const MidiClipNode> clips,
                BlockNotes& out) noexcept EVENFLOW_REALTIME;

    // The clip playing, if any, and the clip waiting to launch.
    [[nodiscard]] bool is_playing() const noexcept { return playing_; }
    [[nodiscard]] ClipId playing_clip() const noexcept { return clip_; }
    [[nodiscard]] bool has_pending_launch() const noexcept
    {
        return pending_ == Pending::launch;
    }
    [[nodiscard]] ClipId pending_clip() const noexcept { return pending_clip_; }
    // Where the playing clip is, in ticks from its start, at the end of the
    // last block.
    [[nodiscard]] Tick position() const noexcept { return position_; }

private:
    enum class Pending : std::uint8_t { none, launch, stop };
    static constexpr Tick not_sounding = -1;

    void end_note(std::uint8_t pitch, std::uint32_t frame, BlockNotes& out) noexcept
        EVENFLOW_REALTIME;
    void end_all(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME;
    void begin_clip(const MidiClipNode& clip, Tick at) noexcept EVENFLOW_REALTIME;

    Pending pending_ = Pending::none;
    // Counted in ticks of the transport: a pending launch with a boundary of
    // the lowest tick takes effect at the start of the next block.
    Tick pending_tick_ = 0;
    ClipId pending_clip_{};
    bool stop_requested_ = false;

    bool playing_ = false;
    ClipId clip_{};
    // The tick of the clip that falls on transport tick `anchor_transport_`:
    // the clip is at anchor_clip_ + (tick - anchor_transport_) at any tick
    // until it loops, which starts a new anchor.
    Tick anchor_clip_ = 0;
    Tick anchor_transport_ = 0;
    std::size_t next_note_ = 0;
    Tick position_ = 0;

    // The notes sounding: the transport tick each ends on, or not_sounding.
    std::array<Tick, MidiNote::max_pitch + 1U> ends_at_ = make_not_sounding();
    std::uint32_t sounding_ = 0;

    static constexpr std::array<Tick, MidiNote::max_pitch + 1U> make_not_sounding() noexcept
    {
        std::array<Tick, MidiNote::max_pitch + 1U> notes{};
        for (Tick& tick : notes) {
            tick = not_sounding;
        }
        return notes;
    }
};

} // namespace evenflow::engine
