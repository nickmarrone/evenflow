// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/strip_layout.hpp>

#include <algorithm>

namespace evenflow::app {

namespace {
constexpr int margin = 6;
constexpr int gap = 4;
constexpr int button_height = 24;
constexpr int under_rows = 4; // to the strip's lower edge
constexpr int level_least = strip_least_height - strip_buttons_height;
// In a row.
constexpr int level_long = 90;
constexpr int button_wide = 26;
constexpr int row_long = 90;
} // namespace

std::vector<StripRow> strip_rows(const StripContent& content, const std::set<std::string>& hidden)
{
    using Kind = StripRow::Kind;
    std::vector<StripRow> rows{{Kind::pan}};
    if (!hidden.contains("sends")) {
        for (std::size_t n = 0; n < content.sends; ++n) {
            rows.push_back({Kind::send, n});
        }
    }
    if (content.input && !hidden.contains("inputs")) {
        rows.push_back({Kind::input});
        if (content.tap) {
            rows.push_back({Kind::taken_at});
        }
    }
    if (!hidden.contains("outputs")) {
        rows.push_back({Kind::output});
    }
    if (!hidden.contains("delays")) {
        rows.push_back({Kind::delay});
    }
    if (!hidden.contains("macros")) {
        for (std::size_t n = 0; n < content.macros; ++n) {
            rows.push_back({Kind::macro, n});
        }
    }
    return rows;
}

int strip_height_for(std::size_t rows, int sides_height)
{
    return strip_least_height + sides_height + (rows == 0 ? 0 : under_rows + static_cast<int>(rows) * strip_row_height);
}

StripPlan strip_plan(int height, std::size_t rows, int sides_height)
{
    const int room = std::max(0, height - strip_least_height - sides_height - under_rows) / strip_row_height;
    const int all = static_cast<int>(rows);
    const int least = std::min(all, static_cast<int>(strip_least_rows));
    const int seen = room < least ? 0 : std::min(room, all);
    StripPlan plan;
    plan.sides_height = sides_height;
    plan.rows_height = seen * strip_row_height;
    plan.level_height = std::max(level_least, height - strip_buttons_height - sides_height
                                                  - plan.rows_height - (seen == 0 ? 0 : under_rows));
    return plan;
}

StripPlaces strip_as_column(int width, const StripPlan& plan, std::size_t rows, bool arm, bool cue)
{
    StripPlaces places;
    const int across = width - 2 * margin;
    const int buttons = arm ? across - gap - button_height : across;
    const int button = (buttons - gap) / 2;
    places.level = {margin, 0, across, plan.level_height};
    places.mute = {margin, plan.level_height, button, button_height};
    places.solo = {margin + buttons - button, plan.level_height, button, button_height};
    if (arm) {
        places.arm = {margin + across - button_height, plan.level_height, button_height,
                      button_height};
    }
    if (plan.sides_height > 0) {
        const int y = plan.sides_y();
        const int high = plan.sides_height - 2;
        const int cue_width = cue ? (across - gap) * 9 / 20 : 0;
        const int sides = cue ? across - gap - cue_width : across;
        const int x = margin + across - sides;
        if (cue) {
            places.cue = {margin, y, cue_width, high};
        }
        places.side_a = {x, y, sides / 2, high};
        places.side_b = {x + sides / 2, y, sides - sides / 2, high};
    }
    int y = plan.rows_y();
    for (std::size_t n = 0; n < rows; ++n) {
        places.rows.push_back({margin, y, across, strip_row_height});
        y += strip_row_height;
    }
    return places;
}

StripPlaces strip_as_row(int width, int height, std::size_t rows)
{
    StripPlaces places;
    const int tall = std::min(height, button_height);
    const int y = (height - tall) / 2;
    int x = margin;
    const auto next = [&](int wide) {
        const FrameArea area{x, y, wide, tall};
        x += wide + gap;
        return area;
    };
    places.level = next(level_long);
    places.mute = next(button_wide);
    places.solo = next(button_wide);
    for (std::size_t n = 0; n < rows && x + row_long + margin <= width; ++n) {
        places.rows.push_back(next(row_long));
    }
    return places;
}

} // namespace evenflow::app
