// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Mapping what a controller has to what there is in Evenflow (MAP-3), and the list of all that
// is mapped (MAP-11).

#include <evenflow/app/command_mappings.hpp>
#include <evenflow/app/controller_switches.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>

#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/engine.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace evenflow::app {

// While it is on, the user clicks what is to be moved, and then moves the control: the mapping
// is there at once, as one undo step. Then the next one can be clicked.
//
// UI thread only.
class ControllerMapModel {
public:
    // The commands' mappings, which are the computer's (MAP-4).
    struct Commands {
        CommandMappings* mappings = nullptr;
        std::function<void()> changed;                  // they are to be kept and used
        std::function<std::string(CommandId)> name;     // as the menus call it
    };
    ControllerMapModel(ProjectSession& session, engine::Engine& engine, ModulationModel& modulation,
                       const ControllerSwitches& switches)
        : session_(session), engine_(engine), modulation_(modulation), switches_(switches)
    {
    }
    ~ControllerMapModel() { end(); }
    ControllerMapModel(const ControllerMapModel&) = delete;
    ControllerMapModel& operator=(const ControllerMapModel&) = delete;
    ControllerMapModel(ControllerMapModel&&) = delete;
    ControllerMapModel& operator=(ControllerMapModel&&) = delete;

    void set_commands(Commands commands) { commands_ = std::move(commands); }

    // ---- The switch ---------------------------------------------------------

    // Lock holds it back (MAP-12), and says so.
    void start();
    void end();
    [[nodiscard]] bool on() const noexcept { return on_; }

    // ---- What is to be moved ------------------------------------------------

    // A Slot, and in a block the last one after the first.
    struct Slot {
        engine::TrackId track{};
        engine::SceneId scene{};
        friend bool operator==(const Slot&, const Slot&) = default;
    };
    // Each returns why not, or nothing. A control of a Destination is picked by a click on it,
    // through the ModulationModel.
    std::string pick(const engine::ModulationDestination& destination);
    std::string pick(const Slot& slot);
    std::string pick(engine::SceneId scene);
    std::string pick(CommandId command);
    std::string pick(const engine::SwitchTarget& target);
    // The next two Slots are the corners of a block, and then come its first and last pad.
    void pick_block();
    [[nodiscard]] bool picks_block() const noexcept { return block_.has_value(); }

    // Reads what was moved, regularly while it is on, and maps it. Returns what there is to
    // say, such as why it could not be mapped.
    std::string follow();

    // What the user is to do, what was moved last, and what that moves already.
    [[nodiscard]] std::string prompt() const;
    [[nodiscard]] std::string last_moved() const;
    [[nodiscard]] std::string moves_already() const;

    // ---- The list -----------------------------------------------------------

    using Id = std::variant<engine::ControllerMappingId, engine::PadMappingId,
                            engine::SwitchMappingId, std::uint32_t>;
    enum class Mode : std::uint8_t {
        wait,
        jump,
        scale,
        steps_twos_complement,
        steps_sign_and_size,
        steps_around_64,
        press,           // a button that does something, or changes a switch over
        follow,          // a switch is on while the button is down
        fixed_scenes,    // a pad's Scene is the one it was mapped to
        follow_selected, // it goes from the selected one (GRID-80)
    };
    struct Row {
        Id id{};
        std::string control; // "CC 21"
        std::string port;    // "Desk, ch 1"
        std::string moves;   // "Pad: Filter: Frequency"
        // The ends of its range, for a parameter whose range is known.
        std::optional<std::string> from{};
        std::optional<std::string> to{};
        // How much of the travel a step is, in per cent, in one of the modes of steps.
        std::optional<double> step{};
        Mode mode = Mode::wait;
        std::vector<Mode> modes{}; // that it can have
        bool computer = false;     // kept there, not in the Project
        bool missing = false;      // its port
        // Whether the message goes to the tracks as well (MAP-2); none for a command's.
        std::optional<bool> passes_on{};
        std::string now{};         // what there is to say of it, such as that it waits
        friend bool operator==(const Row&, const Row&) = default;
    };
    [[nodiscard]] std::vector<Row> rows() const;
    [[nodiscard]] static std::string text_of(Mode mode);
    // The switches of every track and Device (MAP-15).
    [[nodiscard]] std::vector<ControllerSwitches::Owner> switches() const { return switches_.all(); }
    // Every command and its name, by the alphabet.
    [[nodiscard]] std::vector<std::pair<CommandId, std::string>> commands() const;

