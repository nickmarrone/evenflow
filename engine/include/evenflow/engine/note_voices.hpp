// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The voices of a MIDI Track (VOX-1): one for each note that plays or is still releasing,
// whatever the Instrument has. The per-voice Modulators have a copy for each, and what has
// one value for all notes follows one of them (VOX-4).
//
// Notes that several sources play at one pitch are a voice each (VOX-10), where what goes to
// the Instrument sounds once (TrackNotes). Which voice a note gets is settled here, and when a
// voice ends, all on the audio thread, without allocating. Trivially copyable, so it is
// carried from one graph to the next.

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/note_expression.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace evenflow::engine {

class NoteVoices {
public:
    // VOX-8. A further note takes one over.
    static constexpr std::size_t count = 64;
    // VOX-7: how long after its note's end a voice ends at the latest.
    static constexpr double longest_release_s = 30.0;

    // Who plays a note: its end has to come from the same one. The bits are the caller's.
    using Player = std::uint32_t;

    struct Voice {
        // It plays, or is releasing.
        bool in_use = false;
        bool held = false;
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        double tune = 0.0; // how far above the pitch it is, in semitones (TOOL-53)
        // Drawn when its note started, from -1 to +1 (VOX-2).
        double random = 0.0;
        // Of its expression where it is now, by NoteExpressionKind (MPE-7); and how fast its key
        // came up, from 0 to 1, which is 0 until then.
        std::array<double, note_expression_kinds> expression{
            neutral(NoteExpressionKind::bend), neutral(NoteExpressionKind::pressure),
            neutral(NoteExpressionKind::slide)};
        double release = 0.0;
        Player player = 0;
        // When its note started and ended: the count of starts and ends by then.
        std::uint64_t began = 0;
        std::uint64_t ended = 0;
        // Since its end, once a block.
        double released_s = 0.0;
    };

    // A voice starts with a new note, or its note ends, on a frame of the block.
    struct Event {
        std::uint32_t frame = 0;
        std::uint8_t voice = 0;
        bool starts = false;
        // The note's, as Voice has them: the voice may be another note's by the block's end.
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        double tune = 0.0;
        double random = 0.0;
        double release = 0.0; // of one that ends
    };
    // The expression of a voice's note moves on a frame of the block.
    struct Moved {
        std::uint32_t frame = 0;
        std::uint8_t voice = 0;
        NoteExpressionKind kind = NoteExpressionKind::bend;
        double value = 0.0;
    };

    // `track` tells them from those of other tracks, and picks the random values.
    explicit NoteVoices(std::uint64_t track = 0) noexcept : track_(track), random_(track) {}
    [[nodiscard]] std::uint64_t track() const noexcept EVENFLOW_REALTIME { return track_; }

    // The voice a note got, and which of the notes it has had that is (Voice::began, which is
    // never 0 for one).
    struct Place {
        std::uint8_t voice = 0;
        std::uint64_t began = 0;
        double tune = 0.0; // the note's, as Voice has it
    };

    // The events of the block before are done with.
    void begin_block() noexcept EVENFLOW_REALTIME;

    // In the order of their frames. A pitch that the same player still holds ends first.
    // Nothing if there is no room for the note, which then has no voice.
    std::optional<Place> note_on(Player player, std::uint8_t pitch, std::uint8_t velocity,
                                 std::uint32_t frame, double tune = 0.0) noexcept
        EVENFLOW_REALTIME;
    void note_off(Player player, std::uint8_t pitch, std::uint32_t frame,
                  std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME;
    // Of a note that the player holds.
    void express(Player player, const NoteExpression& now, std::uint32_t frame) noexcept
        EVENFLOW_REALTIME;
    // Every note at the pitch ends, whoever plays it.
    void end_pitch(std::uint8_t pitch, std::uint32_t frame) noexcept EVENFLOW_REALTIME;
    // As if there had been no notes.
    void clear() noexcept EVENFLOW_REALTIME;
    // Every note ends.
    void end_all(std::uint32_t frame) noexcept EVENFLOW_REALTIME;

    // After the block: ends the voices whose note has ended and that nothing in `sounding`
    // holds on to.
    void end_block(double seconds, const std::bitset<count>& sounding) noexcept
        EVENFLOW_REALTIME;

    [[nodiscard]] std::span<const Event> events() const noexcept EVENFLOW_REALTIME
    {
        return {events_.data(), events_size_};
    }
    // What moved in it, in order; a start on the same frame comes before.
    [[nodiscard]] std::span<const Moved> moved() const noexcept EVENFLOW_REALTIME
    {
        return {moved_.data(), moved_size_};
    }
    // As they are after the block's events.
    [[nodiscard]] const Voice& voice(std::size_t n) const noexcept EVENFLOW_REALTIME
    {
        return voices_[n];
    }
    // Those in use before the block's events.
    [[nodiscard]] const std::bitset<count>& in_use_before() const noexcept EVENFLOW_REALTIME
    {
        return in_use_before_;
    }
    // The voice that what has one value for all notes follows (VOX-4), before the block's
    // events; each start in it takes its place. It is that of the most recent note until its
    // release has ended, then that of the most recent one held. None before the first note,
    // and once every voice has ended.
    [[nodiscard]] std::optional<std::size_t> followed_before() const noexcept EVENFLOW_REALTIME
    {
        return followed_before_;
    }

private:
    [[nodiscard]] std::size_t voice_for_new() const noexcept EVENFLOW_REALTIME;
    void end(std::size_t voice, std::uint32_t frame,
             std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME;
    void put(std::size_t voice, std::uint32_t frame, bool starts) noexcept EVENFLOW_REALTIME;
    [[nodiscard]] double draw() noexcept EVENFLOW_REALTIME;

    // A note is left out when there would be no room for its end and for those of all
    // that are held.
    static constexpr std::size_t most_events = 1024;

    std::array<Voice, count> voices_{};
    std::array<Event, most_events> events_{};
    std::size_t events_size_ = 0;
    std::array<Moved, most_events> moved_{}; // past the last, that takes the newest
    std::size_t moved_size_ = 0;
    std::size_t held_ = 0;
    std::uint64_t moments_ = 0;
    std::uint64_t track_ = 0;
    std::uint64_t random_ = 0;
    std::bitset<count> in_use_before_{};
    std::optional<std::size_t> followed_{};
    std::optional<std::size_t> followed_before_{};
};

} // namespace evenflow::engine
