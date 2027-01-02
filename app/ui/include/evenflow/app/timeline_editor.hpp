// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/copied_clips.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/timeline_layout.hpp>
#include <evenflow/app/timeline_model.hpp>

#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// What is selected on the Timeline and how it is edited (TED-1 to TED-7, TED-15), without
// widgets. The Project has the edits, and the rule of what gives way (TED-4); this says which
// clips and where to.
//
// Either clips are selected or a span of time over neighbouring rows, never both. A clip that
// is deleted drops out.
//
// A drag is begun, moved and finished. Until it is finished nothing is edited: ghosts() says
// where the clips would land. It is one undo step.
//
// Each edit returns why nothing came of it, or nothing. The models must outlive it.
class TimelineEditor {
public:
    using Tick = engine::Tick;

    TimelineEditor(ProjectEditor& editor, GridModel& grid, TimelineModel& timeline);

    // ---- Selecting (TED-1) ---------------------------------------------------------------
    struct TimeSelection {
        Tick from = 0;
        Tick to = 0;
        std::vector<engine::TrackId> tracks{}; // from the top
        friend bool operator==(const TimeSelection&, const TimeSelection&) = default;
    };
    [[nodiscard]] const std::vector<engine::ClipId>& clips();
    [[nodiscard]] const std::optional<TimeSelection>& time();
    [[nodiscard]] bool anything_selected();
    [[nodiscard]] bool is_selected(engine::ClipId clip) const;
    // Alone; or, `toggled`, to those selected or away from them.
    void select(engine::ClipId clip, bool toggled = false);
    // With all from the one selected last up to it, on the rows between too.
    void select_up_to(engine::ClipId clip);
    // Those that are, if only in part, from `from` to `to` on the tracks of these rows
    // (positions in TimelineModel::rows()); with `added`, to those selected.
    void select_within(Tick from, Tick to, std::size_t row, std::size_t other_row, bool added);
    // Every clip of the tracks. Returns false if there is none.
    bool select_all();
    // Drops the time selection if it is nothing long. The rows of a Group have its tracks.
    void select_time(Tick from, Tick to, std::size_t row, std::size_t other_row);
    void clear_selection();

    // ---- Snapping (TED-2) ----------------------------------------------------------------
    // The steps on offer, the longest first, with their names: "8 bars" to "1/64 T".
    [[nodiscard]] std::vector<std::pair<Tick, std::string>> steps() const;
    // Which of those, or none for the finest lines that are in sight.
    void set_step(std::optional<std::size_t> which) { step_ = which; }
    [[nodiscard]] Tick step(const timeline_layout::Sight& sight) const;
    // To the nearest line, or to the edge of a clip, the position or an end of the loop range
    // if one of these is about as near.
    [[nodiscard]] Tick snapped(Tick tick, const timeline_layout::Sight& sight) const;
    // To the nearest line only.
    [[nodiscard]] Tick to_line(Tick tick, const timeline_layout::Sight& sight) const;

    // ---- Automation (TED-15 to TED-17) ---------------------------------------------------
    // What its edits ask of plugins and CV outputs; without it, of none.
    using Surroundings = std::function<engine::DestinationSurroundings()>;
    void set_surroundings(Surroundings around) { around_ = std::move(around); }
    // Whether clips that are moved, copied or duplicated take the automation of their track over
    // their length along.
    void set_automation_follows(bool follows) noexcept { follows_ = follows; }
    [[nodiscard]] bool automation_follows() const noexcept { return follows_; }
    // Whether the Lane is open: then it is selected with the time on its track.
    using IsOpen = std::function<bool(const engine::ModulationDestination&)>;
    void set_open_lanes(IsOpen is_open) { is_open_ = std::move(is_open); }

