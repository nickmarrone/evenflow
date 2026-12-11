// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// The launch quantization values the user can choose (TR-10), in menu order:
// None, the bar and note values from longest to shortest, then their
// triplets.
[[nodiscard]] std::vector<engine::LaunchQuantization> launch_quantization_choices();
// How a value is shown: "None", "4 bars", "1 bar", "1/16", "1/8 triplet".
[[nodiscard]] std::string launch_quantization_name(engine::LaunchQuantization quantization);

// What the Grid view shows and does (UI-3, GRID-3), without any widgets:
// tracks are columns and Scenes rows, addressed by position. Every edit goes
// to the Project and is handed to the engine at once, so it is heard from
// the next audio block.
//
// UI thread only. The Project and the engine must outlive the model.
class GridModel {
public:
    // How one Slot looks.
    struct SlotView {
        bool filled = false;
        std::string name; // the clip's name, empty for an empty Slot
        bool playing = false;
        // Launched, and waiting for its quantization boundary (GRID-5).
        bool pending = false;
        double progress = 0.0; // 0 to 1 through the clip while playing
    };

    GridModel(engine::Project& project, engine::Engine& engine);

    [[nodiscard]] std::size_t track_count() const noexcept { return project_.tracks().size(); }
    [[nodiscard]] std::size_t scene_count() const noexcept { return project_.scene_count(); }
    [[nodiscard]] std::string track_name(std::size_t track) const;
    [[nodiscard]] bool is_midi_track(std::size_t track) const;
    [[nodiscard]] SlotView slot(std::size_t track, std::size_t scene) const;

    // Imports `file` into a Slot, replacing its clip: an audio file on an
    // Audio Track, a Standard MIDI File on a MIDI Track (MID-2), where a file
    // with several tracks fills the Slots below as well. Returns an empty
    // string, or a message for the user saying why the file was not imported.
    std::string import_file(std::size_t track, std::size_t scene,
                            const std::filesystem::path& file);
    // Creates an empty MIDI clip in a Slot of a MIDI Track, replacing its clip
    // (MID-1). Returns an empty string, or a message saying why not.
    std::string create_midi_clip(std::size_t track, std::size_t scene);
    // Where a MIDI Track sends its notes (TRK-12); empty for nowhere. Returns an
    // empty string, or a message saying why not.
    std::string set_midi_output(std::size_t track,
                                std::optional<engine::MidiOutputTarget> output);
    // Empties a Slot; a clip playing there fades out.
    void remove_clip(std::size_t track, std::size_t scene);

    // Editing (GRID-6). Tracks and Scenes are addressed by position. Each
    // edit reaches the engine as a new render graph, so it works while
    // playing: clips it does not touch play on, and what it removes fades
    // out. Positions out of range throw std::out_of_range.
    void add_audio_track(const std::string& name);
    void add_midi_track(const std::string& name);
    void remove_track(std::size_t track);
    void duplicate_track(std::size_t track);
    void rename_track(std::size_t track, const std::string& name);
    void set_track_colour(std::size_t track, std::optional<engine::Colour> colour);
    // Moves a track to position `to`.
    void move_track(std::size_t track, std::size_t to);

    void add_scene(const std::string& name = {});
    void remove_scene(std::size_t scene);
    void duplicate_scene(std::size_t scene);
    void rename_scene(std::size_t scene, const std::string& name);
    void set_scene_colour(std::size_t scene, std::optional<engine::Colour> colour);
    [[nodiscard]] std::string scene_name(std::size_t scene) const;
    // What a Scene's row header shows (GRID-12): its number, which is its
    // position counted from 1, then its name if it has one.
    [[nodiscard]] std::string scene_label(std::size_t scene) const;
    void move_scene(std::size_t scene, std::size_t to);

    void rename_clip(std::size_t track, std::size_t scene, const std::string& name);
    void set_clip_colour(std::size_t track, std::size_t scene,
                         std::optional<engine::Colour> colour);
    // Copies a clip into the next empty Slot below it; does nothing if there
    // is none.
    void duplicate_clip(std::size_t track, std::size_t scene);
    // Move or copy a clip to another Slot, replacing any clip there. Return
    // an empty string, or a message for the user saying why the clip was
    // refused (an audio clip on a MIDI Track, or a MIDI clip on an Audio Track).
    std::string move_clip(std::size_t from_track, std::size_t from_scene, std::size_t to_track,
                          std::size_t to_scene);
    std::string copy_clip(std::size_t from_track, std::size_t from_scene, std::size_t to_track,
                          std::size_t to_scene);

    // A filled Slot's launch control (GRID-3); does nothing for an empty one.
    void launch(std::size_t track, std::size_t scene);
    // A Scene's launch control (GRID-10): launches every clip in its row and
    // stops the tracks whose Slot in it is empty, all on the same boundary.
    void launch_scene(std::size_t scene);
    // A track's stop control (GRID-3).
    void stop(std::size_t track);

    // The Project's global launch quantization (TR-10).
    [[nodiscard]] engine::LaunchQuantization launch_quantization() const noexcept
    {
        return project_.launch_quantization();
    }
    void set_launch_quantization(engine::LaunchQuantization quantization);

    // A filled Slot's clip's launch quantization (TR-11): empty for Global.
    // Throws std::invalid_argument for an empty Slot.
    [[nodiscard]] std::optional<engine::LaunchQuantization>
    clip_launch_quantization(std::size_t track, std::size_t scene) const;
    void set_clip_launch_quantization(std::size_t track, std::size_t scene,
                                      std::optional<engine::LaunchQuantization> quantization);

    // Call regularly (as on each repaint): frees what the audio thread has
    // finished with.
    void refresh() noexcept { engine_.reclaim(); }

private:
    [[nodiscard]] engine::TrackId track_id(std::size_t track) const;

    engine::Project& project_;
    engine::Engine& engine_;
};

} // namespace evenflow::app
