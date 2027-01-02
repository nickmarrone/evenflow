// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/background_render.hpp>
#include <evenflow/app/project_editor.hpp>

#include <evenflow/engine/freeze.hpp>

#include <string>
#include <vector>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

// Freeze and Unfreeze (FRZ-1): tracks, or Groups with all that is in them, are rendered in the
// background, one after the other, and play as before until all of them are; then freezing them
// is one undo step (FRZ-7). An edit meanwhile that changes what is rendered cancels it.
//
// UI thread only. All it is given must outlive it.
class Freezer {
public:
    Freezer(ProjectEditor& editor, engine::Engine& engine);

    // Begins with these; one that is frozen is rendered again. Returns why it did not, or nothing.
    std::string begin(const std::vector<engine::TrackId>& tracks);
    // In one step. Those that are not frozen stay as they are.
    std::string unfreeze(const std::vector<engine::TrackId>& tracks);
    [[nodiscard]] bool running() const noexcept { return render_.running(); }
    void cancel();
    // Of all of it, from 0 to 1, and the track that is being rendered.
    [[nodiscard]] double progress() const { return render_.progress(); }
    [[nodiscard]] engine::TrackId rendering() const { return render_.rendering(); }

    [[nodiscard]] bool is_waiting(engine::TrackId track) const;
    [[nodiscard]] double progress_of(engine::TrackId track) const
    {
        return render_.progress_of(track);
    }
    // The tracks with clips among these and in the Groups among them.
    [[nodiscard]] std::vector<engine::TrackId>
    with_clips(const std::vector<engine::TrackId>& tracks) const;

    // Call regularly: freezes them once they are all rendered. Returns what there is to say, if
    // it has come to nothing.
    std::string poll() { return render_.poll(); }

private:
    struct Part {
        engine::TrackId track{};
        std::vector<engine::RenderedPart> rendered;
    };

    ProjectEditor& editor_;
    engine::Project& project_;
    engine::Engine& engine_;
    std::vector<engine::TrackId> tracks_; // of the last one
    BackgroundRender render_;
};

} // namespace evenflow::app
