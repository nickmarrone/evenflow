// SPDX-License-Identifier: AGPL-3.0-or-later

#include "scale_table.hpp"

#include <algorithm>
#include <bit>

namespace evenflow::engine {

namespace {

constexpr int highest = MidiNote::max_pitch;

} // namespace

std::span<const NamedScale> named_scales() noexcept
{
    return scale_table;
}

std::string scale_name(const Scale& scale)
{
    const std::string root(scale_roots.at(scale.root));
    const auto named = std::ranges::find(scale_table, scale.steps, &NamedScale::steps);
    if (named != scale_table.end()) {
        return root + " " + std::string(named->name);
    }
    const int others = std::popcount(scale.steps) - (scale.has(scale.root) ? 1 : 0);
    return root + " and " + std::to_string(others) + (others == 1 ? " other" : " others");
}

std::uint8_t nearest_in(const Scale& scale, std::uint8_t pitch) noexcept
{
    for (int away = 0; away < Scale::pitches; ++away) {
        for (const int there : {pitch - away, pitch + away}) {
            if (there >= 0 && there <= highest && scale.has(there)) {
                return static_cast<std::uint8_t>(there);
            }
        }
    }
    return pitch; // only for one that is not valid
}

std::optional<std::uint8_t> moved_in(const Scale& scale, std::uint8_t pitch, int steps) noexcept
{
    if (!scale.valid()) {
        return std::nullopt;
    }
    int below = pitch; // which can be under the lowest that there is
    while (!scale.has(below)) {
        --below;
    }
    const int beside = pitch - below;
    const int way = steps < 0 ? -1 : 1;
    int there = below;
    for (int left = steps * way; left > 0; --left) {
        do {
            there += way;
        } while (!scale.has(there));
        if (there < -Scale::pitches || there > highest + Scale::pitches) {
            return std::nullopt;
        }
    }
    there += beside;
    return there >= 0 && there <= highest ? std::optional(static_cast<std::uint8_t>(there))
                                          : std::nullopt;
}

} // namespace evenflow::engine
