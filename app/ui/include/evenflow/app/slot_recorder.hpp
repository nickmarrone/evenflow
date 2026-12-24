// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/recording.hpp>
#include <evenflow/engine/slot_recording.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace evenflow::app {

// Records into the empty Slots of armed tracks (GRID-72 to GRID-79): each is a clip that plays
// on the sample on which it ends, and is written into the Project as one undo step with those
// that were begun with it.
//
// UI thread only. The editor, the engine and the model of Record must outlive it.
class SlotRecorder {
public:
    SlotRecorder(ProjectEditor& editor, engine::Engine& engine, RecordModel& record);
    ~SlotRecorder();
    SlotRecorder(const SlotRecorder&) = delete;
    SlotRecorder& operator=(const SlotRecorder&) = delete;
    SlotRecorder(SlotRecorder&&) = delete;
    SlotRecorder& operator=(SlotRecorder&&) = delete;

    // That of the clips it makes (AUD-31).
    void set_default_stretch_mode(engine::StretchMode mode) noexcept { stretch_mode_ = mode; }
    // Record length (GRID-73), in bars: 0 for Open. From the next one on.
    [[nodiscard]] int bars() const;
    void set_bars(int bars);

    enum class State : std::uint8_t {
        waits, // for its boundary
        records,
        ends,  // it is a clip already, which has yet to be written
    };
    struct Now {
        State state = State::waits;
        engine::Tick length = 0;     // so far
        engine::Tick wanted = 0;     // 0 for Open
        bool then_stops = false;
        // How long until it begins, or ends, if it waits for that and the transport runs.
        std::optional<engine::Tick> left{};
    };
    // What is recorded into the Slot, if anything is.
    [[nodiscard]] std::optional<Now> at(engine::TrackId track, std::size_t scene) const;
    [[nodiscard]] std::optional<Now> on(engine::TrackId track) const; // its newest
    [[nodiscard]] std::optional<engine::ClipId> clip_at(engine::TrackId track,
                                                        std::size_t scene) const;
    // What its clip will be called.
    [[nodiscard]] std::string name_at(engine::TrackId track, std::size_t scene) const;
    // Whether anything is recorded into a Slot of that Scene, which is not to be moved or
    // deleted until it is written (GRID-78); and the same for a track.
    [[nodiscard]] bool in_scene(std::size_t scene) const;
    [[nodiscard]] bool in_track(engine::TrackId track) const;
    // Whether the Slot has a record control: its track is armed, and it is empty.
    [[nodiscard]] bool can_record(engine::TrackId track, std::size_t scene) const;

    // What follows returns why nothing happened, or nothing.
    //
    // The control of a Slot: begins a recording there on the next boundary, calls that off, or
    // ends it on the next boundary.
    std::string press(engine::TrackId track, std::size_t scene);
    // Record Scene (GRID-75): all empty Slots of armed tracks, or it ends those.
    [[nodiscard]] bool can_record_scene(std::size_t scene) const;
    std::string press_scene(std::size_t scene);
    // Below the last clip of each of those tracks that is armed, with a new Scene if there is no
    // room (GRID-77).
    std::string record_below(std::span<const engine::TrackId> tracks);
    void set_then_stops(engine::TrackId track, std::size_t scene, bool stops);

    // Call regularly, after RecordModel::poll().
    void poll();
    // Ends all of them where they are and writes them, for when the Project is about to go.
    void finish();
    [[nodiscard]] bool busy() const noexcept { return !items_.empty(); }
    [[nodiscard]] std::uint64_t written() const noexcept { return written_; }
    // Whether the clip is on its way into the Project.
    [[nodiscard]] bool is_to_come(engine::ClipId clip) const noexcept;
    // Puts what there is up to now into a copy of the Project, for recovery; and the files.
    void put_so_far(engine::Project& project) const;
    void add_files(std::vector<engine::ListedRecording>& files) const;
    void forget_files() { written_files_.clear(); }
    // What there is to say, once.
    [[nodiscard]] std::optional<std::string> take_message();

private:
    struct Item {
        engine::TrackId track{};
        engine::SceneId scene{};
        std::uint32_t group = 0;
        std::shared_ptr<engine::SlotRecording> recording{};
        std::optional<RecordModel::NewSound> sound{};
        std::optional<engine::Recording> notes{}; // of a MIDI Track, once it has begun
        std::size_t marks = 0; // of the recording's Anchors, that `notes` knows
        std::size_t keys = 0;  // that the engine was told of
        std::future<std::shared_ptr<const engine::AudioData>> reading{};
        std::shared_ptr<const engine::AudioData> audio{};
        std::string trouble{};
        bool ready = false;
        std::chrono::steady_clock::time_point since{}; // it was
    };
    struct Place {
        engine::TrackId track{};
        std::size_t scene = 0;
    };

    [[nodiscard]] const Item* find(engine::TrackId track, std::size_t scene) const;
    [[nodiscard]] Item* find(engine::TrackId track, std::size_t scene)
    {
        return const_cast<Item*>(std::as_const(*this).find(track, scene));
    }
    [[nodiscard]] std::optional<std::size_t> position_of(engine::SceneId scene) const;
    std::string begin(std::span<const Place> places);
    void end(Item& item);
    void hear(const engine::RecordedEvent& event);
    void follow_notes(Item& item);
    // Whether all of it is there; with `patient` false, all that is to come.
    [[nodiscard]] bool look_at(Item& item, bool patient);
    void write(std::vector<Item> items);
    void write_ready(bool patient);
    // Its clip from what there is; none if that is nothing.
    [[nodiscard]] std::optional<engine::AnyClip> clip_of(const Item& item,
                                                         engine::Project& project) const;

    ProjectEditor& editor_;
    engine::Engine& engine_;
    RecordModel& record_;
    engine::StretchMode stretch_mode_ = engine::StretchMode::high_quality;
    std::vector<Item> items_; // in the order they were begun
    std::deque<engine::RecordedEvent> lately_; // what was played, for the keys that are held
    // Written, while the engine goes over from memory to the file.
    std::vector<std::pair<std::shared_ptr<engine::SlotRecording>,
                          std::chrono::steady_clock::time_point>> settling_;
    static void add_file(const Item& item, const engine::Project& project,
                         std::vector<engine::ListedRecording>& files);
    std::vector<engine::ListedRecording> written_files_;
    std::uint64_t written_ = 0;
    std::optional<std::string> message_;
};

} // namespace evenflow::app
