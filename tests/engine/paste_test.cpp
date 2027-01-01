// SPDX-License-Identifier: AGPL-3.0-or-later

// Pasting what was copied from the Project as it was (PRJ-42).

#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
using evenflow::test::mappings_of;

namespace {

std::vector<std::string> names(const Project& project)
{
    std::vector<std::string> found;
    for (const Track& track : project.tracks()) {
        found.push_back(track.name);
    }
    return found;
}

const ModulationAmount* amount_to(const Project& project, const ModulationDestination& to)
{
    const auto found = std::ranges::find(project.amounts(), to, &ModulationAmount::destination);
    return found == project.amounts().end() ? nullptr : &*found;
}

// What is pasted can be saved and read back: every id is its own.
void check_document(const Project& project)
{
    const std::string document = project_document(project);
    CHECK(project_document(read_project_document(document, project.folder())) == document);
}

} // namespace

TEST_CASE("Tracks are pasted as they were when they were copied", "[engine][PRJ-42][GRP-7]")
{
    TempFolder folder;
    Project project{folder.path(), 2};
    const TrackId bass = project.add_audio_track("Bass");
    const TrackId kick = project.add_audio_track("Kick");
    const TrackId group = project.group_tracks({kick}, "Drums");
    const TrackId hall = project.add_return("Hall");
    const DeviceId filter = project.add_device(kick, EffectDevice::of(EffectKind::filter));
    const ModulatorId lfo = project.add_lfo(kick);
    (void)project.add_offset(lfo, TrackPanDestination{kick}, 0.5);
    (void)project.add_offset(lfo, TrackPanDestination{bass}, 0.5);
    const Project copied = project;

    // Neither what is done to the originals later nor their going changes it.
    project.rename_track(kick, "Snare");
    project.remove_track(group);
    (void)project.add_scene("New");
    REQUIRE(names(project) == std::vector<std::string>{"Bass", "Hall"});

    const std::vector<TrackId> pasted = project.paste_tracks(copied, {group, hall}, bass);
    REQUIRE(pasted.size() == 2);
    CHECK(names(project)
          == std::vector<std::string>{"Bass", "Drums", "Kick", "Hall", "Hall copy"});
    CHECK(project.tracks()[1].id == pasted[0]);
    const Track& inner = project.tracks()[2];
    CHECK(inner.group == pasted[0]);
    CHECK(inner.id != kick);
    CHECK(inner.slots.size() == project.scenes().size());
    CHECK(inner.sends.size() == 2);
    REQUIRE(inner.devices.size() == 1);
    CHECK(id_of(inner.devices[0]) != filter);
    REQUIRE(inner.modulators.size() == 1);
    // It is moved by its own LFO; Bass is not moved by that too.
    const ModulationAmount* const pan = amount_to(project, TrackPanDestination{inner.id});
    REQUIRE(pan != nullptr);
    CHECK(pan->source == ModulationSource{inner.modulators[0].id});
    CHECK(mappings_of(project).size() == 1);
    check_document(project);

    // Into the Group of the one it goes after; and with none, before the Returns.
    const TrackId in_group = project.paste_tracks(copied, {bass}, inner.id).front();
    CHECK(project.track(in_group).group == pasted[0]);
    CHECK(project.track(in_group).name == "Bass copy");
    (void)project.paste_tracks(copied, {bass}, std::nullopt);
    CHECK(names(project)[4] == "Bass copy");
    CHECK_FALSE(project.tracks()[4].group);
    CHECK_THROWS_AS(project.paste_tracks(copied, {bass}, TrackId{9999}), std::out_of_range);
}

