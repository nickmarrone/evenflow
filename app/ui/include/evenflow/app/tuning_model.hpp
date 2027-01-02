// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/own_files.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/tuning.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {
class Engine;
class PluginHost;
}

namespace evenflow::app {

class ProjectSession;

// What plays the track's notes in no tuning, in words; empty if it all does, or if the track's
// notes are as they are without one (SCL-6).
[[nodiscard]] std::string untuned(const engine::Project& project, const engine::Track& track,
                                  const engine::PluginHost& plugins);

// The user's tunings, those of the open Project and of its MIDI Tracks, and how they are changed
// (SCL-3, SCL-6). UI thread only.
class TuningModel {
public:
    // The user's are the scale files in `folder`, each with a mapping of its name if there is
    // one. A file that is loaded is copied there.
    TuningModel(ProjectSession& session, engine::Engine& engine, std::filesystem::path folder);

    // None: the Project.
    using Of = std::optional<engine::TrackId>;
    struct Row {
        Of of{};
        std::string name; // "The Project", or the track's
        bool as_project = false; // the track has none of its own
        std::optional<std::string> scale{}; // none: equal temperament
        std::string about{};   // "5 notes, C is 261.626 Hz"
        std::string warning{}; // untuned()
        // Its notes go to what a pitch bend can be for; and the range, if it is on.
        bool can_bend = false;
        std::optional<double> bend_range{};
    };
    // The Project first, then the MIDI Tracks in their order.
    [[nodiscard]] std::vector<Row> rows() const;
    // The names of the user's tunings.
    [[nodiscard]] std::vector<std::string> names() const;
    [[nodiscard]] double reference() const;

    // Each is one undo step, and returns why it did not work, or nothing.
    std::string choose(Of of, const std::string& name);
    std::string choose_equal(Of of);
    std::string choose_project(engine::TrackId track);
    // A scale file, or a mapping for the scale that is there.
    std::string load(Of of, const std::filesystem::path& file);
    // Another name for one of the user's tunings, and taking one away, each with its mapping
    // (DEV-10). A Project that uses it has its own copy and stays as it is.
    std::string rename(const std::string& from, const std::string& to);
    std::string remove(const std::string& name, const Trash& trash);
    // Of all there are in the Project, held to its range.
    std::string set_reference(double hz);
    std::string set_bend_range(engine::TrackId track, std::optional<double> semitones);

    // Changes as the folder is written to from here.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }

private:
    std::string set(Of of, std::optional<engine::ChosenTuning> tuning);
    [[nodiscard]] const engine::ChosenTuning& tuning_of(Of of) const;
    // With the Project's reference. Throws what ChosenTuning's constructor does.
    [[nodiscard]] engine::ChosenTuning read(const std::string& name) const;
    [[nodiscard]] std::filesystem::path file_of(const std::string& name, const char* ending) const;

    ProjectSession& session_;
    engine::Engine& engine_;
    std::filesystem::path folder_;
    std::uint64_t version_ = 0;
};

} // namespace evenflow::app
