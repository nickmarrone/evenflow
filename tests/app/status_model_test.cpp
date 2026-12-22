// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"

#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using evenflow::app::StatusModel;
using evenflow::engine::AudioFormat;
using evenflow::engine::DeviceId;
using evenflow::engine::EffectDevice;
using evenflow::engine::Engine;
using evenflow::engine::main_track;
using evenflow::engine::PluginDevice;
using evenflow::engine::Problem;
using evenflow::engine::ProblemKind;
using evenflow::engine::Project;
using evenflow::engine::TrackId;
using evenflow::test::TempFolder;

TEST_CASE("A problem posted from the engine appears in the status area", "[app][UI-22]")
{
    const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = 128};
    Engine engine;
    const TempFolder folder;
    const Project project{folder.path(), 1};
    StatusModel status;
    CHECK(status.drain(engine, project) == 0);
    CHECK(status.entries().empty());

    engine.request_test_problem();
    (void)evenflow::engine::render_offline(engine, format, 1000);

    CHECK(status.drain(engine, project) == 1);
    REQUIRE(status.entries().size() == 1);
    const auto& entry = status.entries().front();
    CHECK(entry.problem.kind == ProblemKind::test);
    CHECK_FALSE(entry.message.empty());
    CHECK(entry.count == 1);

    // Drained once, not twice.
    CHECK(status.drain(engine, project) == 0);
    CHECK(status.entries().size() == 1);
}

TEST_CASE("Every kind of problem has a message in words", "[app][UI-22]")
{
    for (const auto kind : {ProblemKind::test, ProblemKind::missing_media,
                            ProblemKind::missing_plugin, ProblemKind::sandbox_crash,
                            ProblemKind::sandbox_late,
                            ProblemKind::lost_sync, ProblemKind::cv_clipping,
                            ProblemKind::audio_device, ProblemKind::autosave,
                            ProblemKind::project_file, ProblemKind::plugin_scan,
                            ProblemKind::plugin_state, ProblemKind::preferences,
                            ProblemKind::broken_device, ProblemKind::broken_loop,
                            ProblemKind::dropouts}) {
        CHECK(StatusModel::describe({kind, 7, 0}).size() > 10);
    }
}

TEST_CASE("A broken signal is told of with the names of where it came from",
          "[app][SIG-5][UI-22]")
{
    const TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Drums");
    const TrackId echo = project.add_return("Echo");
    const TrackId hall = project.add_return("Hall");
    const DeviceId utility =
        project.add_device(track, EffectDevice::of(evenflow::engine::EffectKind::utility));
    const DeviceId on_main = project.add_device(
        main_track, PluginDevice{.plugin_id = "maker.warm", .name = "Warm"});
    const auto number = [](auto id) { return static_cast<std::uint32_t>(id); };
    const auto told = [&](ProblemKind kind, std::uint32_t subject, std::int64_t detail = 0) {
        return StatusModel::describe({kind, subject, detail}, project);
    };

    CHECK(told(ProblemKind::broken_device, number(utility))
          == "Utility on Drums put out a broken signal: it was silenced and reset");
    CHECK(told(ProblemKind::broken_device, number(on_main))
          == "Warm on Main put out a broken signal: it was silenced and reset");
    CHECK(told(ProblemKind::broken_loop, number(hall), number(echo))
          == "The loop of Sends from Hall back to Echo grew without end: it was silenced "
             "and reset");
    CHECK(told(ProblemKind::broken_loop, number(hall), number(hall))
          == "The Send from Hall to itself grew without end: it was silenced and reset");

    // Gone by the time it is told of, and every other kind: the words without names.
    project.remove_track(hall);
    for (const Problem& problem : {Problem{ProblemKind::broken_device, 999, 0},
                                   Problem{ProblemKind::broken_loop, number(hall), number(echo)},
                                   Problem{ProblemKind::lost_sync, 0, 0}}) {
        CHECK(StatusModel::describe(problem, project) == StatusModel::describe(problem));
    }
}

TEST_CASE("The same problem repeated is one entry with a count", "[app][UI-22]")
{
    StatusModel status;
    status.report({ProblemKind::missing_media, 3, 0});
    status.report({ProblemKind::missing_plugin, 3, 0});
    status.report({ProblemKind::missing_media, 3, 0});
    status.report({ProblemKind::missing_media, 4, 0});

    REQUIRE(status.entries().size() == 3);
    CHECK(status.entries()[0].count == 2);
    CHECK(status.entries()[1].count == 1);
    CHECK(status.entries()[2].count == 1);
}

