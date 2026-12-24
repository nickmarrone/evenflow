// SPDX-License-Identifier: AGPL-3.0-or-later

// Instrument Stacks (STK-1) and turning Devices into a Stack and back (STK-2), in the
// Project and its document. How they play is in
// tests/plugins/instrument_stack_playback_test.cpp.

#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
using evenflow::test::mappings_of;

namespace {

PluginDevice synth(std::string id = "a.synth")
{
    return {.role = PluginRole::instrument, .plugin_id = std::move(id), .name = "Synth"};
}
EffectDevice utility() { return EffectDevice::of(EffectKind::utility); }

std::vector<DeviceId> ids_of(const std::vector<Device>& devices)
{
    std::vector<DeviceId> ids;
    for (const Device& device : devices) {
        ids.push_back(id_of(device));
    }
    return ids;
}

struct Song {
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Notes");

    [[nodiscard]] const std::vector<Device>& chain() const { return project.track(track).devices; }
    [[nodiscard]] const StackDevice& stack(DeviceId id) const
    {
        return *project.track(track).device<StackDevice>(id);
    }
    // Saved and opened, it is as it was.
    void check_document() const
    {
        const std::string document = project_document(project);
        const Project opened = read_project_document(document, project.folder());
        CHECK(opened.track(track).devices == chain());
        CHECK(opened.amounts() == project.amounts());
        CHECK(project_document(opened) == document);
    }
};

} // namespace

TEST_CASE("An Instrument Stack stands in the Instrument position", "[engine][STK-1][PLG-4]")
{
    Song song;
    Project& project = song.project;
    const DeviceId effect = project.add_device(song.track, utility());
    const DeviceId stack = project.add_device(song.track, StackDevice::of(StackRole::instrument));

    CHECK(ids_of(song.chain()) == std::vector{stack, effect});
    CHECK(song.stack(stack).name == "Instrument Stack");
    CHECK(project.track(song.track).instrument() == nullptr);
    CHECK(project.track(song.track).instrument_stack() == &song.stack(stack));
    CHECK(project.track(song.track).has_sound());

    SECTION("each Layer has an Instrument, first in its chain")
    {
        const LayerId first = project.add_layer(song.track, stack);
        const LayerId second = project.add_layer(song.track, stack);
        const DeviceId after = project.add_device_to_layer(first, utility());
        const DeviceId replaced = project.add_device_to_layer(first, synth());
        const DeviceId now = project.add_device_to_layer(first, synth("another.synth"));
        CHECK(ids_of(project.layer(first)->devices) == std::vector{now, after});
        CHECK(project.track(song.track).device(replaced) == nullptr);
        const DeviceId voltages = project.add_device_to_layer(second, PitchGateDevice{});
        CHECK(ids_of(project.layer(second)->devices) == std::vector{voltages});
        // It does not move from there, and no other moves before it.
        project.move_device(song.track, now, 1);
        project.move_device(song.track, after, 0);
        CHECK(ids_of(project.layer(first)->devices) == std::vector{now, after});
        song.check_document();
    }
    SECTION("a Layer may hold a further one, but an Effect Stack in it no Instrument")
    {
        const LayerId outer = project.add_layer(song.track, stack);
        const DeviceId inner =
            project.add_device_to_layer(outer, StackDevice::of(StackRole::instrument));
        (void)project.add_device_to_layer(project.add_layer(song.track, inner), synth());
        const DeviceId effects = project.add_device_to_layer(outer, StackDevice{});
        const LayerId layer = project.add_layer(song.track, effects);
        CHECK_THROWS_AS(project.add_device_to_layer(layer, synth()), std::invalid_argument);
        CHECK_THROWS_AS(
            project.add_device_to_layer(layer, StackDevice::of(StackRole::instrument)),
            std::invalid_argument);
        song.check_document();
    }
    SECTION("it is only on a MIDI Track")
    {
        const TrackId audio = project.add_audio_track("Audio");
        for (const TrackId track : {audio, main_track}) {
            CHECK_THROWS_AS(project.add_device(track, StackDevice::of(StackRole::instrument)),
                            std::invalid_argument);
        }
    }
    SECTION("an Instrument takes its place, and what reached into it goes")
    {
        const LayerId layer = project.add_layer(song.track, stack);
        const DeviceId held = project.add_device_to_layer(layer, synth());
        (void)project.add_offset(project.add_lfo(), PluginParameterDestination{held, 1}, 0.25);
        const DeviceId plain = project.add_device(song.track, synth());
        CHECK(ids_of(song.chain()) == std::vector{plain, effect});
        CHECK(mappings_of(project).empty());
    }
}

