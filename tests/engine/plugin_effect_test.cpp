// SPDX-License-Identifier: AGPL-3.0-or-later

// Plugin effects in a track's chain, as the Project holds them (TRK-1, PLG-4).
// How they play is in tests/plugins/plugin_effect_playback_test.cpp.

#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <stdexcept>

using namespace evenflow::engine;

namespace {

PluginInfo effect(std::string id, std::string name)
{
    PluginInfo info;
    info.format = PluginFormat::clap;
    info.file = "/plugins/" + id + ".clap";
    info.id = std::move(id);
    info.name = std::move(name);
    info.vendor = "Someone";
    info.features = {"audio-effect", "stereo"};
    return info;
}

} // namespace

TEST_CASE("Plugin effects join a track's chain in order, and leave it", "[engine][TRK-1][PLG-11]")
{
    Project project(std::filesystem::temp_directory_path(), 1);
    const TrackId track = project.add_audio_track("Audio");
    CHECK(project.track(track).plugin_effects.empty());

    const DeviceId first = project.add_plugin_effect(track, effect("org.example.delay", "Delay"));
    const DeviceId second = project.add_plugin_effect(track, effect("org.example.verb", "Verb"));
    CHECK(first != second);
    const auto& chain = project.track(track).plugin_effects;
    REQUIRE(chain.size() == 2);
    CHECK(chain[0].id == first);
    CHECK(chain[0].format == PluginFormat::clap);
    CHECK(chain[0].plugin_id == "org.example.delay");
    CHECK(chain[0].name == "Delay");
    CHECK(chain[1].plugin_id == "org.example.verb");

    project.remove_plugin_effect(track, first);
    REQUIRE(project.track(track).plugin_effects.size() == 1);
    CHECK(project.track(track).plugin_effects[0].id == second);
    CHECK_THROWS_AS(project.remove_plugin_effect(track, first), std::out_of_range);
}

TEST_CASE("Only audio effects go in a track's effect chain", "[engine][TRK-1][PLG-4]")
{
    Project project(std::filesystem::temp_directory_path(), 1);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");

    PluginInfo instrument = effect("org.example.synth", "Synth");
    instrument.features = {"instrument", "synthesizer"};
    CHECK_THROWS_AS(project.add_plugin_effect(audio, instrument), std::invalid_argument);
    // An instrument that also takes audio is still an instrument (PLG-4).
    instrument.features = {"instrument", "audio-effect"};
    CHECK_THROWS_AS(project.add_plugin_effect(audio, instrument), std::invalid_argument);
    PluginInfo note_effect = effect("org.example.arp", "Arp");
    note_effect.features = {"note-effect"};
    CHECK_THROWS_AS(project.add_plugin_effect(audio, note_effect), std::invalid_argument);
    CHECK(project.track(audio).plugin_effects.empty());

    // Audio effects follow the Instrument on a MIDI Track too (TRK-1).
    CHECK_NOTHROW(project.add_plugin_effect(midi, effect("org.example.delay", "Delay")));
    CHECK_THROWS_AS(project.add_plugin_effect(TrackId{999}, effect("org.example.delay", "Delay")),
                    std::out_of_range);
}

TEST_CASE("A duplicated track gets its own copies of the plugin effects", "[engine][TRK-1][GRID-6]")
{
    Project project(std::filesystem::temp_directory_path(), 1);
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_plugin_effect(track, effect("org.example.delay", "Delay"));
    const TrackId copy = project.duplicate_track(track);
    REQUIRE(project.track(copy).plugin_effects.size() == 1);
    CHECK(project.track(copy).plugin_effects[0].id != device);
    CHECK(project.track(copy).plugin_effects[0].plugin_id == "org.example.delay");
}
