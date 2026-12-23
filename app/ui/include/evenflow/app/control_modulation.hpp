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
// it in place of the control (MOD-5), until a hand takes it over (MOD-24).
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
    // Of one that is driven: a hand has taken it over; where its Base Value is, which is
    // what the control shows; and the ends of the Range, all in its own units.
    bool held = false;
    std::optional<double> base = std::nullopt;
    double low = 0.0;
    double high = 0.0;
    // Its Lane sets it now (AUT-10), at `base`: no Range mapping does, and the Lane counts.
    bool automated = false;
    // It has a Lane, whether that counts or not; and where that is while a hand holds the
    // control against it, in the same units.
    bool lane = false;
    std::optional<double> lane_at = std::nullopt;
    // Which it is, also with nothing mapped to it; none if it is not in the Project.
    std::optional<engine::ModulationDestination> destination = std::nullopt;
    // All its mappings: a Range first, as it sets the control, then the Offsets as they
    // were made.
    std::vector<From> sources{};

    [[nodiscard]] bool any() const noexcept { return modulated || driven; }
    // What the control shows, in place of the Project's `value`.
    [[nodiscard]] double shown(double value) const noexcept { return base.value_or(value); }
    // The same in the units of the control.
    template <class Convert>
    [[nodiscard]] ControlModulation in_units(Convert&& convert) const
    {
        ControlModulation in = *this;
        if (in.now) {
            in.now = convert(*in.now);
        }
        if (in.base) {
            in.base = convert(*in.base);
        }
        if (in.lane_at) {
            in.lane_at = convert(*in.lane_at);
        }
        if (driven) {
            in.low = convert(low);
            in.high = convert(high);
        }
        return in;
    }

    friend bool operator==(const ControlModulation&, const ControlModulation&) = default;
};

// The kind of a Source, for its colour.
[[nodiscard]] look::Source source_kind(const engine::Project& project,
                                       const engine::ModulationSource& source);

// What modulation does to it in `project` now, which `engine` plays.
[[nodiscard]] ControlModulation control_modulation(const engine::Project& project,
                                                   engine::Engine& engine,
                                                   const engine::ModulationDestination& destination);

// What every control does first when it is changed: where a Range mapping sets it, this puts
// it at `value`, in its own units, and the mapping waits until it is released (MOD-24).
// False where none does, and the change is one of the Project.
bool take_over(const engine::Project& project, engine::Engine& engine,
               const engine::ModulationDestination& destination, double value);

} // namespace evenflow::app
