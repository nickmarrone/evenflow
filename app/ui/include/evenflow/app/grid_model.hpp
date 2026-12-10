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
    [[nodiscard]] SlotView slot(std::size_t track, std::size_t scene) const;

    // Imports `file` into a Slot, replacing its clip. Returns an empty string,
    // or a message for the user saying why the file was not imported.
    std::string import_file(std::size_t track, std::size_t scene,
                            const std::filesystem::path& file);
    // Empties a Slot; a clip playing there fades out.
    void remove_clip(std::size_t track, std::size_t scene);

    // A filled Slot's launch control (GRID-3); does nothing for an empty one.
    void launch(std::size_t track, std::size_t scene);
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
    engine::Project& project_;
    engine::Engine& engine_;
};

} // namespace evenflow::app
