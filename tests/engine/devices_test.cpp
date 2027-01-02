// SPDX-License-Identifier: AGPL-3.0-or-later

// What every kind of Device does alike (TRK-1, TRK-2): each test goes through
// all of them, and a kind without an example here does not build.

#include "wav_writer.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;

namespace {

// A Device of each kind with no setting at its default.
PluginDevice example(std::type_identity<PluginDevice>)
{
    return {.own_name = "Long echo",
            .role = PluginRole::effect,
            .format = PluginFormat::vst3,
            .plugin_id = "org.example.delay",
            .name = "A long enough name to be kept outside the string",
            .enabled = false};
}

PitchGateDevice example(std::type_identity<PitchGateDevice>)
{
    return {.own_name = "The modular",
            .voices = {{.pitch = "Pitch", .gate = "Gate", .velocity = "Velocity"},
                       {.pitch = "Pitch 2", .gate = "Gate 2"}},
            .allocation = evenflow::engine::VoiceAllocation::reuse,
            .reference_note = 48,
            .transpose = -12,
            .fine_tune_cents = 12.5,
            .bend_range = 12.0,
            .gate_volts = 8.0,
            .retrigger_ms = 0.5,
            .velocity_max_volts = 2.5};
}

CvLevelDevice example(std::type_identity<CvLevelDevice>)
{
    return {.own_name = "Slide", .output = "Pitch", .level_volts = -2.25};
}

ClockDevice example(std::type_identity<ClockDevice>)
{
    return {.output = "Clock",
            .pulses_per_quarter = 24,
            .width_mode = ClockWidthMode::milliseconds,
            .width_percent = 25.0,
            .width_ms = 12.5,
            .reset_output = "Reset",
            .reset_width_ms = 2.5,
            .run_output = "Run"};
}

EffectDevice example(std::type_identity<EffectDevice>)
{
    return {.effect = EffectKind::utility, .values = {3.0, 1.0, 1.0, 62.5, -4.5}, .enabled = false};
}

// Its Layers are in a test of their own (effect_stack_test.cpp): adding one gives
// what it holds new ids.
StackDevice example(std::type_identity<StackDevice>)
{
    return {.name = "Spread", .colour = Colour{.red = 0x20, .green = 0x40, .blue = 0x80}, .enabled = false, .layers = {}};
}

template <std::size_t... Index>
std::vector<Device> examples(std::index_sequence<Index...>)
{
    return {Device{example(std::type_identity<std::variant_alternative_t<Index, Device>>{})}...};
}

std::vector<Device> every_kind()
{
    return examples(std::make_index_sequence<std::variant_size_v<Device>>{});
}

std::string_view kind_of(const Device& device)
{
    return std::visit([](const auto& kind) { return std::remove_cvref_t<decltype(kind)>::kind; },
                      device);
}

Project empty_project()
{
    return Project(std::filesystem::temp_directory_path(), 1);
}

} // namespace

TEST_CASE("Every kind of Device is saved and opens as it was", "[engine][TRK-1][PRJ-2][PRJ-3]")
{
    for (const Device& device : every_kind()) {
        INFO("kind " << kind_of(device));
        Project project = empty_project();
        const TrackId track = project.add_midi_track("Notes");
        const DeviceId id = project.add_device(track, device);
        const std::string document = project_document(project);
        CHECK_THAT(document, ContainsSubstring("\"kind\": \"" + std::string(kind_of(device)) + "\""));

        const Project opened = read_project_document(document, project.folder());
        REQUIRE(opened.track(track).devices.size() == 1);
        CHECK(opened.track(track).devices == project.track(track).devices);
        Device expected = device;
        set_id(expected, id);
        CHECK(*opened.track(track).device(id) == expected);
        CHECK(project_document(opened) == document);
    }
}

TEST_CASE("Every kind of Device is copied with its track under a new id, and removed by it",
          "[engine][TRK-1]")
{
    for (const Device& device : every_kind()) {
        INFO("kind " << kind_of(device));
        Project project = empty_project();
        const TrackId track = project.add_midi_track("Notes");
        const DeviceId id = project.add_device(track, device);
        const TrackId copy = project.duplicate_track(track);
        REQUIRE(project.track(copy).devices.size() == 1);
        Device copied = project.track(copy).devices.front();
        CHECK(id_of(copied) != id);
        set_id(copied, id);
        CHECK(copied == project.track(track).devices.front());

        project.remove_device(track, id);
        CHECK(project.track(track).devices.empty());
        CHECK(project.track(track).device(id) == nullptr);
        CHECK(project.track(copy).devices.size() == 1);
        CHECK_THROWS_AS(project.remove_device(track, id), std::out_of_range);
        CHECK_THROWS_AS(project.remove_device(TrackId{999}, id), std::out_of_range);
        CHECK_THROWS_AS(project.move_device(track, id, 0), std::out_of_range);
    }
}