TEST_CASE("The status area keeps a problem until the user dismisses it", "[app][UI-22]")
{
    StatusModel status;
    status.report({ProblemKind::lost_sync, 0, 0});
    status.report({ProblemKind::cv_clipping, 2, 0});
    REQUIRE(status.entries().size() == 2);

    status.dismiss(status.entries()[0].id);
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries()[0].problem.kind == ProblemKind::cv_clipping);

    // A dismissed problem that happens again comes back.
    status.report({ProblemKind::lost_sync, 0, 0});
    CHECK(status.entries().size() == 2);
}

TEST_CASE("The status area has a one-line summary", "[app][UI-22]")
{
    StatusModel status;
    CHECK(status.summary() == "No problems");
    status.report({ProblemKind::lost_sync, 0, 0});
    CHECK(status.summary() == status.entries().front().message);
    status.report({ProblemKind::cv_clipping, 2, 0});
    CHECK(status.summary() == "2 problems");
}

TEST_CASE("Device trouble is listed with its reason, never as a dialog", "[app][IO-1][UI-22]")
{
    StatusModel status;
    const Problem problem{ProblemKind::audio_device, 0, 0};
    status.report(problem, "No audio: JACK: no server; ALSA: device busy");
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries()[0].message == "No audio: JACK: no server; ALSA: device busy");

    // The same trouble again is counted, with the latest reason.
    status.report(problem, "No audio: ALSA: device busy");
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries()[0].count == 2);
    CHECK(status.entries()[0].message == "No audio: ALSA: device busy");
}

TEST_CASE("A problem that is dealt with leaves the status area", "[app][UI-22]")
{
    StatusModel status;
    status.report({ProblemKind::audio_device, 0, 0}, "No audio");
    status.report({ProblemKind::missing_media, 3, 0});
    status.resolve(ProblemKind::audio_device);
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries()[0].problem.kind == ProblemKind::missing_media);
    status.resolve(ProblemKind::audio_device); // not listed: nothing happens
    CHECK(status.entries().size() == 1);
}

TEST_CASE("Opening another Project drops the problems of the one before, not the app's",
          "[app][UI-22]")
{
    StatusModel status;
    status.report({ProblemKind::audio_device, 0, 0}, "No audio");
    status.report({ProblemKind::missing_plugin, 3, 0});
    status.report({ProblemKind::preferences, 0, 0}, "Could not save the preferences");
    status.report({ProblemKind::project_file, 0, 0}, "Could not save the Project");
    status.replace(ProblemKind::plugin_scan, {"a folder is missing"});
    status.follow(ProblemKind::autosave, "disk full");
    REQUIRE(status.entries().size() == 6);

    status.project_replaced();
    REQUIRE(status.entries().size() == 3);
    CHECK(status.entries()[0].message == "No audio");
    CHECK(status.entries()[1].message == "Could not save the preferences");
    CHECK(status.entries()[2].message == "a folder is missing");

    // The new Project's autosave fails for the same reason: that is news.
    status.follow(ProblemKind::autosave, "disk full");
    CHECK(status.entries().size() == 4);
}

TEST_CASE("A lasting problem is listed once, and stays dismissed until its reason changes",
          "[app][UI-22]")
{
    StatusModel status;
    status.follow(ProblemKind::autosave, std::nullopt);
    CHECK(status.entries().empty());
    status.follow(ProblemKind::autosave, "disk full");
    status.follow(ProblemKind::autosave, "disk full");
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries()[0].count == 1);

    status.dismiss(status.entries()[0].id);
    status.follow(ProblemKind::autosave, "disk full");
    CHECK(status.entries().empty());

    status.follow(ProblemKind::autosave, "read-only folder");
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries()[0].message == "read-only folder");

    status.follow(ProblemKind::autosave, std::nullopt);
    CHECK(status.entries().empty());
}

TEST_CASE("The problems a scan finds replace the ones of the scan before", "[app][PLG-1][UI-22]")
{
    StatusModel status;
    status.report({ProblemKind::preferences, 0, 0}, "other");
    status.replace(ProblemKind::plugin_scan, {"one", "two"});
    CHECK(status.entries().size() == 3);
    status.replace(ProblemKind::plugin_scan, {"two"});
    REQUIRE(status.entries().size() == 2);
    CHECK(status.entries()[1].message == "two");
    CHECK(status.entries()[1].count == 1);
    status.replace(ProblemKind::plugin_scan, {});
    CHECK(status.entries().size() == 1);
}

TEST_CASE("The status says when a view must draw it again", "[app][UI-22]")
{
    StatusModel status;
    auto seen = status.revision();
    const auto changed = [&] { return std::exchange(seen, status.revision()) != seen; };
    status.report({ProblemKind::lost_sync, 0, 0});
    CHECK(changed());
    status.report({ProblemKind::lost_sync, 0, 0}); // counted
    CHECK(changed());
    status.resolve(ProblemKind::audio_device); // not listed
    status.follow(ProblemKind::autosave, std::nullopt);
    CHECK_FALSE(changed());
    status.dismiss(status.entries()[0].id);
    CHECK(changed());
}

