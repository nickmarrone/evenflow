// SPDX-License-Identifier: AGPL-3.0-or-later

// Modulators that belong to a Stack (STK-30), and what a copy of it takes along (STK-31).

#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::mappings_of;

namespace {

// An Audio Track with an Effect Stack, which has a Layer.
struct Song {
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_audio_track("Audio");
    DeviceId stack = project.add_device(track, StackDevice::of(StackRole::effect));
    LayerId layer = project.add_layer(track, stack);

    const StackDevice& in(DeviceId id) const
    {
        return *project.track_with(id)->device<StackDevice>(id);
    }
    const ModulationAmount* to(const ModulationDestination& destination) const
    {
        const auto found = std::ranges::find(project.amounts(), destination,
                                             &ModulationAmount::destination);
        return found == project.amounts().end() ? nullptr : &*found;
    }
};

ModulationDestination volume_of(LayerId layer)
{
    return LayerSettingDestination{layer, LayerSetting::volume};
}

} // namespace

TEST_CASE("A Stack has Modulators of its own, which go with it", "[engine][STK-30][MOD-17][MOD-18]")
{
    Song song;
    Project& project = song.project;
    const ModulatorId lfo = project.add_lfo(song.stack);
    const ModulatorId envelope = project.add_envelope(song.stack);
    CHECK(project.modulator(lfo).name == "LFO 1");
    CHECK(project.gates_into(envelope)
          == std::vector<ModulationSource>{LaunchSource{song.track}});
    CHECK(song.in(song.stack).modulators.size() == 2);
    CHECK(project.track(song.track).modulators.empty());
    CHECK(project.modulator_track(lfo) == song.track);
    CHECK(project.modulator_owner(lfo).stack == song.stack);
    const TrackId midi = project.add_midi_track("Keys");
    const DeviceId keys = project.add_device(midi, StackDevice::of(StackRole::instrument));
    CHECK(project.gates_into(project.add_envelope(keys))
          == std::vector<ModulationSource>{
              NoteValueSource{.track = midi, .value = NoteValue::gate}});
    CHECK_THROWS_AS(project.add_lfo(DeviceId{9999}), std::out_of_range);

    (void)project.add_offset(lfo, volume_of(song.layer), 0.5);

    SECTION("into the document and back, with the tracks they name")
    {
        project.set_gate(envelope, LaunchSource{midi});
        const std::string document = project_document(project);
        const Project opened = read_project_document(document, song.folder.path());
        CHECK(opened.track(song.track).devices == project.track(song.track).devices);
        CHECK(project_document(opened) == document);
        // A track that goes is no longer named.
        project.remove_track(midi);
        CHECK(project.gates_into(envelope).empty());
    }
    SECTION("to another owner and back")
    {
        project.move_modulator(lfo, song.track);
        CHECK(song.in(song.stack).modulators.size() == 1);
        CHECK(project.modulator_owner(lfo) == ModulatorOwner{song.track});
        project.move_modulator(lfo, song.stack);
        CHECK(project.modulator_owner(lfo).stack == song.stack);
        CHECK(mappings_of(project).size() == 1);
        const ModulatorId copy = project.duplicate_modulator(lfo, true);
        CHECK(project.modulator_owner(copy).stack == song.stack);
        project.remove_modulator(copy);
        CHECK(mappings_of(project).size() == 1);
    }
    SECTION("away with it")
    {
        (void)project.add_offset(lfo, TrackPanDestination{song.track}, 0.5);
        project.remove_device(song.track, song.stack);
        CHECK(project.find_modulator(lfo) == nullptr);
        CHECK(mappings_of(project).empty());
    }
    SECTION("but to where its devices go when it is unstacked")
    {
        const DeviceId inner =
            project.add_device_to_layer(song.layer, StackDevice::of(StackRole::effect));
        (void)project.add_layer(song.track, inner);
        const ModulatorId within = project.add_lfo(inner);
        (void)project.add_offset(within, TrackPanDestination{song.track}, 0.5);
        project.unstack(song.track, inner);
        CHECK(project.modulator_owner(within).stack == song.stack);
        project.unstack(song.track, song.stack);
        CHECK(project.modulator_owner(within) == ModulatorOwner{song.track});
        CHECK(project.track(song.track).modulators.size() == 3);
        CHECK(song.to(TrackPanDestination{song.track}) != nullptr);
    }
}

