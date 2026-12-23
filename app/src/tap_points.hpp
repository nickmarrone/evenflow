// SPDX-License-Identifier: AGPL-3.0-or-later

// The tap points (TRK-24) as every list of them names them.

#pragma once

#include <evenflow/engine/project.hpp>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cstddef>

namespace evenflow::app {

struct Tap {
    engine::TapPoint point;
    const char* name;
};
inline constexpr std::array<Tap, 3> taps{{{engine::TapPoint::before_effects, "Pre fx"},
                                          {engine::TapPoint::after_effects, "Post fx"},
                                          {engine::TapPoint::after_strip, "Post"}}};

inline juce::StringArray tap_names()
{
    juce::StringArray names;
    for (const Tap& tap : taps) {
        names.add(tap.name);
    }
    return names;
}

// The item of such a list, with ids from 1.
inline int tap_item(engine::TapPoint point)
{
    const auto found = std::ranges::find(taps, point, &Tap::point);
    return static_cast<int>(found - taps.begin()) + 1;
}
// The tap point of an item of the list.
inline engine::TapPoint tap_of(int item)
{
    return taps.at(static_cast<std::size_t>(item - 1)).point;
}

} // namespace evenflow::app
