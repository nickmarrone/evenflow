// SPDX-License-Identifier: AGPL-3.0-or-later

// Where MIDI effects stand in a Project (MFX-1, MFX-4): first in the chain of a MIDI Track, and
// in the Layers of its Instrument Stack.

#include "reopened.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::reopened;

namespace {

const EffectDevice length = EffectDevice::of(EffectKind::note_length);
const EffectDevice delay = EffectDevice::of(EffectKind::delay);
const EffectDevice gear = EffectDevice::of(EffectKind::hardware_instrument);

std::vector<DeviceId> ids(const std::vector<Device>& devices)
{
    std::vector<DeviceId> all;
    for (const Device& device : devices) {
        all.push_back(id_of(device));
    }
    return all;
}

struct Fixture {
    Project project{std::filesystem::temp_directory_path(), 1};
    TrackId track = project.add_midi_track("Keys");
    [[nodiscard]] std::vector<DeviceId> chain() const { return ids(project.track(track).devices); }
};

} // namespace

TEST_CASE("MIDI effects stand before the Instrument, whatever is added when",
          "[engine][MFX-1][TRK-1]")
{
    Fixture f;
    Project& project = f.project;
    const DeviceId echo = project.add_device(f.track, delay);
    const DeviceId first = project.add_device(f.track, length);
    CHECK_FALSE(project.track(f.track).has_sound());
    const DeviceId synth = project.add_device(f.track, gear);
    const DeviceId second = project.add_device(f.track, length);
    CHECK(f.chain() == std::vector{first, second, synth, echo});
    CHECK(project.track(f.track).has_sound());

    SECTION("they change places among themselves only")
    {
        project.move_device(f.track, second, 0);
        CHECK(f.chain() == std::vector{second, first, synth, echo});
        project.move_device(f.track, second, 3);
        CHECK(f.chain() == std::vector{first, second, synth, echo});
        project.move_device(f.track, echo, 0);
        CHECK(f.chain() == std::vector{first, second, synth, echo});
    }
    SECTION("they stay as the Instrument is another, or goes")
    {
        const DeviceId other = project.add_device(f.track, gear);
        CHECK(f.chain() == std::vector{first, second, other, echo});
        project.remove_instrument(f.track);
        CHECK(f.chain() == std::vector{first, second, echo});
    }
    SECTION("they are saved, opened, and changed as other Devices are")
    {
        project.set_effect_setting(f.track, first, NoteLengthSetting::share, 50.0);
        project.set_device(f.track, second, &EffectDevice::enabled, false);
        (void)project.add_offset(ModulationSource{NoteValueSource{.track = f.track}},
                                 EffectSettingDestination{first, NoteLengthSetting::share}, 0.5);
        CHECK(reopened(project).track(f.track).devices == project.track(f.track).devices);
        CHECK(reopened(project).amounts() == project.amounts());
    }
    SECTION("they are copied in their order")
    {
        const TrackId other = project.add_midi_track("Other");
        const DeviceId there = project.add_device(other, delay);
        const auto copies = project.paste_devices(project, {first, second, synth, echo}, other,
                                                  std::nullopt, there);
        REQUIRE(copies.size() == 4);
        CHECK(ids(project.track(other).devices)
              == std::vector{copies[0], copies[1], copies[2], there, copies[3]});
        const auto one = project.paste_devices(project, {first}, other, std::nullopt, std::nullopt);
        CHECK(ids(project.track(other).devices)
              == std::vector{copies[0], copies[1], one[0], copies[2], there, copies[3]});
    }
    SECTION("they are stacked with their Instrument, not without")
    {
        CHECK_THROWS_AS(project.stack_devices(f.track, first, second), std::invalid_argument);
        const DeviceId stack = project.stack_devices(f.track, second, echo);
        CHECK(f.chain() == std::vector{first, stack});
        const StackDevice& made = *project.track(f.track).instrument_stack();
        CHECK(ids(made.layers[0].devices) == std::vector{second, synth, echo});
        CHECK(reopened(project).track(f.track).devices == project.track(f.track).devices);
    }
}

TEST_CASE("Only a MIDI Track and the Layers of its Instrument have MIDI effects", "[engine][MFX-1]")
{
    Fixture f;
    Project& project = f.project;
    CHECK_THROWS_AS(project.add_device(project.add_audio_track("Audio"), length),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(project.add_group("Group"), length), std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(main_track, length), std::invalid_argument);

    StackDevice effects = StackDevice::of(StackRole::effect);
    effects.layers.push_back(Layer{.name = "One"});
    const DeviceId stack = project.add_device(f.track, effects);
    const LayerId layer = project.track(f.track).device<StackDevice>(stack)->layers[0].id;
    CHECK_THROWS_AS(project.add_device_to_layer(layer, length), std::invalid_argument);

    StackDevice wrong = StackDevice::of(StackRole::instrument);
    wrong.layers.push_back(Layer{.name = "One"});
    wrong.layers[0].devices = {gear, length};
    CHECK_THROWS_AS(project.add_device(f.track, wrong), std::invalid_argument);
}

TEST_CASE("Whether a track takes another's notes before its MIDI effects is saved",
          "[engine][MFX-6][TRK-26]")
{
    Fixture f;
    const TrackId other = f.project.add_midi_track("Other");
    f.project.set_track_midi_input(other,
                                   MidiInputSource{.track = f.track, .before_effects = true});
    CHECK(reopened(f.project).track(other).midi_input == f.project.track(other).midi_input);
}
