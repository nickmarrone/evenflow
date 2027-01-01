// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/timeline_layout.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/waveform_overview.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// What the Timeline shows (UI-120 to UI-125), and what its view can do: locate and set the
// loop range. The tracks and which of them is selected are the Grid's (GridModel).
//
// UI thread only. What it is given must outlive it.
class TimelineModel {
public:
    TimelineModel(ProjectEditor& editor, engine::Engine& engine, GridModel& grid);

    // The tracks with a row, by position: those with a column in the Grid, but for Returns.
    [[nodiscard]] std::vector<std::size_t> rows() const;

    // How a clip looks (UI-122).
    struct ClipView {
        engine::ClipId id{};
        std::string name;
        engine::Tick start = 0;
        engine::Tick end = 0; // the next clip's start, where it is cut short there (TLN-5)
        bool midi = false;
        bool active = true;
        bool offline = false; // its file is missing
        bool reversed = false; // it plays backwards (TED-10)
        bool frozen = false;   // it plays what was rendered of it (FRZ-1)
        bool plays = false;
        bool with_grid = false; // its track is, so that it waits for that to come back
        std::optional<engine::Colour> colour{}; // else its track's
        std::vector<engine::Tick> comes_round{}; // where its loop starts again
        struct Fade {
            double ticks = 0.0; // how long it is
            double curve = 0.0;
            friend bool operator==(const Fade&, const Fade&) = default;
        };
        Fade fade_in{}; // of an audio clip (TED-11)
        Fade fade_out{};
        // With the clip it touches there (TED-13): so far to either side of the cut.
        struct Crossfade {
            engine::Tick reach = 0;
            bool equal_power = true;
            friend bool operator==(const Crossfade&, const Crossfade&) = default;
        };
        std::optional<Crossfade> crossfade_in{};
        std::optional<Crossfade> crossfade_out{};
        // Where the device lost some of it as it was recorded (REC-32), in the song.
        struct Gap {
            engine::Tick at = 0;
            double milliseconds = 0.0; // about; 0 if that is not known
            friend bool operator==(const Gap&, const Gap&) = default;
        };
        std::vector<Gap> gaps{};
        friend bool operator==(const ClipView&, const ClipView&) = default;
    };
    // Those of the track that are at least in part from `from` up to `to`, in order. A Group
    // has none of its own.
    [[nodiscard]] std::vector<ClipView> clips(std::size_t track, engine::Tick from,
                                              engine::Tick to) const;
    // The same of a row of takes of the track, the lowest being 0 (TakesModel). What notes()
    // and sound() are asked for can be a take.
    [[nodiscard]] std::vector<ClipView> takes(engine::TrackId track, std::size_t row,
                                              engine::Tick from, engine::Tick to) const;

    // A note as a clip shows it, its pitch from 0, the lowest of the clip, to 1.
    struct NoteMark {
        engine::Tick start = 0;
        engine::Tick end = 0;
        double pitch = 0.5;
        friend bool operator==(const NoteMark&, const NoteMark&) = default;
    };
    // Those that sound from `from` up to `to`, no more than there is a point in drawing.
    [[nodiscard]] std::vector<NoteMark> notes(engine::ClipId clip, engine::Tick from,
                                              engine::Tick to) const;
    // The lowest and highest sample of an audio clip in each of `columns` spans of time of
    // `ticks` each, from `from` on. Empty while its file is missing; zero where its waveform
    // is not worked out yet.
    [[nodiscard]] std::vector<engine::Peak> sound(engine::ClipId clip, double from, double ticks,
                                                  std::size_t columns) const;
    // Whether the waveform of the clip is worked out to its end, so that it need not be read
    // again.
    [[nodiscard]] bool sound_complete(engine::ClipId clip) const;

    // What a track that plays only CV sends out now (UI-121): "pitch" and "gate" of its first
    // voice, or its level. Empty for one that is heard. An output that the device lacks has
    // no volts.
    struct Voltage {
        std::string name;
        std::optional<double> volts;
        friend bool operator==(const Voltage&, const Voltage&) = default;
    };
    [[nodiscard]] std::vector<Voltage> voltages(std::size_t track,
                                                const std::vector<engine::CvOutput>& outputs) const;

    // Goes up with what is edited, so that a view can tell that it has to paint again.
    [[nodiscard]] std::size_t edits() const { return editor_.history().position(); }

    // The end of the last clip (TLN-12), 0 without one.
    [[nodiscard]] engine::Tick end() const;

    struct Now {
        bool playing = false;
        engine::Tick position = 0;
        // The tempos and time signatures, with that which plays where there is only one.
        engine::TempoMap song{};
        engine::TimeSignature signature{}; // at the position
        friend bool operator==(const Now&, const Now&) = default;
    };
    [[nodiscard]] Now now() const;
    // To a place on the Timeline (TR-15).
    void locate(engine::Tick tick);
    // By so much, with the keys: to a line `step` apart first, from a place between two. It
    // counts from where the last one asked to go, until the engine has got there.
    void step_position(engine::Tick by, engine::Tick step);

    [[nodiscard]] engine::LoopRange loop_range() const { return project_.loop_range(); }
    [[nodiscard]] bool loops() const { return project_.loops(); }
    // Whether only that range is recorded (REC-21).
    [[nodiscard]] bool punches() const { return project_.record_settings().punches; }
    // An undo step (TR-18), which a gesture is one of. Moved into what is allowed: from tick
    // 0 on, and no shorter than the least. Says why nothing changed, if Lock holds it back.
    std::string set_loop_range(engine::LoopRange range, Gesture gesture = {});
    // No undo step, and never held back.
    void set_loops(bool on);

private:
    [[nodiscard]] std::vector<ClipView> views(const std::vector<engine::TimelineClip>& row,
                                              const engine::TrackPlayback& playback,
                                              engine::Tick from, engine::Tick to) const;
    [[nodiscard]] const engine::TimelineClip* find(engine::ClipId clip) const;
    [[nodiscard]] const engine::TempoMap& song() const;

    ProjectEditor& editor_;
    engine::Project& project_;
    mutable engine::TempoMap played_; // at the tempo that plays
    engine::Engine& engine_;
    GridModel& grid_;
    // Where locate() last asked to go, and where the engine was then.
    struct Asked {
        engine::Tick to = 0;
        engine::Tick from = 0;
        std::chrono::steady_clock::time_point at{};
    };
    std::optional<Asked> asked_;
};

} // namespace evenflow::app
