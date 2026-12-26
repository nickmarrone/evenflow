// SPDX-License-Identifier: AGPL-3.0-or-later

// Presets in files, for this Project or another (DEV-3 to DEV-5, DEV-8).

#include "wav_writer.hpp"
#include "../support/mappings.hpp"
#include "../support/text_file.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/preset.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::TempFolder;
using evenflow::test::mappings_of;
using evenflow::test::read_text;
namespace fs = std::filesystem;

namespace {

PluginStates state_of(DeviceId device)
{
    return {.present = "state " + std::to_string(static_cast<std::uint64_t>(device)),
            .other = "other"};
}

void write(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

PluginDevice plugin(const std::string& id)
{
    return {.role = PluginRole::effect, .format = PluginFormat::clap, .plugin_id = id, .name = id};
}

// A track with an Effect Stack: a utility and a plugin in its Layer, a Macro on the utility's
// gain, an LFO of its own on the Layer's volume; and a Project LFO, from outside, on both.
struct Song {
    TempFolder folder;
    Project project{folder.path() / "Song", 1};
    TrackId track = project.add_audio_track("Audio");
    DeviceId stack = project.add_device(track, StackDevice::of(StackRole::effect));
    LayerId layer = project.add_layer(track, stack);
    DeviceId utility = project.add_device_to_layer(layer, EffectDevice::of(EffectKind::utility));
    DeviceId synth = project.add_device_to_layer(layer, plugin("com.example.one"));
    MacroId macro = in(stack).macros.front().id;
    ModulatorId lfo = project.add_lfo(stack);
    ModulatorId outside = project.add_lfo(std::nullopt);

    Song()
    {
        project.set_effect_setting(track, utility, UtilitySetting::gain, -6.0);
        (void)project.add_offset(macro, gain(utility), 0.5);
        (void)project.add_offset(lfo, LayerSettingDestination{layer, LayerSetting::volume}, 0.25);
        (void)project.add_offset(outside, gain(utility), 0.75);
        (void)project.add_offset(lfo, TrackVolumeDestination{track}, 0.1);
    }
    const StackDevice& in(DeviceId id) const
    {
        return *project.track_with(id)->device<StackDevice>(id);
    }
    static ModulationDestination gain(DeviceId id)
    {
        return EffectSettingDestination{id, UtilitySetting::gain};
    }
    fs::path presets() const { return folder.path() / "Presets"; }
};

} // namespace

TEST_CASE("A Stack comes back from its preset in another Project, with all that is in it",
          "[engine][DEV-3][DEV-4][DEV-5]")
{
    Song song;
    const Preset made = make_preset(song.project, song.stack, state_of);
    const fs::path folder = song.presets() / preset_kind(*made.device()) / "Wide";
    write_preset(folder, made);

    // The other Project uses the same ids for other things.
    Project other(song.folder.path() / "Other", 3);
    const TrackId track = other.add_audio_track("One");
    (void)other.add_lfo(track);
    const Preset read = read_preset(folder);
    const auto id = std::get<DeviceId>(read.what);
    const DeviceId pasted =
        other.paste_devices(read.content, {id}, track, std::nullopt, std::nullopt).front();
    const StackDevice& stack = *other.track(track).device<StackDevice>(pasted);
    REQUIRE(stack.layers.size() == 1);
    REQUIRE(stack.layers[0].devices.size() == 2);
    CHECK(std::get<EffectDevice>(stack.layers[0].devices[0]).values[UtilitySetting::gain] == -6.0);
    CHECK(stack.macros.size() == song.in(song.stack).macros.size());
    REQUIRE(stack.modulators.size() == 1);

    // Its own two mappings, and neither the one from outside nor the one to it.
    REQUIRE(mappings_of(other).size() == 2);
    CHECK(mappings_of(other)[0].source == ModulationSource{stack.macros.front().id});
    CHECK(mappings_of(other)[0].strength == 0.5);
    CHECK(mappings_of(other)[1].source == ModulationSource{stack.modulators.front().id});

    // The plugin's state is that of the one saved.
    REQUIRE(read.states.size() == 1);
    CHECK(read.states.begin()->second.present == state_of(song.synth).present);
    CHECK_FALSE(read.states.begin()->second.other);
    REQUIRE(presets_in(song.presets(), "effect-stack").size() == 1);
    CHECK(presets_in(song.presets(), "effect-stack")[0].unreadable.empty());
}

TEST_CASE("Loading a preset keeps the device, and the mappings to it", "[engine][DEV-3][DEV-1]")
{
    Song song;
    Project& project = song.project;
    const DeviceId kept = project.add_device(song.track, EffectDevice::of(EffectKind::utility));
    const AmountId mapped = project.add_offset(song.outside, Song::gain(kept), 0.3);
    project.change_device<EffectDevice>(song.track, kept, [](EffectDevice& it) {
        it.enabled = false;
        it.values[UtilitySetting::gain] = 2.0;
    });
    const Preset preset = make_preset(project, song.utility, state_of);
    project.replace_settings(kept, preset.content, std::get<DeviceId>(preset.what));
    const auto& effect = *project.track(song.track).device<EffectDevice>(kept);
    CHECK(effect.values[UtilitySetting::gain] == -6.0);
    CHECK_FALSE(effect.enabled);
    CHECK(effect.other[UtilitySetting::gain] == 2.0); // state B stays as it was
    CHECK(std::ranges::count(project.amounts(), mapped, &ModulationAmount::id) == 1);

    // A Stack: what is in it is replaced, and what was mapped to that goes.
    const Preset wide = make_preset(project, song.stack, state_of);
    const DeviceId second = project.add_device(song.track, StackDevice::of(StackRole::effect));
    const LayerId gone = project.add_layer(song.track, second);
    const AmountId lost = project.add_offset(
        song.outside, LayerSettingDestination{gone, LayerSetting::volume}, 0.3);
    const std::size_t before = mappings_of(project).size();
    project.replace_settings(second, wide.content, std::get<DeviceId>(wide.what));
    CHECK(song.in(second).layers.size() == 1);
    CHECK(song.in(second).layers[0].devices.size() == 2);
    CHECK(std::ranges::count(project.amounts(), lost, &ModulationAmount::id) == 0);
    CHECK(mappings_of(project).size() == before - 1 + 2);

    CHECK_THROWS_AS(project.replace_settings(kept, wide.content, std::get<DeviceId>(wide.what)),
                    std::invalid_argument);
}

TEST_CASE("A Modulator's preset has its settings and what it does to itself",
          "[engine][DEV-3][DEV-4]")
{
    Song song;
    Project& project = song.project;
    const Preset preset = make_preset(project, song.lfo);
    REQUIRE(preset.modulator() != nullptr);
    CHECK(mappings_of(preset.content).empty());
    const std::string name = project.modulator(song.outside).name;
    REQUIRE(name != project.modulator(song.lfo).name + " copy");
    const std::size_t amounts = mappings_of(project).size();
    Modulator below = project.modulator(song.outside);
    below.row = 2;
    project.set_modulator(below);
    project.replace_settings(song.outside, preset.content, std::get<ModulatorId>(preset.what));
    CHECK(project.modulator(song.outside).name == name);
    CHECK(project.modulator(song.outside).row == 2); // its strip stays where it is (TOOL-68)
    CHECK(mappings_of(project).size() == amounts);
    const ModulatorId envelope = project.add_envelope(song.track);
    CHECK_THROWS_AS(project.replace_settings(envelope, preset.content,
                                             std::get<ModulatorId>(preset.what)),
                    std::invalid_argument);
}

TEST_CASE("What a plugin's panel shows is saved with it and with its preset",
          "[engine][PLG-70][PLG-72][DEV-4]")
{
    Song song;
    const auto choose = [&](std::vector<std::uint32_t> ids) {
        song.project.change_device<PluginDevice>(song.track, song.synth,
                                                 [&](PluginDevice& it) { it.panel = ids; });
    };
    CHECK_THAT(project_document(song.project), !ContainsSubstring("\"panel\""));
    choose({4294967295U, 3, 0});
    const std::string document = project_document(song.project);
    const Project read = read_project_document(document, song.folder.path());
    CHECK(read.track(song.track).device<PluginDevice>(song.synth)->panel
          == std::vector<std::uint32_t>{4294967295U, 3, 0});
    CHECK_THROWS_AS(choose({3, 3}), std::invalid_argument);

    const Preset preset = make_preset(song.project, song.synth, state_of);
    choose({});
    song.project.replace_settings(song.synth, preset.content, std::get<DeviceId>(preset.what));
    CHECK(song.project.track(song.track).device<PluginDevice>(song.synth)->panel.size() == 3);

    std::string broken = document;
    const std::size_t at = broken.find("4294967295");
    REQUIRE(at != std::string::npos);
    for (const char* const bad : {"4294967296", "-1", "0.5", "\"x\"", "3"}) {
        CAPTURE(bad);
        std::string changed = broken;
        changed.replace(at, 10, bad);
        CHECK_THROWS_AS(read_project_document(changed, song.folder.path()), ProjectFileError);
    }
}

TEST_CASE("A preset that cannot be read is listed as such", "[engine][DEV-5][DEV-8]")
{
    Song song;
    const fs::path kind = song.presets() / "utility";
    CHECK(presets_in(song.presets(), "utility").empty());
    const Preset preset = make_preset(song.project, song.utility, state_of);
    write_preset(kind / "good", preset);
    write_preset(kind / "Newer", preset);
    write_preset(kind / "Elsewhere", make_preset(song.project, song.stack, state_of));
    write(kind / "broken" / "preset.json", "{ \"format\": ");
    fs::create_directories(kind / "Empty");
    write(kind / "a file", "not a folder");
    std::string document = read_text(kind / "Newer" / "preset.json");
    const std::string version = "\"schema_version\": 1";
    REQUIRE(document.find(version) != std::string::npos);
    document.replace(document.find(version), version.size(), "\"schema_version\": 99");
    write(kind / "Newer" / "preset.json", document);

    const std::vector<PresetEntry> entries = presets_in(song.presets(), "utility");
    REQUIRE(entries.size() == 5);
    CHECK(entries[0].name == "broken");
    CHECK_FALSE(entries[0].unreadable.empty());
    CHECK(entries[1].name == "Elsewhere");
    CHECK_THAT(entries[1].unreadable, ContainsSubstring("something else"));
    CHECK(entries[2].name == "Empty");
    CHECK_FALSE(entries[2].unreadable.empty());
    CHECK(entries[3].name == "good");
    CHECK(entries[3].unreadable.empty());
    CHECK_THAT(entries[4].unreadable, ContainsSubstring("newer version of Evenflow"));
    CHECK_THROWS_AS(read_preset(kind / "Newer"), ProjectFileError);

    // Written again, it is replaced whole; nothing is left beside it.
    song.project.set_effect_setting(song.track, song.utility, UtilitySetting::gain, 1.0);
    write_preset(kind / "good", make_preset(song.project, song.utility, state_of));
    CHECK(std::get<EffectDevice>(*read_preset(kind / "good").device())
              .values[UtilitySetting::gain]
          == 1.0);
    for (const auto& each : fs::directory_iterator(kind)) {
        CHECK(each.path().filename().string().front() != '.');
    }
}

TEST_CASE("A preset's name can be the name of a folder anywhere", "[engine][DEV-5]")
{
    for (const char* const good : {"Wide", "Größe 2", "a.b", "console", "com", "50 %"}) {
        CAPTURE(good);
        CHECK(preset_name_refused(good).empty());
    }
    for (const char* const bad : {"", " x", "x ", ".x", "x.", "a/b", "a\\b", "a:b", "a\nb", "NUL",
                                  "com1", "LPT9.x", ".."}) {
        CAPTURE(bad);
        CHECK_FALSE(preset_name_refused(bad).empty());
    }
    // Whatever a plugin's maker chose as its id.
    CHECK(preset_kind(Device{plugin("a/../b c.")}) == "clap-a%2f..%2fb%20c.~");
}