TEST_CASE("A copied Stack's inner mappings are of the copies, and outer ones are not copied",
          "[engine][STK-30][STK-31][MOD-11]")
{
    Song song;
    Project& project = song.project;
    const ModulatorId inside = project.add_lfo(song.stack);
    const ModulatorId outside = project.add_lfo(song.track);
    const MacroId macro = song.in(song.stack).macros[0].id;
    const AmountId inner = project.add_offset(inside, volume_of(song.layer), 0.5);
    (void)project.add_offset(macro, AmountDestination{inner}, 0.25);
    (void)project.add_offset(inside, TrackPanDestination{song.track}, 0.5);
    (void)project.add_offset(macro, TrackVolumeDestination{song.track}, 0.5);
    (void)project.add_offset(outside, MacroDestination{macro}, 0.75);
    const std::vector<ModulationAmount> before = mappings_of(project);
    const StackDevice original = song.in(song.stack);

    const auto check = [&](const StackDevice& copy) {
        REQUIRE(copy.modulators.size() == 1);
        CHECK(copy.modulators[0].id != inside);
        CHECK(copy.modulators[0].kind == original.modulators[0].kind);
        // What was there is as it was; three are new.
        REQUIRE(mappings_of(project).size() == before.size() + 3);
        const std::vector<ModulationAmount> now = mappings_of(project);
        CHECK(std::equal(before.begin(), before.end(), now.begin()));
        const ModulationAmount* const volume = song.to(volume_of(copy.layers[0].id));
        REQUIRE(volume != nullptr);
        CHECK(volume->source == ModulationSource{copy.modulators[0].id});
        const ModulationAmount* const strength =
            song.to(AmountDestination{volume->id});
        REQUIRE(strength != nullptr);
        CHECK(strength->source == ModulationSource{copy.macros[0].id});
        // What moved the original from outside moves the copy too.
        const ModulationAmount* const moved = song.to(MacroDestination{copy.macros[0].id});
        REQUIRE(moved != nullptr);
        CHECK(moved->source == ModulationSource{outside});
    };
    SECTION("the Stack")
    {
        const DeviceId copy = project.duplicate_stack(song.stack);
        const auto& chain = project.track(song.track).devices;
        REQUIRE(chain.size() == 2);
        CHECK(id_of(chain[1]) == copy);
        CHECK(song.in(copy).name == original.name + " copy");
        CHECK(song.in(song.stack) == original);
        check(song.in(copy));
    }
    SECTION("the Layer around it")
    {
        // Stacked, so that a Layer holds it.
        const DeviceId around = project.stack_devices(song.track, song.stack, song.stack);
        const LayerId copy = project.duplicate_layer(song.in(around).layers[0].id);
        const auto& layers = song.in(around).layers;
        REQUIRE(layers.size() == 2);
        CHECK(layers[1].id == copy);
        check(std::get<StackDevice>(layers[1].devices.front()));
    }
    SECTION("but an Instrument Stack stays the only Instrument")
    {
        const TrackId midi = project.add_midi_track("Keys");
        const DeviceId keys = project.add_device(midi, StackDevice::of(StackRole::instrument));
        CHECK_THROWS_AS(project.duplicate_stack(keys), std::invalid_argument);
        CHECK_THROWS_AS(project.duplicate_stack(DeviceId{9999}), std::out_of_range);
    }
}

TEST_CASE("A copied track's Stacks keep their Modulators, and followers listen to the copy",
          "[engine][STK-30][STK-31][FOL-1]")
{
    Song song;
    Project& project = song.project;
    const ModulatorId follower = project.add_follower(song.stack);
    Modulator changed = project.modulator(follower);
    std::get<Follower>(changed.kind).source = song.track;
    project.set_modulator(changed);
    (void)project.add_offset(follower, volume_of(song.layer), 0.5);

    const TrackId copy = project.duplicate_track(song.track);
    const auto& stack = std::get<StackDevice>(project.track(copy).devices.front());
    REQUIRE(stack.modulators.size() == 1);
    CHECK(stack.modulators[0].id != follower);
    CHECK(stack.modulators[0].follower()->source == copy);
    const ModulationAmount* const volume = song.to(volume_of(stack.layers[0].id));
    REQUIRE(volume != nullptr);
    CHECK(volume->source == ModulationSource{stack.modulators[0].id});
}

TEST_CASE("A Stack's LFO is heard, and a copy's own moves the copy", "[engine][STK-30][STK-31]")
{
    Song song;
    Project& project = song.project;
    project.set_launch_quantization(LaunchQuantization::none());
    TempFolder sources;
    const std::vector<std::vector<float>> sound(2, std::vector<float>(480000, 0.5f));
    const ClipId clip = project
                            .import_audio_clip(song.track, 0,
                                               sources.write("sound.wav",
                                                             float_wav_file(48000, sound)))
                            .id;
    const ModulatorId lfo = project.add_lfo(song.stack);
    project.set_lfo_rate(lfo, 4.0);
    (void)project.add_offset(lfo, volume_of(song.layer), -0.5);

    // How far the level goes up and down, once it plays.
    const auto swing = [&] {
        Engine engine;
        OfflineRenderer renderer{
            engine, {.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2}};
        engine.update(project);
        REQUIRE(engine.launch_clip(song.track, clip));
        (void)renderer.render(4800);
        const RenderedChannels heard = renderer.render(24000);
        const auto [low, high] = std::ranges::minmax(heard[0]);
        return high - low;
    };
    CHECK(swing() > 0.1f);
    const DeviceId copy = project.duplicate_stack(song.stack);
    project.remove_modulator(lfo);
    CHECK(swing() > 0.1f);
    project.remove_modulator(song.in(copy).modulators[0].id);
    CHECK(swing() < 0.001f);
}
