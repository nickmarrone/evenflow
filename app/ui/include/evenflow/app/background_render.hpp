// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/render_queue.hpp>

#include <functional>
#include <string>
#include <vector>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

// Parts of the Project are rendered into files while everything plays on, and then put into it as
// one undo step; if it comes to nothing, the Project and its folder are as they were. What Freeze,
// Bounce and Consolidate have in common: they say what is rendered, and what becomes of it.
//
// UI thread only. All it is given must outlive it.
class BackgroundRender {
public:
    struct Work {
        std::string name;                   // of the undo step
        std::vector<RenderQueue::Job> jobs; // none: it is put into the Project at once
        // Whether the same would still be rendered. If not, an edit has overtaken it.
        std::function<bool()> still_so;
        std::function<void()> put; // the files are there now: edits the Project
        std::function<void()> done; // after that, if there is anything
        std::string edited;         // what to say once it is not still so
        std::string failed;         // what to say before the reason, if it fails
    };

    BackgroundRender(ProjectEditor& editor, engine::Engine& engine);

    // Begins. Returns why it did not, or nothing. One at a time.
    std::string begin(Work work);
    [[nodiscard]] bool running() const noexcept { return running_; }
    void cancel();
    // Call regularly. Returns what there is to say, if it has come to nothing.
    std::string poll();

    // Of all of it, from 0 to 1, the track that is being rendered, and what there is of one.
    [[nodiscard]] double progress() const { return queue_.progress(); }
    [[nodiscard]] engine::TrackId rendering() const { return queue_.rendering(); }
    [[nodiscard]] double progress_of(engine::TrackId track) const
    {
        return queue_.progress_of(track);
    }

private:
    std::string put();

    ProjectEditor& editor_;
    RenderQueue queue_;
    Work work_{};
    bool running_ = false;
};

} // namespace evenflow::app
