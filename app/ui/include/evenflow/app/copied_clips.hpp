// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace evenflow::app {

// Clips as they were when they were copied or taken along, from Slots or the Timeline (TED-15,
// TED-19): by the tracks they were on, from the top, each with its position on the Timeline
// counted from the start of what was copied. Their ids are good for nothing: each paste gives
// new ones.
struct CopiedClips {
    struct Row {
        bool midi = false;
        std::vector<engine::TimelineClip> clips{};
    };
    std::vector<Row> rows{};
    [[nodiscard]] std::size_t count() const noexcept;
};

// What to say when so many of them found no track of their kind; nothing for none.
[[nodiscard]] std::string left_out(std::size_t clips);

} // namespace evenflow::app
