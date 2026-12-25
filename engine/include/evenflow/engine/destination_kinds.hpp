// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What is true of each kind of Destination (ADR 0010), asked of it whatever its
// kind: whether it is in a Project, what becomes of it when its track is copied,
// its key in the project file, the values it can have, its Base Value and the
// ends a Range mapping of it may have.
//
// Each kind answers in one entry of its own (destination_kinds.cpp), which the
// Project, its file, the Engine and the window all ask. A kind added to
// ModulationDestination does not compile until it has its entry.

#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/modulation.hpp>

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace evenflow::engine {

class PluginHost;
class Project;

// What a Destination's values depend on beyond the Project.
struct DestinationSurroundings {
    // A plugin's parameters; none where no plugins are loaded.
    const PluginHost* plugins = nullptr;
    // The span of the CV output of that name, in volts; empty for the default.
    std::function<double(const std::optional<std::string>& output)> cv_span;
};

// The values a Destination can have, and the one it is set to.
struct DestinationReach {
    DestinationRange range;
    double base_value = 0.0; // in its own units, as the document has it
};

// The originals of a copied track and of what it holds, or of a copied
// Modulator, each with its copy.
struct DestinationCopies {
    std::span<const std::pair<TrackId, TrackId>> tracks{};
    std::span<const std::pair<DeviceId, DeviceId>> devices{};
    std::span<const std::pair<LayerId, LayerId>> layers{};
    std::span<const std::pair<MacroId, MacroId>> macros{};
    std::span<const std::pair<AmountId, AmountId>> amounts{};
    std::span<const std::pair<ModulatorId, ModulatorId>> modulators{};
};

// Its kind's key in the project file, such as "track_volume".
[[nodiscard]] std::string_view destination_key(const ModulationDestination& destination) noexcept;

// Every kind's key, in the order of ModulationDestination's alternatives.
[[nodiscard]] std::span<const std::string_view> destination_keys() noexcept;

// Whether it is in the Project and can be modulated there.
[[nodiscard]] bool destination_exists(const Project& project,
                                      const ModulationDestination& destination) noexcept;

// What it is on the copy, when what holds it is copied: none where nothing it
// belongs to was copied. A Send goes to the same Return.
[[nodiscard]] std::optional<ModulationDestination>
copied_destination(const ModulationDestination& destination, const DestinationCopies& copies);
// The same of what takes notes.
[[nodiscard]] std::optional<NotesInput> copied_notes_input(const NotesInput& input,
                                                           const DestinationCopies& copies);

// Whether its values are decibels, -infinity for silence, which the file writes
// as such.
[[nodiscard]] bool in_decibels(const Project& project,
                               const ModulationDestination& destination) noexcept;

// Whether it is a pitch or a frequency, which can be moved by octaves (TOOL-45).
[[nodiscard]] bool is_pitched(const Project& project,
                              const ModulationDestination& destination);

// Why `end` cannot be an end of a Range mapping of it (MOD-3), in its own units;
// none where it can.
[[nodiscard]] std::optional<std::string>
range_end_refusal(const Project& project, const ModulationDestination& destination, double end);

// The end the Project keeps for `end`: a volume or a Send's level above the most
// it can be is taken as that most; any other as it is.
[[nodiscard]] double kept_range_end(const ModulationDestination& destination, double end) noexcept;

// Its values and Base Value; none where they are not known, as for a plugin that
// is not loaded or an effect that is gone.
[[nodiscard]] std::optional<DestinationReach>
destination_reach(const Project& project, const DestinationSurroundings& surroundings,
                  const ModulationDestination& destination);

} // namespace evenflow::engine
