// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/engine_hand_over.hpp>
#include <evenflow/app/undo_history.hpp>
#include <evenflow/engine/plugin_host.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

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

// What an edit is called in the history, and whether it goes on under Lock.
struct EditName {
    EditName(std::string name) : text(std::move(name)) {} // NOLINT: a name is one
    EditName(const char* name) : text(name) {}            // NOLINT

    std::string text;
    bool plays = false;
};
// The name of an edit that is part of playing, which Lock never holds back (UI-111).
[[nodiscard]] inline EditName played(std::string name)
{
    EditName edit(std::move(name));
    edit.plays = true;
    return edit;
}

// The switch against accidental edits (UI-110). It outlives the Project, and is not in it.
class EditLock {
public:
    static constexpr const char* message = "Lock is on: nothing was changed.";

    void set(bool on) noexcept { on_ = on; }
    [[nodiscard]] bool on() const noexcept { return on_; }
    // Says so, if it is on. For what leads to an edit, such as typing a name.
    bool holds_back() const
    {
        if (on_ && on_held_back) {
            on_held_back();
        }
        return on_;
    }
    std::function<void()> on_held_back;

private:
    bool on_ = false;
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
// Under Lock it refuses every edit whose name does not say that it is played(), and to
// undo and redo.
//
// UI thread only. The Project and the engine must outlive it.
class ProjectEditor {
public:
    using Clock = EngineHandOver::Clock;

    // Edits `project` from as it is now, with an empty history. The engine is
    // given nothing until the first edit.
    // `lock` must outlive it; none is one that is off.
    ProjectEditor(engine::Project& project, engine::Engine& engine, Clock clock = {},
                  const EditLock* lock = nullptr);

    ProjectEditor(const ProjectEditor&) = delete;
    ProjectEditor& operator=(const ProjectEditor&) = delete;

    [[nodiscard]] engine::Project& project() noexcept { return project_; }
    [[nodiscard]] UndoHistory& history() noexcept { return history_; }
    [[nodiscard]] const UndoHistory& history() const noexcept { return history_; }

    // Lock is on, and has said so.
    [[nodiscard]] bool holds_back() const { return lock_ != nullptr && lock_->holds_back(); }

    // Runs `make`, which edits the Project, and commits what it did as the step
    // `name`; the edits of one `gesture` are one step. `make` returns nothing, or
    // why it refused, having changed nothing (empty if it did not refuse), which
    // is returned, as is what Lock says and that a track is frozen. Throws what `make` or the hand-over throws. References into
    // the Project from before a call that throws may dangle.
    template <class Make>
    std::string edit(EditName name, Make&& make, Gesture gesture = {}, Delivery delivery = {})
    {
        if constexpr (std::is_void_v<std::invoke_result_t<Make&>>) {
            return commit(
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

    // ---- The plugins' own settings, which are not in the document ------------
    //
    // Each change is a step too, and undone in the plugin, in the state A or B in which it
    // was made (PRJ-30, DEV-1).

    // Sets a parameter of a plugin. False if it could not be sent.
    bool set_plugin_parameter(engine::DeviceId device, std::uint32_t parameter, double value,
                              Gesture gesture = {});
    // Makes the plugin's other state the same as the one it is in. False if it has none.
    bool copy_plugin_state(engine::DeviceId device);
    // Gives the plugin another state in place of the one it is in, as the step `name`: it
    // loads it as when it goes to its other state. A part of the step of `gesture`.
    void load_plugin_state(engine::DeviceId device, const std::string& state, std::string name,
                           Gesture gesture = {});
    // What PluginHost::take_edits() tells, in order: what the user does in the plugin's own
    // editor (PLG-22) is a step from taking hold of a control to letting go. A value that
    // comes without that is one with those soon before it, if the editor is open; else the
    // plugin changed it of itself, or in answer to what it was sent, which is no step.
    void follow_plugin_edit(const engine::DevicePluginEdit& made);

    // Undo, redo and a jump to the document after `position` steps
    // (UndoHistory), handed to the engine with its tempo. Return false, changing
    // nothing, if there is no such step.
    bool undo();
    bool redo();
    bool go_to(std::size_t position);

    // Gives the engine what is in the Project and in no step, such as the loop's switch
    // (TR-18).
    void hand_over() { hand_over_.soon({}); }

    // How what the engine plays differs from the Project, which is not edited by it: notes that
    // are being added while it is recorded (REC-25), a take that is listened to (TAKE-8). Asked
    // at each hand-over, in the order in which they were added; `change` is given a copy.
    struct Heard {
        std::function<bool()> differs;
        std::function<void(engine::Project&)> change;
    };
    void add_heard(const void* whose, Heard heard)
    {
        heard_.emplace_back(whose, std::move(heard));
    }
    void remove_heard(const void* whose)
    {
        std::erase_if(heard_, [whose](const auto& each) { return each.first == whose; });
    }
    // When that has changed: hands it over, at most once every `interval`.
    void hear_anew(std::chrono::milliseconds interval) { hand_over_.soon(interval); }

    // Whether the engine is still to be given something.
    [[nodiscard]] bool holds_something() const noexcept { return hand_over_.holds_back(); }

    // Call regularly: hands over what a drag held back, when it is due, and gives the
    // Project the tempo and the time signature of a Scene that has started (GRID-46), which
    // is no step.
    void poll()
    {
        follow_scenes();
        hand_over_.poll();
    }

private:
    std::string commit(EditName name, const std::function<std::string()>& make,
                       Gesture gesture, Delivery delivery);
    void take_back(); // what an edit that failed has done
    void deliver(Delivery delivery);
    void update_engine();
    void follow_scenes();
    // For the step of a change of the plugin of `device`.
    [[nodiscard]] std::optional<bool> plugin_in_b(engine::DeviceId device) const;
    void record_parameter(engine::DeviceId device, std::uint32_t parameter, double before,
                          double after, Gesture gesture);
    // Hands over the document the history has put back, and the plugins' settings.
    void restored();

    engine::Project& project_;
    engine::Engine& engine_;
    UndoHistory history_;
    EngineHandOver hand_over_;
    const EditLock* lock_ = nullptr;
    std::vector<std::pair<const void*, Heard>> heard_;

    // The controls held in the editor of a plugin, and the gesture that they, or the values
    // that come without a hold, are.
    struct PluginHand {
        std::set<std::uint32_t> held{};
        // What those that a recording holds are set to themselves.
        std::map<std::uint32_t, double> own{};
        Gesture gesture{};
        std::optional<std::chrono::steady_clock::time_point> last_loose{};
        // When it was last sent something from here.
        std::optional<std::chrono::steady_clock::time_point> sent{};
    };
    std::map<engine::DeviceId, PluginHand> hands_;
    Clock clock_;
};

} // namespace evenflow::app
