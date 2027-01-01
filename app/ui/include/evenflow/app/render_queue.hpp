// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace evenflow::engine {
class Engine;
}

namespace evenflow::app {

// Renders parts of the Project into files in the background, one after the other, for what puts
// the files into the Project once all of them are there: Freeze and Bounce. The plugins are as
// they are now. What sounds through hardware is rendered in real time, with the transport
// standing still (EXP-18).
//
// UI thread only. The engine must outlive it.
class RenderQueue {
public:
    struct Job {
        engine::Project project;
        engine::ExportSettings settings;
        engine::TrackId track{};
    };

    explicit RenderQueue(engine::Engine& engine);

    // Returns why it did not begin, or nothing.
    std::string begin(std::vector<Job> jobs);
    [[nodiscard]] bool running() const noexcept { return !jobs_.empty(); }
    // How many are rendered side by side now: on one thread each, and as many as what plays
    // leaves room for. One in real time is by itself.
    [[nodiscard]] std::size_t at_once() const noexcept { return renders_.size(); }
    // Of all of it, from 0 to 1, and the first of the tracks that are being rendered.
    [[nodiscard]] double progress() const;
    [[nodiscard]] engine::TrackId rendering() const;
    // Of what there is of one track.
    [[nodiscard]] double progress_of(engine::TrackId track) const;

    enum class State { rendering, done, failed };
    // Call regularly. Once it is done or has failed, take() or cancel() ends it.
    [[nodiscard]] State poll();
    [[nodiscard]] const std::string& failure() const noexcept { return failure_; }

    void take();   // the files are in use now
    void cancel(); // waits until it has ended, and removes the files

private:
    struct Render {
        std::size_t job = 0;
        std::unique_ptr<engine::TimelineExport> now;
    };
    void render_next();
    [[nodiscard]] double load_now() const; // of what plays, from 0 to 1
    // Whether the next one may begin while others are rendered.
    [[nodiscard]] bool has_room() const;
    // How the engine stands now, for a job.
    void set_up(Job& job);

    engine::Engine& engine_;
    std::vector<Job> jobs_;
    std::size_t next_ = 0; // the first that has not begun
    std::vector<Render> renders_;
    std::string failure_;
};

} // namespace evenflow::app
