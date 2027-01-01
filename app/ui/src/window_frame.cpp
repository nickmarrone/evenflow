// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/window_frame.hpp>

#include "settings_text.hpp"

#include <algorithm>
#include <sstream>

namespace evenflow::app {

namespace {
constexpr SettingsFormat file_format{"evenflow-window", 1, "window sizes"};
} // namespace

int browser_most(int width)
{
    // The Scenes, four tracks, the Returns and Main.
    constexpr int beside = 860;
    return std::clamp(width - beside, frame_left_least, frame_left_most);
}

Frame frame_of(int width, int height, const FrameChoices& choices, const FrameNeeds& needs)
{
    Frame frame;
    const bool perform = choices.layout == WindowLayout::perform;
    const int grid_wanted = perform ? frame_grid_wanted_in_perform : frame_grid_wanted;
    frame.left_open = perform && choices.browser
                          ? choices.browser_in_perform
                          : choices.left_open.value_or(width >= frame_left_folds_below);
    const int open = choices.browser ? std::clamp(choices.browser_width.value_or(frame_left_open),
                                                  frame_left_least, browser_most(width))
                                     : frame_left_open;
    frame.transport = {0, 0, width, frame_transport_height};
    frame.status = {0, height - frame_status_height, width, frame_status_height};
    const int top = frame.transport.bottom();
    const int body = std::max(0, frame.status.y - top);
    frame.left = {0, top,
                  frame.left_open      ? open
                  : perform            ? frame_left_folded_in_perform
                  : choices.patch_view ? frame_left_folded_with_jacks
                                       : frame_left_folded,
                  body};

    int strips = 0;
    int lower = body;
    if (!choices.lower_fills) {
        // What the Grid and the least strips leave is the most the lower area gets.
        const int kept = choices.strips_whole ? std::max(needs.strips_least, needs.strips_whole)
                                              : needs.strips_least;
        const int most = std::max(needs.lower_least, body - kept - frame_grid_least);
        const int unasked = std::min(needs.lower_wanted,
                                     body - needs.strips_least - grid_wanted);
        lower = std::clamp(choices.own_lower_height().value_or(unasked), needs.lower_least, most);
        // The strips' other rows take only what the Grid does not want.
        const int grid = choices.strips_whole ? frame_grid_least : grid_wanted;
        strips = std::clamp(body - lower - grid, needs.strips_least,
                            std::max(needs.strips_least, needs.strips_whole));
    }
    const int x = frame.left.right();
    const int across = width - x;
    frame.lower = {x, frame.status.y - lower, across, lower};
    frame.strips = {x, frame.lower.y - strips, across, strips};
    frame.grid = {x, top, across, frame.strips.y - top};
    return frame;
}

std::filesystem::path frame_choices_file(const std::filesystem::path& settings_folder)
{
    return settings_folder / "window.conf";
}

std::string to_text(const FrameChoices& choices)
{
    std::ostringstream out;
    out << settings_header(file_format);
    out << "layout\t" << (choices.layout == WindowLayout::perform ? "perform" : "build") << '\n';
    out << "timeline\t" << (choices.timeline ? "true" : "false") << '\n';
    if (choices.left_open) {
        out << "left_panel\t" << (*choices.left_open ? "open" : "folded") << '\n';
    }
    out << "browser\t" << (choices.browser ? "true" : "false") << '\n';
    if (choices.browser_width) {
        out << "browser_width\t" << *choices.browser_width << '\n';
    }
    if (choices.lower_height) {
        out << "lower_height\t" << *choices.lower_height << '\n';
    }
    if (choices.lower_height_in_perform) {
        out << "lower_height_in_perform\t" << *choices.lower_height_in_perform << '\n';
    }
    out << "strips_whole\t" << (choices.strips_whole ? "true" : "false") << '\n';
    out << "lower_fills\t" << (choices.lower_fills ? "true" : "false") << '\n';
    out << "patch_view\t" << (choices.patch_view ? "true" : "false") << '\n';
    out << "all_cables\t" << (choices.all_cables ? "true" : "false") << '\n';
    out << "cable_opacity\t" << choices.cable_opacity << '\n';
    // Written also when none is hidden: without the line, the rows are as they start.
    out << "hidden_rows";
    for (const std::string& row : choices.hidden_rows) {
        out << '\t' << row;
    }
    out << '\n';
    return out.str();
}

std::optional<FrameChoices> frame_choices_from_text(std::string_view text, std::string* error)
{
    const auto lines = read_settings_lines(text, file_format, error);
    if (!lines) {
        return std::nullopt;
    }
    FrameChoices choices;
    for (const SettingsLine& fields : *lines) {
        const std::string_view key = fields[0];
        const std::string_view word = fields.size() == 2 ? fields[1] : std::string_view();
        if (key == "layout" && (word == "perform" || word == "build")) {
            choices.layout = word == "perform" ? WindowLayout::perform : WindowLayout::build;
        } else if (key == "left_panel" && (word == "open" || word == "folded")) {
            choices.left_open = word == "open";
        } else if (key == "browser" && (word == "true" || word == "false")) {
            choices.browser = word == "true";
        } else if (key == "browser_width") {
            int value = 0;
            if (whole_int(word, value) && value > 0) {
                choices.browser_width = value;
            }
        } else if (key == "lower_height" || key == "lower_height_in_perform") {
            int value = 0;
            if (whole_int(word, value) && value > 0) {
                (key == "lower_height" ? choices.lower_height : choices.lower_height_in_perform) =
                    value;
            }
        } else if (key == "timeline" && (word == "true" || word == "false")) {
            choices.timeline = word == "true";
        } else if (key == "lower_fills" && (word == "true" || word == "false")) {
            choices.lower_fills = word == "true";
        } else if (key == "strips_whole" && (word == "true" || word == "false")) {
            choices.strips_whole = word == "true";
        } else if (key == "patch_view" && (word == "true" || word == "false")) {
            choices.patch_view = word == "true";
        } else if (key == "all_cables" && (word == "true" || word == "false")) {
            choices.all_cables = word == "true";
        } else if (key == "cable_opacity") {
            int value = 0;
            if (whole_int(word, value) && value >= 0 && value <= 100) {
                choices.cable_opacity = value;
            }
        } else if (key == "hidden_rows") {
            choices.hidden_rows.clear();
            for (std::size_t field = 1; field < fields.size(); ++field) {
                choices.hidden_rows.emplace(fields[field]);
            }
        }
    }
    return choices;
}

FrameChoices load_frame_choices(const std::filesystem::path& settings_folder)
{
    const auto text = load_settings_text(frame_choices_file(settings_folder), nullptr);
    return text ? frame_choices_from_text(*text).value_or(FrameChoices{}) : FrameChoices{};
}

bool save_frame_choices(const std::filesystem::path& settings_folder, const FrameChoices& choices)
{
    return save_settings_text(frame_choices_file(settings_folder), to_text(choices), nullptr);
}

} // namespace evenflow::app
