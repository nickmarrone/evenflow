// SPDX-License-Identifier: AGPL-3.0-or-later

// The effects on Main, as the Project holds them, saves them and takes them
// back (MIX-7, TRK-1). How they play is in tests/plugins/main_effects_playback_test.cpp.

#include "reopened.hpp"
#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::reopened;
using evenflow::test::mappings_of;

namespace {

PluginInfo plugin(std::string id, std::string name, std::string feature = "audio-effect")
{
    PluginInfo info;
    info.format = PluginFormat::clap;
    info.file = "/plugins/" + id + ".clap";
    info.id = std::move(id);
    info.name = std::move(name);
    info.features = {std::move(feature)};
    return info;
}

Project new_project()
{
    return Project(std::filesystem::temp_directory_path(), 1);
}

std::vector<std::string> names_of(const Project& project)
{
    std::vector<std::string> names;
    for (const PluginDevice* const effect : project.main().effects()) {
        names.push_back(effect->name);
    }
    return names;
}

} // namespace

TEST_CASE("Main takes audio effects, in an order of their own", "[engine][MIX-7][TRK-1][TRK-2]")
{
    Project project = new_project();
    CHECK(project.main().id == main_track);
    CHECK(project.main().name == "Main");
    CHECK(names_of(project).empty());
    CHECK(project.tracks().empty()); // it is none of them

    const DeviceId comp = project.add_plugin_effect(main_track, plugin("org.example.comp", "Comp"));
    const DeviceId limit = project.add_plugin_effect(main_track, plugin("org.example.limit", "Limit"));
    CHECK(names_of(project) == std::vector<std::string>{"Comp", "Limit"});
    project.move_device(main_track, limit, 0);
    CHECK(names_of(project) == std::vector<std::string>{"Limit", "Comp"});
    project.set_device(main_track, comp, &PluginDevice::enabled, false);
    CHECK_FALSE(project.main().device<PluginDevice>(comp)->enabled);
    project.remove_device(main_track, limit);
    CHECK(names_of(project) == std::vector<std::string>{"Comp"});
    CHECK_THROWS_AS(project.remove_device(main_track, limit), std::out_of_range);
}

TEST_CASE("Main takes nothing but audio effects", "[engine][MIX-7][PLG-4]")
{
    Project project = new_project();
    const PluginInfo synth = plugin("org.example.synth", "Synth", "instrument");
    CHECK_THROWS_AS(project.add_plugin_effect(main_track, synth), std::invalid_argument);
    CHECK_THROWS_AS(project.set_instrument(main_track, synth), std::invalid_argument);
    // The other devices send a track's CV; Main has none.
    CHECK_THROWS_AS(project.add_device(main_track, CvLevelDevice{}), std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(main_track, ClockDevice{}), std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(main_track, PitchGateDevice{}), std::invalid_argument);
    CHECK(project.main().devices.empty());

    // Nor is it a track for anything else.
    CHECK_THROWS_AS(project.track(main_track), std::out_of_range);
    CHECK_THROWS_AS(project.create_midi_clip(main_track, 0), std::out_of_range);
    CHECK_THROWS_AS(project.remove_track(main_track), std::out_of_range);
    CHECK_THROWS_AS(project.rename_track(main_track, "Other"), std::out_of_range);
}

TEST_CASE("Main holds Modulators of its own", "[engine][MIX-7][MOD-17]")
{
    Project project = new_project();
    const ModulatorId lfo = project.add_lfo(main_track);
    REQUIRE(project.main().modulators.size() == 1);
    CHECK(project.main().modulators[0].name == "LFO 1");
    CHECK(project.modulator_track(lfo) == main_track);
    const ModulatorId other = project.add_lfo(main_track);
    CHECK(project.main().modulators[1].name == "LFO 2");
    (void)project.add_offset(
        lfo, ModulatorSettingDestination{.modulator = other, .setting = LfoSetting::rate}, 0.25);
    const Project opened = read_project_document(project_document(project), project.folder());
    CHECK(opened.main().modulators == project.main().modulators);
    CHECK(opened.amounts() == project.amounts());
    project.remove_modulator(lfo);
    CHECK(project.main().modulators.size() == 1);
    CHECK(mappings_of(project).empty());
}

TEST_CASE("A Modulator can move a parameter of an effect on Main until it is removed",
          "[engine][MIX-7][PLG-23][MOD-12]")
{
    Project project = new_project();
    const ModulatorId lfo = project.add_lfo();
    const DeviceId comp = project.add_plugin_effect(main_track, plugin("org.example.comp", "Comp"));
    (void)project.add_offset(lfo, PluginParameterDestination{comp, 3}, 0.5);
    REQUIRE(mappings_of(project).size() == 1);

    const Project opened = reopened(project);
    CHECK(opened.amounts() == project.amounts());

    project.remove_device(main_track, comp);
    CHECK(mappings_of(project).empty());
}

TEST_CASE("Main's effects are saved with the Project", "[engine][MIX-7][PRJ-3][PRJ-13]")
{
    Project project = new_project();
    // A Project without any is written as it was before Main could have them.
    CHECK_THAT(project_document(project), ContainsSubstring(R"("main": {"volume_db": 0})"));

    const TrackId track = project.add_audio_track("Audio");
    const DeviceId delay = project.add_plugin_effect(track, plugin("org.example.delay", "Delay"));
    const DeviceId comp = project.add_plugin_effect(main_track, plugin("org.example.comp", "Comp"));
    const DeviceId limit = project.add_plugin_effect(main_track, plugin("org.example.limit", "Limit"));
    project.set_device(main_track, limit, &PluginDevice::enabled, false);
    project.set_main_volume(-3.0);

    const Project opened = reopened(project);
    CHECK(opened.main() == project.main());
    CHECK(opened.main_volume_db() == -3.0);
    CHECK(project_document(opened) == project_document(project));
    // Their plugins' state is kept as every other's.
    CHECK(plugin_devices(opened) == std::vector<DeviceId>{delay, comp, limit});
}

TEST_CASE("A Project with something else on Main is refused", "[engine][MIX-7][PRJ-2]")
{
    Project project = new_project();
    (void)project.add_plugin_effect(main_track, plugin("org.example.comp", "Comp"));
    std::string document = project_document(project);
    const std::string effect = R"("role": "effect")";
    const std::size_t at = document.find(effect);
    REQUIRE(at != std::string::npos);
    document.replace(at, effect.size(), R"("role": "instrument")");
    CHECK_THROWS_AS(read_project_document(document, project.folder()), ProjectFileError);
}

TEST_CASE("Main's effects are part of what undo puts back", "[engine][MIX-7][PRJ-30]")
{
    Project project = new_project();
    const DeviceId comp = project.add_plugin_effect(main_track, plugin("org.example.comp", "Comp"));
    const ProjectSnapshot before = project.snapshot();
    const std::string document = project_document(project);

    project.set_device(main_track, comp, &PluginDevice::enabled, false);
    CHECK_FALSE(project.snapshot(&before) == before);
    project.remove_device(main_track, comp);
    (void)project.add_plugin_effect(main_track, plugin("org.example.limit", "Limit"));
    const ProjectSnapshot after = project.snapshot(&before);
    CHECK_FALSE(after == before);

    project.restore(before);
    CHECK(project_document(project) == document);
    project.restore(after);
    CHECK(names_of(project) == std::vector<std::string>{"Limit"});
}