TEST_CASE("Only a MIDI Track takes a Device for the Instrument position", "[engine][PLG-4][CV-10]")
{
    for (const Device& device : every_kind()) {
        INFO("kind " << kind_of(device));
        Project project = empty_project();
        const TrackId audio = project.add_audio_track("Audio");
        if (takes_instrument_position(device)) {
            CHECK_THROWS_AS(project.add_device(audio, device), std::invalid_argument);
            CHECK(project.track(audio).devices.empty());
        } else {
            CHECK_NOTHROW(project.add_device(audio, device));
        }
    }
}

TEST_CASE("The Device in the Instrument position is first in the chain and stays there",
          "[engine][PLG-4][CV-10][TRK-2]")
{
    Project project = empty_project();
    const TrackId track = project.add_midi_track("Notes");
    const DeviceId level = project.add_device(track, CvLevelDevice{});
    const DeviceId clock = project.add_device(track, ClockDevice{});
    const DeviceId first = project.add_device(track, PitchGateDevice{});
    const auto order = [&] {
        std::vector<DeviceId> ids;
        for (const Device& device : project.track(track).devices) {
            ids.push_back(id_of(device));
        }
        return ids;
    };
    CHECK(order() == std::vector{first, level, clock});

    // No other moves before it, and it does not move.
    project.move_device(track, clock, 0);
    CHECK(order() == std::vector{first, clock, level});
    project.move_device(track, first, 2);
    CHECK(order() == std::vector{first, clock, level});

    // Another takes its place.
    const DeviceId synth = project.add_device(
        track, PluginDevice{.role = PluginRole::instrument, .plugin_id = "org.example.synth"});
    CHECK(order() == std::vector{synth, clock, level});
    CHECK(project.track(track).instrument() != nullptr);
    CHECK(project.track(track).pitch_gate() == nullptr);

    // A change of settings cannot take a Device in or out of the position.
    CHECK_THROWS_AS(project.set_device(track, synth, &PluginDevice::role, PluginRole::effect),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_device(track, synth, &PluginDevice::id, DeviceId{77}),
                    std::invalid_argument);
    CHECK(project.track(track).instrument()->id == synth);

    project.remove_instrument(track);
    CHECK(order() == std::vector{clock, level});
    CHECK_NOTHROW(project.remove_instrument(track));
    CHECK(order() == std::vector{clock, level});
}

TEST_CASE("A Device moves to another track with all that is mapped to it", "[engine][TRK-40]")
{
    Project project = empty_project();
    const TrackId from = project.add_audio_track("From");
    const TrackId to = project.add_audio_track("To");
    const TrackId notes = project.add_midi_track("Notes");
    const DeviceId first = project.add_device(to, CvLevelDevice{});
    const DeviceId last = project.add_device(to, EffectDevice{});
    const DeviceId moved = project.add_device(from, EffectDevice{});
    const EffectSettingDestination width{moved, UtilitySetting::width};
    (void)project.add_offset(ModuleOutput(project.add_lfo()), width, 0.5);
    const auto amounts = project.amounts();
    (void)project.add_controller_mapping({.port = "Desk", .destination = width});
    (void)project.add_switch_mapping(
        {.port = "Desk", .target = {.kind = SwitchTarget::Kind::device, .device = moved}});
    const auto order = [&](TrackId track) {
        std::vector<DeviceId> ids;
        for (const Device& device : project.track(track).devices) {
            ids.push_back(id_of(device));
        }
        return ids;
    };
    const Device before = *project.track(from).device(moved);

    project.move_device_to(moved, to, std::nullopt, first);
    CHECK(order(from).empty());
    CHECK(order(to) == std::vector{first, moved, last});
    CHECK(*project.track(to).device(moved) == before);
    CHECK(project.amounts() == amounts);
    CHECK(project.controller_mappings().size() == 1);
    CHECK(project.switch_mappings().size() == 1);
    const Project opened =
        read_project_document(project_document(project), std::filesystem::temp_directory_path());
    CHECK(opened.amounts() == project.amounts());

    project.move_device_to(moved, main_track, std::nullopt, std::nullopt);
    CHECK(project.main().device(moved) != nullptr);
    CHECK(project.amounts() == amounts);

    // What cannot be changes nothing.
    const DeviceId synth = project.add_device(
        notes, PluginDevice{.role = PluginRole::instrument, .plugin_id = "org.example.synth"});
    CHECK_THROWS_AS(project.move_device_to(synth, to, std::nullopt, std::nullopt),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.move_device_to(first, main_track, std::nullopt, std::nullopt),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.move_device_to(moved, to, std::nullopt, synth), std::out_of_range);
    CHECK_THROWS_AS(project.move_device_to(DeviceId{999}, to, std::nullopt, std::nullopt),
                    std::out_of_range);
    CHECK(order(to) == std::vector{first, last});
    CHECK(order(notes) == std::vector{synth});

    // An Instrument takes the place of the one there.
    const TrackId more = project.add_midi_track("More notes");
    (void)project.add_device(more, PitchGateDevice{});
    project.move_device_to(synth, more, std::nullopt, std::nullopt);
    CHECK(order(notes).empty());
    CHECK(order(more) == std::vector{synth});
}

