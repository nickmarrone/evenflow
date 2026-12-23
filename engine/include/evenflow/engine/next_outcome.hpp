// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace evenflow::engine {

// What the Next Action of a clip does when it is due (NEXT-3), as far as the Project says.
struct NextOutcome {
    enum class Kind : std::uint8_t {
        play_on,
        stop,
        launch,
        by_chance, // drawn when the clip starts (NEXT-7)
    };
    Kind kind = Kind::play_on;
    std::size_t scene = 0; // for launch: where on the track the clip is
    friend bool operator==(const NextOutcome&, const NextOutcome&) = default;
};

// Nothing without a clip there, or if its Next Action or all of them are off.
[[nodiscard]] std::optional<NextOutcome> next_outcome(const Project& project, const Track& track,
                                                      std::size_t scene);

} // namespace evenflow::engine
