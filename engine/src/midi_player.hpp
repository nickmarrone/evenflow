// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a MIDI Track plays: its clips as compiled, and the notes sounding from
// the one that plays (MID-10, MID-11).

#include "note_odds.hpp"
#include "pitch_set.hpp"
#include "track_notes.hpp"

#include <evenflow/engine/controller_curve.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>
#include <evenflow/engine/transport.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace evenflow::engine {

// A MIDI clip as compiled (MID-10): its notes, and the ticks of the clip it
// plays, in ticks from the clip's start.
struct MidiClipNode {
    std::vector<MidiNote> notes; // valid_notes()
    std::vector<NoteOdds> odds{}; // of each note, or empty (NOTE-6)
    std::vector<NoteMove> moves{}; // the same, of its groove (GRV-3)
    Tick reach = 0; // reach_of() those
    std::vector<ControllerCurve> controllers{}; // at most one for each (MID-43)
    // Where playback begins, and, without a loop, where it ends.
    Tick start = 0;
    Tick region_end = 0;
    // With a loop, playback runs from `start` to loop_end, then repeats from
    // loop_begin to loop_end.
    bool loop = false;
    Tick loop_begin = 0;
    Tick loop_end = 0;
    // Where that is instead, for a clip that is recorded still.
    const Tick* open_loop_end = nullptr;

    // Where the part that plays ends: the loop's end, or the region's.
    [[nodiscard]] Tick segment_end() const noexcept 
    {
        return open_loop_end != nullptr ? *open_loop_end : loop ? loop_end : region_end;
    }
    [[nodiscard]] bool goes_round() const noexcept { return loop && segment_end() > loop_begin; }
};

