// SPDX-License-Identifier: AGPL-3.0-or-later

// Saving and opening the Project document (PRJ-1..5, PRJ-10, PRJ-11).

#include "device_helpers.hpp"
#include "midi_bytes.hpp"
#include "../../engine/src/json.hpp" // a test migration edits the parsed document
#include "finish_tasks.hpp"
#include "wav_writer.hpp"
#include "../support/text_file.hpp"

#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using evenflow::engine::AudioClip;
using evenflow::engine::Colour;
using evenflow::engine::CvLevelDevice;
using evenflow::engine::DecodeCache;
using evenflow::engine::DeviceId;
using evenflow::engine::DurableStep;
using evenflow::engine::LaunchMode;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::MediaServices;
using evenflow::engine::MidiClip;
using evenflow::engine::MidiNote;
using evenflow::engine::NextAction;
using evenflow::engine::NextChoice;
using evenflow::engine::MidiInputSource;
using evenflow::engine::InputMonitor;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::NewerProjectError;
using evenflow::engine::PitchGateDevice;
using evenflow::engine::PitchGateVoiceOutputs;
using evenflow::engine::PluginDevice;
using evenflow::engine::open_project;
using evenflow::engine::open_project_migrating;
using evenflow::engine::Project;
using evenflow::engine::project_document;
using evenflow::engine::project_schema_version;
using evenflow::engine::ClockDevice;
using evenflow::engine::ClockWidthMode;
using evenflow::engine::ProjectFileError;
using evenflow::engine::QuantizationGrid;
using evenflow::engine::read_project_document;
using evenflow::engine::read_project_document_migrating;
using evenflow::engine::save_project;
using evenflow::engine::save_project_as;
using evenflow::engine::StretchMode;
using evenflow::engine::Tempo;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TimeSignature;
using evenflow::engine::TrackId;
using evenflow::engine::TrackKind;
using evenflow::test::Bytes;
using evenflow::test::float_wav_file;
using evenflow::test::read_file;
using evenflow::test::TempFolder;
using evenflow::test::read_text;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace {

constexpr double minus_infinity = -std::numeric_limits<double>::infinity();

fs::path document_in(const fs::path& folder)
{
    return folder / "project.json";
}

// Media services that keep their cache in `cache`, away from the user's.
MediaServices services_in(const TempFolder& cache)
{
    return MediaServices{.cache = std::make_shared<DecodeCache>(cache.path() / "cache"),
                         .worker = nullptr};
}

// A Project with every field away from its default: two Audio Tracks and a
// MIDI Track, Scenes moved so their ids are out of order, and clips that
// share a file.
// A Plugin the scan found that is an audio effect (PLG-1).
evenflow::engine::PluginInfo effect_plugin(std::string id, std::string name)
{
    evenflow::engine::PluginInfo info;
    info.file = "/plugins/" + id + ".clap";
    info.id = std::move(id);
    info.name = std::move(name);
    info.features = {"audio-effect"};
    return info;
}

evenflow::engine::PluginInfo instrument_plugin(std::string id, std::string name)
{
    evenflow::engine::PluginInfo info = effect_plugin(std::move(id), std::move(name));
    info.features = {"instrument"};
    return info;
}

struct FullProject {
    TempFolder sources;
    TempFolder folder;
    TempFolder cache;
    Project project{folder.path(), 3, services_in(cache)};

    FullProject()
    {
        const auto kick = sources.write("kick.wav", float_wav_file(44100, {{0.5f, -0.25f, 0.125f, 0.0f}}));
        const auto pad = sources.write(
            "pad.wav", float_wav_file(48000, {{0.1f, 0.2f, 0.3f}, {-0.1f, -0.2f, -0.3f}}));

        project.set_tempo(Tempo::from_hundredths_of_bpm(13'337));
        project.set_time_signature(TimeSignature{.numerator = 7, .denominator = 8});
        project.set_launch_quantization(
            LaunchQuantization{.grid = QuantizationGrid::quarter_note, .triplet = true});
        project.set_main_volume(-3.5);

        project.rename_scene(0, "Intro");
        project.set_scene_colour(1, Colour{.red = 255, .green = 128, .blue = 0});
        project.set_scene_tempo(1, Tempo::from_hundredths_of_bpm(9'050));
        project.set_scene_time_signature(1, TimeSignature{.numerator = 5, .denominator = 8});
        project.set_scene_tempo(2, Tempo::from_bpm(140.0));
        project.set_scene_next_action(
            1, {.on = true, .a = {.what = NextChoice::other}, .chance = 60, .times = 2});
        (void)project.add_scene("Outro", 1);
        project.move_scene(0, 3);

        const TrackId drums = project.add_audio_track("Drums");
        const TrackId keys = project.add_midi_track("Keys");
        const TrackId pads = project.add_audio_track("Pads");
        project.set_track_colour(drums, Colour{.red = 1, .green = 2, .blue = 3});
        project.set_track_volume(drums, minus_infinity);
        project.set_track_pan(drums, -0.3);
        project.set_track_mute(drums, true);
        project.set_track_solo(pads, true);
        project.set_track_volume(pads, 1.0 / 3.0);
        project.set_track_pan(keys, 1.0);
        project.move_track(pads, 0);

        // CV level devices on an Audio Track and a MIDI Track; the names are
        // the CV outputs the user's settings mark, not the Project's.
        (void)project.add_device(drums, CvLevelDevice{.output = "Pitch \"A\"", .level_volts = 2.5});
        (void)project.add_device(drums, CvLevelDevice{.output = "Mod ü", .level_volts = -10.0});
        (void)project.add_device(keys,
                                 CvLevelDevice{.output = std::nullopt, .level_volts = 1.0 / 3.0});

        // Clock output devices (CV-30), with each setting away from its default.
        {
            const DeviceId clock = project.add_device(drums, ClockDevice{.output = "Clock \"ü\""});
            project.set_device(drums, clock, &ClockDevice::pulses_per_quarter, 24);
            project.set_device(drums, clock, &ClockDevice::width_mode,
                               ClockWidthMode::milliseconds);
            project.set_device(drums, clock, &ClockDevice::width_percent, 1.0 / 3.0 * 100.0);
            project.set_device(drums, clock, &ClockDevice::width_ms, 7.25);
            project.set_device(drums, clock, &ClockDevice::reset_output, "Reset");
            project.set_device(drums, clock, &ClockDevice::reset_width_ms, 12.5);
            project.set_device(drums, clock, &ClockDevice::run_output, "Run");
            (void)project.add_device(keys, ClockDevice{});
        }

        // Plugin effects in chain order (TRK-1), named by format and id; where
        // their files are is the user's settings' (PRJ-5).
        (void)project.add_plugin_effect(drums, effect_plugin("org.example.delay", "Delay \"ü\""));
        (void)project.add_plugin_effect(drums, effect_plugin("org.example.verb", "Verb"));
        (void)project.add_plugin_effect(keys, effect_plugin("org.example.chorus", "Chorus"));

        (void)project.set_instrument(keys, instrument_plugin("org.example.synth", "Synth \"ü\""));

        // The pitch and gate device on a MIDI Track of its own (CV-10).
        const TrackId bass = project.add_midi_track("Bass");
        (void)project.add_device(bass, PitchGateDevice{});
        set_pitch_gate_output(project, bass, &PitchGateVoiceOutputs::pitch, "Pitch \"A\" ü");
        set_pitch_gate_output(project, bass, &PitchGateVoiceOutputs::gate, "Gate");
        set_pitch_gate(project, bass, &PitchGateDevice::reference_note, 36);
        set_pitch_gate(project, bass, &PitchGateDevice::transpose, -7);
        set_pitch_gate(project, bass, &PitchGateDevice::fine_tune_cents, 12.5);
        set_pitch_gate(project, bass, &PitchGateDevice::bend_range, 12.0);
        set_pitch_gate(project, bass, &PitchGateDevice::gate_volts, 8.0);
        set_pitch_gate(project, bass, &PitchGateDevice::retrigger_ms, 0.0);
        set_pitch_gate(project, bass, &PitchGateDevice::velocity_max_volts, 1.0 / 3.0);

        // MIDI clips on the MIDI Track, and where it sends them (TRK-12).
        project.set_track_midi_output(keys, MidiOutputTarget{.port = "Synth \"A\" ü", .channel = 10});
        // What it listens to (TRK-10, TRK-11).
        project.set_track_midi_input(
            keys,
            MidiInputSource{.port = "Keys \"A\" ü", .channel = 10, .monitor = InputMonitor::on});
        (void)project.create_midi_clip(keys, 1);
        project.add_midi_note(project.clip_at(keys, 1),
            MidiNote{.pitch = 60, .start = 0, .length = 20'160, .velocity = 90});
        project.add_midi_note(project.clip_at(keys, 1),
            MidiNote{.pitch = 64, .start = 20'160, .length = 80'640, .velocity = 1});
        project.add_midi_note(project.clip_at(keys, 1),
            MidiNote{.pitch = 127, .start = 100'000, .length = 7, .velocity = 127});
        project.set_midi_clip_length(project.clip_at(keys, 1), 2 * 4 * ticks_per_quarter_note);
        project.set_midi_clip_region(project.clip_at(keys, 1), 10, 300'000);
        project.set_midi_clip_loop(project.clip_at(keys, 1), true, 5'000, 160'000);
        project.set_clip_name(project.clip_at(keys, 1), "riff \"x\"");
        project.set_clip_colour(project.clip_at(keys, 1), Colour{.red = 9, .green = 8, .blue = 7});
        project.set_clip_time_signature(project.clip_at(keys, 1),
            TimeSignature{.numerator = 5, .denominator = 4});
        project.set_clip_launch_quantization(project.clip_at(keys, 1),
            LaunchQuantization{.grid = QuantizationGrid::half_note, .triplet = true});
        project.set_clip_launch_mode(project.clip_at(keys, 1), LaunchMode::toggle);
        project.set_clip_legato(project.clip_at(keys, 1), true);
        project.set_clip_next_action(project.clip_at(keys, 1),
            {.on = true,
             .a = {.what = NextChoice::jump, .scene = project.scenes().at(2).id},
             .b = {.what = NextChoice::other},
             .chance = 35,
             .times = 4});
        project.set_next_actions(false);
        (void)project.create_midi_clip(keys, 3);
        project.set_clip_active(project.clip_at(keys, 3), false);
        project.set_midi_clip_loop(project.clip_at(keys, 3), false);

        project.set_stop_mark(drums, 1, false);
        project.set_stop_mark(keys, 0, false);
        (void)project.import_audio_clip(drums, 0, kick);
        (void)project.import_audio_clip(drums, 2, kick);
        project.set_clip_region(project.clip_at(drums, 2), 1, 3);
        project.set_clip_gain_db(project.clip_at(drums, 2), minus_infinity);
        project.set_clip_declick(project.clip_at(drums, 2), false);
        project.set_clip_active(project.clip_at(drums, 2), false);
        project.set_clip_name(project.clip_at(drums, 2), "kick \"tight\"");
        project.set_clip_colour(project.clip_at(drums, 2),
            Colour{.red = 0, .green = 255, .blue = 16});
        project.set_clip_time_signature(project.clip_at(drums, 2),
            TimeSignature{.numerator = 3, .denominator = 4});
        project.set_clip_launch_quantization(project.clip_at(drums, 2), LaunchQuantization::none());
        project.set_clip_launch_mode(project.clip_at(drums, 2), LaunchMode::gate);
        project.set_clip_legato(project.clip_at(drums, 2), true);
        project.set_clip_next_action(project.clip_at(drums, 2),
            {.a = {.what = NextChoice::stop}, .fixed = true, .length = 12'345});
        project.set_clip_launch_mode(project.clip_at(drums, 0), LaunchMode::repeat);
        (void)project.import_audio_clip(pads, 3, pad);
        project.set_clip_gain_db(project.clip_at(pads, 3), 1.5);
        project.set_clip_region(project.clip_at(pads, 3), 0, std::nullopt);
        project.set_clip_launch_quantization(project.clip_at(pads, 3),
            LaunchQuantization{.grid = QuantizationGrid::eight_bars, .triplet = false});
        // Stretch (AUD-10, AUD-26): three Anchors, a region with a lead-in
        // before the loop, and another clip with a single Anchor.
        project.set_clip_stretch(project.clip_at(pads, 3), true);
        project.set_clip_anchors(project.clip_at(pads, 3), {{.sample = 0, .tick = 0},
                                           {.sample = 1, .tick = 40'000},
                                           {.sample = 3, .tick = 200'000}});
        project.set_clip_tick_region(project.clip_at(pads, 3), 10, 150'000);
        project.set_clip_loop(project.clip_at(pads, 3), true, 20, 5'000);
        project.set_clip_stretch_mode(project.clip_at(pads, 3), StretchMode::high_quality);
        project.set_clip_transpose(project.clip_at(pads, 3), -19);
        project.set_clip_detune_cents(project.clip_at(pads, 3), 12.5);
        project.set_clip_preserve_formants(project.clip_at(pads, 3), true);
        project.set_clip_stretch(project.clip_at(drums, 0), true);
        project.set_clip_anchors(project.clip_at(drums, 0), {{.sample = 1, .tick = 500}});
        project.set_clip_tick_region(project.clip_at(drums, 0), 0, 1'000);
    }
};

void check_same_midi_clip(const MidiClip& a, const MidiClip& b)
{
    CHECK(a.id == b.id);
    CHECK(a.name == b.name);
    CHECK(a.length == b.length);
    CHECK(a.notes == b.notes);
    CHECK(a.start == b.start);
    CHECK(a.end == b.end);
    CHECK(a.loop == b.loop);
    CHECK(a.loop_start == b.loop_start);
    CHECK(a.loop_length == b.loop_length);
    CHECK(a.launch_mode == b.launch_mode);
    CHECK(a.legato == b.legato);
    CHECK(a.next_action == b.next_action);
    CHECK(a.launch_quantization == b.launch_quantization);
    if (a.launch_quantization && b.launch_quantization) {
        CHECK(a.launch_quantization->triplet == b.launch_quantization->triplet);
    }
    CHECK(a.active == b.active);
    CHECK(a.colour == b.colour);
    CHECK(a.time_signature == b.time_signature);
}

void check_same_clip(const AudioClip& a, const AudioClip& b)
{
    CHECK(a.id == b.id);
    CHECK(a.name == b.name);
    CHECK(a.file == b.file);
    CHECK(a.launch_mode == b.launch_mode);
    CHECK(a.legato == b.legato);
    CHECK(a.next_action == b.next_action);
    CHECK(a.launch_quantization == b.launch_quantization);
    if (a.launch_quantization && b.launch_quantization) {
        CHECK(a.launch_quantization->triplet == b.launch_quantization->triplet);
    }
    CHECK(a.start == b.start);
    CHECK(a.end == b.end);
    CHECK(a.stretch == b.stretch);
    CHECK(a.stretch_mode == b.stretch_mode);
    CHECK(a.transpose == b.transpose);
    CHECK(a.detune_cents == b.detune_cents);
    CHECK(a.preserve_formants == b.preserve_formants);
    CHECK(a.anchors == b.anchors);
    CHECK(a.source_tempo == b.source_tempo);
    CHECK(a.start_tick == b.start_tick);
    CHECK(a.end_tick == b.end_tick);
    CHECK(a.loop == b.loop);
    CHECK(a.loop_start == b.loop_start);
    CHECK(a.loop_length == b.loop_length);
    CHECK(a.gain_db == b.gain_db);
    CHECK(a.declick == b.declick);
    CHECK(a.active == b.active);
    CHECK(a.colour == b.colour);
    CHECK(a.time_signature.has_value() == b.time_signature.has_value());
    if (a.time_signature && b.time_signature) {
        CHECK(a.time_signature->numerator == b.time_signature->numerator);
        CHECK(a.time_signature->denominator == b.time_signature->denominator);
    }
    REQUIRE(a.audio != nullptr);
    REQUIRE(b.audio != nullptr);
    CHECK(a.audio->sample_rate() == b.audio->sample_rate());
    REQUIRE(a.audio->channel_count() == b.audio->channel_count());
    for (std::size_t c = 0; c < a.audio->channel_count(); ++c) {
        const auto x = a.audio->channel(c);
        const auto y = b.audio->channel(c);
        CHECK(std::vector<float>(x.begin(), x.end()) == std::vector<float>(y.begin(), y.end()));
    }
    CHECK(b.overview != nullptr);
}

// Every field of the two Projects is the same, apart from where they are kept.
void check_same(const Project& a, const Project& b)
{
    CHECK(a.tempo() == b.tempo());
    CHECK(a.time_signature().numerator == b.time_signature().numerator);
    CHECK(a.time_signature().denominator == b.time_signature().denominator);
    CHECK(a.launch_quantization() == b.launch_quantization());
    CHECK(a.next_actions() == b.next_actions());
    CHECK(a.launch_quantization().triplet == b.launch_quantization().triplet);
    CHECK(a.main_volume_db() == b.main_volume_db());

    REQUIRE(a.scenes().size() == b.scenes().size());
    for (std::size_t n = 0; n < a.scenes().size(); ++n) {
        CHECK(a.scenes()[n].id == b.scenes()[n].id);
        CHECK(a.scenes()[n].name == b.scenes()[n].name);
        CHECK(a.scenes()[n].colour == b.scenes()[n].colour);
        CHECK(a.scenes()[n].next_action == b.scenes()[n].next_action);
    }

    REQUIRE(a.tracks().size() == b.tracks().size());
    for (std::size_t t = 0; t < a.tracks().size(); ++t) {
        const auto& x = a.tracks()[t];
        const auto& y = b.tracks()[t];
        CHECK(x.id == y.id);
        CHECK(x.kind == y.kind);
        CHECK(x.name == y.name);
        CHECK(x.colour == y.colour);
        CHECK(x.mixer == y.mixer);
        CHECK(x.devices == y.devices);
        CHECK(std::signbit(x.mixer.pan) == std::signbit(y.mixer.pan));
        CHECK(x.midi_output == y.midi_output);
        CHECK(x.midi_input == y.midi_input);
        REQUIRE(x.slots.size() == y.slots.size());
        for (std::size_t s = 0; s < x.slots.size(); ++s) {
            CHECK(x.slots[s].stop_mark == y.slots[s].stop_mark);
            REQUIRE(x.slots[s].clip.is_audio() == y.slots[s].clip.is_audio());
            if (x.slots[s].clip.audio()) {
                check_same_clip(*x.slots[s].clip.audio(), *y.slots[s].clip.audio());
            }
            REQUIRE(x.slots[s].clip.is_midi() == y.slots[s].clip.is_midi());
            if (x.slots[s].clip.midi()) {
                check_same_midi_clip(*x.slots[s].clip.midi(), *y.slots[s].clip.midi());
            }
        }
    }
}

// Every key that appears in the document, at any depth.
std::set<std::string> keys_in(std::string_view document)
{
    std::set<std::string> keys;
    std::size_t at = 0;
    while (at < document.size()) {
        if (document[at] != '"') {
            ++at;
            continue;
        }
        // A string: up to the next quote that is not escaped.
        std::string text;
        std::size_t end = at + 1;
        while (end < document.size() && document[end] != '"') {
            if (document[end] == '\\') {
                ++end;
            }
            text += document[end];
            ++end;
        }
        REQUIRE(end < document.size());
        if (end + 1 < document.size() && document[end + 1] == ':') {
            keys.insert(text);
        }
        at = end + 1;
    }
    return keys;
}

} // namespace

TEST_CASE("A Project's tempo is 120 BPM until set", "[engine][TR-4]")
{
    TempFolder folder;
    Project project(folder.path());
    CHECK(project.tempo() == Tempo{});
    project.set_tempo(Tempo::from_bpm(98.76));
    CHECK(project.tempo().hundredths_of_bpm() == 9'876);
}

TEST_CASE("The document has one fixed layout: stable keys, one Scene per line",
          "[engine][PRJ-3][PRJ-2][PRJ-4]")
{
    TempFolder sources;
    TempFolder folder;
    TempFolder cache;
    const auto kick = sources.write("kick.wav", float_wav_file(44100, {{0.5f, -0.25f}}));
    Project project(folder.path(), 2, services_in(cache));
    project.rename_scene(1, "Verse");
    project.set_scene_colour(1, Colour{.red = 255, .green = 128, .blue = 0});
    const TrackId audio = project.add_audio_track("Audio 1");
    (void)project.import_audio_clip(audio, 0, kick);
    (void)project.add_midi_track("MIDI");

    CHECK(project_document(project) == R"({
  "format": "evenflow-project",
  "schema_version": 1,
  "ticks_per_quarter_note": 80640,
  "next_id": 6,
  "tempo": 120,
  "time_signature": {"numerator": 4, "denominator": 4},
  "launch_quantization": {"grid": "one_bar", "triplet": false},
  "main": {"volume_db": 0},
  "scenes": [
    {"id": 1, "name": "", "colour": null},
    {"id": 2, "name": "Verse", "colour": "#ff8000"}
  ],
  "tracks": [
    {
      "id": 3,
      "kind": "audio",
      "name": "Audio 1",
      "colour": null,
      "mixer": {"volume_db": 0, "pan": 0, "mute": false, "solo": false},
      "clips": [
        {
          "id": 4,
          "scene": 1,
          "name": "kick",
          "file": "media/kick.wav",
          "start": 0,
          "end": null,
          "gain_db": 0,
          "declick": true,
          "active": true,
          "colour": null,
          "time_signature": null,
          "launch_quantization": null,
          "stretch": false,
          "stretch_mode": "repitch",
          "transpose": 0,
          "detune_cents": 0,
          "preserve_formants": false,
          "source_tempo": 120,
          "anchors": [],
          "start_tick": 0,
          "end_tick": null,
          "loop": false,
          "loop_start": null,
          "loop_length": null
        }
      ]
    },
    {
      "id": 5,
      "kind": "midi",
      "name": "MIDI",
      "colour": null,
      "mixer": {"volume_db": 0, "pan": 0, "mute": false, "solo": false},
      "clips": []
    }
  ]
}
)");
}

TEST_CASE("Anchors and a clip's loop are saved, one Anchor to a line", "[engine][PRJ-3][AUD-26]")
{
    FullProject full;
    const std::string document = project_document(full.project);
    CHECK_THAT(document, ContainsSubstring("\"stretch\": true,"));
    CHECK_THAT(document, ContainsSubstring("          \"anchors\": [\n"
                                           "            {\"sample\": 0, \"tick\": 0},\n"
                                           "            {\"sample\": 1, \"tick\": 40000},\n"
                                           "            {\"sample\": 3, \"tick\": 200000}\n"
                                           "          ],\n"
                                           "          \"start_tick\": 10,\n"
                                           "          \"end_tick\": 150000,\n"
                                           "          \"loop\": true,\n"
                                           "          \"loop_start\": 20,\n"
                                           "          \"loop_length\": 5000\n"));
    save_project(full.project);
    TempFolder cache;
    const Project opened = open_project(full.folder.path(), services_in(cache));
    const AudioClip& pad = *opened.tracks()[0].slots[3].clip.audio();
    CHECK(pad.anchors.size() == 3);
    CHECK(pad.loop);
    CHECK(pad.loop_start == 20);
    CHECK(pad.loop_length == 5000);
}

TEST_CASE("A clip's Stretch mode is saved and opened", "[engine][PRJ-3][AUD-30]")
{
    FullProject full;
    const std::string document = project_document(full.project);
    CHECK_THAT(document, ContainsSubstring("\"stretch_mode\": \"high_quality\","));
    CHECK_THAT(document, ContainsSubstring("\"stretch_mode\": \"repitch\","));
    save_project(full.project);
    TempFolder cache;
    const Project opened = open_project(full.folder.path(), services_in(cache));
    CHECK(opened.tracks()[0].slots[3].clip.audio()->stretch_mode == StretchMode::high_quality);
    CHECK(opened.tracks()[1].slots[0].clip.audio()->stretch_mode == StretchMode::repitch);

    // Any other mode is refused, saying where.
    std::string unknown = document;
    const std::string from = "\"stretch_mode\": \"high_quality\"";
    unknown.replace(unknown.find(from), from.size(), "\"stretch_mode\": \"tape\"");
    try {
        (void)read_project_document(unknown, full.folder.path(), services_in(cache));
        FAIL("read");
    } catch (const ProjectFileError& error) {
        CHECK_THAT(std::string(error.what()), ContainsSubstring("stretch_mode"));
    }
}

TEST_CASE("A clip's transpose, detune and formant setting are saved, and an older document "
          "without them opens untransposed",
          "[engine][PRJ-3][AUD-43]")
{
    FullProject full;
    const std::string document = project_document(full.project);
    CHECK_THAT(document, ContainsSubstring("\"transpose\": -19,"));
    CHECK_THAT(document, ContainsSubstring("\"detune_cents\": 12.5,"));
    CHECK_THAT(document, ContainsSubstring("\"preserve_formants\": true,"));
    save_project(full.project);
    TempFolder cache;
    const Project opened = open_project(full.folder.path(), services_in(cache));
    const AudioClip& pad = *opened.tracks()[0].slots[3].clip.audio();
    CHECK(pad.transpose == -19);
    CHECK(pad.detune_cents == 12.5);
    CHECK(pad.preserve_formants);
    const AudioClip& untouched = *opened.tracks()[1].slots[0].clip.audio();
    CHECK(untouched.transpose == 0);
    CHECK(untouched.detune_cents == 0.0);
    CHECK_FALSE(untouched.preserve_formants);

    // A document from before these keys: every key of the three removed.
    std::string older = document;
    for (const std::string key : {"transpose", "detune_cents", "preserve_formants"}) {
        for (std::size_t at = older.find("\"" + key + "\":"); at != std::string::npos;
             at = older.find("\"" + key + "\":")) {
            older.erase(older.rfind('\n', at) + 1, older.find('\n', at) - older.rfind('\n', at));
        }
    }
    REQUIRE_THAT(older, !ContainsSubstring("detune_cents"));
    const Project from_older = read_project_document(older, full.folder.path(), services_in(cache));
    CHECK(from_older.tracks()[0].slots[3].clip.audio()->transpose == 0);
    CHECK(from_older.tracks()[0].slots[3].clip.audio()->detune_cents == 0.0);

    // Out of range or fractional values are refused, saying which.
    for (const auto& [from, to] : {std::pair<std::string, std::string>{"\"transpose\": -19", "\"transpose\": 49"},
                                   {"\"transpose\": -19", "\"transpose\": 1.5"},
                                   {"\"detune_cents\": 12.5", "\"detune_cents\": 51"}}) {
        std::string bad = document;
        bad.replace(bad.find(from), from.size(), to);
        try {
            (void)read_project_document(bad, full.folder.path(), services_in(cache));
            FAIL("read " << to);
        } catch (const ProjectFileError& error) {
            CHECK_THAT(std::string(error.what()), ContainsSubstring(to.substr(1, to.find('"', 1) - 1)));
        }
    }
}

TEST_CASE("A document with Anchors outside the file opens offline, and one with a loop on "
          "an unstretched clip or Anchors out of order is refused",
          "[engine][PRJ-2][AUD-12][AUD-21]")
{
    FullProject full;
    save_project(full.project);
    const std::string document = project_document(full.project);
    const auto changed = [&](const std::string& from, const std::string& to) {
        std::string copy = document;
        const auto at = copy.find(from);
        REQUIRE(at != std::string::npos);
        return copy.replace(at, from.size(), to);
    };
    TempFolder cache;
    // An Anchor past the end of the file is not a wrong document but another
    // file: the clip opens offline, not matching (AUD-50).
    {
        const Project opened = read_project_document(
            changed("{\"sample\": 3, \"tick\": 200000}", "{\"sample\": 4, \"tick\": 200000}"),
            full.folder.path(), services_in(cache));
        std::size_t mismatched = 0;
        for (const auto& track : opened.tracks()) {
            for (const auto& slot : track.slots) {
                mismatched += slot.clip.audio() && slot.clip.audio()->fault
                              && slot.clip.audio()->fault->kind == evenflow::engine::MediaFault::Kind::mismatched;
            }
        }
        CHECK(mismatched > 0);
    }
    CHECK_THROWS_AS(read_project_document(changed("{\"sample\": 3, \"tick\": 200000}",
                                                  "{\"sample\": 3, \"tick\": 20000}"),
                                          full.folder.path(), services_in(cache)),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(changed("\"stretch\": true,", "\"stretch\": false,"),
                                          full.folder.path(), services_in(cache)),
                    ProjectFileError);
}

TEST_CASE("CV level devices are saved with their track, one per line (CV-20, PRJ-3)",
          "[engine][CV-20][CV-21][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.add_device(midi, CvLevelDevice{.output = "Pitch", .level_volts = 2.5});
    (void)project.add_device(midi, CvLevelDevice{});
    const std::string document = project_document(project);

    // A track without devices has no key for them.
    CHECK_THAT(document, ContainsSubstring(R"("name": "Audio",)"));
    CHECK_THAT(document, ContainsSubstring(R"(      "chain": [
        {"id": 3, "kind": "cv_level", "output": "Pitch", "level_volts": 2.5},
        {"id": 4, "kind": "cv_level", "output": null, "level_volts": 0}
      ],
      "clips": []
    })"));
    CHECK(document.find("\"chain\"") == document.rfind("\"chain\""));

    const Project opened = read_project_document(document, folder.path());
    check_same(project, opened);
    CHECK(opened.track(audio).devices_of<CvLevelDevice>().empty());
    REQUIRE(opened.track(midi).devices_of<CvLevelDevice>().size() == 2);
    CHECK(project_document(opened) == document);
    // Ids carry on past the devices'.
    Project again = read_project_document(document, folder.path());
    CHECK(again.add_device(midi, CvLevelDevice{}) == project.add_device(midi, CvLevelDevice{}));
}

TEST_CASE("Clock output devices are saved with their track, and a document without them opens",
          "[engine][CV-30][CV-31][PRJ-3][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");
    CHECK(project_document(project).find("chain") == std::string::npos);
    const DeviceId device = project.add_device(midi, ClockDevice{.output = "Clock"});
    project.set_device(midi, device, &ClockDevice::pulses_per_quarter, 12);
    project.set_device(midi, device, &ClockDevice::width_mode, ClockWidthMode::milliseconds);
    project.set_device(midi, device, &ClockDevice::reset_output, "Reset");
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("chain": [
        {"id": 3, "kind": "clock", "output": "Clock", "pulses_per_quarter": 12, "width_mode": "milliseconds", "width_percent": 50, "width_ms": 5, "reset_output": "Reset", "reset_width_ms": 10, "run_output": null}
      ],)"));
    CHECK(document.find("\"chain\"") == document.rfind("\"chain\""));

    const Project opened = read_project_document(document, folder.path());
    check_same(project, opened);
    CHECK(opened.track(audio).devices_of<ClockDevice>().empty());
    REQUIRE(opened.track(midi).devices_of<ClockDevice>().size() == 1);
    CHECK(opened.track(midi).devices_of<ClockDevice>()[0]->id == device);
    CHECK(project_document(opened) == document);

    // Every setting but the id may be left out: the defaults.
    std::string sparse = document;
    const auto from = sparse.find("{\"id\": 3, \"kind\"");
    const auto to = sparse.find("}", from);
    REQUIRE(from != std::string::npos);
    sparse.replace(from, to + 1 - from, "{\"id\": 3, \"kind\": \"clock\"}");
    const Project defaults = read_project_document(sparse, folder.path());
    ClockDevice expected;
    expected.id = device;
    CHECK(*defaults.track(midi).devices_of<ClockDevice>().at(0) == expected);

    const auto refused = [&](std::string_view what, std::string_view to_what) {
        std::string text = document;
        const auto at = text.find(what);
        REQUIRE(at != std::string::npos);
        text.replace(at, what.size(), to_what);
        return read_project_document(text, folder.path());
    };
    CHECK_THROWS_AS(refused("\"pulses_per_quarter\": 12", "\"pulses_per_quarter\": 5"),
                    ProjectFileError);
    CHECK_THROWS_AS(refused("\"width_mode\": \"milliseconds\"", "\"width_mode\": \"fast\""),
                    ProjectFileError);
    CHECK_THROWS_AS(refused("\"width_percent\": 50", "\"width_percent\": 100"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"width_ms\": 5", "\"width_ms\": 0"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"output\": \"Clock\"", "\"output\": \"\""), ProjectFileError);
}

TEST_CASE("The pitch and gate device is saved with its track, on one line (CV-10, PRJ-3)",
          "[engine][CV-10][CV-11][CV-12][CV-13][CV-14][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");
    const DeviceId device = project.add_device(midi, PitchGateDevice{});
    set_pitch_gate_output(project, midi, &PitchGateVoiceOutputs::pitch, "Pitch");
    set_pitch_gate_output(project, midi, &PitchGateVoiceOutputs::velocity, "Vel");
    set_pitch_gate(project, midi, &PitchGateDevice::transpose, -12);
    const std::string document = project_document(project);

    CHECK_THAT(document,
               ContainsSubstring(R"(      "chain": [
        {"id": 3, "kind": "pitch_gate", "reference_note": 60, "transpose": -12, "fine_tune_cents": 0, "bend_range": 2, "gate_volts": 5, "retrigger_ms": 2, "velocity_max_volts": 5, "allocation": "rotate", "voices": [{"pitch": "Pitch", "gate": null, "velocity": "Vel", "pressure": null, "slide": null}], "input_gain_db": 0, "input_time_ms": 0}
      ],
)"));
    CHECK(document.find("\"chain\"") == document.rfind("\"chain\""));

    Project opened = read_project_document(document, folder.path());
    check_same(project, opened);
    CHECK(opened.track(audio).pitch_gate() == nullptr);
    REQUIRE(opened.track(midi).pitch_gate() != nullptr);
    CHECK(opened.track(midi).pitch_gate()->id == device);
    CHECK(opened.track(midi).pitch_gate()->transpose == -12);
    CHECK(project_document(opened) == document);
    // Ids carry on past the device's.
    CHECK(opened.add_device(midi, CvLevelDevice{}) == project.add_device(midi, CvLevelDevice{}));
}

TEST_CASE("The pitch table a voice uses is saved by its name", "[engine][TUN-10][PRJ-5]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.add_device(midi, PitchGateDevice{});
    CHECK(project_document(project).find("pitch_table") == std::string::npos);
    set_pitch_gate(project, midi, &PitchGateDevice::voices,
                   std::vector<PitchGateVoiceOutputs>{{.pitch = "Pitch", .pitch_table = "Osc"}});
    std::string document = project_document(project);
    const std::string named = "\"pitch_table\": \"Osc\"";
    REQUIRE(document.find(named) != std::string::npos);
    check_same(project, read_project_document(document, folder.path()));
    document.replace(document.find(named), named.size(), "\"pitch_table\": \"\"");
    CHECK_THROWS_AS(read_project_document(document, folder.path()), ProjectFileError);
}

TEST_CASE("A document without a pitch and gate device, or with its settings left out, opens",
          "[engine][CV-10][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId midi = project.add_midi_track("Notes");
    CHECK(project_document(project).find("pitch_gate") == std::string::npos);
    CHECK(read_project_document(project_document(project),
                                folder.path()).track(midi).devices.empty());

    // Only the id: every setting is its default, with one voice and no outputs.
    (void)project.add_device(midi, PitchGateDevice{});
    std::string document = project_document(project);
    const auto from = document.find("{\"id\": 2, \"kind\"");
    REQUIRE(from != std::string::npos);
    const auto to = document.find('\n', from);
    REQUIRE(to != std::string::npos);
    document.replace(from, to - from, "{\"id\": 2, \"kind\": \"pitch_gate\"}");
    const Project opened = read_project_document(document, folder.path());
    REQUIRE(opened.track(midi).pitch_gate() != nullptr);
    CHECK(opened.track(midi).devices == project.track(midi).devices);
}

TEST_CASE("A broken pitch and gate device is refused, saying where", "[engine][CV-10][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId midi = project.add_midi_track("Notes");
    (void)project.add_device(midi, PitchGateDevice{});
    set_pitch_gate_output(project, midi, &PitchGateVoiceOutputs::pitch, "Pitch");
    const std::string good = project_document(project);
    CHECK_NOTHROW((void)read_project_document(good, folder.path()));

    const auto refused = [&](std::string_view from, std::string_view to) {
        std::string text = good;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        return read_project_document(text, folder.path());
    };
    CHECK_THROWS_AS(refused("\"reference_note\": 60", "\"reference_note\": 128"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"reference_note\": 60", "\"reference_note\": \"C4\""), ProjectFileError);
    CHECK_THROWS_AS(refused("\"transpose\": 0", "\"transpose\": 49"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"transpose\": 0", "\"transpose\": 1.5"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"fine_tune_cents\": 0", "\"fine_tune_cents\": -101"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"bend_range\": 2", "\"bend_range\": 49"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"gate_volts\": 5", "\"gate_volts\": 0.5"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"gate_volts\": 5", "\"gate_volts\": 11"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"retrigger_ms\": 2", "\"retrigger_ms\": -1"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"velocity_max_volts\": 5", "\"velocity_max_volts\": 0"), ProjectFileError);
    CHECK_THROWS_AS(refused("\"pitch\": \"Pitch\"", "\"pitch\": \"\""), ProjectFileError);
    CHECK_THROWS_AS(refused("\"pitch\": \"Pitch\"", "\"pitch\": 7"), ProjectFileError);
    // One of the allocations, and 1 to 16 voices.
    CHECK_THROWS_AS(refused("\"allocation\": \"rotate\"", "\"allocation\": \"random\""),
                    ProjectFileError);
    std::string sixteen_more = "\"voices\": [{";
    for (int n = 0; n < 16; ++n) {
        sixteen_more += "}, {";
    }
    CHECK_THROWS_AS(refused("\"voices\": [{", sixteen_more), ProjectFileError);
    CHECK_THROWS_AS(refused("\"voices\": [{\"pitch\": \"Pitch\", \"gate\": null, \"velocity\": null, "
                            "\"pressure\": null, \"slide\": null}]",
                            "\"voices\": []"),
                    ProjectFileError);
    // An id of its own.
    CHECK_THROWS_AS(refused("{\"id\": 2, \"kind\"", "{\"id\": 1, \"kind\""),
                    ProjectFileError);
    // Not on an Audio Track.
    CHECK_THROWS_AS(refused("\"kind\": \"midi\"", "\"kind\": \"audio\""), ProjectFileError);
}

TEST_CASE("Plugin effects are saved with their track, one per line (PLG-11, PRJ-3)",
          "[engine][PLG-11][TRK-1][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId other = project.add_audio_track("Other");
    (void)project.add_plugin_effect(audio, effect_plugin("org.example.delay", "Delay"));
    (void)project.add_plugin_effect(audio, effect_plugin("org.example.verb", "Big \"Verb\""));
    const std::string document = project_document(project);

    CHECK_THAT(document, ContainsSubstring(R"(      "chain": [
        {"id": 3, "kind": "plugin", "role": "effect", "format": "clap", "plugin": "org.example.delay", "name": "Delay"},
        {"id": 4, "kind": "plugin", "role": "effect", "format": "clap", "plugin": "org.example.verb", "name": "Big \"Verb\""}
      ],
      "clips": []
    })"));
    // A track without them has no key for them.
    CHECK(document.find("\"chain\"") == document.rfind("\"chain\""));

    const Project opened = read_project_document(document, folder.path());
    check_same(project, opened);
    CHECK(opened.track(other).effects().empty());
    CHECK(project_document(opened) == document);
    // Ids carry on past the effects'.
    Project again = read_project_document(document, folder.path());
    CHECK(again.add_plugin_effect(other, effect_plugin("a.b", "C")) ==
          project.add_plugin_effect(other, effect_plugin("a.b", "C")));
}

TEST_CASE("A switched-off plugin is saved with its flag, and one that is on has none (TRK-3)",
          "[engine][TRK-3][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId midi = project.add_midi_track("Notes");
    const auto synth = project.set_instrument(midi, instrument_plugin("org.example.synth", "Synth"));
    const auto delay = project.add_plugin_effect(midi, effect_plugin("org.example.delay", "Delay"));
    (void)project.add_plugin_effect(midi, effect_plugin("org.example.verb", "Verb"));
    const std::string all_on = project_document(project);
    CHECK(all_on.find("enabled") == std::string::npos);

    project.set_device(midi, synth, &PluginDevice::enabled, false);
    project.set_device(midi, delay, &PluginDevice::enabled, false);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("name": "Synth", "enabled": false})"));
    CHECK_THAT(document, ContainsSubstring(R"("name": "Delay", "enabled": false})"));
    CHECK_THAT(document, ContainsSubstring(R"("name": "Verb"})"));

    const Project opened = read_project_document(document, folder.path());
    CHECK_FALSE(opened.track(midi).instrument()->enabled);
    CHECK_FALSE(opened.track(midi).effects()[0]->enabled);
    CHECK(opened.track(midi).effects()[1]->enabled);
    CHECK(project_document(opened) == document);
    // A file written before the flag existed reads as on, at the same schema version.
    const Project older = read_project_document(all_on, folder.path());
    CHECK(older.track(midi).instrument()->enabled);
    CHECK(older.track(midi).effects()[0]->enabled);
    // A flag that is not a boolean is refused.
    std::string broken = document;
    broken.replace(broken.find("\"enabled\": false"), 17, "\"enabled\": 3");
    CHECK_THROWS_AS(read_project_document(broken, folder.path()), ProjectFileError);
}

TEST_CASE("A MIDI Track's Instrument is saved with it", "[engine][PLG-4][TRK-1][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId midi = project.add_midi_track("Notes");
    const TrackId other = project.add_midi_track("Other");
    (void)project.set_instrument(midi, instrument_plugin("org.example.synth", "Big \"Synth\""));
    (void)project.add_plugin_effect(midi, effect_plugin("org.example.verb", "Verb"));
    const std::string document = project_document(project);

    CHECK_THAT(document, ContainsSubstring(R"(      "chain": [
        {"id": 3, "kind": "plugin", "role": "instrument", "format": "clap", "plugin": "org.example.synth", "name": "Big \"Synth\""},
        {"id": 4, "kind": "plugin", "role": "effect", )"));
    // A track without one has no key for it.
    CHECK(document.find("\"chain\"") == document.rfind("\"chain\""));

    const Project opened = read_project_document(document, folder.path());
    check_same(project, opened);
    CHECK(opened.track(other).instrument() == nullptr);
    CHECK(project_document(opened) == document);
}

TEST_CASE("A VST3 plugin is saved with its format, apart from a CLAP plugin of the same id",
          "[engine][PLG-1][PLG-4][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId midi = project.add_midi_track("Notes");
    evenflow::engine::PluginInfo synth = instrument_plugin("ABCDEF0123456789ABCDEF0123456789", "Synth");
    synth.format = evenflow::engine::PluginFormat::vst3;
    synth.features = {"Instrument", "Synth"};
    evenflow::engine::PluginInfo vst3_delay = effect_plugin("org.example.delay", "Delay");
    vst3_delay.format = evenflow::engine::PluginFormat::vst3;
    vst3_delay.features = {"Fx", "Delay"};
    (void)project.set_instrument(midi, synth);
    (void)project.add_plugin_effect(midi, vst3_delay);
    (void)project.add_plugin_effect(midi, effect_plugin("org.example.delay", "Delay"));
    const std::string document = project_document(project);

    CHECK_THAT(document, ContainsSubstring(
                             R"({"id": 2, "kind": "plugin", "role": "instrument", "format": "vst3", "plugin": "ABCDEF0123456789ABCDEF0123456789", "name": "Synth"})"));
    CHECK_THAT(document, ContainsSubstring(R"({"id": 3, "kind": "plugin", "role": "effect", "format": "vst3", "plugin": "org.example.delay")"));
    CHECK_THAT(document, ContainsSubstring(R"({"id": 4, "kind": "plugin", "role": "effect", "format": "clap", "plugin": "org.example.delay")"));

    const Project opened = read_project_document(document, folder.path());
    check_same(project, opened);
    CHECK(opened.track(midi).instrument()->format == evenflow::engine::PluginFormat::vst3);
    CHECK(opened.track(midi).effects()[0]->format == evenflow::engine::PluginFormat::vst3);
    CHECK(opened.track(midi).effects()[1]->format == evenflow::engine::PluginFormat::clap);
    CHECK(project_document(opened) == document);
}

TEST_CASE("A document with an Instrument where none can be, or a broken one, is refused",
          "[engine][PLG-4][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_midi_track("Notes");
    (void)project.set_instrument(track, instrument_plugin("org.example.synth", "Synth"));
    const std::string good = project_document(project);
    CHECK_NOTHROW((void)read_project_document(good, folder.path()));
    const auto changed = [&](std::string_view from, std::string_view to) {
        std::string text = good;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        return text;
    };
    // On an Audio Track.
    CHECK_THROWS_AS(read_project_document(changed(R"("kind": "midi")", R"("kind": "audio")"),
                                          folder.path()),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(
                        changed(R"("plugin": "org.example.synth")", R"("plugin": "")"),
                        folder.path()),
                    ProjectFileError);
    // An id used twice.
    CHECK_THROWS_AS(read_project_document(
                        changed(R"({"id": 2, "kind": "plugin")", R"({"id": 1, "kind": "plugin")"),
                        folder.path()),
                    ProjectFileError);
}

TEST_CASE("A document with a broken plugin effect is refused", "[engine][PLG-11][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Audio");
    (void)project.add_plugin_effect(track, effect_plugin("org.example.delay", "Delay"));
    const std::string good = project_document(project);
    CHECK_NOTHROW((void)read_project_document(good, folder.path()));
    const auto changed = [&](std::string_view from, std::string_view to) {
        std::string text = good;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        return text;
    };
    CHECK_THROWS_AS(read_project_document(changed(R"("format": "clap")", R"("format": "vst2")"),
                                          folder.path()),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(
                        changed(R"("plugin": "org.example.delay")", R"("plugin": "")"),
                        folder.path()),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(changed(R"("name": "Delay")", R"("name": 3)"),
                                          folder.path()),
                    ProjectFileError);
}

TEST_CASE("A document without CV level devices opens as it always did",
          "[engine][CV-20][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 1);
    (void)project.add_audio_track("Audio");
    const std::string document = project_document(project);
    CHECK(document.find("chain") == std::string::npos);
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.tracks()[0].devices_of<CvLevelDevice>().empty());
}

TEST_CASE("A document with a broken CV level device is refused, saying where",
          "[engine][CV-20][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId track = project.add_audio_track("Audio");
    (void)project.add_device(track, CvLevelDevice{.output = "Pitch", .level_volts = 2.5});
    const std::string good = project_document(project);
    CHECK_NOTHROW((void)read_project_document(good, folder.path()));

    const auto changed = [&](std::string_view from, std::string_view to) {
        std::string text = good;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        return text;
    };
    CHECK_THROWS_AS(read_project_document(changed("\"level_volts\": 2.5", "\"level_volts\": \"loud\""),
                                          folder.path()),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(changed("\"level_volts\": 2.5", "\"level_volts\": 1e999"),
                                          folder.path()),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(changed("\"output\": \"Pitch\"", "\"output\": \"\""),
                                          folder.path()),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(changed("\"output\": \"Pitch\"", "\"output\": 7"),
                                          folder.path()),
                    ProjectFileError);
    // An id of its own, below next_id and not used twice.
    CHECK_THROWS_AS(read_project_document(changed("{\"id\": 2,", "{\"id\": 1,"), folder.path()),
                    ProjectFileError);
    CHECK_THROWS_AS(read_project_document(changed("\"chain\": [", "\"chain\": 4, \"x\": ["),
                                          folder.path()),
                    ProjectFileError);
}

TEST_CASE("Saving makes the Project folder: the document, media, state and autosave",
          "[engine][PRJ-1]")
{
    TempFolder parent;
    const fs::path folder = parent.path() / "Song";
    Project project(folder);
    (void)project.add_audio_track("Audio 1");

    save_project(project);

    CHECK(fs::is_regular_file(document_in(folder)));
    CHECK(fs::is_directory(folder / "media"));
    CHECK(fs::is_directory(folder / "state"));
    CHECK(fs::is_directory(folder / "autosave"));
    CHECK(read_text(document_in(folder)) == project_document(project));
    // Nothing is left under a temporary name.
    std::size_t entries = 0;
    for ([[maybe_unused]] const auto& entry : fs::directory_iterator(folder)) {
        ++entries;
    }
    CHECK(entries == 4);
}

TEST_CASE("Saving an unchanged Project produces an identical file", "[engine][PRJ-3]")
{
    FullProject full;
    save_project(full.project);
    const Bytes first = read_file(document_in(full.folder.path()));

    save_project(full.project);
    CHECK(read_file(document_in(full.folder.path())) == first);

    // Opened and saved again, unchanged, it is still the same file.
    TempFolder cache;
    const Project opened = open_project(full.folder.path(), services_in(cache));
    save_project(opened);
    CHECK(read_file(document_in(full.folder.path())) == first);
}

TEST_CASE("The document uses \\n line endings and ends with one", "[engine][PRJ-3]")
{
    FullProject full;
    save_project(full.project);
    const std::string text = read_text(document_in(full.folder.path()));
    CHECK(text.find('\r') == std::string::npos);
    REQUIRE_FALSE(text.empty());
    CHECK(text.back() == '\n');
    CHECK(text[text.size() - 2] == '}');
}

TEST_CASE("Open then save round-trips every field", "[engine][PRJ-3][PRJ-2][GRID-20]")
{
    FullProject full;
    save_project(full.project);

    TempFolder cache;
    Project opened = open_project(full.folder.path(), services_in(cache));

    CHECK(opened.folder() == full.folder.path());
    check_same(full.project, opened);
    CHECK(project_document(opened) == project_document(full.project));

    SECTION("clips of one file share its audio, as after an import")
    {
        const auto& drums = opened.tracks()[1];
        REQUIRE(drums.name == "Drums");
        REQUIRE(drums.slots[0].clip.is_audio());
        REQUIRE(drums.slots[2].clip.is_audio());
        CHECK(drums.slots[0].clip.audio()->audio == drums.slots[2].clip.audio()->audio);
        CHECK(drums.slots[0].clip.audio()->overview == drums.slots[2].clip.audio()->overview);
    }

    SECTION("ids carry on from where they were: new ones never collide")
    {
        CHECK(opened.add_audio_track("New") == full.project.add_audio_track("New"));
    }
}

TEST_CASE("Numbers read back exactly", "[engine][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path());
    const std::vector<double> volumes = {0.1,
                                         1.0 / 3.0,
                                         -5.000000000000001,
                                         5.999999999999999,
                                         1e-300,
                                         std::numeric_limits<double>::denorm_min(),
                                         -std::numeric_limits<double>::max(),
                                         -0.0,
                                         minus_infinity};
    std::vector<TrackId> tracks;
    for (const double volume : volumes) {
        tracks.push_back(project.add_audio_track("T"));
        project.set_track_volume(tracks.back(), volume);
        project.set_track_pan(tracks.back(), volume > -1.0 && volume < 1.0 ? -volume : -0.0);
    }

    const Project opened = read_project_document(project_document(project), folder.path());

    for (std::size_t n = 0; n < volumes.size(); ++n) {
        const auto& mixer = opened.track(tracks[n]).mixer;
        CHECK(mixer.volume_db == volumes[n]);
        CHECK(std::signbit(mixer.volume_db) == std::signbit(volumes[n]));
        CHECK(mixer.pan == project.track(tracks[n]).mixer.pan);
        CHECK(std::signbit(mixer.pan) == std::signbit(project.track(tracks[n]).mixer.pan));
    }
    CHECK(project_document(opened) == project_document(project));
}

TEST_CASE("Tempos keep every hundredth of a BPM", "[engine][PRJ-3][TR-4]")
{
    TempFolder folder;
    for (const std::int32_t hundredths : {2'000, 2'001, 12'000, 12'050, 13'337, 99'900}) {
        Project project(folder.path());
        project.set_tempo(Tempo::from_hundredths_of_bpm(hundredths));
        const Project opened = read_project_document(project_document(project), folder.path());
        CHECK(opened.tempo().hundredths_of_bpm() == hundredths);
    }
}

TEST_CASE("Names keep quotes, control characters and any Unicode", "[engine][PRJ-3]")
{
    TempFolder sources;
    TempFolder folder;
    TempFolder cache;
    const std::string name = "say \"hi\" \\ back\nslash\ttab \x01 Ünïcødé 🎹 /";
    const auto file = sources.write("Grüße 🎹.wav", float_wav_file(44100, {{0.5f}}));
    Project project(folder.path(), 2, services_in(cache));
    const TrackId track = project.add_audio_track(name);
    project.rename_scene(0, name);
    (void)project.import_audio_clip(track, 1, file);
    project.set_clip_name(project.clip_at(track, 1), name);
    save_project(project);

    const std::string text = read_text(document_in(folder.path()));
    // Every line holds one value: escaped newlines never split one.
    CHECK(text.find("\\n") != std::string::npos);
    CHECK(text.find("\\u0001") != std::string::npos);

    const Project opened = open_project(folder.path(), services_in(cache));
    CHECK(opened.tracks()[0].name == name);
    CHECK(opened.scenes()[0].name == name);
    REQUIRE(opened.tracks()[0].slots[1].clip.is_audio());
    CHECK(opened.tracks()[0].slots[1].clip->name == name);
    CHECK(opened.tracks()[0].slots[1].clip.audio()->file == project.tracks()[0].slots[1].clip.audio()->file);
}

TEST_CASE("Device settings and calibration are never written into the Project",
          "[engine][PRJ-5][CV-3]")
{
    FullProject full;
    const std::string document = project_document(full.project);

    // Every key the document may hold; a new one must be a Project setting.
    const std::set<std::string> allowed = {
        "format", "schema_version", "ticks_per_quarter_note", "next_id", "tempo", "tempo_from", "tempo_sure",
        "time_signature", "numerator", "denominator", "launch_quantization", "grid",
        "triplet", "main", "volume_db", "scenes", "id", "name", "colour", "tracks",
        "kind", "mixer", "pan", "mute", "solo", "clips", "scene", "file", "start",
        "end", "gain_db", "declick", "active", "stretch", "stretch_mode", "transpose", "detune_cents", "preserve_formants", "source_tempo",
        "anchors", "sample", "tick", "start_tick", "end_tick", "loop", "loop_start",
        "loop_length", "chain", "output", "level_volts", "midi_output", "midi_input", "monitor", "port",
        "channel", "length", "notes", "pitch", "velocity", "plugin", "role",
        "reference_note", "fine_tune_cents", "bend_range", "gate_volts", "retrigger_ms",
        "velocity_max_volts", "allocation", "voices", "input_gain_db", "input_time_ms", "gate", "pulses_per_quarter", "width_mode",
        "pressure", "slide", "width_percent", "width_ms", "reset_output", "reset_width_ms", "run_output",
        "launch_mode", "legato", "no_stop_marks", "next_action", "on", "a", "b", "what", "chance",
        "fixed", "times", "next_actions"};
    const std::set<std::string> keys = keys_in(document);
    for (const auto& key : keys) {
        INFO("key " << key);
        CHECK(allowed.contains(key));
    }
    CHECK(keys.size() == allowed.size());

    // A MIDI channel is part of a track's MIDI output (TRK-12), so only the
    // audio device's channels are kept out.
    for (const std::string_view word : {"device", "calibrat", "sample_rate", "buffer", "latency",
                                        "driver", "audio_channel", "cv_channel", "scan", "cache",
                                        "plugin_path"}) {
        INFO(word);
        CHECK(document.find(word) == std::string::npos);
    }
}

TEST_CASE("Media references are relative to the Project folder, or absolute for files "
          "referenced in place",
          "[engine][PRJ-4]")
{
    TempFolder sources;
    TempFolder folder;
    TempFolder cache;
    const auto kick = sources.write("kick.wav", float_wav_file(44100, {{0.5f, -0.25f}}));
    Project project(folder.path(), 1, services_in(cache));
    const TrackId track = project.add_audio_track("Audio 1");
    (void)project.import_audio_clip(track, 0, kick);
    std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("file": "media/kick.wav")"));

    // A file referenced in place, by its absolute path.
    const auto u8 = kick.generic_u8string();
    const std::string absolute(u8.begin(), u8.end());
    document.replace(document.find("media/kick.wav"), std::string_view("media/kick.wav").size(),
                     absolute);
    const Project opened = read_project_document(document, folder.path(), services_in(cache));
    const auto& clip = opened.tracks()[0].slots[0].clip;
    REQUIRE(clip.is_audio());
    CHECK(clip.audio()->file == kick);
    REQUIRE(clip.audio()->audio != nullptr);
    CHECK(clip.audio()->audio->frames() == 2);
    CHECK(project_document(opened) == document);
}

TEST_CASE("A document from a newer Evenflow is refused with a clear message", "[engine][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path());
    std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring("\"schema_version\": " +
                                           std::to_string(project_schema_version) + ",\n"));

    const std::string newer = std::to_string(project_schema_version + 1);
    const std::string current = "\"schema_version\": " + std::to_string(project_schema_version);
    document.replace(document.find(current), current.size(), "\"schema_version\": " + newer);
    try {
        (void)read_project_document(document, folder.path());
        FAIL("a newer document was read");
    } catch (const NewerProjectError& error) {
        CHECK(error.version() == project_schema_version + 1);
        CHECK_THAT(std::string(error.what()), ContainsSubstring("newer"));
        // Both versions are named, so the user can tell what to update to.
        CHECK_THAT(std::string(error.what()),
                   ContainsSubstring("document version " + newer));
        CHECK_THAT(std::string(error.what()),
                   ContainsSubstring("up to version " + std::to_string(project_schema_version)));
    }
}

TEST_CASE("A document that is not a valid Project is refused, saying where",
          "[engine][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 2);
    const TrackId midi = project.add_midi_track("Keys");
    (void)midi;
    const std::string good = project_document(project);
    // The document read back is accepted as is.
    CHECK_NOTHROW((void)read_project_document(good, folder.path()));

    const auto changed = [&](std::string_view from, std::string_view to) {
        std::string text = good;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        return text;
    };

    SECTION("not JSON: the message gives the line")
    {
        try {
            (void)read_project_document(changed("\"tempo\": 120,", "\"tempo\": 120,,"),
                                        folder.path());
            FAIL("read");
        } catch (const ProjectFileError& error) {
            CHECK_THAT(std::string(error.what()), ContainsSubstring("line 6"));
        }
    }
    SECTION("empty")
    {
        CHECK_THROWS_AS(read_project_document("", folder.path()), ProjectFileError);
    }
    SECTION("trailing text")
    {
        CHECK_THROWS_AS(read_project_document(good + "{}", folder.path()), ProjectFileError);
    }
    SECTION("not an Evenflow Project")
    {
        CHECK_THROWS_AS(read_project_document(changed("evenflow-project", "something-else"),
                                              folder.path()),
                        ProjectFileError);
    }
    SECTION("an older or broken schema version")
    {
        const std::string current_version =
            "\"schema_version\": " + std::to_string(project_schema_version);
        CHECK_THROWS_AS(
            read_project_document(changed(current_version, "\"schema_version\": 0"),
                                  folder.path()),
            ProjectFileError);
        CHECK_THROWS_AS(
            read_project_document(changed(current_version, "\"schema_version\": 1.5"),
                                  folder.path()),
            ProjectFileError);
    }
    SECTION("another tick rate")
    {
        CHECK_THROWS_AS(read_project_document(changed("80640", "960"), folder.path()),
                        ProjectFileError);
    }
    SECTION("a missing key")
    {
        CHECK_THROWS_AS(read_project_document(changed("\"tempo\": 120,\n", ""), folder.path()),
                        ProjectFileError);
    }
    SECTION("a value of the wrong type or out of range")
    {
        CHECK_THROWS_AS(read_project_document(changed("\"tempo\": 120", "\"tempo\": \"fast\""),
                                              folder.path()),
                        ProjectFileError);
        CHECK_THROWS_AS(
            read_project_document(changed("\"tempo\": 120", "\"tempo\": 5"), folder.path()),
            ProjectFileError);
        CHECK_THROWS_AS(read_project_document(changed("\"volume_db\": 0, \"pan\"",
                                                      "\"volume_db\": 7, \"pan\""),
                                              folder.path()),
                        ProjectFileError);
        CHECK_THROWS_AS(read_project_document(changed("\"numerator\": 4", "\"numerator\": 100"),
                                              folder.path()),
                        ProjectFileError);
        CHECK_THROWS_AS(read_project_document(changed("\"one_bar\"", "\"one_and_a_bit\""),
                                              folder.path()),
                        ProjectFileError);
        CHECK_THROWS_AS(read_project_document(changed("\"kind\": \"midi\"", "\"kind\": \"cv\""),
                                              folder.path()),
                        ProjectFileError);
    }
    SECTION("two things with one id")
    {
        CHECK_THROWS_AS(read_project_document(changed("{\"id\": 2,", "{\"id\": 1,"),
                                              folder.path()),
                        ProjectFileError);
    }
    SECTION("a clip on a MIDI Track")
    {
        const std::string clip = R"("clips": [
        {
          "id": 9,
          "scene": 1,
          "name": "x",
          "file": "media/x.wav",
          "start": 0,
          "end": null,
          "gain_db": 0,
          "declick": true,
          "active": true,
          "colour": null,
          "time_signature": null,
          "launch_quantization": null
        }
      ])";
        CHECK_THROWS_AS(read_project_document(changed("\"clips\": []", clip), folder.path()),
                        ProjectFileError);
    }
    SECTION("a clip in a Scene that does not exist; media that is missing opens offline")
    {
        const auto worker = std::make_shared<evenflow::engine::BackgroundWorker>();
        Project with_audio(folder.path(), 1, {.cache = nullptr, .worker = worker});
        const TrackId audio = with_audio.add_audio_track("A");
        TempFolder sources;
        (void)with_audio.import_audio_clip(
            audio, 0, sources.write("gone.wav", float_wav_file(44100, {{0.5f}})));
        std::string document = project_document(with_audio);
        const auto scene = document.find("\"scene\": 1");
        REQUIRE(scene != std::string::npos);
        CHECK_THROWS_AS(read_project_document(std::string(document).replace(
                                                  scene, 10, "\"scene\": 99"),
                                              folder.path()),
                        ProjectFileError);

        // Media that is not there no longer refuses the document: the clip
        // opens offline, naming the file (AUD-50).
        evenflow::test::finish_tasks(*worker);
        fs::remove(folder.path() / "media" / "gone.wav");
        const Project opened = read_project_document(project_document(with_audio), folder.path());
        const auto& clip = opened.tracks()[0].slots[0].clip;
        REQUIRE(clip.is_audio());
        CHECK(clip.audio()->offline());
        REQUIRE(clip.audio()->fault.has_value());
        CHECK_THAT(clip.audio()->fault->message, ContainsSubstring("gone.wav"));
    }
}

TEST_CASE("Opening a folder without a document says so", "[engine][PRJ-1]")
{
    TempFolder folder;
    CHECK_THROWS_AS(open_project(folder.path()), ProjectFileError);
    CHECK_THROWS_AS(open_project(folder.path() / "nowhere"), ProjectFileError);
}

TEST_CASE("Save As makes a new Project folder holding the document and its media",
          "[engine][PRJ-11][PRJ-1]")
{
    FullProject full;
    TempFolder parent;
    const fs::path target = parent.path() / "Copy";
    const std::string before = project_document(full.project);

    save_project_as(full.project, target);

    CHECK(full.project.folder() == target);
    CHECK(read_text(document_in(target)) == before);
    CHECK(fs::is_regular_file(target / "media" / "kick.wav"));
    CHECK(fs::is_regular_file(target / "media" / "pad.wav"));
    CHECK(read_file(target / "media" / "kick.wav") ==
          read_file(full.folder.path() / "media" / "kick.wav"));
    // The old folder is left as it was.
    CHECK(fs::is_regular_file(full.folder.path() / "media" / "kick.wav"));

    TempFolder cache;
    const Project opened = open_project(target, services_in(cache));
    check_same(full.project, opened);

    SECTION("into a folder that is not empty: refused, nothing changed")
    {
        const fs::path elsewhere = parent.path() / "Taken";
        fs::create_directories(elsewhere);
        evenflow::test::write_file(elsewhere / "note.txt", Bytes{'x'});
        CHECK_THROWS_AS(save_project_as(full.project, elsewhere), fs::filesystem_error);
        CHECK(full.project.folder() == target);
        CHECK_FALSE(fs::exists(elsewhere / "project.json"));
        CHECK_FALSE(fs::exists(elsewhere / "media"));
    }
}

TEST_CASE("MIDI clips are saved with their track, one note to a line (MID-3, PRJ-3)",
          "[engine][PRJ-3][MID-3][MID-10][TRK-12]")
{
    TempFolder folder;
    Project project(folder.path(), 2);
    const TrackId keys = project.add_midi_track("Keys");
    (void)project.create_midi_clip(keys, 0);
    project.add_midi_note(project.clip_at(keys, 0),
        MidiNote{.pitch = 60, .start = 0, .length = 80'640, .velocity = 100});
    project.add_midi_note(project.clip_at(keys, 0),
        MidiNote{.pitch = 62, .start = 80'640, .length = 40'320, .velocity = 64});
    project.set_track_midi_output(keys, MidiOutputTarget{.port = "Synth", .channel = 3});
    const std::string document = project_document(project);

    CHECK_THAT(document, ContainsSubstring(R"("midi_output": {"port": "Synth", "channel": 3},)"));
    CHECK_THAT(document, ContainsSubstring(R"(          "notes": [
            {"pitch": 60, "start": 0, "length": 80640, "velocity": 100},
            {"pitch": 62, "start": 80640, "length": 40320, "velocity": 64}
          ])"));

    const Project opened = read_project_document(document, folder.path());
    check_same(project, opened);
    CHECK(project_document(opened) == document);
    REQUIRE(opened.track(keys).slots[0].clip.is_midi());
    CHECK(opened.track(keys).slots[0].clip.midi()->notes.size() == 2);

    // A clip with no notes has an empty list, and a track with no output has no key.
    Project bare(folder.path(), 1);
    const TrackId empty = bare.add_midi_track("Empty");
    (void)bare.create_midi_clip(empty, 0);
    const std::string bare_document = project_document(bare);
    CHECK(bare_document.find("midi_output") == std::string::npos);
    CHECK_THAT(bare_document, ContainsSubstring(R"("notes": [])"));
    check_same(bare, read_project_document(bare_document, folder.path()));
}

TEST_CASE("Notes between tracks are saved as they were set, and checked when opened",
          "[engine][PRJ-3][TRK-26][TRK-27]")
{
    TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId bass = project.add_midi_track("Bass");
    const TrackId synth = project.add_midi_track("Synth"); // after the one that names it
    project.set_track_midi_output(bass, MidiOutputTarget::to_track(synth, 5));
    project.set_track_midi_input(
        bass, MidiInputSource{.monitor = InputMonitor::on, .track = synth});
    const std::string document = project_document(project);

    const Project opened = read_project_document(document, folder.path());
    check_same(project, opened);
    CHECK(project_document(opened) == document);

    // A loop, or a track that is not there, is no Project.
    const auto changed = [&](const std::string& from, const std::string& to) {
        std::string text = document;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        return text.replace(at, from.size(), to);
    };
    const std::string name = "\"track\": " + std::to_string(static_cast<std::uint64_t>(synth));
    CHECK_THROWS(read_project_document(changed(name, "\"track\": 9999"), folder.path()));
    CHECK_THROWS(read_project_document(
        changed(name, "\"track\": " + std::to_string(static_cast<std::uint64_t>(bass))),
        folder.path()));
}

TEST_CASE("A MIDI clip is saved and reopened without any .mid file in the Project folder",
          "[engine][MID-2][PRJ-3]")
{
    TempFolder sources;
    TempFolder folder;
    Project project(folder.path(), 2);
    const TrackId keys = project.add_midi_track("Keys");
    evenflow::test::MidiTrackBytes track;
    track.note_on(0, 0, 60, 100).note_off(480, 0, 60).note_on(0, 0, 67, 90).note_off(240, 0, 67).end();
    const auto file = sources.path() / "tune.mid";
    evenflow::test::write_bytes(file, evenflow::test::midi_file_bytes(0, 480, {track}));
    (void)project.import_midi_file(keys, 0, file);

    save_project(project);
    fs::remove(file); // the file is not needed to open the Project

    const Project opened = open_project(folder.path());
    check_same(project, opened);
    REQUIRE(opened.track(keys).slots[0].clip.is_midi());
    CHECK(opened.track(keys).slots[0].clip.midi()->notes.size() == 2);
    for (const auto& entry : fs::recursive_directory_iterator(folder.path())) {
        CHECK(entry.path().extension() != ".mid");
        CHECK(entry.path().extension() != ".midi");
    }
    CHECK_THAT(read_text(document_in(folder.path())), !ContainsSubstring(".mid"));
}

TEST_CASE("A document with a broken MIDI clip or MIDI output is refused, saying where",
          "[engine][MID-3][TRK-12][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId keys = project.add_midi_track("Keys");
    (void)project.create_midi_clip(keys, 0);
    project.add_midi_note(project.clip_at(keys, 0),
        MidiNote{.pitch = 60, .start = 0, .length = 100, .velocity = 100});
    project.add_midi_note(project.clip_at(keys, 0),
        MidiNote{.pitch = 62, .start = 200, .length = 100, .velocity = 100});
    project.set_track_midi_output(keys, MidiOutputTarget{.port = "Synth", .channel = 3});
    const std::string good = project_document(project);
    CHECK_NOTHROW((void)read_project_document(good, folder.path()));

    const auto refused = [&](std::string_view from, std::string_view to) {
        std::string text = good;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        INFO(from << " -> " << to);
        CHECK_THROWS_AS(read_project_document(text, folder.path()), ProjectFileError);
    };
    // Notes in range, in order and without overlaps (MID-3).
    refused("\"pitch\": 60", "\"pitch\": 128");
    refused("\"velocity\": 100},\n", "\"velocity\": 0},\n");
    refused("\"velocity\": 100},\n", "\"velocity\": 128},\n");
    refused("\"length\": 100, \"velocity\": 100},\n", "\"length\": 0, \"velocity\": 100},\n");
    refused("{\"pitch\": 62, \"start\": 200", "{\"pitch\": 62, \"start\": -1");
    refused("{\"pitch\": 62, \"start\": 200", "{\"pitch\": 62, \"start\": \"late\"");
    refused("{\"pitch\": 62, \"start\": 200", "{\"pitch\": 60, \"start\": 50"); // overlaps the first
    refused("{\"pitch\": 62, \"start\": 200", "{\"pitch\": 62, \"start\": -0.5");
    // The first note must come first.
    refused("\"start\": 0, \"length\": 100", "\"start\": 300, \"length\": 100");
    // The clip's own values.
    refused("\"length\": 322560,", "\"length\": 0,");
    refused("\"loop\": true,", "\"loop\": 1,");
    refused("\"notes\": [", "\"notes\": 4, \"x\": [");
    // The output: a named port and a channel from 1 to 16.
    refused("\"port\": \"Synth\"", "\"port\": \"\"");
    refused("\"channel\": 3", "\"channel\": 0");
    refused("\"channel\": 3", "\"channel\": 17");
    refused("\"channel\": 3", "\"channel\": \"3\"");
    refused("\"midi_output\": {", "\"midi_output\": 5, \"x\": {");

    // An output on an Audio Track, a MIDI clip on one, and two clips in one Slot.
    refused("\"kind\": \"midi\"", "\"kind\": \"audio\"");
}

TEST_CASE("The document holds what a MIDI Track's input differs in from the default",
          "[engine][TRK-10][TRK-11][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId keys = project.add_midi_track("Keys");
    CHECK(project_document(project).find("midi_input") == std::string::npos);

    const auto [input, text] = GENERATE(
        std::pair{MidiInputSource{.port = "Keys", .channel = 3, .monitor = InputMonitor::off},
                  R"("midi_input": {"port": "Keys", "channel": 3, "monitor": "off"},)"},
        std::pair{MidiInputSource{.port = {}, .channel = 16, .monitor = InputMonitor::automatic},
                  R"("midi_input": {"channel": 16, "monitor": "auto"},)"},
        std::pair{MidiInputSource{.port = {}, .channel = {}, .monitor = InputMonitor::on},
                  R"("midi_input": {"monitor": "on"},)"});
    project.set_track_midi_input(keys, input);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(text));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.track(keys).midi_input == input);
    CHECK(project_document(opened) == document);
}

TEST_CASE("A damaged MIDI input is refused", "[engine][TRK-10][TRK-11][PRJ-2]")
{
    TempFolder folder;
    Project project(folder.path(), 1);
    const TrackId keys = project.add_midi_track("Keys");
    project.set_track_midi_input(
        keys, MidiInputSource{.port = "Keys In", .channel = 3, .monitor = InputMonitor::off});
    const std::string good = project_document(project);

    const auto [from, to] = GENERATE(Catch::Generators::table<std::string, std::string>({
        {"\"port\": \"Keys In\"", "\"port\": \"\""},
        {"\"port\": \"Keys In\"", "\"port\": 1"},
        {"\"channel\": 3", "\"channel\": 0"},
        {"\"channel\": 3", "\"channel\": 17"},
        {"\"monitor\": \"off\"", "\"monitor\": \"loud\""},
        {"\"monitor\": \"off\"", "\"monitor\": false"},
        {"\"midi_input\": {", "\"midi_input\": 5, \"x\": {"},
        {"\"kind\": \"midi\"", "\"kind\": \"audio\""},
    }));
    std::string text = good;
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    CAPTURE(from, to);
    CHECK_THROWS_AS(read_project_document(text, folder.path()), ProjectFileError);
}

// A crash cannot be staged in a test, but the observer stops a save between
// its steps, and what is on the disk then is what a crash at that point would
// leave. (The flushes carry it through a power cut; the order is checked.)

TEST_CASE("A save killed at any point leaves a Project that opens",
          "[engine][PRJ-10][acceptance][scenario-9]")
{
    FullProject full;
    save_project(full.project);
    const fs::path folder = full.folder.path();
    const std::string old_document = read_text(document_in(folder));
    full.project.rename_scene(0, "Verse, renamed so the document changes length");
    (void)full.project.add_audio_track("One more");
    const std::string new_document = project_document(full.project);
    REQUIRE(new_document != old_document);

    std::vector<DurableStep> steps;
    save_project(full.project, [&](DurableStep step, const fs::path&) {
        steps.push_back(step);
        TempFolder cache;
        const Project opened = open_project(folder, services_in(cache));
        const std::string found = project_document(opened);
        CHECK((found == old_document || found == new_document));
    });
    CHECK(read_text(document_in(folder)) == new_document);
    // The new document reached the disk before it replaced the old one, and
    // the folder after.
    CHECK(steps == std::vector<DurableStep>{DurableStep::temporary_written,
                                            DurableStep::file_flushed, DurableStep::replaced,
                                            DurableStep::folder_flushed});
}

TEST_CASE("A first save killed at any point leaves no document or a whole one",
          "[engine][PRJ-10][PRJ-1]")
{
    TempFolder parent;
    const fs::path folder = parent.path() / "Song";
    Project project(folder);
    (void)project.add_audio_track("Audio 1");
    const std::string document = project_document(project);

    std::vector<std::pair<DurableStep, fs::path>> steps;
    save_project(project, [&](DurableStep step, const fs::path& path) {
        steps.emplace_back(step, path);
        if (fs::exists(document_in(folder))) {
            CHECK(read_text(document_in(folder)) == document);
        }
    });
    CHECK(read_text(document_in(folder)) == document);
    // The new folder is flushed into its parent before anything goes in it.
    REQUIRE(steps.size() >= 2);
    CHECK(steps[0] == std::pair{DurableStep::folder_made, folder});
    CHECK(steps[1] == std::pair{DurableStep::folder_flushed, parent.path()});
}

TEST_CASE("A temporary document left by a crash is ignored by Open and replaced by Save",
          "[engine][PRJ-10]")
{
    FullProject full;
    save_project(full.project);
    const fs::path folder = full.folder.path();
    const fs::path leftover = evenflow::engine::temporary_name_for(document_in(folder));
    evenflow::test::write_file(leftover, Bytes{'{', '"', 'h', 'a'});

    TempFolder cache;
    const Project opened = open_project(folder, services_in(cache));
    check_same(full.project, opened);

    full.project.rename_scene(0, "Changed");
    save_project(full.project);
    CHECK(read_text(document_in(folder)) == project_document(full.project));
    CHECK_FALSE(fs::exists(leftover));
}

TEST_CASE("Save As killed at any point leaves the old Project, and the new one whole or "
          "without a document",
          "[engine][PRJ-10][PRJ-11]")
{
    FullProject full;
    save_project(full.project);
    const fs::path old_folder = full.folder.path();
    const std::string old_document = read_text(document_in(old_folder));
    TempFolder parent;
    const fs::path target = parent.path() / "Copy";
    const Project expected = open_project(old_folder, services_in(full.cache));

    std::vector<std::pair<DurableStep, fs::path>> steps;
    save_project_as(full.project, target, [&](DurableStep step, const fs::path& path) {
        steps.emplace_back(step, path);
        CHECK(read_text(document_in(old_folder)) == old_document);
        if (fs::exists(document_in(target))) {
            TempFolder cache;
            const Project opened = open_project(target, services_in(cache));
            check_same(expected, opened);
        }
    });
    CHECK(full.project.folder() == target);

    // Every copied file and every folder holding media reached the disk
    // before the document was written.
    const auto written = std::find_if(steps.begin(), steps.end(), [](const auto& step) {
        return step.first == DurableStep::temporary_written;
    });
    REQUIRE(written != steps.end());
    const std::vector<std::pair<DurableStep, fs::path>> before(steps.begin(), written);
    const auto happened = [&](DurableStep step, const fs::path& path) {
        return std::find(before.begin(), before.end(), std::pair{step, path}) != before.end();
    };
    std::size_t media = 0;
    for (const auto& [step, path] : before) {
        if (step == DurableStep::media_copied) {
            CHECK(happened(DurableStep::file_flushed, path));
        }
        if (step == DurableStep::media_copied || step == DurableStep::media_linked) {
            ++media;
            CHECK(happened(DurableStep::folder_flushed, path.parent_path()));
        }
    }
    CHECK(media >= 2);
    CHECK(happened(DurableStep::folder_flushed, parent.path()));
}

TEST_CASE("Save As on the same file system hard-links media", "[engine][PRJ-11]")
{
    FullProject full;
    TempFolder parent;
    const fs::path target = parent.path() / "Copy";
    REQUIRE(fs::hard_link_count(full.folder.path() / "media" / "kick.wav") == 1);

    std::vector<std::pair<DurableStep, fs::path>> steps;
    save_project_as(full.project, target,
                    [&](DurableStep step, const fs::path& path) { steps.emplace_back(step, path); });

    for (const char* name : {"kick.wav", "pad.wav"}) {
        const fs::path linked = target / "media" / name;
        CHECK(fs::hard_link_count(linked) == 2);
        CHECK(fs::equivalent(linked, full.folder.path() / "media" / name));
        CHECK(std::find(steps.begin(), steps.end(), std::pair{DurableStep::media_linked, linked}) !=
              steps.end());
    }
}

TEST_CASE("A MIDI Track and its kind survive a save", "[engine][PRJ-3][GRID-1]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId keys = project.add_midi_track("Keys");
    const Project opened = read_project_document(project_document(project), folder.path());
    CHECK(opened.track(keys).kind == TrackKind::midi);
}

TEST_CASE("The reader takes any JSON escape and refuses text that is not UTF-8",
          "[engine][PRJ-2][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 1);
    project.rename_scene(0, "NAME");
    const std::string good = project_document(project);
    const auto named = [&](std::string_view name) {
        std::string text = good;
        text.replace(text.find("NAME"), 4, name);
        return text;
    };

    const Project read = read_project_document(named(R"(é🎹\/\b\f\rA)"),
                                               folder.path());
    CHECK(read.scenes()[0].name == "\xC3\xA9\xF0\x9F\x8E\xB9/\b\f\rA");

    for (const std::string_view bad :
         {std::string_view("\xC3"), std::string_view("\xC0\xAF"), std::string_view("\xED\xA0\x80"),
          std::string_view("\xF5\x80\x80\x80"), std::string_view(R"(\ud83c)"),
          std::string_view(R"(\udfb9)"), std::string_view(R"(\x41)"), std::string_view("a\tb")}) {
        INFO(bad);
        CHECK_THROWS_AS(read_project_document(named(bad), folder.path()), ProjectFileError);
    }

    // Nesting deep enough to exhaust the stack is refused, not followed.
    const std::string deep = std::string(100'000, '[') + std::string(100'000, ']');
    CHECK_THROWS_AS(read_project_document(deep, folder.path()), ProjectFileError);
}

// ---- Migration (PRJ-2) --------------------------------------------------------
//
// Version 1 is the only layout so far, so these tests stand an older one in
// with SchemaForTests: the committed version 1 document plays the older one.

namespace {

using evenflow::engine::older_schema_version;
using evenflow::engine::detail::SchemaForTests;
namespace json = evenflow::engine::json;

// A folder holding the committed version 1 document and the media it names.
struct OlderProject {
    TempFolder folder;
    TempFolder cache;
    std::string document;

    OlderProject()
    {
        const std::filesystem::path fixtures{EVENFLOW_TEST_FIXTURES};
        std::filesystem::create_directories(folder.path() / "media");
        std::filesystem::copy_file(fixtures / "tone.flac", folder.path() / "media" / "tone.flac");
        std::filesystem::copy_file(fixtures / "project_v1.json",
                                   folder.path() / "project.json");
        document = read_text(folder.path() / "project.json");
    }
};

// Which test steps ran, in order.
std::vector<int> steps_run;

// From version 1 to 2: the tempo becomes 140.
void step_1_to_2(json::Value& root)
{
    steps_run.push_back(1);
    if (json::Value* tempo = root.find("tempo")) {
        *tempo = json::Value::number(140);
    }
}

// From version 2 to 3: changes nothing but says it ran.
void step_2_to_3(json::Value&)
{
    steps_run.push_back(2);
}

std::string with_version(std::string document, int version)
{
    const std::string from = "\"schema_version\": 1,";
    const auto at = document.find(from);
    REQUIRE(at != std::string::npos);
    return document.replace(at, from.size(), "\"schema_version\": " + std::to_string(version) + ",");
}

} // namespace

TEST_CASE("An older document is migrated in memory, step by step, and says from what",
          "[engine][PRJ-2]")
{
    OlderProject older;
    const SchemaForTests schema(3, {step_1_to_2, step_2_to_3});
    steps_run.clear();

    SECTION("from version 1, every step runs in order, and the file is left alone")
    {
        const auto opened = open_project_migrating(older.folder.path(), services_in(older.cache));
        CHECK(opened.migrated_from == 1);
        CHECK(steps_run == std::vector<int>{1, 2});
        // The reader saw what the steps made.
        CHECK(opened.project.tempo() == Tempo::from_bpm(140));
        REQUIRE(opened.project.tracks().size() == 2);
        CHECK(opened.project.tracks()[0].slots[0].clip->name == "tone");
        // It would now be written as the current version; nothing was written.
        CHECK_THAT(project_document(opened.project), ContainsSubstring("\"schema_version\": 3,"));
        CHECK(read_text(older.folder.path() / "project.json") == older.document);
    }
    SECTION("from version 2, only the steps after it run")
    {
        const auto opened = read_project_document_migrating(
            with_version(older.document, 2), older.folder.path(), services_in(older.cache));
        CHECK(opened.migrated_from == 2);
        CHECK(steps_run == std::vector<int>{2});
        CHECK(opened.project.tempo() == Tempo::from_bpm(96));
    }
    SECTION("a current document runs none and is not reported as migrated")
    {
        const auto opened = read_project_document_migrating(
            with_version(older.document, 3), older.folder.path(), services_in(older.cache));
        CHECK_FALSE(opened.migrated_from.has_value());
        CHECK(steps_run.empty());
    }
    SECTION("a migrated document is still checked, saying where it is wrong")
    {
        std::string broken = older.document;
        broken.replace(broken.find("\"next_id\": "), 11, "\"next_id\": -");
        CHECK_THROWS_AS(read_project_document_migrating(broken, older.folder.path(),
                                                        services_in(older.cache)),
                        ProjectFileError);
    }
}

TEST_CASE("Today's version 1 documents are current: none is reported as migrated",
          "[engine][PRJ-2]")
{
    OlderProject older;
    const auto opened = open_project_migrating(older.folder.path(), services_in(older.cache));
    CHECK_FALSE(opened.migrated_from.has_value());
    CHECK(opened.project.tempo() == Tempo::from_bpm(96));
    TempFolder folder;
    CHECK_FALSE(read_project_document_migrating(project_document(Project(folder.path())),
                                                folder.path())
                    .migrated_from.has_value());
}

TEST_CASE("Only an older document's version is read without opening it", "[engine][PRJ-2]")
{
    OlderProject older;
    CHECK_FALSE(older_schema_version(older.document).has_value());
    {
        const SchemaForTests schema(2, {step_2_to_3});
        CHECK(older_schema_version(older.document) == 1);
        CHECK_FALSE(older_schema_version(with_version(older.document, 2)).has_value());
        CHECK_FALSE(older_schema_version(with_version(older.document, 3)).has_value());
    }
    // Anything without a whole version number has none.
    for (const std::string_view broken :
         {"not json", "[]", "{}", R"({"schema_version": 0.5})", R"({"schema_version": "1"})", ""}) {
        const SchemaForTests schema(2, {step_2_to_3});
        CHECK_FALSE(older_schema_version(broken).has_value());
    }
}

TEST_CASE("A stand-in schema needs a step for each version after 1, one at a time",
          "[engine][PRJ-2]")
{
    CHECK_THROWS_AS(SchemaForTests(3, {step_1_to_2}), std::logic_error);
    const SchemaForTests schema(2, {step_1_to_2});
    CHECK_THROWS_AS(SchemaForTests(2, {step_1_to_2}), std::logic_error);
}

TEST_CASE("Whether a track's recordings are placed as heard is saved", "[engine][REC-13][PRJ-1]")
{
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId voice = project.add_audio_track("Voice");
    const TrackId keys = project.add_midi_track("Keys");
    const TrackId group = project.add_group("Group");
    project.set_placed_as_heard(keys, true);
    CHECK_THROWS_AS(project.set_placed_as_heard(group, true), std::invalid_argument);
    save_project(project);
    const Project opened = open_project(folder.path());
    CHECK_FALSE(opened.track(voice).placed_as_heard);
    CHECK(opened.track(keys).placed_as_heard);
}