    // ---- Dragging (TED-3 to TED-6) -------------------------------------------------------
    enum class Grip {
        move,
        start, // the clip's edges
        end,
        slip, // what it plays, under its edges
    };
    // At `clip`, held at tick `at`: it and the others selected if it is, else it alone.
    void begin_drag(engine::ClipId clip, Grip grip, Tick at);
    // To tick `to`, `rows` rows further down. `copy` moves copies instead, `free` does not
    // snap.
    void drag(Tick to, int rows, bool copy, bool free, const timeline_layout::Sight& sight);
    [[nodiscard]] bool dragging() const noexcept { return drag_.has_value(); }
    // Where clips would land, or are: their kind, colours and what they play are the clip's.
    struct Ghost {
        engine::ClipId clip{};
        engine::TrackId track{};
        Tick start = 0;
        Tick end = 0;
        engine::TrackId from{}; // where the clip still is
        Tick from_start = 0;
        Tick slid = 0; // so much later is what it plays than now, on the Timeline
        friend bool operator==(const Ghost&, const Ghost&) = default;
    };
    [[nodiscard]] std::vector<Ghost> ghosts() const;
    [[nodiscard]] bool dragging_copies() const noexcept { return drag_ && drag_->copy; }
    std::string finish_drag();
    void cancel_drag() { drag_.reset(); }

    // ---- Fades (TED-11, TED-13) ----------------------------------------------------------
    // The handle of the fade at the start or the end of an audio clip, dragged to `to`.
    void begin_fade(engine::ClipId clip, bool at_end);
    void drag_fade(Tick to, bool free, const timeline_layout::Sight& sight);
    // While it is: how long the fade would be.
    struct HeldFade {
        engine::ClipId clip{};
        bool at_end = false;
        double ticks = 0.0;
        friend bool operator==(const HeldFade&, const HeldFade&) = default;
    };
    [[nodiscard]] const std::optional<HeldFade>& held_fade() const noexcept { return fade_; }
    std::string finish_fade();
    void cancel_fade() { fade_.reset(); }
    // Gives each two selected audio clips that touch a crossfade, a beat long; takes them all
    // away if all have one. Of a single clip, with the one that touches its end.
    std::string crossfade();
    // Turns each selected audio clip round, to play backwards or forwards again (TED-10).
    std::string reverse();
    // Takes the marks of dropouts from the selected clips (REC-32).
    std::string dismiss_gaps();
    [[nodiscard]] bool can_dismiss_gaps() const;
    // Writes the tempo of the selected clip into the Timeline, over its length (TMP-13).
    std::string take_tempo();

    // ---- Keys and commands ---------------------------------------------------------------
    // By steps in time, and by tracks of the same kind.
    std::string move_by(int steps, int rows, const timeline_layout::Sight& sight);
    // Trims or slides those selected by a step.
    std::string change_by(Grip grip, int steps, const timeline_layout::Sight& sight);
    // From where to where the time selection goes, or the clips selected; none without either.
    [[nodiscard]] std::optional<engine::LoopRange> selected_range();
    std::string split(); // at the position, or at both ends of the time selection (TED-7)
    [[nodiscard]] CopiedClips copied();
    std::string remove(const char* name = "Delete");
    std::string duplicate();
    // Of a time selection: trims its clips to it, and changes nothing else (TED-8).
    std::string crop();
    // Puts as much empty time as is selected before it on all tracks, or takes it out of all of
    // them (TED-16).
    std::string insert_time();
    std::string remove_time();
    // At the position, from the selected track on down (TED-15). What was pasted is selected.
    std::string paste(const CopiedClips& clips);

    // ---- From elsewhere (TED-18, TED-19) -------------------------------------------------
    // As paste(), at a place: from this track on down.
    std::string put(const CopiedClips& clips, engine::TrackId from, Tick at);
    // Where put() would put them.
    struct Landing {
        engine::TrackId track{};
        Tick start = 0;
        Tick end = 0;
        std::string name;
        friend bool operator==(const Landing&, const Landing&) = default;
    };
    [[nodiscard]] std::vector<Landing> landings(const CopiedClips& clips, engine::TrackId from,
                                                Tick at) const;
    // Files of audio or notes, one below the other from this track on, and on new tracks where
    // there are none of the kind. What cannot be read is left out, and said.
    std::string import(const std::vector<std::filesystem::path>& files, engine::TrackId from,
                       Tick at);
    // The sound or the notes of a file in place of the clip, for as long as that is, and
    // selected (BRW-7).
    std::string replace(engine::ClipId clip, const std::filesystem::path& file, Gesture gesture);
    // An empty clip on a MIDI Track where there is none: as long as `span`, or else a bar from
    // the line before `at`, up to the next clip. Selects it.
    std::string add_clip(engine::TrackId track, Tick at, const std::optional<TimeSelection>& span,
                         const timeline_layout::Sight& sight);

private:
    struct Drag {
        Grip grip = Grip::move;
        engine::ClipId held{};
        std::vector<engine::ClipId> clips{};
        Tick at = 0;
        Tick by = 0;
        int rows = 0;
        bool copy = false;
    };

