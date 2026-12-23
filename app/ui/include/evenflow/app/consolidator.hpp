// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_editor.hpp>
#include <evenflow/app/timeline_editor.hpp>

#include <evenflow/engine/consolidate.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// Makes one clip of several on each track (TED-9): of what is in the time selection, or from
// the first to the last of the clips selected. Audio is rendered into the Project's media in the
// background, track by track, while everything plays on; then all of it is one undo step. An
// edit meanwhile of what is being made into one, or of the tempo, cancels it.
//
// UI thread only. All it is given must outlive it.
class Consolidator {
public:
    Consolidator(ProjectEditor& editor, engine::Engine& engine, TimelineEditor& timeline);

    // Begins with what is selected. Returns why it did not, or nothing. Notes alone are done
    // at once.
    std::string begin();
    [[nodiscard]] bool running() const noexcept { return !parts_.empty(); }
    void cancel();

    // Call regularly: puts the clips where they belong once they are all there. Returns what
    // there is to say, if it has come to nothing.
    std::string poll();

private:
    struct Part {
        engine::TrackSpan span;
        std::vector<engine::TimelineClip> before; // the clips it was made of
        std::filesystem::path file{};             // none for notes
    };

    void render_next();
    [[nodiscard]] bool changed() const;
    std::string finish();
    [[nodiscard]] std::filesystem::path new_file(const std::string& name) const;

    ProjectEditor& editor_;
    engine::Project& project_;
    engine::Engine& engine_;
    TimelineEditor& timeline_;
    std::vector<Part> parts_; // none while there is nothing to do
    std::size_t next_ = 0;    // of those, the one to render after the one that is
    engine::TempoMap song_;   // as it was
    std::unique_ptr<engine::TimelineExport> render_;
};

} // namespace evenflow::app
