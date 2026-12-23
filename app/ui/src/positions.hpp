// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Between the tracks or Scenes of a Project and their ids: a position changes with
// every edit before it, an id does not.

#include <algorithm>
#include <cstddef>
#include <optional>
#include <vector>

namespace evenflow::app {

template <class Thing>
[[nodiscard]] auto ids_of(const std::vector<Thing>& things)
{
    std::vector<decltype(Thing::id)> ids;
    ids.reserve(things.size());
    for (const Thing& thing : things) {
        ids.push_back(thing.id);
    }
    return ids;
}

// None once it is gone.
template <class Thing>
[[nodiscard]] std::optional<std::size_t> position_of(const std::vector<Thing>& things,
                                                     decltype(Thing::id) id)
{
    const auto found = std::ranges::find(things, id, &Thing::id);
    if (found == things.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - things.begin());
}

} // namespace evenflow::app
