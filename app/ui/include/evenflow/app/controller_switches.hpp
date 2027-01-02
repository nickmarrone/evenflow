// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a button of a controller switches of a track or a Device (MAP-15): Solo, Arm, Cue, Stop
// and a Device's switch, which no Destination is.

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/project_session.hpp>

#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/engine.hpp>

#include <span>
#include <string>
#include <vector>

namespace evenflow::app {

// UI thread only. All it is given must outlive it.
class ControllerSwitches {
public:
    ControllerSwitches(ProjectSession& session, engine::Engine& engine, ChainModel& chain)
        : session_(session), engine_(engine), chain_(chain)
    {
    }

    // Does what a click on each would for those of the Project's own that were pressed, and
    // returns what there is to say, such as why a track cannot be armed. Lock does not hold it
    // back, but for arming (MAP-12).
    std::string follow(std::span<const engine::ControlPress> presses);

    [[nodiscard]] bool is_on(const engine::SwitchTarget& target) const;
    // "Drums: Solo".
    [[nodiscard]] std::string name_of(const engine::SwitchTarget& target) const;

    // All that there are, by track, Main last.
    struct Switch {
        engine::SwitchTarget target{};
        std::string name; // "Solo"
    };
    struct Owner {
        std::string name;
        std::vector<Switch> switches;
    };
    [[nodiscard]] std::vector<Owner> all() const;

private:
    std::string turn(const engine::SwitchTarget& target, bool on);

    ProjectSession& session_;
    engine::Engine& engine_;
    ChainModel& chain_;
};

} // namespace evenflow::app
