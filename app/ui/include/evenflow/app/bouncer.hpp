// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/render_queue.hpp>

#include <evenflow/engine/bounce.hpp>

#include <string>
#include <vector>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

// Bounce (BNC-1): clips are rendered in the background, while everything plays on; then audio
// clips of them are put into the Project, as one undo step. An edit meanwhile of a track they
// are on, or of the tempo, cancels it.
//
// UI thread only. All it is given must outlive it.
class Bouncer {
public:
    Bouncer(ProjectEditor& editor, engine::Engine& engine);

    // Begins. Of the settings, those of the engine are filled in. Returns why it did not, or
    // nothing.
    std::string begin(const engine::BounceChoice& choice, engine::BounceSettings settings);
    [[nodiscard]] bool running() const noexcept { return !parts_.empty(); }
    void cancel();
    [[nodiscard]] double progress() const { return queue_.progress(); }
    [[nodiscard]] engine::TrackId rendering() const { return queue_.rendering(); }

    // Call regularly: puts the clips where they belong once they are all there. Returns what
    // there is to say, if it has come to nothing.
    std::string poll();
    // The clips that the last one made.
    [[nodiscard]] const std::vector<engine::ClipId>& made() const noexcept { return made_; }

private:
    [[nodiscard]] bool changed() const;
    [[nodiscard]] std::string failed(const std::string& why);

    ProjectEditor& editor_;
    engine::Project& project_;
    engine::Engine& engine_;
    engine::BounceSettings settings_;
    std::vector<engine::BouncedPart> parts_; // none while there is nothing to do
    std::vector<engine::Track> before_;      // the tracks they are on
    engine::TempoMap song_;                  // as it was
    std::vector<engine::ClipId> made_;
    RenderQueue queue_;
};

} // namespace evenflow::app