// The notes of a MIDI Track's clips: at most one clip plays at a time (GRID-2).
// A note that starts also ends, wherever the clip goes (MID-11): at its own end,
// the clip's end or loop point, a replacement, or a stop. When a clip starts or
// stops is the ClipPlayer's to say.
//
// It follows the transport's ticks, not the sample rate: each event is placed
// on the sample of its tick in the block (TR-6, SYNC-6). It holds no more of the
// clip it plays than its id, so a newer graph (RT-2) carries the player over as
// it is.
//
// Audio thread only. Trivially copyable, so it can be carried from one graph
// to the next without allocating.
class MidiPlayer {
public:
    // Plays `clip` from its start marker, which falls on tick `at` of the
    // transport, or from `into` ticks after that: a note that would have begun by then
    // is not heard, unless it `resumes` and the note is not over. The clip playing until now
    // ends its notes on `frame`.
    void start(ClipId id, const MidiClipNode& clip, Tick at, std::uint32_t frame,
               BlockNotes& out, Tick into = 0, bool resumes = false) noexcept EVENFLOW_REALTIME;
    // Ends the clip playing, and its notes on `frame`.
    void stop(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME;

    // The transport is `ticks` further on than it was about to be, or with a minus
    // less far: the clip plays on as if it were not.
    void move(Tick ticks) noexcept EVENFLOW_REALTIME;

    // Plays the ticks [from, to) of `block`, putting each note's start and end
    // on its frame in `out` (SYNC-6, PLG-24). `clip` is the clip playing, as the
    // track's graph now has it.
    void render(const TransportBlock& block, Tick from, Tick to, const MidiClipNode& clip,
                BlockNotes& out) noexcept EVENFLOW_REALTIME;

    // How often the transport has jumped since it started: with that, another time through the
    // same ticks draws anew what is left to chance (NOTE-6).
    void set_jumps(std::uint64_t jumps) noexcept EVENFLOW_REALTIME { jumps_ = jumps; }

    // The Project's amount of groove (GRV-4), for the notes whose place is not settled yet.
    void set_groove_amount(double amount) noexcept EVENFLOW_REALTIME { groove_amount_ = amount; }

    // How loud the notes are that start from now on: 1 as they are, and never silent.
    void set_level(double level) noexcept EVENFLOW_REALTIME { level_ = level; }

    // The clip playing, if any.
    [[nodiscard]] bool is_playing() const noexcept { return playing_; }
    // Where in the clip it is.
    [[nodiscard]] Tick place() const noexcept { return position_; }
    // It has been at `clip`, in its own ticks, on `transport`, and gone on from there since.
    struct Anchor {
        Tick clip = 0;
        Tick transport = 0;
        friend bool operator==(const Anchor&, const Anchor&) = default;
    };
    [[nodiscard]] Anchor anchor() const noexcept { return {anchor_clip_, anchor_transport_}; }
    [[nodiscard]] ClipId playing_clip() const noexcept { return clip_; }
    // How far through the part that plays the clip playing, `clip`, is after the
    // ticks rendered last, 0 to 1.
    [[nodiscard]] double progress(const MidiClipNode& clip) const noexcept EVENFLOW_REALTIME;

private:
    static constexpr Tick not_sounding = std::numeric_limits<Tick>::min();
    static constexpr Tick no_curves = std::numeric_limits<Tick>::min();
    // A note that is settled, in the transport's ticks.
    struct Waiting {
        Tick at = 0;
        Tick ends = 0;
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        std::uint8_t release = MidiNote::usual_release;
        Tick starts = no_curves; // in the clip, if it has curves
        Tick origin = 0;
    };

    void end_note(std::uint8_t pitch, std::uint32_t frame, BlockNotes& out) noexcept
        EVENFLOW_REALTIME;
    void end_all(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME;

    // Says on `frame` where the clip's controllers are at `place` in it, those that it has not
    // told so already (MID-44).
    void tell_controllers(const MidiClipNode& clip, Tick place, std::uint32_t frame,
                          BlockNotes& out) noexcept EVENFLOW_REALTIME;
    // The clip goes: those that rest go back to 0, and the others stay.
    void rest_controllers(std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME;

    // Settles when the clip's `n`th note is heard, once for each pass and no later than it can
    // be, and starts it if that is now, `cursor`, or has it wait. `from`: where in the clip
    // it plays from.
    void settle(const MidiClipNode& clip, std::size_t n, Tick from, bool resumes, Tick cursor,
                std::uint32_t frame, BlockNotes& out) noexcept EVENFLOW_REALTIME;
    // `due.at` no later than it is heard.
    void sound(const MidiClipNode& clip, const Waiting& due, Tick cursor, std::uint32_t frame,
               BlockNotes& out) noexcept EVENFLOW_REALTIME;
    // The curves of the note that sounds at `pitch`, as the clip has them now; null if it has
    // none any more.
    [[nodiscard]] const NoteCurves* curves_of(const MidiClipNode& clip,
                                              std::uint8_t pitch) noexcept EVENFLOW_REALTIME;
    // Finds in the clip what is still to be told of the curves of the note that sounds at
    // `pitch`. An edit may have changed it, so it is looked up anew in each render().
    void find_steps(const MidiClipNode& clip, std::uint8_t pitch) noexcept EVENFLOW_REALTIME;
    // Says where the curves of the notes that sound are at `cursor` (MPE-3), and when the next of
    // them goes on. Both after find_steps().
    void tell_expression(Tick cursor, std::uint32_t frame,
                         BlockNotes& out) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::optional<Tick> next_expression() const noexcept EVENFLOW_REALTIME;
    // Its next pass is as if it had begun on that tick.
    void begin_pass(Tick began) noexcept EVENFLOW_REALTIME;
    // How loud the clip's `n`th note is at this pass; 0 if it does not play.
    [[nodiscard]] std::uint8_t velocity_of(const MidiClipNode& clip, std::size_t n) const noexcept
        EVENFLOW_REALTIME;

    bool playing_ = false;
    double level_ = 1.0;
    ClipId clip_{};
    std::uint64_t jumps_ = 0;
    std::uint64_t pass_ = 0; // ClipPass::place()
    // Where it last put each controller (MidiController::place()), and how far into the clip
    // that was looked up.
    static constexpr std::int16_t not_told = std::numeric_limits<std::int16_t>::min();
    std::array<std::int16_t, MidiController::places> told_ = make_none_told();
    Tick controlled_to_ = 0;
    // The tick of the clip that falls on transport tick `anchor_transport_`:
    // the clip is at anchor_clip_ + (tick - anchor_transport_) at any tick
    // until it loops, which starts a new anchor.
    // Of each pitch that sounds with curves: where its note starts in the clip, the
    // transport's tick that its curves count from, and how far they have been told.
    struct Expression {
        Tick starts = no_curves;
        Tick origin = 0;
        Tick told_to = 0;
        // In the curves, within one render(); none if the clip has them no more.
        const NoteCurves::Step* next = nullptr;
        const NoteCurves::Step* end = nullptr;
        // Where the note and that step were last, to look there first.
        std::size_t note = 0;
        std::size_t step = 0;
    };
    std::array<Expression, MidiNote::max_pitch + 1U> expressions_{};
    std::array<std::uint8_t, MidiNote::max_pitch + 1U> releases_{}; // of those that sound
    PitchSet expressive_; // those that have one
    Tick anchor_clip_ = 0;
    Tick anchor_transport_ = 0;
    std::size_t next_note_ = 0; // that is not settled
    Tick settled_to_ = 0; // of the clip: no note that starts before is still to be settled
    double groove_amount_ = 1.0;
    // Notes that are not heard yet. One for which there is no room is heard at once.
    std::array<Waiting, 128> waiting_{};
    std::size_t waits_ = 0;
    Tick position_ = 0; // in the clip, after the ticks rendered last

    // The notes sounding: the transport tick each ends on, or not_sounding.
    std::array<Tick, MidiNote::max_pitch + 1U> ends_at_ = make_not_sounding();
    PitchSet sounding_;

    static constexpr std::array<std::int16_t, MidiController::places> make_none_told() noexcept
    {
        std::array<std::int16_t, MidiController::places> none{};
        for (std::int16_t& each : none) {
            each = not_told;
        }
        return none;
    }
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
