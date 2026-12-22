// SPDX-License-Identifier: AGPL-3.0-or-later

// A plugin's own state is kept in a file of the Project and given back when the
// plugin loads, before it plays (PRJ-13, PLG-50). A state that cannot be read,
// or that the plugin refuses, leaves it at its defaults and is flagged. The test
// plugin is the recorder effect, whose state is its parameter values.

#include "../engine/wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"
#include "host/scoped_log.hpp"
#include "plugin_state_support.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::TempFolder;
using namespace evenflow::test::plugin_state;

TEST_CASE("A plugin's state file is loaded into it before it plays",
          "[engine][PLG-50][PRJ-13][PLG-4][test_plugins][TEST-5]")
{
    // Gains in each format's terms: dB for CLAP; for VST3, the part of the
    // range from -60 to +12 dB, so 0 dB is 5/6.
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const bool vst3 = format == tp::Format::vst3;
    CAPTURE(vst3);
    const double saved = vst3 ? 0.5 : -9.0;
    const double other_saved = vst3 ? 0.75 : 3.0;
    const auto defaults = Catch::Approx(vst3 ? 5.0 / 6.0 : 0.0);

    tp::ScopedLog log;
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_plugin_effect(track, recorder_effect(format));

    std::string state;
    {
        Rig rig(project);
        rig.engine.update(project);
        REQUIRE(rig.engine.plugins().set_parameter(device, tp::param_gain, saved));
        rig.run_block();
        state = rig.engine.plugins().state(device).state.value_or("");
        REQUIRE_FALSE(state.empty());
    }

    SECTION("a state file is given to the plugin")
    {
        write_state_file(folder.path(), device, state);
        Rig rig(project);
        rig.engine.update(project);
        CHECK(gain_of(rig.engine, device) == saved);
        CHECK(rig.engine.plugins().state_refused().empty());
        CHECK(rig.engine.plugins().missing().empty());
    }
    SECTION("no state file leaves it at its defaults, unflagged")
    {
        Rig rig(project);
        rig.engine.update(project);
        CHECK(gain_of(rig.engine, device) == defaults);
        CHECK(rig.engine.plugins().state_refused().empty());
    }
    SECTION("it is also given in the background, before the graph that plays it")
    {
        write_state_file(folder.path(), device, state);
        Rig rig(project, PluginLoading::background);
        rig.engine.update(project);
        REQUIRE(rig.engine.wait_for_plugin_loads(std::chrono::seconds(30)));
        CHECK(gain_of(rig.engine, device) == saved);
    }
    SECTION("state folders are tried in order")
    {
        const std::filesystem::path first = folder.path() / "first";
        const std::filesystem::path second = folder.path() / "second";
        write_state_file(second, device, state, false);
        Rig rig(project);
        rig.engine.plugins().set_state_folders({first, second});
        rig.engine.update(project);
        CHECK(gain_of(rig.engine, device) == saved);

        // The first holds a state of its own: that one wins.
        Rig other(project);
        other.engine.update(project);
        REQUIRE(other.engine.plugins().set_parameter(device, tp::param_gain, other_saved));
        other.run_block();
        write_state_file(first, device, other.engine.plugins().state(device).state.value_or(""),
                         false);
        Rig third(project);
        third.engine.plugins().set_state_folders({first, second});
        third.engine.update(project);
        CHECK(gain_of(third.engine, device) == other_saved);
    }
}

TEST_CASE("A state that cannot be read or is refused leaves the plugin at its defaults, flagged",
          "[engine][PLG-50][PRJ-13][test_plugins][TEST-5]")
{
    tp::ScopedLog log;
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_plugin_effect(track, recorder_effect());
    const DeviceId other = project.add_plugin_effect(track, recorder_effect());

    SECTION("corrupt bytes")
    {
        write_state_file(folder.path(), device, "these bytes are not a state");
        Rig rig(project);
        rig.engine.update(project);
        CHECK(rig.engine.plugins().state_refused() == std::vector<DeviceId>{device});
        // It plays, at its defaults, and the plugin next to it is not touched.
        CHECK(rig.engine.plugins().missing().empty());
        CHECK(gain_of(rig.engine, device) == 0.0);
        const auto parameters = rig.engine.plugins().parameters(device);
        CHECK(std::ranges::all_of(parameters, [](const PluginParameter& parameter) {
            return parameter.value == parameter.default_value;
        }));
        CHECK(gain_of(rig.engine, other) == 0.0);
        // A Save has nothing of its own to write for it: the file is not its to
        // replace.
        CHECK_FALSE(rig.engine.plugins().state(device).state.has_value());
        CHECK(rig.engine.plugins().state(other).state.has_value());
    }
    SECTION("a state cut short, which a plugin that wants more refuses")
    {
        Rig made(project);
        made.engine.update(project);
        REQUIRE(made.engine.plugins().set_parameter(device, tp::param_gain, -9.0));
        made.run_block();
        std::string state = made.engine.plugins().state(device).state.value_or("");
        REQUIRE(state.size() > 8);
        state.resize(state.size() - 8);
        write_state_file(folder.path(), device, state);
        Rig rig(project);
        rig.engine.update(project);
        CHECK(rig.engine.plugins().state_refused() == std::vector<DeviceId>{device});
        CHECK(gain_of(rig.engine, device) == 0.0);
    }
    SECTION("a state the plugin takes in part, then refuses")
    {
        // The plugin takes the values, then finds the padding after them
        // damaged: only a fresh instance is sure to hold its defaults.
        const tp::ScopedEnvironment padding(tp::state_padding_env, "64");
        Rig made(project);
        made.engine.update(project);
        REQUIRE(made.engine.plugins().set_parameter(device, tp::param_gain, -9.0));
        made.run_block();
        std::string state = made.engine.plugins().state(device).state.value_or("");
        REQUIRE(state.size() > 64);
        state.back() = static_cast<char>(state.back() ^ 0x55);
        write_state_file(folder.path(), device, state);
        Rig rig(project);
        rig.engine.update(project);
        CHECK(rig.engine.plugins().state_refused() == std::vector<DeviceId>{device});
        CHECK(gain_of(rig.engine, device) == 0.0);
    }
    SECTION("an empty file")
    {
        write_state_file(folder.path(), device, "");
        Rig rig(project);
        rig.engine.update(project);
        CHECK(rig.engine.plugins().state_refused() == std::vector<DeviceId>{device});
    }
    SECTION("a file that cannot be read")
    {
        // A folder where the file should be.
        std::filesystem::create_directories(state_file(folder.path(), device));
        Rig rig(project);
        rig.engine.update(project);
        CHECK(rig.engine.plugins().state_refused() == std::vector<DeviceId>{device});
        CHECK(gain_of(rig.engine, device) == 0.0);
        CHECK(rig.engine.plugins().missing().empty());
    }
    SECTION("the flag goes when the device does")
    {
        write_state_file(folder.path(), device, "these bytes are not a state");
        Rig rig(project);
        rig.engine.update(project);
        REQUIRE_FALSE(rig.engine.plugins().state_refused().empty());
        project.remove_device(track, device);
        rig.engine.update(project);
        CHECK(rig.engine.plugins().state_refused().empty());
    }
}

