// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/engine_hand_over.hpp>
#include <evenflow/app/undo_history.hpp>

#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>

namespace evenflow::engine {
class Engine;
class Project;
} // namespace evenflow::engine

namespace evenflow::app {

// What of an edit the engine needs, and how soon.
class Delivery {
public:
    // The whole Project, compiled at once.
    constexpr Delivery() noexcept = default;
    // For a drag, whose every step would compile the Project: at most once every
    // `interval`. poll() delivers the last of it.
    [[nodiscard]] static constexpr Delivery every(std::chrono::milliseconds interval) noexcept
    {
        return {Reach::document, interval, false};
    }
    // For a drag whose values cost more still: once no edit has come for
    // `interval`.
    [[nodiscard]] static constexpr Delivery once_still(std::chrono::milliseconds interval) noexcept
    {
        return {Reach::document, interval, true};
    }
    // Only a mixer control moved: the graph in play takes its value (RT-2).
    [[nodiscard]] static constexpr Delivery mixer() noexcept { return {Reach::mixer, {}, false}; }
    // Only the tempo changed: the Transport takes it.
    [[nodiscard]] static constexpr Delivery tempo() noexcept { return {Reach::tempo, {}, false}; }

private:
    friend class ProjectEditor;
    enum class Reach { document, mixer, tempo };

    constexpr Delivery(Reach reach, std::chrono::milliseconds interval, bool settle) noexcept
        : reach_(reach), interval_(interval), settle_(settle)
    {
    }

    Reach reach_ = Reach::document;
    std::chrono::milliseconds interval_{0};
    bool settle_ = false;
};

// The one way to edit the open Project. An edit happens whole or not at all:
//
// - what changed the document is handed to the engine and is a step of the undo
//   history (PRJ-30);
// - what changed nothing is neither;
// - what throws, in the edit or in handing it over, leaves the document, the
//   history and, at the next poll(), the engine as they were before it.
//
// The engine compiles the whole Project for each hand-over (RT-2), so the edits
// of a drag may be handed over now and then (Delivery). There is one schedule
// for all edits: handing one over takes with it whatever was held back.
//
// UI thread only. The Project and the engine must outlive it.
class ProjectEditor {
public:
    using Clock = EngineHandOver::Clock;

    // Edits `project` from as it is now, with an empty history. The engine is
    // given nothing until the first edit.
    ProjectEditor(engine::Project& project, engine::Engine& engine, Clock clock = {});

    ProjectEditor(const ProjectEditor&) = delete;
    ProjectEditor& operator=(const ProjectEditor&) = delete;

    [[nodiscard]] engine::Project& project() noexcept { return project_; }
    [[nodiscard]] UndoHistory& history() noexcept { return history_; }
    [[nodiscard]] const UndoHistory& history() const noexcept { return history_; }

    // Runs `make`, which edits the Project, and commits what it did as the step
    // `name`; the edits of one `gesture` are one step. `make` returns nothing, or
    // why it refused, having changed nothing (empty if it did not refuse), which
    // is returned. Throws what `make` or the hand-over throws. References into
    // the Project from before a call that throws may dangle.
    template <class Make>
    auto edit(std::string name, Make&& make, Gesture gesture = {}, Delivery delivery = {})
    {
        if constexpr (std::is_void_v<std::invoke_result_t<Make&>>) {
            (void)commit(
                std::move(name),
                [&make] {
                    make();
                    return std::string();
                },
                gesture, delivery);
        } else {
            return commit(std::move(name), std::ref(make), gesture, delivery);
        }
    }

    // Undo, redo and a jump to the document after `position` steps
    // (UndoHistory), handed to the engine with its tempo. Return false, changing
    // nothing, if there is no such step.
    bool undo();
    bool redo();
    bool go_to(std::size_t position);

    // Call regularly: hands over what a drag held back, when it is due.
    void poll() noexcept { hand_over_.poll(); }

private:
    std::string commit(std::string name, const std::function<std::string()>& make,
                       Gesture gesture, Delivery delivery);
    void deliver(Delivery delivery);
    // Hands over the document the history has put back.
    void restored();

    engine::Project& project_;
    engine::Engine& engine_;
    UndoHistory history_;
    EngineHandOver hand_over_;
};

} // namespace evenflow::app
