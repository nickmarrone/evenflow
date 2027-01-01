// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Recording a performance in the Grid into the Timeline (REC-1 to REC-9).
//
// The audio thread says what each track does, on which tick, through a queue
// (Recorder::take_event()). Recording, on the UI thread, keeps that and writes it into a
// Project: at the end as one edit, and before that into the copy that is saved for recovery.

#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/recorded_voltage.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::engine {

// What the audio thread tells while it records.
struct RecordedEvent {
    enum class Kind : std::uint8_t {
        nears,     // it plays from `tick` on towards where the recording is to begin (REC-21)
        begins,    // the transport runs from `tick` on, at the start or after it went elsewhere;
                   // what the tracks do there comes after it
        breaks,    // and here it goes elsewhere, or is no longer recorded
        ends,      // the recording does
        with_grid, // the track is with the Grid from here on
        starts,    // its clip starts, so far after its start marker
        goes_on,   // its clip, which played already, is there in it
        stops,
        with_timeline, // the track is with its Timeline again
        moves,     // a hand has the control at `value` from here on
        lets_go,   // and here it is released
        tempo,     // here on it is `tempo`, set by a Scene or the user; without one the song's
        signature, // the same for the time signature
        passes,    // the song is there on that frame: once a beat, and where the tempo changes
        sound_begins, // the sound `take` of the track, whose file begins on `file_frame`
        sound_ends,   // and what is played to it from here on is not in it any more
        gap,          // the device lost some of what came in before this
        notes_begin,  // the notes the MIDI Track takes are recorded from here on
        notes_end,    // and from here on not any more
        midi,         // what a MIDI Track that is armed or heard took on that frame, whether it
                      // is recorded or not
        clip_place,   // from that frame on the clip that an armed MIDI Track plays from the Grid
                      // is at `place`, and goes on by `value` ticks a frame; no clip: none plays.
                      // Told whenever that is not so any more, and now and then
    };
    Kind kind = Kind::begins;
    Tick tick = 0;
    TrackId track{};
    ClipId clip{};
    // How far in: in ticks of the clip, or for an audio clip without Stretch in seconds of its
    // file.
    double place = 0.0;
    ModulationDestination destination{};
    double value = 0.0;
    std::optional<Tempo> tempo{};
    std::optional<TimeSignature> signature{};
    // The frame of the device on which `tick` is rendered, counted from when the engine was
    // made. Not of what a track plays or a hand does.
    std::uint64_t frame = 0;
    std::uint32_t lost = 0; // `gap`: about so many frames; 0 if that is not known
    std::uint32_t take = 0;
    std::uint64_t file_frame = 0;
    // `sound_begins`: the file has what came in before that too. `begins`: so do the notes, from
    // `file_frame` on, whether it was counted in or came nearer (REC-20).
    bool ahead = false;
    MidiMessage message{};
    // `midi`: it came from a port, played to what was heard, and not from another track.
    bool from_port = false;
    bool round = false;       // `breaks`: at the end of the loop range, to go on at its start
    bool device_gone = false; // `ends`: for want of the device, or since it was opened anew
    // `begins`, `passes`, `breaks`, `ends` and `gap`: not of a recording, but told of the song
    // for as long as a track is armed, for what is kept of what was played (REC-38).
    bool kept = false;
};

// What was recorded of one track in one go, as a clip of the file it went into (REC-14).
struct RecordedPart {
    TrackId track{};
    Tick from = 0;
    Tick until = 0;
    // What came in before it, for as long, is in the file too (REC-20).
    Tick before = 0;
    std::vector<Anchor> anchors{}; // to its end; tick 0 is so long before its start
    std::size_t frame = 0;         // on which it starts
    Tempo tempo{};                 // at its start
    std::vector<RecordingGap> gaps{}; // where the device lost some (REC-32)
    bool beside = false; // the track was with the Grid: a take, and not put on the track (REC-11)
    bool broken_off = false; // a pass of the loop range that did not come to its end: the same (TAKE-3)
};

