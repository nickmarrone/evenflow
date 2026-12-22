// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Which notes reach a Layer, and how hard (STK-20, STK-21).

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstdint>
#include <span>

namespace evenflow::engine {

// The velocity that a note has past all the zones of `through`, from the outermost
// Stack's in: each takes what the one before passes on. 0 if one of them stops it.
[[nodiscard]] std::uint8_t velocity_past(std::span<const NoteZones> through, std::uint8_t pitch,
                                         std::uint8_t velocity) noexcept EVENFLOW_REALTIME;

} // namespace evenflow::engine
