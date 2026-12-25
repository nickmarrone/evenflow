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
constexpr int channel_controls = 292; // of that, without the output
constexpr int pair_width = 96;        // of two outputs of a row, with the name of one

int side(std::size_t jacks, int names)
{
    return jacks > 0 ? names + beside_names : no_side;
}

std::size_t up(std::size_t count, std::size_t by)
{
    return (count + by - 1) / by;
}

ModulePlan folded_plan(const ModuleContent& content, int height)
{
    ModulePlan plan;
    const std::size_t inputs = content.inputs + content.channels + content.patched_settings;
    const std::size_t outputs = content.outputs + content.channels;
    // The name stands between the two sides, so the jacks may go all the way down.
    const auto in_a_column = static_cast<std::size_t>(
        std::max(1, (height - first_folded_jack - module_jack_pitch / 2) / module_jack_pitch + 1));
    const std::size_t left = std::max<std::size_t>(1, up(inputs, in_a_column));
    const std::size_t right = std::max<std::size_t>(1, up(outputs, in_a_column));
    plan.width = module_folded_width + static_cast<int>(left + right - 2) * module_jack_pitch;
    const auto place = [&](std::vector<JackPoint>& all, std::size_t count, int x) {
        for (std::size_t n = 0; n < count; ++n) {
            all.push_back({x + static_cast<int>(n / in_a_column) * module_jack_pitch,
                           first_folded_jack
                               + static_cast<int>(n % in_a_column) * module_jack_pitch});
        }
    };
    place(plan.inputs, inputs, folded_edge);
    place(plan.outputs, outputs,
          plan.width - folded_edge - static_cast<int>(right - 1) * module_jack_pitch);
    const int from = static_cast<int>(left) * module_jack_pitch;
    plan.name = {from, first_folded_jack - 12, 20, std::max(0, height - first_folded_jack + 2)};
    return plan;
}

} // namespace

