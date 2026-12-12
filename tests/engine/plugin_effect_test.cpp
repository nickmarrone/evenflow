// SPDX-License-Identifier: AGPL-3.0-or-later

// Plugins in a track's chain, as the Project holds them (TRK-1, PLG-4). How
// they play is in tests/plugins/plugin_effect_playback_test.cpp and
// instrument_playback_test.cpp.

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

PluginInfo instrument(std::string id, std::string name)
{
    PluginInfo info = effect(std::move(id), std::move(name));
    info.features = {"instrument", "synthesizer", "stereo"};
    return info;
}

} // namespace

TEST_CASE("Plugin effects join a track's chain in order, and leave it", "[engine][TRK-1][PLG-11]")
{
    Project project(std::filesystem::temp_directory_path(), 1);
    const TrackId track = project.add_audio_track("Audio");
    CHECK(project.track(track).effects().empty());

    const DeviceId first = project.add_plugin_effect(track, effect("org.example.delay", "Delay"));
    const DeviceId second = project.add_plugin_effect(track, effect("org.example.verb", "Verb"));
    CHECK(first != second);
    const auto chain = project.track(track).effects();
    REQUIRE(chain.size() == 2);
    CHECK(chain[0]->id == first);
    CHECK(chain[0]->format == PluginFormat::clap);
    CHECK(chain[0]->plugin_id == "org.example.delay");
    CHECK(chain[0]->name == "Delay");
    CHECK(chain[1]->plugin_id == "org.example.verb");

    project.remove_device(track, first);
    REQUIRE(project.track(track).effects().size() == 1);
    CHECK(project.track(track).effects()[0]->id == second);
    CHECK_THROWS_AS(project.remove_device(track, first), std::out_of_range);
}

TEST_CASE("Only audio effects go in a track's effect chain", "[engine][TRK-1][PLG-4]")
{
    Project project(std::filesystem::temp_directory_path(), 1);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");

    PluginInfo synth = instrument("org.example.synth", "Synth");
    CHECK_THROWS_AS(project.add_plugin_effect(audio, synth), std::invalid_argument);
    CHECK_THROWS_AS(project.add_plugin_effect(midi, synth), std::invalid_argument);
    // An instrument that also takes audio is still an instrument (PLG-4).
    synth.features = {"instrument", "audio-effect"};
    CHECK_THROWS_AS(project.add_plugin_effect(audio, synth), std::invalid_argument);
    PluginInfo note_effect = effect("org.example.arp", "Arp");
    note_effect.features = {"note-effect"};
    CHECK_THROWS_AS(project.add_plugin_effect(audio, note_effect), std::invalid_argument);
    CHECK(project.track(audio).effects().empty());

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
    REQUIRE(project.track(copy).effects().size() == 1);
    CHECK(project.track(copy).effects()[0]->id != device);
    CHECK(project.track(copy).effects()[0]->plugin_id == "org.example.delay");
}

TEST_CASE("An instrument goes only in the Instrument position of a MIDI Track",
          "[engine][TRK-1][PLG-4]")
{
    Project project(std::filesystem::temp_directory_path(), 1);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");
    const PluginInfo synth = instrument("org.example.synth", "Synth");

    // Nowhere else, and nothing else there.
    CHECK_THROWS_AS(project.set_instrument(audio, synth), std::invalid_argument);
    CHECK(project.track(audio).instrument() == nullptr);
    CHECK_THROWS_AS(project.set_instrument(midi, effect("org.example.delay", "Delay")),
                    std::invalid_argument);
    PluginInfo note_effect = effect("org.example.arp", "Arp");
    note_effect.features = {"note-effect"};
    CHECK_THROWS_AS(project.set_instrument(midi, note_effect), std::invalid_argument);
    CHECK(project.track(midi).instrument() == nullptr);
    CHECK_THROWS_AS(project.set_instrument(TrackId{999}, synth), std::out_of_range);

    const DeviceId first = project.set_instrument(midi, synth);
    REQUIRE(project.track(midi).instrument() != nullptr);
    CHECK(project.track(midi).instrument()->id == first);
    CHECK(project.track(midi).instrument()->format == PluginFormat::clap);
    CHECK(project.track(midi).instrument()->plugin_id == "org.example.synth");
    CHECK(project.track(midi).instrument()->name == "Synth");

    // At most one (TRK-1): another takes its place. A refused one changes
    // nothing.
    const DeviceId second = project.set_instrument(midi, instrument("org.example.keys", "Keys"));
    CHECK(second != first);
    CHECK(project.track(midi).instrument()->plugin_id == "org.example.keys");
    CHECK_THROWS_AS(project.set_instrument(midi, note_effect), std::invalid_argument);
    CHECK(project.track(midi).instrument()->id == second);

    project.remove_instrument(midi);
    CHECK(project.track(midi).instrument() == nullptr);
    CHECK_NOTHROW(project.remove_instrument(midi));
    CHECK_THROWS_AS(project.remove_instrument(TrackId{999}), std::out_of_range);
}