TEST_CASE("Neighbouring Devices are turned into a Stack and back", "[engine][STK-2]")
{
    Song song;
    Project& project = song.project;
    const DeviceId instrument = project.add_device(song.track, synth());
    const DeviceId first = project.add_device(song.track, utility());
    const DeviceId second = project.add_device(song.track, utility());
    const DeviceId third = project.add_device(song.track, utility());
    const ModulatorId lfo = project.add_lfo();
    (void)project.add_offset(lfo, PluginParameterDestination{instrument, 1}, 0.25);
    (void)project.add_offset(lfo, EffectSettingDestination{second, 0}, 0.25);
    // A track that takes a further output of the Instrument (PLG-60).
    const TrackId taker = project.add_audio_track("Taker");
    project.set_track_input(taker, song.track, PluginOutput{.device = instrument, .number = 1});
    const std::vector<Device> before = song.chain();
    const std::vector<ModulationAmount> amounts = project.amounts();

    SECTION("with the Instrument, an Instrument Stack")
    {
        const DeviceId stack = project.stack_devices(song.track, instrument, first);
        CHECK(ids_of(song.chain()) == std::vector{stack, second, third});
        const StackDevice& made = song.stack(stack);
        CHECK(made.role == StackRole::instrument);
        REQUIRE(made.layers.size() == 1);
        CHECK(made.layers[0].name == "Layer 1");
        CHECK(made.layers[0].strip == MixerStrip{});
        CHECK(ids_of(made.layers[0].devices) == std::vector{instrument, first});
    }
    SECTION("without it, an Effect Stack in the same place")
    {
        const DeviceId stack = project.stack_devices(song.track, first, second);
        CHECK(ids_of(song.chain()) == std::vector{instrument, stack, third});
        CHECK(song.stack(stack).role == StackRole::effect);
        CHECK(ids_of(song.stack(stack).layers.at(0).devices) == std::vector{first, second});
        // One of those in the Layer can be stacked again.
        const DeviceId inner = project.stack_devices(song.track, second, second);
        CHECK(ids_of(song.stack(stack).layers.at(0).devices) == std::vector{first, inner});
        project.unstack(song.track, inner);
    }
    CHECK(project.amounts() == amounts);
    CHECK(project.track(taker).audio_input.output == PluginOutput{instrument, 1});
    song.check_document();

    // Back, a mapping of the Layer's own strip goes.
    const StackDevice& stack = std::get<StackDevice>(
        *std::ranges::find_if(song.chain(), [](const Device& device) {
            return std::holds_alternative<StackDevice>(device);
        }));
    const LayerId layer = stack.layers.at(0).id;
    const DeviceId id = stack.id;
    (void)project.add_offset(lfo, LayerSettingDestination{.layer = layer}, 0.25);
    project.unstack(song.track, id);
    CHECK(song.chain() == before);
    CHECK(project.amounts() == amounts);
    CHECK(project.track(taker).audio_input.output == PluginOutput{instrument, 1});
}

TEST_CASE("What cannot be stacked or unstacked is left as it is", "[engine][STK-2]")
{
    Song song;
    Project& project = song.project;
    const DeviceId instrument = project.add_device(song.track, synth());
    const DeviceId first = project.add_device(song.track, utility());
    const DeviceId stack = project.add_device(song.track, StackDevice{});
    const DeviceId inner =
        project.add_device_to_layer(project.add_layer(song.track, stack), utility());
    (void)project.add_layer(song.track, stack);
    const std::vector<Device> before = song.chain();

    CHECK_THROWS_AS(project.stack_devices(song.track, first, instrument), std::invalid_argument);
    CHECK_THROWS_AS(project.stack_devices(song.track, first, inner), std::out_of_range);
    CHECK_THROWS_AS(project.stack_devices(song.track, DeviceId{999}, first), std::out_of_range);
    CHECK_THROWS_AS(project.unstack(song.track, stack), std::invalid_argument); // two Layers
    CHECK_THROWS_AS(project.unstack(song.track, first), std::invalid_argument);
    CHECK(song.chain() == before);
}

TEST_CASE("A document from before there were Instrument Stacks opens", "[engine][STK-1][PRJ-2]")
{
    Song song;
    (void)song.project.add_device(song.track, StackDevice{});
    std::string document = project_document(song.project);
    const std::string now = "\"kind\": \"stack\"";
    const auto at = document.find(now);
    REQUIRE(at != std::string::npos);
    document.replace(at, now.size(), "\"kind\": \"effect_stack\"");
    const auto role = document.find("\"role\": \"effect\"", at);
    REQUIRE(role != std::string::npos);
    document.erase(role, document.find('"', document.find(',', role)) - role);
    const Project opened = read_project_document(document, song.project.folder());
    CHECK(opened.track(song.track).devices == song.chain());
}

