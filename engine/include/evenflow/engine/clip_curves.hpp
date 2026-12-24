// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The curves that clips have for something (CLA-1, CLM-1), and where in its clips a Track is.

#include <evenflow/engine/automation.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace evenflow::engine {

enum class ClipId : std::uint64_t; // project.hpp

// Where in its clip a Track is over some frames (CLA-2), in the ticks of ClipAutomation.
struct ClipPart {
    std::size_t frames = 0;
    ClipId clip{}; // none for none
    bool starts = false; // it does not go on from the part before
    // At the first frame. It is as far in as this since the clip started, which does not go
    // round with the loop.
    double place = 0.0;
    double since = 0.0;
    double per_frame = 0.0;
    bool loops = false; // then from the one to the other
    double loop_begin = 0.0;
    double loop_end = 0.0;
};

// The points that a clip has, and the length of their own, if they have one.
struct CurveOfClip {
    std::shared_ptr<const AutomationPoints> points;
    ClipId clip{};
    std::optional<Tick> length{};
};

} // namespace evenflow::engine
