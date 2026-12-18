// SPDX-License-Identifier: AGPL-3.0-or-later

// A device's sidechain as the Project holds it, saves it and takes it back (SIDE-2,
// SIDE-3, SIDE-6). How it plays is in tests/plugins/plugin_sidechain_test.cpp.

#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

namespace {

constexpr double silent = -std::numeric_limits<double>::infinity();

// kick, bass with a plugin, and a plugin on Main.
struct Tracks {
    Project project{std::filesystem::temp_directory_path(), 1};
    TrackId kick = project.add_audio_track("kick");
    TrackId bass = project.add_audio_track("bass");
    DeviceId ducker = project.add_device(bass, PluginDevice{.plugin_id = "a", .name = "A"});
    DeviceId on_main = project.add_device(main_track, PluginDevice{.plugin_id = "b", .name = "B"});

    [[nodiscard]] const Sidechain& sidechain() const { return of(project); }
    [[nodiscard]] const Sidechain& of(const Project& in) const
    {
        return in.track(bass).device<PluginDevice>(ducker)->sidechain;
    }
    void set(const Sidechain& sidechain)
    {
        project.set_device(bass, ducker, &PluginDevice::sidechain, sidechain);
    }
};

Project opened_from(const std::string& document, const Project& project)
{
    return read_project_document(document, project.folder());
}

std::string with(std::string document, const std::string& from, const std::string& to)
{
    const std::size_t at = document.find(from);
    REQUIRE(at != std::string::npos);
    return document.replace(at, from.size(), to);
}

} // namespace

TEST_CASE("A plugin's sidechain takes any track at a tap point, with a gain",
          "[engine][SIDE-2][SIDE-3][PRJ-2]")
{
    Tracks tracks;
    Project& project = tracks.project;
    CHECK(tracks.sidechain() == Sidechain{});
    CHECK_FALSE(tracks.sidechain().source);
    CHECK(tracks.sidechain().tap == TapPoint::after_effects);
    CHECK(tracks.sidechain().gain_db == 0.0);
    CHECK_THAT(project_document(project), !ContainsSubstring("sidechain"));

    // The device's own track as well: that closes a loop (SIDE-5).
    for (const Sidechain& wanted :
         {Sidechain{.source = tracks.kick, .tap = TapPoint::before_effects, .gain_db = 24.0},
          Sidechain{.source = tracks.bass, .tap = TapPoint::after_strip, .gain_db = silent},
          Sidechain{.source = std::nullopt, .tap = TapPoint::after_effects, .gain_db = -6.5}}) {
        tracks.set(wanted);
        CHECK(tracks.sidechain() == wanted);
        const Project opened = opened_from(project_document(project), project);
        CHECK(tracks.of(opened) == wanted);
        CHECK(project_document(opened) == project_document(project));
    }
    project.set_device(main_track, tracks.on_main, &PluginDevice::sidechain,
                       Sidechain{.source = tracks.kick});
    const Project opened = opened_from(project_document(project), project);
    CHECK(opened.main().device<PluginDevice>(tracks.on_main)->sidechain.source == tracks.kick);
}

TEST_CASE("A sidechain outside its limits is refused", "[engine][SIDE-2][SIDE-3]")
{
    Tracks tracks;
    const Project& project = tracks.project;
    for (const double gain : {24.1, std::nan("")}) {
        CHECK_THROWS_AS(tracks.set({.source = tracks.kick, .gain_db = gain}),
                        std::invalid_argument);
    }
    CHECK_THROWS_AS(tracks.set({.source = TrackId{999}}), std::out_of_range);
    CHECK_THROWS_AS(tracks.set({.source = main_track}), std::out_of_range);
    CHECK(tracks.sidechain() == Sidechain{});

    tracks.set({.source = tracks.kick, .gain_db = 3.0});
    const std::string document = project_document(project);
    const std::string source =
        "\"source\": " + std::to_string(static_cast<std::uint64_t>(tracks.kick));
    CHECK_THROWS_MATCHES(opened_from(with(document, source, "\"source\": 999"), project),
                         ProjectFileError, MessageMatches(ContainsSubstring("no track 999")));
    CHECK_THROWS_MATCHES(opened_from(with(document, "\"after_effects\"", "\"later\""), project),
                         ProjectFileError, MessageMatches(ContainsSubstring("\"tap\"")));
    CHECK_THROWS_MATCHES(opened_from(with(document, "\"gain_db\": 3", "\"gain_db\": 30"), project),
                         ProjectFileError, MessageMatches(ContainsSubstring("\"gain_db\"")));
}

TEST_CASE("Deleting a sidechain's source track sets it to none, on Main too",
          "[engine][SIDE-6]")
{
    Tracks tracks;
    Project& project = tracks.project;
    tracks.set({.source = tracks.kick, .tap = TapPoint::after_strip, .gain_db = -3.0});
    project.set_device(main_track, tracks.on_main, &PluginDevice::sidechain,
                       Sidechain{.source = tracks.kick});
    const Project before = project; // what Undo puts back
    project.remove_track(tracks.kick);
    CHECK(tracks.sidechain()
          == Sidechain{.source = std::nullopt, .tap = TapPoint::after_strip, .gain_db = -3.0});
    CHECK_FALSE(project.main().device<PluginDevice>(tracks.on_main)->sidechain.source);
    CHECK(tracks.of(before).source == tracks.kick);
}

TEST_CASE("A copied track's sidechains listen as the original's do, and to the copies in a "
          "copied Group",
          "[engine][SIDE-2][GRID-6]")
{
    Tracks tracks;
    Project& project = tracks.project;
    const auto copied = [&](TrackId copy) {
        return std::get<PluginDevice>(project.track(copy).devices.front()).sidechain.source;
    };
    tracks.set({.source = tracks.kick});
    CHECK(copied(project.duplicate_track(tracks.bass)) == tracks.kick);
    tracks.set({.source = tracks.bass});
    const TrackId copy = project.duplicate_track(tracks.bass);
    CHECK(copied(copy) == copy);
}

TEST_CASE("The mixer's copy takes a sidechain's gain, not its source", "[engine][SIDE-3]")
{
    Tracks tracks;
    tracks.set({.source = tracks.kick});
    Project playing = tracks.project;
    tracks.set({.source = tracks.bass, .gain_db = -12.0});
    playing.take_mixer_from(tracks.project);
    CHECK(tracks.of(playing) == Sidechain{.source = tracks.kick, .gain_db = -12.0});
}