TEST_CASE("The Layers of an Instrument Stack have zones of keys and velocities",
          "[engine][STK-20][STK-21][PRJ-2]")
{
    Song song;
    const DeviceId stack =
        song.project.add_device(song.track, StackDevice::of(StackRole::instrument));
    const LayerId low = song.project.add_layer(song.track, stack);
    const LayerId high = song.project.add_layer(song.track, stack);
    CHECK(song.project.layer(low)->zones == NoteZones{});
    CHECK(NoteZones{}.keys == NoteZone{.low = 0, .high = 127});
    CHECK(NoteZones{}.velocities == NoteZone{.low = 1, .high = 127});
    // The whole range is not written, so older documents say the same.
    CHECK(project_document(song.project).find("\"keys\"") == std::string::npos);

    const NoteZones zones{.keys = {.low = 48, .high = 72, .fade_low = 12, .fade_high = 24},
                          .velocities = {.low = 64, .high = 64}};
    song.project.set_layer_zones(low, zones);
    CHECK(song.project.layer(low)->zones == zones);
    CHECK(song.project.layer(high)->zones == NoteZones{});
    song.check_document();
    // A copy of the Layer has them too.
    CHECK(song.project.layer(song.project.duplicate_layer(low))->zones == zones);

    const auto refused = [&](const NoteZones& wrong) {
        CHECK_THROWS_AS(song.project.set_layer_zones(low, wrong), std::invalid_argument);
        CHECK(song.project.layer(low)->zones == zones);
    };
    refused({.keys = {.low = 61, .high = 60}});
    refused({.keys = {.high = 128}});
    refused({.keys = {.low = 60, .high = 72, .fade_low = 13}});
    refused({.keys = {.low = 60, .high = 72, .fade_high = 13}});
    refused({.velocities = {.low = 0}});
    CHECK_THROWS_AS(song.project.set_layer_zones(LayerId{999}, {}), std::out_of_range);

    // The Layers of an Effect Stack take no notes.
    const TrackId audio = song.project.add_audio_track("Audio");
    const DeviceId effects = song.project.add_device(audio, StackDevice{});
    const LayerId layer = song.project.add_layer(audio, effects);
    CHECK_THROWS_AS(song.project.set_layer_zones(layer, zones), std::invalid_argument);
    song.project.set_layer_zones(layer, {});

    std::string document = project_document(song.project);
    const auto at = document.find("\"high\": 72");
    REQUIRE(at != std::string::npos);
    document.replace(at, 10, "\"high\": 12");
    CHECK_THROWS(read_project_document(document, song.project.folder()));
}

TEST_CASE("Every Stack has a Layer Selector, and each Layer a zone of it",
          "[engine][STK-22][STK-26][PRJ-2]")
{
    Song song;
    const StackRole role = GENERATE(StackRole::instrument, StackRole::effect);
    const DeviceId stack = song.project.add_device(song.track, StackDevice::of(role));
    const LayerId first = song.project.add_layer(song.track, stack);
    (void)song.project.add_layer(song.track, stack);
    (void)song.project.add_layer(song.track, stack);
    const auto layers = [&] { return song.project.stack_of(first)->layers; };
    CHECK(song.project.stack_of(first)->selector == 0);
    CHECK(layers()[0].selector == NoteZone{.low = 0, .high = 127});

    const NoteZone zone{.low = 10, .high = 90, .fade_low = 8, .fade_high = 80};
    song.project.set_layer_selector_zone(first, zone);
    song.project.set_device(song.track, stack, &StackDevice::selector, 77);
    CHECK(layers()[0].selector == zone);
    song.check_document();
    // The engine's copy, which it compiles from by itself, keeps up as the control moves.
    Project playing = song.project;
    song.project.set_device(song.track, stack, &StackDevice::selector, 78);
    playing.take_mixer_from(song.project);
    CHECK(playing.stack_of(first)->selector == 78);
    CHECK(song.project.layer(song.project.duplicate_layer(first))->selector == zone);
    song.project.remove_layer(layers()[1].id);

    CHECK_THROWS_AS(song.project.set_layer_selector_zone(first, {.low = 9, .high = 8}),
                    std::invalid_argument);
    CHECK_THROWS_AS(song.project.set_layer_selector_zone(first, {.high = 128}),
                    std::invalid_argument);
    CHECK_THROWS_AS(song.project.set_device(song.track, stack, &StackDevice::selector, 128),
                    std::invalid_argument);

    // Spread, they cover the range in order, each as much as another or one more.
    song.project.spread_selector_zones(song.track, stack);
    CHECK(layers()[0].selector == NoteZone{.low = 0, .high = 41});
    CHECK(layers()[1].selector == NoteZone{.low = 42, .high = 84});
    CHECK(layers()[2].selector == NoteZone{.low = 85, .high = 127});
}