TEST_CASE("The worst problem is listed first, and of two of a kind the newer", "[app][UI-58]")
{
    StatusModel status;
    status.report({ProblemKind::autosave, 0, 0});
    status.follow_dropouts(1);
    status.report({ProblemKind::missing_media, 3, 0});
    status.report({ProblemKind::missing_media, 4, 0});
    status.report({ProblemKind::lost_sync, 0, 0});
    status.report({ProblemKind::cv_clipping, 2, 0});
    status.report({ProblemKind::sandbox_crash, 9, 0});
    status.report({ProblemKind::missing_media, 3, 0}); // again

    std::vector<std::pair<ProblemKind, std::uint32_t>> order;
    for (const StatusModel::Entry& entry : status.worst_first()) {
        order.emplace_back(entry.problem.kind, entry.problem.subject);
    }
    CHECK(order
          == std::vector<std::pair<ProblemKind, std::uint32_t>>{{ProblemKind::sandbox_crash, 9},
                                                                {ProblemKind::cv_clipping, 2},
                                                                {ProblemKind::lost_sync, 0},
                                                                {ProblemKind::missing_media, 3},
                                                                {ProblemKind::missing_media, 4},
                                                                {ProblemKind::dropouts, 0},
                                                                {ProblemKind::autosave, 0}});
}

TEST_CASE("Dropouts are one problem with their count", "[app][UI-58]")
{
    StatusModel status;
    status.follow_dropouts(0);
    CHECK(status.entries().empty());
    status.follow_dropouts(3);
    status.follow_dropouts(3);
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries().front().count == 3);
    status.follow_dropouts(5);
    CHECK(status.entries().front().count == 5);

    // Dismissed, it comes back with the next one only.
    status.dismiss(status.entries().front().id);
    status.follow_dropouts(5);
    CHECK(status.entries().empty());
    status.follow_dropouts(6);
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries().front().count == 1);
}

TEST_CASE("Resetting the dropouts counts them from none again", "[app][UI-57][UI-58]")
{
    StatusModel status;
    status.follow_dropouts(3);
    status.dismiss(status.entries().front().id);
    CHECK(status.dropouts() == 3); // the bar still counts them
    status.follow_dropouts(4);
    status.reset_dropouts();
    CHECK(status.entries().empty());
    CHECK(status.dropouts() == 0);
    status.follow_dropouts(4);
    CHECK(status.dropouts() == 0);

    // The audio was started again, and counts from none itself.
    status.follow_dropouts(0);
    status.follow_dropouts(2);
    CHECK(status.dropouts() == 2);
}

TEST_CASE("Each problem offers what can be done about it", "[app][UI-58]")
{
    using Action = StatusModel::Action;
    StatusModel status;
    const auto actions = [&](ProblemKind kind) {
        status.report({kind, 1, 0});
        return StatusModel::actions_for(status.entries().back());
    };
    CHECK(actions(ProblemKind::sandbox_crash) == std::vector{Action::reload});
    CHECK(actions(ProblemKind::missing_media)
          == std::vector{Action::search_folder, Action::link_file});
    CHECK(actions(ProblemKind::lost_sync) == std::vector{Action::settings});
    CHECK(actions(ProblemKind::audio_device) == std::vector{Action::settings});
    CHECK(actions(ProblemKind::dropouts) == std::vector{Action::reset});
    CHECK(actions(ProblemKind::autosave).empty());
}

TEST_CASE("A problem says what happened, then what that means", "[app][UI-58]")
{
    StatusModel status;
    const auto words = [&](const std::string& message) {
        status.report({ProblemKind::project_file, static_cast<std::uint32_t>(message.size()), 0},
                      message);
        const auto said = StatusModel::worded(status.worst_first().front());
        return std::pair{said.title, said.detail};
    };
    using Said = std::pair<std::string, std::string>;
    CHECK(words("No audio: JACK: no server") == Said{"No audio", "JACK: no server"});
    CHECK(words("Echo crashed: it is silent") == Said{"Echo crashed", "It is silent"});
    CHECK(words("It is gone; 2 clips play silence") == Said{"It is gone", "2 clips play silence"});
    CHECK(words("Could not open C:/Song") == Said{"Could not open C:/Song", ""});
    CHECK(words("Ends with:") == Said{"Ends with:", ""});
    CHECK(words("Echo crashed: it is silent") == Said{"Echo crashed (x2)", "It is silent"});

    status.follow_dropouts(1);
    CHECK(StatusModel::worded(status.worst_first().front()).title == "1 dropout");
    status.follow_dropouts(3);
    CHECK(StatusModel::worded(status.worst_first().front()).title == "3 dropouts");
}
