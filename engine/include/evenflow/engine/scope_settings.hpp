// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the Scope is set to (TOOL-61 to TOOL-65), which the Project keeps but undo does not.

#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace evenflow::engine {

// An output; a cable, which shows what arrives, after its strength; or the Hardware CV out of
// that name, which shows all that leaves there.
using ScopeSignal = std::variant<ModulationSource, AmountId, std::string>;

constexpr std::size_t scope_traces = 4;
using ScopeSignals = std::array<std::optional<ScopeSignal>, scope_traces>;

// How much time goes across.
struct ScopeSeconds {
    static constexpr double least = 0.005;
    static constexpr double most = 30.0;
    double seconds = 0.1;
    friend bool operator==(const ScopeSeconds&, const ScopeSeconds&) = default;
};
struct ScopeTicks { // beats or bars, in line with the transport
    static constexpr Tick most = 256 * ticks_per_quarter_note;
    Tick ticks = 4 * ticks_per_quarter_note;
    friend bool operator==(const ScopeTicks&, const ScopeTicks&) = default;
};
using ScopeSpan = std::variant<ScopeSeconds, ScopeTicks>;

// A sweep starts when this trace rises through that voltage. While it does not, the picture runs
// freely.
struct ScopeTrigger {
    std::size_t trace = 0;
    double volts = 1.0;
    friend bool operator==(const ScopeTrigger&, const ScopeTrigger&) = default;
};

// One group of signals that are looked at together (TOOL-72), with how they are shown.
struct ScopeSettings {
    // Those that are no longer there stay until others take their place: undo can bring them back.
    ScopeSignals signals{};
    std::optional<std::size_t> follows{}; // this trace shows whatever is selected
    ScopeSpan span{};
    std::optional<ScopeTrigger> trigger{};
    std::array<bool, scope_traces> as_notes{}; // a voltage is read as a pitch
    bool fitted = false;                       // each goes from the bottom to the top
    friend bool operator==(const ScopeSettings&, const ScopeSettings&) = default;
};

struct ScopeGroup {
    std::string name{};
    ScopeSettings settings{};
    friend bool operator==(const ScopeGroup&, const ScopeGroup&) = default;
};
struct ScopeGroups {
    static constexpr std::size_t most = 64;
    std::vector<ScopeGroup> all{{.name = "Group 1"}}; // never empty
    std::size_t shown = 0;
    friend bool operator==(const ScopeGroups&, const ScopeGroups&) = default;
};

} // namespace evenflow::engine
