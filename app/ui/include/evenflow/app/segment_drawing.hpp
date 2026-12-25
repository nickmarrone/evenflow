// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/segments.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace evenflow::app {

// The curve of Segments as it is drawn (TOOL-35): where each segment is and how it gets to its
// level, and what a drag of its end makes of it.
class SegmentDrawing {
public:
    static constexpr double least_width = 34.0; // of a segment, however short

    // Kept while the mouse drags, so that what it drags stays under it.
    struct Scale {
        double per_second = 0.0; // in points
        double low = 0.0;        // in volts
        double high = 10.0;
        friend bool operator==(const Scale&, const Scale&) = default;
    };
    struct Piece {
        double left = 0.0;
        double right = 0.0;
        double from = 0.0; // in volts
        double to = 0.0;
    };
    using SecondsOf = std::function<double(const engine::LfoCycle&)>;

    SegmentDrawing(engine::Segments tool, const SecondsOf& seconds_of, double width,
                   double height, const std::optional<Scale>& scale = {});

    [[nodiscard]] const Scale& scale() const noexcept { return scale_; }
    [[nodiscard]] const std::vector<Piece>& pieces() const noexcept { return pieces_; }
    [[nodiscard]] double y_of(double volts) const noexcept;
    [[nodiscard]] double volts_at(double x) const noexcept;
    [[nodiscard]] std::size_t segment_at(double x) const noexcept;
    // The one whose end is within reach of that point.
    [[nodiscard]] std::optional<std::size_t> end_at(double x, double y) const noexcept;
    // Its end there: that is its level, and its time unless that is a note or a wait.
    [[nodiscard]] engine::Segments with_end_at(std::size_t segment, double x, double y) const;

private:
    engine::Segments tool_;
    double width_;
    double height_;
    Scale scale_;
    std::vector<Piece> pieces_;
};

} // namespace evenflow::app