TEST_CASE("A new Project loads its plugins afresh, with their own state",
          "[engine][PLG-50][PRJ-13][test_plugins][TEST-5]")
{
    tp::ScopedLog log;
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_plugin_effect(track, recorder_effect());
    Rig rig(project);
    rig.engine.update(project);
    REQUIRE(rig.engine.plugins().set_parameter(device, tp::param_gain, -9.0));
    rig.run_block();
    const std::string state = rig.engine.plugins().state(device).state.value_or("");
    REQUIRE_FALSE(state.empty());
    write_state_file(folder.path(), device, state);

    // Same plugin, same device id: without forgetting, the old instance would
    // carry on, with whatever it holds.
    rig.engine.update(project);
    CHECK(gain_of(rig.engine, device) == -9.0);
    rig.engine.plugins().forget();
    std::filesystem::remove(state_file(folder.path(), device));
    rig.engine.update(project);
    CHECK(gain_of(rig.engine, device) == 0.0);
}

TEST_CASE("A plugin that keeps no state gives none, and a Save writes no file for it",
          "[engine][PLG-50][PRJ-13][test_plugins][TEST-5]")
{
    tp::ScopedLog log;
    const tp::ScopedEnvironment no_state(tp::no_state_env, "1");
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_plugin_effect(track, recorder_effect());
    Rig rig(project);
    rig.engine.update(project);
    REQUIRE(rig.engine.plugins().missing().empty());

    CHECK_FALSE(rig.engine.plugins().state(device).state.has_value());
    save_project(project, {},
                 PluginStateSource{.current =
                                       [&](DeviceId id) {
                                           return rig.engine.plugins().state(id).state;
                                       },
                                   .folders = {}});
    // An empty file would be a state the plugin is then asked to take.
    CHECK_FALSE(std::filesystem::exists(state_file(folder.path(), device)));
    CHECK(rig.engine.plugins().state_refused().empty());
}

TEST_CASE("A copied plugin starts with the state of the one copied, before any Save",
          "[engine][PRJ-42][PRJ-13][test_plugins][TEST-5]")
{
    tp::ScopedLog log;
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_plugin_effect(track, recorder_effect());
    Rig rig(project);
    rig.engine.update(project);
    PluginHost& plugins = rig.engine.plugins();
    REQUIRE(plugins.set_parameter(device, tp::param_gain, -9.0));
    rig.run_block();

    const Project before = project;
    const DeviceId copy = project.add_plugin_effect(track, recorder_effect());
    const std::optional<std::string> state = plugins.state_to_copy(device);
    REQUIRE(state);
    plugins.start_with(copy, *state);
    // Until it has loaded, a Save would write what it is to start with.
    CHECK(plugins.state(copy).state == state);
    rig.engine.update(project);
    CHECK(gain_of(rig.engine, copy) == -9.0);
    CHECK(gain_of(rig.engine, device) == -9.0);

    // Undone and done again, it comes back as it was last read.
    REQUIRE(plugins.set_parameter(copy, tp::param_gain, -3.0));
    rig.run_block();
    REQUIRE(plugins.state(copy).state);
    rig.engine.update(before);
    rig.engine.update(project);
    CHECK(gain_of(rig.engine, copy) == -3.0);

    // Of one that is not loaded, its file is copied.
    Rig none(project);
    none.engine.plugins().set_hosting({});
    write_state_file(folder.path(), device, *state);
    none.engine.update(project);
    CHECK(none.engine.plugins().state_to_copy(device) == state);
    CHECK_FALSE(none.engine.plugins().state_to_copy(copy));

    plugins.forget();
    rig.engine.update(project);
    CHECK(gain_of(rig.engine, copy) == 0.0);
}