TEST_CASE("The automation of a Device that moves goes along, but not that in clips",
          "[engine][TRK-40][AUT-20][CLA-1]")
{
    Project project = empty_project();
    const TrackId from = project.add_midi_track("From");
    const TrackId to = project.add_midi_track("To");
    const auto synth = PluginDevice{.role = PluginRole::instrument,
                                    .plugin_id = "org.example.synth"};
    (void)project.add_device(from, synth);
    (void)project.add_device(to, synth);
    const DeviceId moved = project.add_device(from, EffectDevice{});
    const EffectSettingDestination width{moved, UtilitySetting::width};
    const AutomationPoints points{{.tick = 0, .value = 20.0}, {.tick = 960, .value = 80.0}};
    project.set_automation(width, points);
    const ClipId clip = project.create_midi_clip(from, 0).id;
    project.set_clip_automation(clip, width, points);
    project.set_clip_automation(clip, TrackPanDestination{from},
                                {{.tick = 0, .value = 0.5}});

    project.move_device_to(moved, to, std::nullopt, std::nullopt);
    REQUIRE(project.lane(width) != nullptr);
    CHECK(project.lane(width)->points() == points);
    REQUIRE(project.clip_automation(clip).size() == 1);
    CHECK(project.clip_automation(clip)[0].curve.destination
          == ModulationDestination(TrackPanDestination{from}));
    // Else it could not be opened again.
    CHECK_NOTHROW(read_project_document(project_document(project),
                                        std::filesystem::temp_directory_path()));
}

TEST_CASE("A Stack moves with what it holds, into a Layer too but not its own",
          "[engine][TRK-40][STK-2][VOX-2]")
{
    Project project = empty_project();
    const TrackId from = project.add_midi_track("From");
    const TrackId to = project.add_midi_track("To");
    (void)project.add_device(
        from, PluginDevice{.role = PluginRole::instrument, .plugin_id = "org.example.synth"});
    (void)project.add_device(
        to, PluginDevice{.role = PluginRole::instrument, .plugin_id = "org.example.synth"});
    const DeviceId one = project.add_device(from, EffectDevice{});
    const DeviceId two = project.add_device(from, EffectDevice{});
    const DeviceId inner = project.stack_devices(from, one, one);
    const DeviceId outer = project.stack_devices(from, two, two);
    const auto layer_of = [&](TrackId track, DeviceId stack) {
        return project.track(track).device<StackDevice>(stack)->layers.front().id;
    };
    const ModulatorId envelope = project.add_envelope(ModulatorOwner(inner));
    const auto heard = [&] {
        std::vector<TrackId> tracks;
        for (const ModulationSource& source : project.gates_into(envelope)) {
            if (const auto* const note = std::get_if<NoteValueSource>(&source)) {
                tracks.push_back(note->track);
            }
        }
        return tracks;
    };
    REQUIRE(heard() == std::vector{from});

    // The Stack it goes into stands behind it.
    project.move_device_to(inner, from, layer_of(from, outer), std::nullopt);
    CHECK(project.track(from).devices.size() == 2);
    CHECK(heard() == std::vector{from});
    CHECK_THROWS_AS(
        project.move_device_to(outer, from, layer_of(from, inner), std::nullopt),
        std::invalid_argument);

    project.move_device_to(outer, to, std::nullopt, std::nullopt);
    CHECK(project.track(from).devices.size() == 1);
    REQUIRE(project.track(to).device(inner) != nullptr);
    CHECK(project.track(to).device(one) != nullptr);
    CHECK(heard() == std::vector{to}); // the notes of where it is now
}

