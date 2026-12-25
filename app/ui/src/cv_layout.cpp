// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/cv_layout.hpp>

#include <algorithm>

namespace evenflow::app {

namespace {

constexpr int first_folded_jack = 75;
constexpr int folded_edge = 14; // from the side of a folded strip to the middle of its jacks
constexpr int open_edge = 16;
constexpr int beside_names = 34; // the jack and the room around it
constexpr int no_side = 6;
constexpr int most_picture = 150;
constexpr int least_picture = 60;
constexpr int channel_width = 330;

int side(std::size_t jacks, int names)
{
    return jacks > 0 ? names + beside_names : no_side;
}

std::size_t up(std::size_t count, std::size_t by)
{
    return (count + by - 1) / by;
}

StripPlan folded_plan(const StripContent& content, int height)
{
    StripPlan plan;
    const std::size_t inputs = content.inputs + content.channels + content.patched_settings;
    const std::size_t outputs = content.outputs + content.channels;
    // The name stands between the two sides, so the jacks may go all the way down.
    const auto in_a_column = static_cast<std::size_t>(
        std::max(1, (height - first_folded_jack - strip_jack_pitch / 2) / strip_jack_pitch + 1));
    const std::size_t left = std::max<std::size_t>(1, up(inputs, in_a_column));
    const std::size_t right = std::max<std::size_t>(1, up(outputs, in_a_column));
    plan.width = strip_folded_width + static_cast<int>(left + right - 2) * strip_jack_pitch;
    const auto place = [&](std::vector<JackPoint>& all, std::size_t count, int x) {
        for (std::size_t n = 0; n < count; ++n) {
            all.push_back({x + static_cast<int>(n / in_a_column) * strip_jack_pitch,
                           first_folded_jack
                               + static_cast<int>(n % in_a_column) * strip_jack_pitch});
        }
    };
    place(plan.inputs, inputs, folded_edge);
    place(plan.outputs, outputs,
          plan.width - folded_edge - static_cast<int>(right - 1) * strip_jack_pitch);
    const int from = static_cast<int>(left) * strip_jack_pitch;
    plan.name = {from, first_folded_jack - 12, 20, std::max(0, height - first_folded_jack + 2)};
    return plan;
}

} // namespace

StripPlan strip_plan(const StripContent& content, int height)
{
    if (content.folded) {
        return folded_plan(content, height);
    }
    StripPlan plan;
    const int top = strip_head_height + 2;
    const auto rows = static_cast<std::size_t>(std::max(1, (height - top) / strip_row_height));
    const auto row_middle = [&](std::size_t row) {
        return top + static_cast<int>(row) * strip_row_height + strip_row_height / 2;
    };
    const std::size_t left = up(content.inputs, rows);
    const int left_side = side(content.inputs, content.input_names);
    const int left_width = std::max(1, static_cast<int>(left)) * left_side;
    for (std::size_t n = 0; n < content.inputs; ++n) {
        plan.inputs.push_back(
            {open_edge + static_cast<int>(n / rows) * left_side, row_middle(n % rows)});
    }
    int x = left_width + no_side;

    if (content.channels > 0) {
        // The channels above each other, as many as there is room for, and then beside them.
        const std::size_t high = std::max<std::size_t>(1, rows - 1);
        const std::size_t columns = up(content.channels, high);
        std::vector<JackPoint> outputs;
        for (std::size_t n = 0; n < content.channels; ++n) {
            const int at = x + static_cast<int>(n / high) * (channel_width + strip_column_gap);
            const int y = row_middle(n % high);
            plan.inputs.push_back({at + 10, y});
            plan.levels.push_back({at + 50, y});
            plan.channels.push_back(
                {at, y - strip_row_height / 2, channel_width, strip_row_height});
            outputs.push_back({at + channel_width - 10, y});
        }
        const int right = x + static_cast<int>(columns) * (channel_width + strip_column_gap)
                          - strip_column_gap;
        const int under = row_middle(std::min(content.channels, high));
        for (std::size_t n = 0; n < content.settings; ++n) {
            plan.settings.push_back(
                {x + static_cast<int>(n) * (strip_setting_width + strip_setting_jack),
                 under - strip_row_height / 2, strip_setting_width + strip_setting_jack,
                 strip_row_height});
        }
        plan.outputs.push_back({right - 10, under});
        plan.outputs.insert(plan.outputs.end(), outputs.begin(), outputs.end());
        plan.width = std::max(right + no_side, content.least);
        return plan;
    }

    const int cell = strip_setting_width + strip_setting_jack;
    const int inside = height - top - no_side;
    // The picture stands over the settings, in as few columns as leave room for it.
    std::size_t columns = content.settings > 0 ? up(content.settings, rows) : 0;
    int picture_height = 0;
    if (content.picture > 0) {
        for (std::size_t wide = std::max<std::size_t>(1, columns); wide <= 3; ++wide) {
            const int left_over =
                inside - static_cast<int>(up(content.settings, wide)) * strip_row_height - 8;
            if (left_over >= least_picture) {
                columns = wide;
                picture_height = std::min(left_over, most_picture);
                break;
            }
        }
    }
    const auto across = [&](std::size_t count) {
        return static_cast<int>(count) * (cell + strip_column_gap) - strip_column_gap;
    };
    int middle = columns > 0 ? across(columns) : 0;
    const int first_row = picture_height > 0 ? top + picture_height + 8 : top;
    if (picture_height > 0) {
        middle = std::max(middle, content.picture);
        plan.picture = {x, top + 5, middle, picture_height - 2};
    }
    const std::size_t high = columns > 0 ? std::max<std::size_t>(1, up(content.settings, columns)) : 1;
    for (std::size_t n = 0; n < content.settings; ++n) {
        plan.settings.push_back({x + static_cast<int>(n / high) * (cell + strip_column_gap),
                                 first_row + static_cast<int>(n % high) * strip_row_height, cell,
                                 strip_row_height});
    }
    x += middle;

    const std::size_t right = up(content.outputs, rows);
    const int right_side = side(content.outputs, content.output_names);
    plan.width = std::max(x + std::max(1, static_cast<int>(right)) * right_side + no_side,
                          content.least);
    for (std::size_t n = 0; n < content.outputs; ++n) {
        plan.outputs.push_back(
            {plan.width - open_edge
                 - static_cast<int>(right - 1 - n / rows) * right_side,
             row_middle(n % rows)});
    }
    return plan;
}

RackPlan rack_plan(const std::vector<std::vector<StripContent>>& rows, int height)
{
    RackPlan plan;
    const int most = std::max(1, (height + strip_gap) / (strip_least_height + strip_gap));
    const int seen = std::clamp(static_cast<int>(rows.size()), 1, most);
    plan.row_height = (height - (seen - 1) * strip_gap) / seen;
    int y = 0;
    for (const std::vector<StripContent>& row : rows) {
        std::vector<RackPlan::Strip>& strips = plan.rows.emplace_back();
        int x = 0;
        for (const StripContent& content : row) {
            StripPlan strip = strip_plan(content, plan.row_height);
            const int width = strip.width;
            strips.push_back({.area = {x, y, width, plan.row_height}, .plan = std::move(strip)});
            x += width + strip_gap;
        }
        plan.width = std::max(plan.width, x - strip_gap);
        y += plan.row_height + strip_gap;
    }
    plan.height = std::max(0, y - strip_gap);
    return plan;
}

RackPlace rack_place(const RackPlan& plan, int x, int y)
{
    const int pitch = plan.row_height + strip_gap;
    RackPlace place{.row = std::min(plan.rows.size(),
                                    static_cast<std::size_t>(std::max(0, y) / std::max(1, pitch)))};
    if (place.row < plan.rows.size()) {
        for (const RackPlan::Strip& strip : plan.rows[place.row]) {
            place.before += x >= strip.area.x + strip.area.width / 2 ? 1U : 0U;
        }
    }
    return place;
}

} // namespace evenflow::app
