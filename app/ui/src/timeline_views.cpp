// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/timeline_views.hpp>

#include "settings_text.hpp"

#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <sstream>

namespace evenflow::app {

namespace {

constexpr SettingsFormat file_format{"evenflow-timeline-views", 1, "views of the Timeline"};

std::filesystem::path file_in(const std::filesystem::path& settings_folder)
{
    return settings_folder / "timeline-views.conf";
}

template <class Number>
bool whole(std::string_view text, Number& value)
{
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size();
}

bool allowed(int taller)
{
    return taller >= 0 && taller <= timeline_layout::most_row_height;
}

} // namespace

TimelineLook TimelineViews::of(const std::filesystem::path& project) const
{
    const auto kept = std::ranges::find(kept_, engine::utf8(project), &Kept::project);
    return kept != kept_.end() ? kept->look : TimelineLook{};
}

void TimelineViews::keep(const std::filesystem::path& project, const TimelineLook& look)
{
    const std::string name = engine::utf8(project);
    std::erase_if(kept_, [&name](const Kept& kept) { return kept.project == name; });
    kept_.push_back({name, look});
    if (kept_.size() > most) {
        kept_.erase(kept_.begin(), kept_.end() - most);
    }
}

std::string TimelineViews::to_text() const
{
    std::ostringstream out;
    out << settings_header(file_format);
    for (const auto& [project, look] : kept_) {
        // The zoom in thousandths of a point, for a file that is the same in every language.
        out << "project\t" << escape(project) << '\t' << std::llround(look.sight.first) << '\t'
            << std::llround(look.sight.zoom * 1000.0) << '\t' << (look.follow ? "follow" : "stay")
            << '\t' << (look.in_time ? "time" : "bars") << '\t' << look.taller;
        for (const auto& [track, taller] : look.own_taller) {
            out << '\t' << track << '\t' << taller;
        }
        if (look.step) {
            out << '\t' << *look.step; // the one that has no other
        }
        out << '\n';
        // Of the Project before them.
        for (const TimelineLook::Lane& lane : look.lanes) {
            out << "lane\t" << escape(lane.parameter) << '\t' << lane.taller << '\n';
        }
        for (const std::uint64_t track : look.unfolded) {
            out << "lanes_of\t" << track << '\n';
        }
        for (const std::uint64_t track : look.takes) {
            out << "takes_of\t" << track << '\n';
        }
        if (look.takes_taller != 0) {
            out << "takes_taller\t" << look.takes_taller << '\n';
        }
        if (look.tempo) {
            out << "tempo\n";
        }
    }
    return out.str();
}

std::optional<TimelineViews> TimelineViews::from_text(std::string_view text, std::string* error)
{
    const auto lines = read_settings_lines(text, file_format, error);
    if (!lines) {
        return std::nullopt;
    }
    TimelineViews views;
    bool known = false; // the last Project
    for (const SettingsLine& fields : *lines) {
        if (fields[0] == "tempo") {
            if (known) {
                views.kept_.back().look.tempo = true;
            }
            continue;
        }
        if (fields[0] == "lane" || fields[0] == "lanes_of") {
            int taller = 0;
            std::uint64_t track = 0;
            if (known && fields[0] == "lane" && fields.size() == 3
                && whole_int(fields[2], taller) && allowed(taller)) {
                views.kept_.back().look.lanes.push_back({unescape(fields[1]), taller});
            } else if (known && fields[0] == "lanes_of" && fields.size() == 2
                       && whole(fields[1], track)) {
                views.kept_.back().look.unfolded.push_back(track);
            }
            continue;
        }
        if (fields[0] == "takes_of" || fields[0] == "takes_taller") {
            int taller = 0;
            std::uint64_t track = 0;
            if (known && fields.size() == 2 && fields[0] == "takes_of"
                && whole(fields[1], track)) {
                views.kept_.back().look.takes.push_back(track);
            } else if (known && fields.size() == 2 && fields[0] == "takes_taller"
                       && whole_int(fields[1], taller) && allowed(taller)) {
                views.kept_.back().look.takes_taller = taller;
            }
            continue;
        }
        known = false;
        long long first = 0;
        long long zoom = 0;
        TimelineLook look;
        // Anything else is from a newer version, or broken: that Project starts anew.
        if (fields.size() < 7 || fields[0] != "project" || !whole(fields[2], first) || first < 0
            || !whole(fields[3], zoom) || !whole_int(fields[6], look.taller)
            || !allowed(look.taller)) {
            continue;
        }
        look.sight.first = static_cast<double>(first);
        look.sight.zoom = std::clamp(static_cast<double>(zoom) / 1000.0,
                                     timeline_layout::least_zoom, timeline_layout::most_zoom);
        look.follow = fields[4] == "follow";
        look.in_time = fields[5] == "time";
        for (std::size_t n = 7; n + 1 < fields.size(); n += 2) {
            std::uint64_t track = 0;
            int taller = 0;
            if (whole(fields[n], track) && whole_int(fields[n + 1], taller) && allowed(taller)) {
                look.own_taller[track] = taller;
            }
        }
        if (std::size_t step = 0; fields.size() % 2 == 0 && whole(fields.back(), step)) {
            look.step = step;
        }
        views.kept_.push_back({unescape(fields[1]), std::move(look)});
        known = true;
    }
    return views;
}

TimelineViews TimelineViews::load(const std::filesystem::path& settings_folder)
{
    const auto text = load_settings_text(file_in(settings_folder), nullptr);
    return text ? from_text(*text).value_or(TimelineViews{}) : TimelineViews{};
}

bool TimelineViews::save(const std::filesystem::path& settings_folder) const
{
    return save_settings_text(file_in(settings_folder), to_text(), nullptr);
}

} // namespace evenflow::app
