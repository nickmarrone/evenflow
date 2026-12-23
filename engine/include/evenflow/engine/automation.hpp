// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Automation (AUT-1): the Base Value of a Destination over the time of the Timeline, as the
// document has it. A Lane holds that of one Destination, and a Project at most one Lane for each.

#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {

class Project;

struct AutomationPoint {
    static constexpr double min_curve = -1.0;
    static constexpr double max_curve = 1.0;

    Tick tick = 0;
    // In the Destination's own units, as the ends of a Range mapping are
    // (ModulationAmount::minimum).
    double value = 0.0;
    // How the way to the next point is bent (AUT-3): 0 is straight.
    double curve = 0.0;
    // The value stays until the next point. One whose Destination has discrete values does so
    // in any case.
    bool hold = false;

    friend bool operator==(const AutomationPoint&, const AutomationPoint&) = default;
};

using AutomationPoints = std::vector<AutomationPoint>;

// The points are shared with the snapshots of the Project, and never change.
class AutomationLane {
public:
    AutomationLane(ModulationDestination of, AutomationPoints points)
        : destination(of), points_(std::make_shared<const AutomationPoints>(std::move(points)))
    {
    }

    ModulationDestination destination;

    // In order, at least one, and no more than two at one tick (AUT-4).
    [[nodiscard]] const AutomationPoints& points() const noexcept { return *points_; }
    // The same, to keep beyond the Lane.
    [[nodiscard]] const std::shared_ptr<const AutomationPoints>& shared_points() const noexcept
    {
        return points_;
    }

    friend bool operator==(const AutomationLane& a, const AutomationLane& b)
    {
        return a.destination == b.destination
               && (a.points_ == b.points_ || *a.points_ == *b.points_);
    }

private:
    std::shared_ptr<const AutomationPoints> points_;
};

// An envelope in a clip of a Slot (CLA-1): it sets the Base Value of a Destination on the clip's
// Track while the clip plays.
struct ClipAutomation {
    // How many ticks of its points a second has in an audio clip that is not stretched (CLA-2).
    static constexpr Tick ticks_per_second = 2 * ticks_per_quarter_note;

    // Its points are at places in the clip.
    AutomationLane curve;
    // Without one, it goes round with the clip's loop. With one, above 0, it goes round by
    // itself, from where the clip starts to play, which is its tick 0.
    std::optional<Tick> length{};

    friend bool operator==(const ClipAutomation&, const ClipAutomation&) = default;
};

// The curve that a clip, in a Slot or on the Timeline, has for a Clip Modulation Source of its
// Track (CLM-1): what that puts out while the clip plays.
struct ClipCurve {
    // What a point's value may be, and how it is on the travel.
    static constexpr DestinationRange range{.min = -1.0, .max = 1.0, .smoothed = false};

    ModulatorId source{};
    // As those of ClipAutomation, at least one.
    std::shared_ptr<const AutomationPoints> points;
    std::optional<Tick> length{};

    friend bool operator==(const ClipCurve& a, const ClipCurve& b)
    {
        return a.source == b.source && a.length == b.length
               && (a.points == b.points || *a.points == *b.points);
    }
};

// Whether a Destination of this kind can have a Lane (AUT-2): not a voice's pitch, which has no
// value of its own.
[[nodiscard]] bool can_be_automated(const ModulationDestination& destination) noexcept;

// Whether the value stays after the point until the next one.
[[nodiscard]] bool holds_after(const AutomationPoint& point,
                               const DestinationRange& range) noexcept;

// Where the points have it at `tick`, as a travel from 0 to 1 (AUT-3, AUT-4); at a jump, where
// it jumps to. There is at least one. Not for the audio thread, which has AutomationPlayer.
[[nodiscard]] double travel_at(const AutomationPoints& points, const DestinationRange& range,
                               Tick tick) noexcept;

// Why these cannot be the points of a curve whatever it is of: their order, and how they bend.
[[nodiscard]] std::optional<std::string> order_refusal(const AutomationPoints& points);
// Why these cannot be the points of its Lane; none where they can. The Destination is in the
// Project.
[[nodiscard]] std::optional<std::string> points_refusal(const Project& project,
                                                        const ModulationDestination& destination,
                                                        const AutomationPoints& points);

} // namespace evenflow::engine
