// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// When the engine is given the edited Project. Each hand-over compiles the
// whole Project, so a drag, which edits it at every step of the mouse, hands it
// over only now and then: at most every so often, or once the drag is still.
// What is held back is handed over by poll(), so the last of a drag is never
// lost.
//
// UI thread only. Recording the undo step stays with whoever made the edit.

#include <chrono>
#include <functional>
#include <optional>

namespace evenflow::engine {
class Engine;
} // namespace evenflow::engine

namespace evenflow::app {

class ProjectSession;

class EngineHandOver {
public:
    using Clock = std::function<std::chrono::steady_clock::time_point()>;

    // `hand_over` gives the engine the Project as it is then; it may throw.
    EngineHandOver(std::function<void()> hand_over, Clock clock);
    // Hands the session's open Project to the engine. Both must outlive this.
    EngineHandOver(ProjectSession& session, engine::Engine& engine, Clock clock);

    // Hands over at once. Throws what the hand-over throws.
    void now();
    // Hands over now if the last hand-over is at least `interval` ago, and
    // otherwise when poll() finds that it is. With `settle`, poll() does it once
    // no edit has come for `interval`. Throws as now() does.
    void soon(std::chrono::milliseconds interval, bool settle = false);
    // Called regularly: hands over what was held back, when it is due. Never
    // throws: after a failed hand-over, the next edit tries again.
    void poll() noexcept;

private:
    using Time = std::chrono::steady_clock::time_point;

    std::function<void()> hand_over_;
    Clock clock_;
    std::optional<Time> handed_over_;
    bool held_back_ = false;
    // Of the edit held back:
    std::chrono::milliseconds interval_{0};
    bool settle_ = false;
    Time edited_{};
};

} // namespace evenflow::app
