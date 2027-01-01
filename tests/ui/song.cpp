// SPDX-License-Identifier: AGPL-3.0-or-later

#include "song.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <sstream>

namespace evenflow::test::ui {

namespace {

const Path bars_told{"Timeline", "bars:Bars in sight"};

} // namespace

SongStage::SongStage(const With& with)
    : app({.sound = with.sound, .prepare = [&with](const AppWindow& window) {
               const auto folder = window.home() / "Song";
               write_song(folder, with.more);
               if (with.edit) {
                   engine::Project project = engine::open_project(folder);
                   with.edit(project);
                   engine::save_project(project);
               }
           }})
{
    if (with.opened) {
        open();
    }
}

std::vector<std::pair<int, int>> SongStage::in_sight() const
{
    std::vector<std::pair<int, int>> bars;
    std::istringstream told(app.value(bars_told));
    int bar = 0;
    int x = 0;
    char sign = 0;
    while (told >> bar >> sign >> x) {
        bars.emplace_back(bar, x);
    }
    REQUIRE(bars.size() >= 2);
    return bars;
}

double SongStage::x_of(double bar) const
{
    const auto bars = in_sight();
    const double whole = std::floor(bar);
    for (std::size_t n = 0; n + 1 < bars.size(); ++n) {
        if (bars[n].first == static_cast<int>(whole)) {
            return bars[n].second + (bar - whole) * (bars[n + 1].second - bars[n].second);
        }
    }
    FAIL("bar " << bar << " is not in sight, only " << app.value(bars_told));
    return 0;
}

Point SongStage::at(const Path& in, double bar, int y) const
{
    const int ruler = app.part({"Timeline", "component:Ruler"}).x;
    return {ruler + static_cast<int>(std::lround(x_of(bar))) - app.part(in).x, y};
}

int SongStage::bars(double count) const
{
    const auto seen = in_sight();
    const auto& first = seen.front().second < 0 ? seen[1] : seen[0];
    return static_cast<int>(std::lround(x_of(first.first + count))) - first.second;
}

} // namespace evenflow::test::ui
