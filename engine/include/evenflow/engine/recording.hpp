// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Recording a performance in the Grid into the Timeline (REC-1 to REC-9).
//
// The audio thread says what each track does, on which tick, through a queue
// (Engine::take_recorded()). Recording, on the UI thread, keeps that and writes it into a
// Project: at the end as one edit, and before that into the copy that is saved for recovery.

#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/tempo_map.hpp>

#include <cstdint>
#include <optional>
#include <vector>

namespace evenflow::engine {

// What the audio thread tells while it records.
struct RecordedEvent {
    enum class Kind : std::uint8_t {
        begins,    // the transport runs from `tick` on, at the start or after it went elsewhere;
                   // what the tracks do there comes after it
        breaks,    // and here it goes elsewhere
        ends,      // the recording does
        with_grid, // the track is with the Grid from here on
        starts,    // its clip starts, so far after its start marker
        goes_on,   // its clip, which played already, is there in it
        stops,
        with_timeline, // the track is with its Timeline again
    };
    Kind kind = Kind::begins;
    Tick tick = 0;
    TrackId track{};
    ClipId clip{};
    // How far in: in ticks of the clip, or for an audio clip without Stretch in seconds of its
    // file.
    double place = 0.0;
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

    [[nodiscard]] bool begun() const noexcept { return begun_; }
    [[nodiscard]] bool ended() const noexcept { return ended_; }
    // Ends it there, if nothing more is to come.
    void end(Tick at);

    // Puts what is recorded up to `now` into the Timelines, and into the Lanes there, which
    // rested, the values that counted (REC-2, REC-3). Tracks that are gone are left out. Returns
    // those that have some.
    std::vector<TrackId> write(Project& project, const DestinationSurroundings& around,
                               Tick now) const;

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
        TrackId track{};
        Tick from = 0;
        std::optional<Tick> until{};
        std::vector<Piece> pieces{};
    };

    [[nodiscard]] Span* open(TrackId track);
    static void close(Span& span, Tick at);
    static void start(Span& span, const Project& project, const RecordedEvent& event);

    std::vector<Span> spans_; // in the order they were played
    bool begun_ = false;
    bool ended_ = false;
};

} // namespace evenflow::engine