TEST_CASE("A duplicated track gets its own copy of the Instrument", "[engine][TRK-1][GRID-6]")
{
    Project project(std::filesystem::temp_directory_path(), 1);
    const TrackId track = project.add_midi_track("Notes");
    const DeviceId device =
        project.set_instrument(track, instrument("org.example.synth", "Synth"));
    const TrackId copy = project.duplicate_track(track);
    REQUIRE(project.track(copy).instrument() != nullptr);
    CHECK(project.track(copy).instrument()->id != device);
    CHECK(project.track(copy).instrument()->plugin_id == "org.example.synth");
    CHECK(project.track(track).instrument()->id == device);
}

TEST_CASE("A plugin device is on until it is switched off, and can be switched on again",
          "[engine][TRK-3]")
{
    Project project(std::filesystem::temp_directory_path(), 1);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");
    const DeviceId delay = project.add_plugin_effect(audio, effect("org.example.delay", "Delay"));
    const DeviceId verb = project.add_plugin_effect(audio, effect("org.example.verb", "Verb"));
    const DeviceId synth = project.set_instrument(midi, instrument("org.example.synth", "Synth"));
    CHECK(project.track(audio).effects()[0]->enabled);
    CHECK(project.track(midi).instrument()->enabled);

    project.set_device(audio, delay, &PluginDevice::enabled, false);
    CHECK_FALSE(project.track(audio).effects()[0]->enabled);
    CHECK(project.track(audio).effects()[1]->enabled);
    project.set_device(midi, synth, &PluginDevice::enabled, false);
    CHECK_FALSE(project.track(midi).instrument()->enabled);
    project.set_device(audio, delay, &PluginDevice::enabled, true);
    CHECK(project.track(audio).effects()[0]->enabled);

    CHECK_THROWS_AS(project.set_device(audio, DeviceId{999}, &PluginDevice::enabled, false),
                    std::out_of_range);
    CHECK_THROWS_AS(project.set_device(TrackId{999}, verb, &PluginDevice::enabled, false),
                    std::out_of_range);
    // A device of another track is not found on this one.
    CHECK_THROWS_AS(project.set_device(midi, verb, &PluginDevice::enabled, false),
                    std::out_of_range);

    // A copy of a track keeps its devices as they are switched.
    project.set_device(audio, verb, &PluginDevice::enabled, false);
    const TrackId copy = project.duplicate_track(audio);
    CHECK(project.track(copy).effects()[0]->enabled);
    CHECK_FALSE(project.track(copy).effects()[1]->enabled);
}

TEST_CASE("Effects can be reordered within a track's chain", "[engine][TRK-2]")
{
    Project project(std::filesystem::temp_directory_path(), 1);
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId a = project.add_plugin_effect(track, effect("org.example.a", "A"));
    const DeviceId b = project.add_plugin_effect(track, effect("org.example.b", "B"));
    const DeviceId c = project.add_plugin_effect(track, effect("org.example.c", "C"));
    const auto order = [&] {
        std::vector<DeviceId> ids;
        for (const PluginDevice* const device : project.track(track).effects()) {
            ids.push_back(device->id);
        }
        return ids;
    };
    CHECK(order() == std::vector<DeviceId>{a, b, c});
    project.move_device(track, a, 2);
    CHECK(order() == std::vector<DeviceId>{b, c, a});
    project.move_device(track, a, 0);
    CHECK(order() == std::vector<DeviceId>{a, b, c});
    project.move_device(track, b, 1); // where it is
    CHECK(order() == std::vector<DeviceId>{a, b, c});
    // Past the end is the end.
    project.move_device(track, a, 99);
    CHECK(order() == std::vector<DeviceId>{b, c, a});
    CHECK_THROWS_AS(project.move_device(track, DeviceId{999}, 0), std::out_of_range);
    CHECK_THROWS_AS(project.move_device(TrackId{999}, a, 0), std::out_of_range);
}