    [[nodiscard]] engine::DestinationSurroundings around() const;
    // Moves or copies clips, with their automation if it follows them. Within an edit.
    std::vector<engine::ClipId> carry(const std::vector<engine::Project::ClipMove>& moves,
                                      bool copy);
    // Puts automation where it came from, or what every track has onto another one.
    void put_parts(const std::vector<engine::LanePart>& parts, engine::TrackId from,
                   engine::TrackId to, Tick start, Tick end);
    // Whether the time selection has the Lane of one of its tracks.
    [[nodiscard]] bool takes(const engine::ModulationDestination& lane) const;
    [[nodiscard]] const engine::TimelineClip* find(engine::ClipId clip) const;
    // By so much what the clip plays can slide, of `by`.
    [[nodiscard]] Tick slides(const engine::TimelineClip& clip, Tick by) const;
    [[nodiscard]] Tick end_of(const engine::TimelineClip& clip) const;
    // All tracks that can have clips, whether they are folded away or not.
    [[nodiscard]] std::vector<engine::TrackId> tracks() const;
    [[nodiscard]] std::vector<engine::TrackId> tracks_in(std::size_t row, std::size_t other) const;
    // The track that a clip on `from` comes to `rows` further down among those of its kind.
    [[nodiscard]] std::optional<engine::TrackId> track_below(engine::TrackId from, int rows) const;
    // The nearest number of rows to `rows` that all of the clips can go.
    [[nodiscard]] int rows_for(const std::vector<engine::ClipId>& clips, int rows) const;
    [[nodiscard]] std::vector<engine::Project::ClipMove>
    moves(const std::vector<engine::ClipId>& clips, Tick by, int rows) const;
    // `by`, or what brings an edge at one of `edges` onto something near it.
    [[nodiscard]] Tick snapped_move(Tick by, const std::vector<Tick>& edges,
                                    const std::vector<engine::ClipId>& moved,
                                    const timeline_layout::Sight& sight, bool to_lines) const;
    // The nearest edge of a clip, the position or end of the loop range, if one is near.
    [[nodiscard]] std::optional<Tick> near(Tick tick, const std::vector<engine::ClipId>& but,
                                           const timeline_layout::Sight& sight) const;
    // Those from this one on, from the top.
    [[nodiscard]] std::vector<engine::TrackId> tracks_from(engine::TrackId from) const;
    // Which of `onto` each row goes to, from the top; there can be fewer than rows.
    [[nodiscard]] std::vector<engine::TrackId>
    tracks_for(const CopiedClips& clips, const std::vector<engine::TrackId>& onto) const;
    std::vector<engine::ClipId> place(const CopiedClips& clips, Tick at,
                                      const std::vector<engine::TrackId>& onto);

    ProjectEditor& editor_;
    engine::Project& project_;
    GridModel& grid_;
    TimelineModel& timeline_;
    std::vector<engine::ClipId>& clips_; // GridModel::timeline_clips()
    std::optional<TimeSelection> time_;
    std::optional<std::size_t> step_;
    std::optional<Drag> drag_;
    std::optional<HeldFade> fade_;
    Surroundings around_;
    IsOpen is_open_;
    bool follows_ = true;
    // A clip was selected: it is what is worked on, whatever was selected in the Grid.
    void show_selected();
    [[nodiscard]] double fade_units_per_tick(const engine::TimelineClip& clip) const;
};

} // namespace evenflow::app