// What was recorded of the notes of a MIDI Track in one go up to now, in ticks from `from`.
struct RecordedNotes {
    TrackId track{};
    Tick from = 0;
    Tick until = 0;
    std::vector<MidiNote> notes{};
    std::vector<ControllerCurve> controllers{}; // what was moved meanwhile (MID-43)
    bool beside = false; // as RecordedPart has it
};

// The clip as it is on a Timeline when it plays from `at` up to `until` and is at `place`, in the
// ticks of its curves (ClipCurve), when it begins. None if it is over by then.
[[nodiscard]] std::optional<TimelineClip> played_part(const TimelineClip& clip, double place,
                                                      Tick at, Tick until, const TempoMap& song);

// One recording, from what the audio thread tells. UI thread.
class Recording {
public:
    // The clips are as `project` has them now.
    void take(const RecordedEvent& event, const Project& project);
    // After an edit, which has come to be heard at about `now`: a clip that plays and was
    // changed goes on from there as it is now.
    void follow(const Project& project, Tick now);

    // How many frames after what it was played to was rendered a note comes in; and whether
    // what is played is added to the clips there are (REC-25). Before anything is taken.
    void set_notes(std::uint64_t late, bool adds) noexcept
    {
        notes_late_ = late;
        adds_notes_ = adds;
    }
    // What these tracks take is a take only, and does not come onto their Timelines, as if they
    // were with the Grid. Before anything is taken.
    void set_beside(std::vector<TrackId> tracks) { beside_ = std::move(tracks); }
    // Puts those that are added to the clips there are into a Project that is played while it
    // goes on, so that they are heard in the next pass of the loop range, which ends at
    // `until`, for the engine to play meanwhile: without takes, and without the keys that are
    // still held, which are heard already.
    void add_notes_to(Project& project, Tick until) const;
    // How often a key was pressed or let go, or a pass ended, and with it what was held.
    [[nodiscard]] std::size_t keys_moved() const noexcept
    {
        return played_.size() + stretches_.size();
    }
    // Those that are recorded, if it is `now`. A key held since before is there from the start.
    [[nodiscard]] std::vector<RecordedNotes> notes_so_far(Tick now) const;
    // A key pressed this long before the start was meant for it (REC-20), in seconds.
    static constexpr double early_note = 0.1;

    [[nodiscard]] bool begun() const noexcept { return begun_; }
    [[nodiscard]] bool ended() const noexcept { return ended_; }
    // Whether it has begun, and nothing is recorded where the transport is now (REC-21).
    [[nodiscard]] bool pauses() const noexcept
    {
        return begun_ && !ended_ && stretches_.back().until.has_value();
    }
    // Whether that sound came to be recorded.
    [[nodiscard]] bool has_sound(std::uint32_t take) const noexcept;
    // The device's frame up to which what is played to it comes in: notes are taken until then
    // though it has ended (REC-17).
    [[nodiscard]] std::uint64_t notes_until() const;
    // The frame of the device on which it ended.
    [[nodiscard]] std::uint64_t last_frame() const
    {
        return stretches_.empty() ? 0 : stretches_.back().marks.back().frame;
    }
    // Ends it there, if nothing more is to come.
    void end(Tick at);

    // Moves that come this soon after each other are one movement, which a line follows; after
    // a longer rest the value steps (REC-4).
    static constexpr double one_movement = 0.05; // in seconds
    // How far, of the travel, the curve may be from the moves for a point to be left out. With
    // what a hand moves from one block to the next, that stays within the 0.5 % of REC-4.
    static constexpr double tolerance = 0.003;

