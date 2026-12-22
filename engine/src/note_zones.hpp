// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What reaches a Layer, and how hard: by its zones of keys and velocities (STK-20,
// STK-21), and by where its Stack's Layer Selector is (STK-22).

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

// The velocity that a note has past all the zones of `through`, from the outermost
// Stack's in: each takes what the one before passes on. 0 if one of them stops it.
[[nodiscard]] std::uint8_t velocity_past(std::span<const NoteZones> through, std::uint8_t pitch,
                                         std::uint8_t velocity) noexcept EVENFLOW_REALTIME;

// The selector zone of a Layer, and the Destination that its Stack's selector is.
struct LayerChoice {
    DestinationValues::Index selector = 0;
    NoteZone zone{};
};

// Whether a Layer with that zone plays with the selector at `value`, a whole number.
[[nodiscard]] bool plays_at(const NoteZone& zone, double value) noexcept EVENFLOW_REALTIME;
// How much of its sound goes in then (STK-24): 0 out of the zone, 1 past the fades.
[[nodiscard]] double level_at(const NoteZone& zone, double value) noexcept EVENFLOW_REALTIME;
// The velocity of a note past the selectors of all of `choices`, from the outermost Stack's
// in, on that frame of what `values` last ran: 0 if one of the Layers does not play.
[[nodiscard]] std::uint8_t velocity_chosen(std::span<const LayerChoice> choices,
                                           const DestinationValues& values, std::size_t frame,
                                           std::uint8_t velocity) noexcept EVENFLOW_REALTIME;

} // namespace evenflow::engine
