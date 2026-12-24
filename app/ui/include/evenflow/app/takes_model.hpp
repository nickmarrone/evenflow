// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/copied_clips.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/timeline_editor.hpp>
#include <evenflow/app/timeline_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/takes.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace evenflow::app {

// The take rows under the tracks of the Timeline (UI-147, UI-148): which are open, what is
// selected in them, and choosing from them (TAKE-5, TAKE-7, TAKE-8, TAKE-10).
//
// A row is counted from the lowest, which has the oldest takes: a new one comes on top and
// changes no other's number.
//
// Each edit returns why nothing came of it, or nothing. UI thread only. The models must
// outlive it.
class TakesModel {
public:
    using Tick = engine::Tick;

    TakesModel(ProjectEditor& editor, engine::Engine& engine, GridModel& grid,
               TimelineModel& timeline, TimelineEditor& clips);
    ~TakesModel();
    TakesModel(const TakesModel&) = delete;
    TakesModel& operator=(const TakesModel&) = delete;
    TakesModel(TakesModel&&) = delete;
    TakesModel& operator=(TakesModel&&) = delete;

    // ---- What there is -------------------------------------------------------------------
    [[nodiscard]] std::size_t rows(engine::TrackId track) const;
    // "Take 2", or with a name that was given to a take in it: "Take 2, the soft one".
    [[nodiscard]] std::string name(engine::TrackId track, std::size_t row) const;
    struct TakeView {
        TimelineModel::ClipView clip;
        std::vector<engine::TickSpan> used{}; // by the track (TAKE-9)
        bool broken_off = false;
        friend bool operator==(const TakeView&, const TakeView&) = default;
    };
    // Those that are at least in part from `from` up to `to`.
    [[nodiscard]] std::vector<TakeView> takes(engine::TrackId track, std::size_t row, Tick from,
                                              Tick to) const;

    // ---- Which are open ------------------------------------------------------------------
    // Only where there are any.
    [[nodiscard]] bool open(engine::TrackId track) const;
    void switch_track(engine::TrackId track);
    // Closes those of the tracks if all of them are open.
    void switch_tracks(const std::vector<engine::TrackId>& tracks);
    [[nodiscard]] std::vector<std::uint64_t> remembered() const;
    void open_again(const std::vector<std::uint64_t>& tracks);

    // ---- Selecting (UI-148) --------------------------------------------------------------
    // While something is selected here, nothing is among the clips.
    struct Selected {
        engine::TrackId track{};
        std::size_t row = 0;
        Tick from = 0;
        Tick to = 0;
        friend bool operator==(const Selected&, const Selected&) = default;
    };
    [[nodiscard]] const std::optional<Selected>& selected();
    void select(engine::ClipId take);
    void select(engine::TrackId track, std::size_t row, Tick from, Tick to);
    // To the take before or after the one selected, or the nearest to `at`; or to the row above
    // or below, with the same time if that has a take there.
    void select_next(engine::TrackId track, std::size_t row, bool forward, Tick at);
    void clear_selection() { selected_.reset(); }

    // ---- Choosing ------------------------------------------------------------------------
    // Puts what is selected on the track.
    std::string use();
    // The button of a row: what is selected there, or its take if it has only one, or that at
    // the position.
    std::string use_row(engine::TrackId track, std::size_t row);
    // *Next take* and *Previous take*: to the row below or above, for the selected clips, for a
    // time selected, or for what is selected here.
    std::string use_next(bool below);

    // ---- Listening (TAKE-8) --------------------------------------------------------------
    [[nodiscard]] bool listens(engine::TrackId track, std::size_t row) const;
    // Or no more. No undo step, and never held back.
    void switch_listening(engine::TrackId track, std::size_t row);

    // ---- The takes themselves (TAKE-10) --------------------------------------------------
    // Which take of a row its menu is for, by the rule of use_row().
    [[nodiscard]] std::optional<engine::ClipId> take_of(engine::TrackId track,
                                                        std::size_t row) const;
    [[nodiscard]] std::optional<engine::Colour> colour(engine::ClipId take) const;
    // The name that it was given; empty for that of its recording.
    [[nodiscard]] std::string own_name(engine::ClipId take) const;
    std::string rename(engine::ClipId take, const std::string& name);
    std::string set_colour(engine::ClipId take, std::optional<engine::Colour> colour);
    std::string remove(engine::ClipId take);
    // What is selected, the whole takes of it.
    std::string remove_selected();
    std::string remove_unused(const std::vector<engine::TrackId>& tracks);
    [[nodiscard]] bool can_remove_unused(const std::vector<engine::TrackId>& tracks) const;
    // For the clipboard, from where it goes to a track or a Slot.
    [[nodiscard]] CopiedClips copied();

private:
    struct Place {
        engine::TrackId track{};
        Tick from = 0;
        Tick to = 0;
        friend bool operator==(const Place&, const Place&) = default;
    };

    [[nodiscard]] const engine::Track* track_of(engine::TrackId track) const;
    [[nodiscard]] const std::vector<engine::TimelineClip>* row_of(engine::TrackId track,
                                                                  std::size_t row) const;
    // The takes of a row that have something from `from` up to `to`.
    [[nodiscard]] std::vector<engine::ClipId> within(engine::TrackId track, std::size_t row,
                                                     Tick from, Tick to) const;
    [[nodiscard]] Tick end_of(const engine::TimelineClip& take) const;
    // The row that the track plays at that place, if it plays one.
    [[nodiscard]] std::optional<std::size_t> played(const Place& place) const;
    // The next row with a take there; from the end if `row` is none.
    [[nodiscard]] std::optional<std::size_t> next_row(const Place& place,
                                                      std::optional<std::size_t> row,
                                                      bool below) const;
    [[nodiscard]] bool listening() const;
    // An edit that takes takes away.
    template <class Make>
    std::string remove_by(const char* name, Make make);
    void hear(engine::Project& project) const;

    ProjectEditor& editor_;
    engine::Project& project_;
    engine::Engine& engine_;
    GridModel& grid_;
    TimelineModel& timeline_;
    TimelineEditor& clips_;
    std::set<engine::TrackId> open_;
    std::optional<Selected> selected_;
    std::map<engine::TrackId, std::size_t> listens_; // to that row
    // What use_next() has put there last, and the places it is for: a take can be shorter.
    struct Compared {
        std::vector<engine::ClipId> clips{};
        std::vector<Place> places{};
        std::vector<std::size_t> rows{}; // of each place, also where little of it is heard
    };
    Compared compared_;
};

} // namespace evenflow::app