    struct Written {
        std::vector<TrackId> tracks{}; // Main too
        bool tempo = false;            // or the time signature
        [[nodiscard]] bool anything() const noexcept { return tempo || !tracks.empty(); }
    };
    // The clips that the sound `take` makes, in the order they were recorded. What it was played
    // to came in `late` frames after that was rendered, and its file has so many frames so far.
    [[nodiscard]] std::vector<RecordedPart> parts_of(std::uint32_t take, std::uint64_t late,
                                                     std::uint32_t sample_rate,
                                                     std::uint64_t frames, Tick now) const;
    // How long the transport ran, in the song as it is.
    [[nodiscard]] double seconds(const TempoMap& song, Tick now) const;
    // Whether it ended since the audio device went, or was opened anew (REC-33).
    [[nodiscard]] bool lost_device() const noexcept { return lost_device_; }
    // The first place where the device lost some of what came in.
    [[nodiscard]] std::optional<Tick> first_gap() const noexcept;

    // Puts what is recorded up to `now` into the Timelines, and into the Lanes there, which
    // rested, the values that counted: those of the controls, of the clips and of the hand
    // (REC-2 to REC-5). What is gone is left out. Of the notes there are takes too, and of what
    // gives way to them (TAKE-1).
    // The device's rate, for the notes.
    void set_sample_rate(std::uint32_t rate) noexcept { sample_rate_ = rate; }
    Written write(Project& project, const DestinationSurroundings& around,
                               Tick now) const;
    // After write(): puts a voltage where it is recorded into (REC-40). False, and nothing of it,
    // where it moves too fast for the points of CV (REC-42).
    [[nodiscard]] bool write_voltage(Project& project, const DestinationSurroundings& around,
                                     const RecordedVoltage& voltage, Tick now,
                                     Written& written) const;

private:
    struct Piece {
        ClipId source{};
        TimelineClip clip{};
        double place = 0.0; // as played_part() has it
        Tick from = 0;
        std::optional<Tick> until{};
    };
    // A stretch of the time that a track was with the Grid.
    struct Span {
        std::size_t stretch = 0;
        TrackId track{};
        Tick from = 0;
        std::optional<Tick> until{};
        std::vector<Piece> pieces{};
    };

    // A control in a hand.
    struct Hand {
        std::size_t stretch = 0;
        ModulationDestination destination{};
        std::vector<std::pair<Tick, double>> moves{}; // at least one
        std::optional<Tick> until{};
        bool goes_on = false; // where the transport went to
    };
    template <class Value>
    using Set = std::vector<std::pair<Tick, std::optional<Value>>>;
    // The transport went on from here to there.
    struct Stretch {
        Tick from = 0;
        std::optional<Tick> until{};
        // How it was at the start, and what came after.
        Set<Tempo> tempos{};
        Set<TimeSignature> signatures{};
        // Where the song was on which frame of the device, and how fast it went on: at least
        // one. And where the device lost some.
        struct Mark {
            Tick tick = 0;
            std::uint64_t frame = 0;
            Tempo tempo{};
            std::uint32_t lost = 0;
        };
        std::vector<Mark> marks{};
        std::vector<Mark> gaps{};
        // From which frame on what was played before it counts too.
        std::optional<std::uint64_t> ahead{};
        // It began by going round the loop range, and ended so (REC-22).
        bool came_round = false;
        bool goes_round = false;
        [[nodiscard]] bool broken_off() const noexcept { return came_round && !goes_round; }
    };
    // A sound that is recorded.
    struct Sound {
        std::uint32_t take = 0;
        TrackId track{};
        std::uint64_t file_frame = 0; // of the device, on which its file begins
        bool ahead = false;           // before it is recorded
        bool ended = false;
    };
    // A stretch of the time in which it is, or was, to come onto the track, or beside it.
    struct SoundSpan {
        std::size_t stretch = 0;
        std::uint32_t take = 0;
        Tick from = 0;
        std::optional<Tick> until{};
        bool beside = false; // the track is with the Grid
    };
    // What an armed MIDI Track took, on the frame of the device on which that was in the song.
    struct Played {
        TrackId track{};
        std::int64_t frame = 0;
        MidiMessage message{};
    };
    // A stretch of the time in which that is recorded.
    struct NoteSpan {
        std::size_t stretch = 0;
        TrackId track{};
        Tick from = 0;
        std::optional<Tick> until{};
        bool first = false; // not after a jump: a key may be held since before it
        bool beside = false; // the track is with the Grid
    };
    void open_notes(TrackId track, Tick at, bool first, bool beside);
    void close_notes(TrackId track, Tick at);
    [[nodiscard]] static double tick_at(const Stretch& stretch, double frame,
                                        std::uint32_t sample_rate);
    // The notes of the span, counted from `before` ticks before it, which are what a key held
    // since then makes of it.
    struct SpanNotes {
        std::vector<MidiNote> notes{};
        Tick before = 0;
        // What controllers did meanwhile, as long as each did: ticks counted likewise.
        struct Moved {
            ControllerCurve curve;
            Tick from = 0;
            Tick to = 0;
        };
        std::vector<Moved> controllers{};
        // Whether any note is heard from the start of the span on.
        [[nodiscard]] bool any_heard() const noexcept
        {
            return std::ranges::any_of(notes, [this](const MidiNote& note) {
                return note.start + note.length > before;
            });
        }
    };
    [[nodiscard]] std::vector<SpanNotes::Moved> controllers_of(const NoteSpan& span, Tick until,
                                                               Tick before) const;
    // With or without the keys that are held still.
    [[nodiscard]] SpanNotes notes_of(const NoteSpan& span, Tick until, bool with_held = true) const;
    [[nodiscard]] bool goes_round() const noexcept;
    void write_notes(Project& project, const NoteSpan& span, Tick until, Written& written,
                     bool meanwhile = false) const;

