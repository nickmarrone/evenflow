// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/recording.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::app {

// Add notes (GRID-76): what is played on an armed MIDI Track is added to the clip of a Slot, at
// the place at which that is heard, and is heard itself from the next pass on. Once it ends, all
// of it is one undo step.
//
// UI thread only. The editor, the engine and the model of Record must outlive it.
class SlotNotes {
public:
    SlotNotes(ProjectEditor& editor, engine::Engine& engine, RecordModel& record);
    ~SlotNotes();
    SlotNotes(const SlotNotes&) = delete;
    SlotNotes& operator=(const SlotNotes&) = delete;
    SlotNotes(SlotNotes&&) = delete;
    SlotNotes& operator=(SlotNotes&&) = delete;

    // Whether the Slot has the control: it holds a MIDI clip, and its track is armed.
    [[nodiscard]] bool can_add(engine::TrackId track, std::size_t scene) const;
    [[nodiscard]] bool adds(engine::TrackId track, std::size_t scene) const;
    // Begins, and launches the clip unless it plays or is about to; or ends. One clip of a track
    // at a time. Lock holds back that it begins.
    void press(engine::TrackId track, std::size_t scene);

    // Call regularly, after RecordModel::poll().
    void poll();
    // Ends all of them, for when the Project is about to go.
    void finish();
    [[nodiscard]] bool busy() const;
    [[nodiscard]] std::uint64_t written() const noexcept { return written_; }
    // Puts what was played up to now into a copy of the Project.
    void put_so_far(engine::Project& project) const { put(project, true); }

private:
    // From `frame` of the device on the clip is at `place` and goes on by `rate` ticks a frame,
    // until the next of them.
    struct Place {
        std::optional<engine::ClipId> clip{};
        std::int64_t frame = 0;
        double place = 0.0;
        double rate = 0.0;
        [[nodiscard]] double at(std::int64_t when) const noexcept
        {
            return place + static_cast<double>(when - frame) * rate;
        }
    };
    struct Key {
        std::uint8_t channel = 0;
        std::uint8_t pitch = 0;
        std::uint8_t velocity = 0;
        std::int64_t from = 0;
        double place = 0.0;
    };
    // A step of a controller (MID-43): there it is from that place of the clip on.
    struct Moved {
        engine::MidiController controller{};
        int step = 0;
        std::int64_t frame = 0;
        double place = 0.0;
        double rate = 0.0;
    };
    struct Adding {
        engine::ClipId clip{};
        std::vector<Moved> moved{};
        std::vector<Key> held{};
        std::vector<engine::MidiNote> notes{}; // that have ended, in the order they did
    };

    void hear(const engine::RecordedEvent& event);
    void press_key(engine::TrackId track, Adding& adding, const engine::MidiMessage& message,
                   std::int64_t frame);
    // The place of that clip at that frame; none while it does not play.
    [[nodiscard]] const Place* place_at(engine::TrackId track, engine::ClipId clip,
                                        std::int64_t frame) const;
    // Each as long as it was moved.
    static void put_controllers(engine::Project& project, const engine::MidiClip& clip,
                                const Adding& adding);
    [[nodiscard]] engine::MidiNote note_of(engine::TrackId track, const Adding& adding,
                                           const Key& key, std::int64_t until) const;
    void end(engine::TrackId track);
    void put(engine::Project& project, bool with_held) const;
    void put(engine::Project& project, engine::TrackId track, const Adding& adding,
             bool with_held) const;
    [[nodiscard]] std::int64_t heard_now() const; // the frame that is heard now

    ProjectEditor& editor_;
    engine::Engine& engine_;
    RecordModel& record_;
    std::map<engine::TrackId, Adding> adding_;
    std::map<engine::TrackId, std::deque<Place>> places_; // the latest, of each armed track
    std::uint64_t written_ = 0;
};

} // namespace evenflow::app
