// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/look.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project.hpp>

#include <optional>
#include <string>
#include <vector>

namespace evenflow::app {

// What modulation does to the control of one Destination, the same for every
// control that has one: Offsets move its value (MOD-6), or a Range mapping sets
// it in place of the control, which then cannot be moved (MOD-5).
struct ControlModulation {
    // One mapping to it: its Source, by the tag it shows in the colour of the kind (UI-92).
    struct From {
        engine::ModulationSource source;
        look::Source kind = look::Source::note;
        std::string tag;
        bool range = false;

        friend bool operator==(const From&, const From&) = default;
    };

    bool modulated = false;
    bool driven = false;
    // With either, where it is now, as the engine last rendered it, in its own
    // units (decibels for a volume, 0 or 1 for a mute); none until the engine
    // has played it.
    std::optional<double> now = std::nullopt;
    // All its mappings: a Range first, as it sets the control, then the Offsets as they
    // were made.
    std::vector<From> sources{};

    [[nodiscard]] bool any() const noexcept { return modulated || driven; }

    friend bool operator==(const ControlModulation&, const ControlModulation&) = default;
};

// The kind of a Source, for its colour.
[[nodiscard]] look::Source source_kind(const engine::Project& project,
                                       const engine::ModulationSource& source);

// What modulation does to it in `project` now, which `engine` plays.
[[nodiscard]] ControlModulation control_modulation(const engine::Project& project,
                                                   engine::Engine& engine,
                                                   const engine::ModulationDestination& destination);

// What every control says when it is changed while a Range mapping sets it.
inline constexpr const char* driven_refusal = "A Range mapping sets that.";

// Why its control cannot be changed now: driven_refusal while a Range mapping
// sets it; empty when it can.
[[nodiscard]] std::string refusal_while_driven(const engine::Project& project,
                                               const engine::ModulationDestination& destination);

} // namespace evenflow::app