    // Which of the spans is the first of the sound.
    [[nodiscard]] std::size_t first_of(const Sound& sound) const;
    // The track is with the Grid from there on, or with its Timeline again.
    void change_side(TrackId track, Tick at, bool beside);
    static void mark(std::vector<Stretch::Mark>& marks, const RecordedEvent& event);
    // The device's frame on which it was there.
    [[nodiscard]] static double frame_at(const Stretch& stretch, Tick tick,
                                         std::uint32_t sample_rate);

    // The line over the stretch, in ticks from its start.
    [[nodiscard]] std::vector<VoltagePoint> ticks_of(const Stretch& stretch, Tick until,
                                                     std::span<const TapedPoint> points) const;
    void write_into_clips(Project& project, const Modulator& source, std::size_t stretch,
                          Tick until, std::span<const VoltagePoint> points) const;

    [[nodiscard]] Hand* hand_on(const ModulationDestination& destination);
    void close_all(Tick at);
    [[nodiscard]] bool write_tempo(Project& project, Tick now) const;
    void write_span(Project& project, const DestinationSurroundings& around, const Span& span,
                    Tick until) const;
    static void write_hand(Project& project, const DestinationSurroundings& around,
                           const Hand& hand, Tick until);

    [[nodiscard]] Span* open(TrackId track);
    static void close(Span& span, Tick at);
    static void start(Span& span, const Project& project, const RecordedEvent& event);

    std::vector<Stretch> stretches_;
    std::vector<Stretch::Mark> ahead_; // of the one to come
    std::vector<Span> spans_; // in the order they were played
    std::vector<Hand> hands_; // the same
    std::vector<Sound> sounds_;
    std::vector<SoundSpan> sound_spans_;
    std::vector<Played> played_;
    std::vector<NoteSpan> note_spans_;
    std::vector<TrackId> beside_;
    std::vector<TrackId> note_tracks_; // whose notes are recorded now
    std::uint64_t notes_late_ = 0;
    std::uint32_t sample_rate_ = 48'000;
    bool adds_notes_ = false;
    bool begun_ = false;
    bool ended_ = false;
    bool lost_device_ = false;
};

} // namespace evenflow::engine
