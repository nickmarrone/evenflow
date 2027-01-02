// SPDX-License-Identifier: AGPL-3.0-or-later

// The Projects opened last (PRJ-57).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/recent_projects.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using evenflow::app::RecentProjects;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;

namespace {

std::vector<std::string> texts(const RecentProjects& recent)
{
    std::vector<std::string> all;
    for (const RecentProjects::Entry& each : recent.all()) {
        all.push_back(each.text);
    }
    return all;
}

} // namespace

TEST_CASE("The Projects opened last are remembered, the last one first", "[app][PRJ-57]")
{
    const TempFolder settings;
    const RecentProjects recent(settings.path());
    CHECK(recent.all().empty());
    const fs::path music = fs::path("music");
    recent.opened(music / "One");
    recent.opened(music / "Two\tand a tab");
    recent.opened(music / "One");
    CHECK(texts(recent) == std::vector<std::string>{"One", "Two\tand a tab"});
    CHECK(texts(RecentProjects(settings.path())) == texts(recent));
    CHECK(recent.all().at(0).folder == music / "One");

    // Of two with one name it is said where they are.
    recent.opened(fs::path("old") / "One");
    CHECK(texts(recent)
          == std::vector<std::string>{"One (old)", "One (music)", "Two\tand a tab"});
    recent.forget(fs::path("old") / "One");
    CHECK(texts(recent) == std::vector<std::string>{"One", "Two\tand a tab"});

    for (std::size_t n = 0; n < RecentProjects::most + 3; ++n) {
        recent.opened(music / std::to_string(n));
    }
    CHECK(recent.all().size() == RecentProjects::most);
    CHECK(texts(recent).front() == std::to_string(RecentProjects::most + 2));
    recent.forget_all();
    CHECK(recent.all().empty());
}

TEST_CASE("A damaged list of the Projects opened last is as though there were none",
          "[app][PRJ-57]")
{
    const TempFolder settings;
    const RecentProjects recent(settings.path());
    recent.opened("One");
    REQUIRE(fs::exists(settings.path() / "recent-projects.conf"));
    std::ofstream(settings.path() / "recent-projects.conf") << "something else\n";
    CHECK(recent.all().empty());
    recent.opened("Two");
    CHECK(texts(recent) == std::vector<std::string>{"Two"});
}