TEST_CASE("A Device has a name of the user's own, or is called what it is", "[engine][DEV-9]")
{
    Project project = empty_project();
    const TrackId track = project.add_audio_track("Track");
    const DeviceId effect = project.add_device(track, EffectDevice{});
    const DeviceId stack = project.stack_devices(track, effect, effect);
    const auto name = [&](DeviceId device) {
        return own_name_of(*project.track(track).device(device));
    };
    CHECK(name(effect).empty());
    project.rename_device(effect, "Warmth");
    CHECK(name(effect) == "Warmth");
    project.rename_device(stack, "Parallel");
    CHECK(name(stack) == "Parallel");
    project.rename_device(effect, "");
    project.rename_device(stack, "");
    CHECK(name(effect).empty());
    CHECK(name(stack) == "Effect Stack");
    CHECK_THROWS_AS(project.rename_device(DeviceId{999}, "Nobody"), std::out_of_range);
}

TEST_CASE("A setting outside its limits is refused when it is added or changed, by name",
          "[engine][TRK-1]")
{
    Project project = empty_project();
    const TrackId track = project.add_midi_track("Notes");
    const auto refused = [&](const Device& device, const std::string& message) {
        INFO("kind " << kind_of(device));
        CHECK_THROWS_WITH(project.add_device(track, device), ContainsSubstring(message));
        CHECK_THROWS_AS(project.add_device(track, device), std::invalid_argument);
        CHECK(project.track(track).devices.empty());
    };
    refused(CvLevelDevice{.level_volts = std::numeric_limits<double>::infinity()},
            "\"level_volts\" must be a finite number");
    refused(CvLevelDevice{.output = ""}, "\"output\" must name a CV output, or none");
    refused(ClockDevice{.pulses_per_quarter = 5},
            "\"pulses_per_quarter\" must be one of 1, 2, 4, 8, 12, 24, 48");
    refused(ClockDevice{.width_ms = 0.0}, "\"width_ms\" must be from 0.1 to 1000");
    refused(PitchGateDevice{.reference_note = 128}, "\"reference_note\" must be from 0 to 127");
    refused(PitchGateDevice{.voices = {}}, "\"voices\" must list 1 to 16");
    refused(PitchGateDevice{.voices = {{.gate = ""}}}, "\"gate\" must name a CV output");
    refused(PluginDevice{}, "\"plugin\" must not be empty");
    refused(EffectDevice{.values = {1.0}}, "\"effect\" must have a value for each of its settings");

    const DeviceId clock = project.add_device(track, ClockDevice{});
    CHECK_THROWS_AS(project.set_device(track, clock, &ClockDevice::width_percent, 100.0),
                    std::invalid_argument);
    CHECK(project.track(track).device<ClockDevice>(clock)->width_percent
          == ClockDevice::default_width_percent);
    // It is there, but it is not of that kind.
    CHECK_THROWS_AS(project.set_device(track, clock, &CvLevelDevice::level_volts, 1.0),
                    std::out_of_range);
}

TEST_CASE("A Device's memory counts the text it holds", "[engine][PRJ-30]")
{
    const std::string name(100, 'n');
    CHECK(extra_bytes_of(CvLevelDevice{.output = name}) > 100);
    CHECK(extra_bytes_of(PluginDevice{.plugin_id = name, .name = name}) > 200);
    CHECK(extra_bytes_of(PitchGateDevice{.voices = {{.pitch = name, .gate = name}}})
          > 200 + sizeof(PitchGateVoiceOutputs));
    CHECK(extra_bytes_of(CvLevelDevice{}) == 0);
    CvLevelDevice named;
    named.own_name = name;
    CHECK(extra_bytes_of(named) > 100);
    CHECK(extra_bytes_of(EffectDevice{}) >= UtilitySetting::count * sizeof(double));
}

