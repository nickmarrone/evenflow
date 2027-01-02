// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "painted_parts.hpp"

#include <evenflow/app/clip_model.hpp>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace evenflow::app {

// Two rows over a waveform or the notes of a clip: where it starts and ends, and under that what
// of it loops. All of it can be dragged (UI-172).
class RegionHandles {
public:
    static constexpr int height = 18;
    using Edge = clip_region::Edge;

    // Where they are, from the left of the rows; out of sight, beside them.
    struct Places {
        int start = 0;
        int end = 0;
        int loop_start = 0;
        int loop_end = 0;
        bool loop = false;
        friend bool operator==(const Places&, const Places&) = default;
    };
    // Whether anything is somewhere else than before.
    bool place(const Places& places);

    void paint(juce::Graphics& g, juce::Rectangle<int> rows) const;
    void add_parts(std::vector<PaintedPart>& parts, juce::Rectangle<int> rows) const;

    [[nodiscard]] std::optional<Edge> edge_at(juce::Point<int> at, juce::Rectangle<int> rows) const;
    [[nodiscard]] static juce::MouseCursor cursor_over(Edge edge);

    // Begins to drag what is there, if anything is. `at` is what the pointer is on, in the units
    // of ClipModel::region().
    bool press(const ClipModel& model, const ClipModel::Target& target, juce::Point<int> point,
               juce::Rectangle<int> rows, std::int64_t at);
    [[nodiscard]] bool dragging() const noexcept { return drag_.has_value(); }
    // To lines `step` apart, or freely with 0. Returns what the edit said.
    std::string drag(ClipModel& model, std::int64_t at, std::int64_t step);
    void release() noexcept { drag_.reset(); }

private:
    [[nodiscard]] juce::Rectangle<int> area_of(Edge edge, juce::Rectangle<int> rows) const;

    struct Drag {
        Edge edge = Edge::start;
        ClipModel::Target target;
        clip_region::Region from; // as it was at the press
        std::int64_t at = 0;
        Gesture gesture;
    };
    Places places_;
    std::optional<Drag> drag_;
};

} // namespace evenflow::app