static ModulePlan open_plan(const ModuleContent& content, int height)
{
    ModulePlan plan;
    const int top = module_head_height + 2;
    const auto rows = static_cast<std::size_t>(std::max(1, (height - top) / module_row_height));
    const auto row_middle = [&](std::size_t row) {
        return top + static_cast<int>(row) * module_row_height + module_row_height / 2;
    };
    const std::size_t left = up(content.inputs, rows);
    const int left_side = side(content.inputs, content.input_names);
    const int left_width = std::max(1, static_cast<int>(left)) * left_side;
    for (std::size_t n = 0; n < content.inputs; ++n) {
        plan.inputs.push_back(
            {open_edge + static_cast<int>(n / rows) * left_side, row_middle(n % rows)});
    }
    int x = left_width + no_side;

    if (content.channels > 0 && content.picture > 0) {
        // Beside the picture, which has a lane for each channel (TOOL-22). Too many for that
        // stand in more columns, each with its outputs.
        const std::size_t high = std::max<std::size_t>(1, rows - 1);
        const std::size_t columns = up(content.channels, high);
        const bool lanes = columns == 1;
        plan.channel_names = module_channel_name;
        const int each = (lanes ? channel_controls : channel_width) + module_channel_name;
        const int cell_width = module_setting_width + module_setting_jack;
        const int controls =
            std::max(static_cast<int>(columns) * (each + module_column_gap),
                     static_cast<int>(content.settings) * (cell_width + module_column_gap));
        const int under = row_middle(std::min(content.channels, high));
        plan.picture = {x + controls, row_middle(0) - module_row_height / 2, content.picture,
                        under - row_middle(0) + module_row_height};
        plan.width = std::max(plan.picture.right() + 2 * pair_width - 40, content.least);
        const int right = plan.width - open_edge;
        std::vector<JackPoint> outputs;
        for (std::size_t n = 0; n < content.channels; ++n) {
            const int at = x + static_cast<int>(n / high) * (each + module_column_gap);
            const int y = row_middle(n % high);
            plan.inputs.push_back({at + 10, y});
            plan.levels.push_back({at + 50 + module_channel_name, y});
            plan.channels.push_back({at, y - module_row_height / 2, each, module_row_height});
            outputs.push_back({lanes ? right : at + each - 10, y});
        }
        for (std::size_t n = 0; n < content.settings; ++n) {
            plan.settings.push_back({x + static_cast<int>(n) * (cell_width + module_column_gap),
                                     under - module_row_height / 2, cell_width,
                                     module_row_height});
        }
        // The mix, and what else there is beside it.
        for (std::size_t n = 0; n < content.outputs; ++n) {
            plan.outputs.push_back({right - static_cast<int>(n) * pair_width, under});
        }
        plan.outputs.insert(plan.outputs.begin() + (content.outputs > 0 ? 1 : 0), outputs.begin(),
                            outputs.end());
        return plan;
    }

    if (content.channels > 0) {
        // The channels above each other, as many as there is room for, and then beside them.
        const std::size_t high = std::max<std::size_t>(1, rows - 1);
        const std::size_t columns = up(content.channels, high);
        std::vector<JackPoint> outputs;
        for (std::size_t n = 0; n < content.channels; ++n) {
            const int at = x + static_cast<int>(n / high) * (channel_width + module_column_gap);
            const int y = row_middle(n % high);
            plan.inputs.push_back({at + 10, y});
            plan.levels.push_back({at + 50, y});
            plan.channels.push_back(
                {at, y - module_row_height / 2, channel_width, module_row_height});
            outputs.push_back({at + channel_width - 10, y});
        }
        const int right = x + static_cast<int>(columns) * (channel_width + module_column_gap)
                          - module_column_gap;
        const int under = row_middle(std::min(content.channels, high));
        for (std::size_t n = 0; n < content.settings; ++n) {
            plan.settings.push_back(
                {x + static_cast<int>(n) * (module_setting_width + module_setting_jack),
                 under - module_row_height / 2, module_setting_width + module_setting_jack,
                 module_row_height});
        }
        plan.outputs.push_back({right - 10, under});
        plan.outputs.insert(plan.outputs.end(), outputs.begin(), outputs.end());
        plan.width = std::max(right + no_side, content.least);
        return plan;
    }

    const int cell = module_setting_width + module_setting_jack;
    const int inside = height - top - no_side;
    // The picture stands over the settings, in as few columns as leave room for it.
    std::size_t columns = content.settings > 0 ? up(content.settings, rows) : 0;
    int picture_height = 0;
    if (content.drawn_on) {
        const int fit = (content.picture + module_column_gap) / (cell + module_column_gap);
        columns = std::min(content.settings,
                           static_cast<std::size_t>(std::max(1, fit)));
        const std::size_t deep = columns > 0 ? up(content.settings, columns) : 0;
        picture_height = std::max(least_picture,
                                  inside - static_cast<int>(deep) * module_row_height - 8);
    } else if (content.picture > 0) {
        for (std::size_t wide = std::max<std::size_t>(1, columns); wide <= 3; ++wide) {
            const int left_over =
                inside - static_cast<int>(up(content.settings, wide)) * module_row_height - 8;
            if (left_over >= least_picture) {
                columns = wide;
                picture_height = std::min(left_over, most_picture);
                break;
            }
        }
    }
    const auto across = [&](std::size_t count) {
        return static_cast<int>(count) * (cell + module_column_gap) - module_column_gap;
    };
    int middle = columns > 0 ? across(columns) : 0;
    const int first_row = picture_height > 0 ? top + picture_height + 8 : top;
    if (picture_height > 0) {
        middle = std::max(middle, content.picture);
        plan.picture = {x, top + 5, middle, picture_height - 2};
    }
    const std::size_t high = columns > 0 ? std::max<std::size_t>(1, up(content.settings, columns)) : 1;
    for (std::size_t n = 0; n < content.settings; ++n) {
        // Under a wide picture they read from the left to the right.
        const std::size_t column = content.drawn_on ? n % columns : n / high;
        const std::size_t row = content.drawn_on ? n / columns : n % high;
        plan.settings.push_back({x + static_cast<int>(column) * (cell + module_column_gap),
                                 first_row + static_cast<int>(row) * module_row_height, cell,
                                 module_row_height});
    }
    x += middle;

    if (content.output_rows > 0
        && plan.picture.height / static_cast<int>(content.output_rows) >= module_jack_pitch) {
        plan.width = std::max(x + 2 * pair_width + no_side, content.least);
        const int each = plan.picture.height / static_cast<int>(content.output_rows);
        for (std::size_t n = 0; n < content.outputs; ++n) {
            const std::size_t row = n / 2;
            // What is left over is under them.
            plan.outputs.push_back(
                row < content.output_rows
                    ? JackPoint{plan.width - open_edge - (n % 2 == 0 ? pair_width : 0),
                                plan.picture.y + static_cast<int>(row) * each + each / 2}
                    : JackPoint{plan.width - open_edge
                                    - static_cast<int>(n - 2 * content.output_rows) * pair_width,
                                first_row + module_row_height / 2});
        }
        return plan;
    }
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

ModulePlan module_plan(const ModuleContent& content, int height)
{
    if (content.folded) {
        return folded_plan(content, height);
    }
    ModulePlan plan = open_plan(content, height);
    if (content.goes_to > 0) {
        plan.goes_to = {plan.width, module_head_height + 4, content.goes_to,
                        height - module_head_height - 8};
        plan.width += content.goes_to + open_edge / 2;
    }
    return plan;
}

RackPlan rack_plan(const std::vector<std::vector<ModuleContent>>& rows, int height)
{
    RackPlan plan;
    const int most = std::max(1, (height + module_gap) / (module_least_height + module_gap));
    const int seen = std::clamp(static_cast<int>(rows.size()), 1, most);
    plan.row_height = (height - (seen - 1) * module_gap) / seen;
    int y = 0;
    for (const std::vector<ModuleContent>& row : rows) {
        std::vector<RackPlan::Strip>& strips = plan.rows.emplace_back();
        int x = 0;
        for (const ModuleContent& content : row) {
            ModulePlan strip = module_plan(content, plan.row_height);
            const int width = strip.width;
            strips.push_back({.area = {x, y, width, plan.row_height}, .plan = std::move(strip)});
            x += width + module_gap;
        }
        plan.width = std::max(plan.width, x - module_gap);
        y += plan.row_height + module_gap;
    }
    plan.height = std::max(0, y - module_gap);
    return plan;
}

RackPlace rack_place(const RackPlan& plan, int x, int y)
{
    const int pitch = plan.row_height + module_gap;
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
