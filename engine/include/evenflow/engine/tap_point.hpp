// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Where the sound of a track is taken: by an Audio Track, a sidechain or a follower.

#include <evenflow/engine/settings.hpp>

#include <array>
#include <cstdint>

namespace evenflow::engine {

enum class TrackId : std::uint64_t; // project.hpp

// Where an Audio Track's input or a sidechain takes the sound of a track (TRK-24,
// SIDE-2). Taking it changes nothing for that track.
enum class TapPoint : std::uint8_t {
    before_effects, // what goes into its chain: an Audio Track's clip and input, what a
                    // Group or a Return takes in *(proposed)*; a MIDI Track's Instrument
    after_effects,  // after its chain, before its volume and pan
    after_strip,    // what it sends on, after its volume and pan
};
inline constexpr std::array<SettingWord<TapPoint>, 3> tap_point_words{
    {{TapPoint::before_effects, "before_effects"},
     {TapPoint::after_effects, "after_effects"},
     {TapPoint::after_strip, "after_strip"}}};

} // namespace evenflow::engine