TEST_CASE("A copied track brings its groove, its tuning and its MIDI effects",
          "[engine][PRJ-56][PRJ-47][GRV-3][SCL-2][MFX-1]")
{
    TempFolder folder;
    Project project{folder.path(), 2};
    const TrackId keys = project.add_midi_track("Keys");
    const ClipId clip = project.create_midi_clip(keys, 0).id;
    const Groove swing{.name = "Mine", .steps = {{}, {.move = 5'000, .velocity = -7}}};
    const GrooveUse use{.groove = project.add_groove(swing), .timing = 80, .random = 4};
    project.set_clip_groove(clip, use);
    (void)project.place_clip(keys, project.as_on_timeline(clip), 0);
    const ChosenTuning tuning{TuningSettings{.reference_hz = 432.0}};
    project.set_track_tuning(keys, tuning);
    project.set_track_bend_range(keys, 12.0);
    EffectDevice chord = EffectDevice::of(EffectKind::chord);
    chord.values[ChordSetting::strum] = 30.0;
    (void)project.add_device(keys, chord);
    (void)project.add_device(keys, EffectDevice::of(EffectKind::arpeggiator));
    const auto check = [&](TrackId id) {
        const Track& copy = project.track(id);
        CHECK(copy.tuning == tuning);
        CHECK(copy.bend_range == 12.0);
        REQUIRE(copy.devices.size() == 2);
        CHECK(std::get<EffectDevice>(copy.devices[0]).values == chord.values);
        CHECK(std::get<EffectDevice>(copy.devices[1]).kind
              == EffectDevice::of(EffectKind::arpeggiator).kind);
        REQUIRE(copy.timeline.size() == 1);
        for (const MidiClip* const each :
             {copy.slots[0].clip.midi(), copy.timeline.front().clip.midi()}) {
            REQUIRE(each != nullptr);
            REQUIRE(each->groove);
            CHECK(each->groove->timing == use.timing);
            CHECK(each->groove->random == use.random);
            REQUIRE(project.groove(each->groove->groove) != nullptr);
            CHECK(project.groove(each->groove->groove)->steps == swing.steps);
        }
        check_document(project);
    };
    check(project.duplicate_track(keys));
    CHECK(project.grooves().size() == 1);

    // Also when the Project has lost the groove since it was copied.
    const Project copied = project;
    project.remove_groove(use.groove);
    check(project.paste_tracks(copied, {keys}, std::nullopt).front());
    CHECK(project.grooves().size() == 1);
}

TEST_CASE("A pasted track drops routes that are gone, or that would close a loop now",
          "[engine][PRJ-42][TRK-27]")
{
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId a = project.add_audio_track("A");
    const TrackId b = project.add_audio_track("B");
    const TrackId c = project.add_audio_track("C");
    project.set_track_output(a, AudioOutput::to_track(b));
    project.set_track_input(a, c, TapPoint::after_strip);
    const Project copied = project;
    project.remove_track(a);

    SECTION("a loop")
    {
        project.set_track_input(c, b, TapPoint::after_strip);
        const TrackId pasted = project.paste_tracks(copied, {a}, b).front();
        const Track& track = project.track(pasted);
        CHECK_FALSE((track.audio_input.track && track.audio_output.kind == AudioOutput::Kind::track));
        check_document(project);
    }
    SECTION("a track that is gone")
    {
        project.remove_track(b);
        const TrackId pasted = project.paste_tracks(copied, {a}, c).front();
        CHECK(project.track(pasted).audio_output == AudioOutput{});
        CHECK(project.track(pasted).audio_input.track == c);
    }
}

TEST_CASE("Devices are pasted into any chain that takes them", "[engine][PRJ-42][STK-3]")
{
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Keys");
    const DeviceId filter = project.add_device(track, EffectDevice::of(EffectKind::filter));
    const DeviceId stack = project.add_device(track, StackDevice::of(StackRole::effect));
    const LayerId layer = project.add_layer(track, stack);
    const DeviceId last = project.add_device(track, EffectDevice::of(EffectKind::reverb));
    const DeviceId instrument = project.add_device(midi, PitchGateDevice{});
    const Project copied = project;

    SECTION("after another, in their order")
    {
        const auto pasted = project.paste_devices(copied, {filter, stack}, track, {}, filter);
        const auto& chain = project.track(track).devices;
        REQUIRE(chain.size() == 5);
        CHECK(id_of(chain[1]) == pasted[0]);
        CHECK(id_of(chain[2]) == pasted[1]);
        CHECK(std::get<StackDevice>(chain[2]).name == "Effect Stack copy");
        CHECK(id_of(chain[4]) == last);
        check_document(project);
    }
    SECTION("into a Layer, a Stack into itself among them, and on Main")
    {
        const DeviceId inside =
            project.paste_devices(copied, {stack}, track, layer, std::nullopt).front();
        REQUIRE(project.layer(layer)->devices.size() == 1);
        CHECK(id_of(project.layer(layer)->devices[0]) == inside);
        (void)project.paste_devices(copied, {filter}, main_track, {}, std::nullopt);
        CHECK(project.main().devices.size() == 1);
        check_document(project);
    }
    SECTION("an Instrument in place of the one there")
    {
        const DeviceId pasted =
            project.paste_devices(copied, {instrument}, midi, {}, std::nullopt).front();
        REQUIRE(project.track(midi).devices.size() == 1);
        CHECK(id_of(project.track(midi).devices[0]) == pasted);
        CHECK(pasted != instrument);
        // Effects stay behind it.
        (void)project.paste_devices(copied, {filter}, midi, {}, pasted);
        CHECK(id_of(project.track(midi).devices[0]) == pasted);
    }
    SECTION("not where one of them does not go, and then none")
    {
        CHECK_THROWS_AS(project.paste_devices(copied, {instrument}, track, {}, std::nullopt),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.paste_devices(copied, {instrument}, track, layer, std::nullopt),
                        std::invalid_argument);
        CHECK_THROWS_AS(
            project.paste_devices(copied, {filter}, midi, layer, std::nullopt),
            std::out_of_range);
        CHECK(project.snapshot() == copied.snapshot());
    }
}

TEST_CASE("Layers and Modulators are pasted", "[engine][PRJ-42][STK-5][MOD-18]")
{
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId stack = project.add_device(track, StackDevice::of(StackRole::effect));
    const LayerId layer = project.add_layer(track, stack);
    (void)project.add_device_to_layer(layer, EffectDevice::of(EffectKind::filter));
    const DeviceId other = project.add_device(main_track, StackDevice::of(StackRole::effect));
    const ModulatorId lfo = project.add_lfo(track);
    (void)project.add_offset(lfo, TrackPanDestination{track}, 0.5);
    (void)project.add_offset(lfo, ModulatorSettingDestination{lfo, LfoSetting::shape}, 0.25);
    const Project copied = project;
    project.remove_layer(layer);

    const LayerId pasted = project.paste_layer(copied, layer, other, std::nullopt);
    CHECK(project.layer(pasted)->name == "Layer 1");
    CHECK(project.layer(pasted)->devices.size() == 1);
    CHECK(project.layer(project.paste_layer(copied, layer, other, pasted))->name == "Layer 2");
    const TrackId midi = project.add_midi_track("Keys");
    const DeviceId keys = project.add_device(midi, StackDevice::of(StackRole::instrument));
    CHECK_THROWS_AS(project.paste_layer(copied, layer, keys, std::nullopt), std::invalid_argument);

    const ModulatorId copy = project.paste_modulator(copied, lfo, stack);
    CHECK(project.modulator_owner(copy).stack == stack);
    CHECK(project.modulator(copy).name == "LFO 2"); // after its tag
    CHECK(project.modulator(project.paste_modulator(copied, lfo, track)).name == "LFO 3");
    // What modulates it came along; what it modulates did not.
    CHECK(amount_to(project, ModulatorSettingDestination{copy, LfoSetting::shape}) != nullptr);
    CHECK(std::ranges::count(project.amounts(),
                             ModulationDestination{TrackPanDestination{track}},
                             &ModulationAmount::destination)
          == 1);
    check_document(project);
}