TEST_CASE("A document from when each kind of Device had a key of its own still opens",
          "[engine][PRJ-2][TRK-1]")
{
    Project project = empty_project();
    const TrackId midi = project.add_midi_track("Notes");
    const TrackId audio = project.add_audio_track("Audio");
    // Room for the ids the older document uses.
    for (int n = 0; n < 8; ++n) {
        project.remove_device(audio, project.add_device(audio, CvLevelDevice{}));
    }
    const auto with = [&](std::string_view track, const std::string& keys) {
        std::string document = project_document(project);
        const auto at = document.find("\"mixer\"", document.find(track));
        REQUIRE(at != std::string::npos);
        return document.insert(at, keys);
    };
    const std::string on_midi = "\"name\": \"Notes\"";
    const std::string on_audio = "\"name\": \"Audio\"";
    const std::string synth = R"("instrument": {"id": 5, "format": "clap", "plugin": "a.synth", "name": "Synth"}, )";
    const std::string pitch_gate = R"("pitch_gate": {"id": 6, "transpose": 7, "voices": [{"pitch": "A", "gate": null, "velocity": null}]}, )";
    const std::string rest = R"("cv_levels": [{"id": 8, "output": "A", "level_volts": 2.5}], )"
                             R"("clocks": [{"id": 9, "output": null, "pulses_per_quarter": 12}], )"
                             R"("plugin_effects": [{"id": 10, "format": "vst3", "plugin": "a.delay", "name": "Delay", "enabled": false}], )";

    const Project opened = read_project_document(with(on_midi, synth + rest), project.folder());
    const std::vector<Device> expected{
        PluginDevice{.id = DeviceId{5}, .role = PluginRole::instrument,
                     .plugin_id = "a.synth", .name = "Synth"},
        PluginDevice{.id = DeviceId{10}, .format = PluginFormat::vst3,
                     .plugin_id = "a.delay", .name = "Delay", .enabled = false},
        CvLevelDevice{.id = DeviceId{8}, .output = "A", .level_volts = 2.5},
        ClockDevice{.id = DeviceId{9}, .pulses_per_quarter = 12}};
    CHECK(opened.track(midi).devices == expected);
    // Saved again, it has the chain.
    const std::string saved = project_document(opened);
    CHECK(saved.find("\"cv_levels\"") == std::string::npos);
    CHECK(read_project_document(saved, project.folder()).track(midi).devices == expected);

    const Project cv = read_project_document(with(on_midi, pitch_gate), project.folder());
    REQUIRE(cv.track(midi).pitch_gate() != nullptr);
    CHECK(cv.track(midi).pitch_gate()->transpose == 7);

    // Only one in the Instrument position, and none on an Audio Track.
    CHECK_THROWS_AS(read_project_document(with(on_midi, synth + pitch_gate), project.folder()),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(with(on_audio, synth), project.folder()),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(with(on_audio, pitch_gate), project.folder()),
                    ProjectFileError);
}

TEST_CASE("A chain that cannot be is refused, saying where", "[engine][PRJ-2][TRK-1]")
{
    Project project = empty_project();
    const TrackId track = project.add_midi_track("Notes");
    (void)project.add_device(track, PitchGateDevice{});
    (void)project.add_device(track, CvLevelDevice{});
    const std::string good = project_document(project);
    const auto refused = [&](const std::string& from, const std::string& to,
                             const std::string& message) {
        std::string document = good;
        const auto at = document.find(from);
        REQUIRE(at != std::string::npos);
        document.replace(at, from.size(), to);
        CHECK_THROWS_WITH(read_project_document(document, project.folder()),
                          ContainsSubstring("line ") && ContainsSubstring(message));
    };
    refused("\"cv_level\"", "\"tape\"", "there is no kind of device \"tape\"");
    refused("\"cv_level\"", "\"pitch_gate\"", "one Instrument");
    refused("\"kind\": \"midi\"", "\"kind\": \"audio\"", "only a MIDI Track");
    refused("\"reference_note\": 60", "\"reference_note\": 1e300", "from 0 to 127");
    refused("\"voices\": [{\"pitch\": null, \"gate\": null, \"velocity\": null, "
            "\"pressure\": null, \"slide\": null}]",
            "\"voices\": [3]", "lists objects");
}