    // Each returns why not, or nothing, and is one undo step; but for a command's.
    std::string set_from(const Id& id, const std::string& typed) { return set_end(id, typed, true); }
    std::string set_to(const Id& id, const std::string& typed) { return set_end(id, typed, false); }
    std::string set_step(const Id& id, const std::string& typed);
    std::string set_mode(const Id& id, Mode mode);
    std::string set_passes_on(const Id& id, bool passes_on);
    std::string remove(const Id& id);

    // ---- What the window shows on its controls ------------------------------

    // What moves it, short: "CC 21", and "CC 21 +1" with another; empty if nothing does.
    [[nodiscard]] std::string mark_of(const engine::ModulationDestination& destination) const;
    // The number of the pad of a Slot, counted from 1.
    [[nodiscard]] std::optional<int> pad_of(const Slot& slot) const;
    [[nodiscard]] std::string mark_of(engine::SceneId scene) const;
    [[nodiscard]] std::string mark_of(CommandId command) const;
    // Where the control that waits to be picked up stands, as the control in the window counts
    // (MAP-8); none while none waits.
    [[nodiscard]] std::optional<double>
    waits_at(const engine::ModulationDestination& destination) const;

private:
    struct Block {
        std::optional<Slot> first{};
        std::optional<Slot> last{};
        std::optional<engine::ControlMessages> pad{}; // the first one
        std::string port{};
    };
    using Picked = std::variant<engine::ModulationDestination, Slot, engine::SceneId, CommandId,
                                engine::SwitchTarget>;
    // The one just made, whose next turns say whether it has ends (MAP-7) and 14 bits.
    struct Made {
        engine::ControllerMappingId id{};
        std::string port;
        engine::ControlMessages control{};
        engine::StepCodingFinder finder{};
        std::optional<std::uint8_t> last{};
        bool repeats = false; // which a control with ends does not
        Gesture gesture{};
    };
    std::string picked(Picked what);
    std::string hear(const engine::Controllers::Heard& heard);
    std::string map(const engine::Controllers::Heard& heard,
                    const engine::ControlMessages& control);
    std::string map_block(const std::string& port, const engine::ControlMessages& last);
    void learn(const engine::Controllers::Heard& heard);
    std::string set_end(const Id& id, const std::string& typed, bool low);
    std::string change(engine::ControllerMappingId id, const char* name,
                       const std::function<std::string(engine::ControllerMapping&)>& how,
                       Gesture gesture = {});
    [[nodiscard]] const engine::ControllerMapping* find(engine::ControllerMappingId id) const;
    [[nodiscard]] std::string slot_name(const Slot& slot) const;
    [[nodiscard]] std::string name_of(const Picked& what) const;
    [[nodiscard]] std::string pads_text(const engine::PadMapping& pads) const;
    [[nodiscard]] std::string waiting_text(const engine::ControllerMapping& mapping) const;
    [[nodiscard]] bool is_there(const std::string& port) const;

    ProjectSession& session_;
    engine::Engine& engine_;
    ModulationModel& modulation_;
    const ControllerSwitches& switches_;
    Commands commands_;
    bool on_ = false;
    std::optional<Picked> picked_;
    std::optional<Block> block_;
    std::optional<Made> made_;
    struct Moved {
        std::string port;
        engine::ControlMessages control{};
        int value = 0;
    };
    std::optional<Moved> last_;
};

// What a control is called: "CC 21", "Note C1", "Pitch bend".
[[nodiscard]] std::string text_of(const engine::ControlMessages& control);

} // namespace evenflow::app
