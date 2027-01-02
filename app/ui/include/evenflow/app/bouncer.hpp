// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/background_render.hpp>
#include <evenflow/app/project_editor.hpp>

#include <evenflow/engine/bounce.hpp>

#include <string>
#include <vector>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

// Bounce (BNC-1): clips are rendered in the background, while everything plays on; then audio
// clips of them are put into the Project, as one undo step. An edit meanwhile that changes what is
// rendered cancels it.
//
// UI thread only. All it is given must outlive it.
class Bouncer {
public:
    Bouncer(ProjectEditor& editor, engine::Engine& engine);

    // Begins. Of the settings, those of the engine are filled in. Returns why it did not, or
    // nothing.
    std::string begin(const engine::BounceChoice& choice, engine::BounceSettings settings);
    [[nodiscard]] bool running() const noexcept { return render_.running(); }
    void cancel() { render_.cancel(); }
    [[nodiscard]] double progress() const { return render_.progress(); }
    [[nodiscard]] engine::TrackId rendering() const { return render_.rendering(); }

    // Call regularly: puts the clips where they belong once they are all there. Returns what
    // there is to say, if it has come to nothing.
    std::string poll() { return render_.poll(); }
    // The clips that the last one made.
    [[nodiscard]] const std::vector<engine::ClipId>& made() const noexcept { return made_; }

private:
    ProjectEditor& editor_;
    engine::Project& project_;
    engine::Engine& engine_;
    std::vector<engine::ClipId> made_;
    BackgroundRender render_;
};

} // namespace evenflow::app
