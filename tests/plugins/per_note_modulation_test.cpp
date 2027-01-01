// SPDX-License-Identifier: AGPL-3.0-or-later

// Per-voice modulation of a CLAP instrument's parameters (VOX-3, VOX-6, VOX-9), and voices
// that end when the plugin says so (VOX-7). The recorder instrument records what each note
// is sent in the Sandbox process (TEST-5, TEST-8).
//
// At 120 BPM and 48 kHz a multiple of 25 frames is a whole number of ticks, so the notes
// start and end on such frames.

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/plugin_parameters.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
constexpr double sample_rate = 48000.0;
const AudioFormat stereo{
    .sample_rate = sample_rate, .max_block_frames = block, .output_channels = 2};

// Rises in 100 ms and falls in 100 ms, in straight lines.
const Envelope lines{.attack_s = 0.1,
                     .decay_s = 0.0,
                     .release_s = 0.1,
                     .sustain = 1.0,
                     .attack_curve = 0.0,
                     .decay_curve = 0.0,
                     .release_curve = 0.0};

// In frames.
MidiNote note(int pitch, Tick start, Tick length, int velocity)
{
    return {.pitch = static_cast<std::uint8_t>(pitch),
            .start = start * 84 / 25,
            .length = length * 84 / 25,
            .velocity = static_cast<std::uint8_t>(velocity)};
}

std::size_t frame_of(const tp::LoggedEvent& event)
{
    return static_cast<std::size_t>(event.integer("block")) * block
           + static_cast<std::size_t>(event.integer("offset"));
}

double sine(double rate_hz, std::size_t frame)
{
    return std::sin(2.0 * std::numbers::pi * rate_hz * static_cast<double>(frame) / sample_rate);
}

// A MIDI Track that plays the recorder instrument from a clip.
struct Session {
    tp::ScopedLog log;
    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId keys = project.add_midi_track("Keys");
    DeviceId device;
    Engine engine;
    OfflineRenderer renderer{engine, stereo};

    Session()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        device = project.set_instrument(keys, found_plugin(tp::Kind::recorder_instrument));
        engine.plugins().set_hosting(
            PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                          .plugins = {found_plugin(tp::Kind::recorder_instrument),
                                      found_plugin(tp::Kind::recorder_effect)},
                          .wait = 10s,
                          .loading = PluginLoading::blocking});
    }

    ModulatorId add_envelope()
    {
        const ModulatorId added = project.add_envelope(keys);
        Modulator changed = project.modulator(added);
        changed.kind = lines;
        project.set_modulator(changed);
        return added;
    }
    ModulatorId add_lfo(double rate_hz, bool per_voice)
    {
        const ModulatorId added = project.add_lfo(keys);
        project.set_lfo_rate(added, rate_hz);
        Modulator changed = project.modulator(added);
        changed.per_voice = per_voice;
        project.set_modulator(changed);
        return added;
    }
    [[nodiscard]] NoteValueSource velocity() const
    {
        return {.track = keys, .value = NoteValue::velocity};
    }
    AmountId map(const ModulationSource& source, std::uint32_t parameter, double strength)
    {
        return project.add_offset(source, PluginParameterDestination{device, parameter},
                                  strength);
    }

    void play(const std::vector<MidiNote>& notes, std::size_t blocks)
    {
        const ClipId clip = project.create_midi_clip(keys, 0).id;
        for (const MidiNote& each : notes) {
            project.add_midi_note(project.clip_at(keys, 0), each);
        }
        engine.update(project);
        REQUIRE(engine.launch_clip(keys, clip));
        (void)renderer.render(blocks * block);
    }

    // What the instrument got, in order.
    [[nodiscard]] std::vector<tp::LoggedEvent> events() const
    {
        std::vector<tp::LoggedEvent> result = tp::read_recorder_log(log.path());
        std::erase_if(result, [](const tp::LoggedEvent& event) {
            return event.text("plugin") != tp::spec_for(tp::Kind::recorder_instrument).clap_id;
        });
        return result;
    }
};

// Of one note: where it starts and ends, and what it alone was sent.
struct Sent {
    std::size_t start = 0;
    std::size_t end = std::numeric_limits<std::size_t>::max();
    std::int64_t key = 0;
    std::int64_t channel = 0;
    std::vector<tp::LoggedEvent> modulation{};
};

// By note id. Each `param_mod` with an id has to come after its note began.
std::map<std::int64_t, Sent> notes_in(const std::vector<tp::LoggedEvent>& events)
{
    std::map<std::int64_t, Sent> notes;
    for (const tp::LoggedEvent& event : events) {
        const bool about_a_note = event.kind == "note_on" || event.kind == "note_off"
                                  || event.kind == "param_mod";
        if (!about_a_note || event.integer("note_id") < 0) {
            continue;
        }
        const std::int64_t id = event.integer("note_id");
        if (event.kind == "note_on") {
            REQUIRE_FALSE(notes.contains(id));
            notes[id] = {.start = frame_of(event),
                         .key = event.integer("key"),
                         .channel = event.integer("channel")};
            continue;
        }
        REQUIRE(notes.contains(id));
        Sent& of = notes[id];
        CHECK(event.integer("key") == of.key);
        CHECK(event.integer("channel") == of.channel);
        if (event.kind == "note_off") {
            of.end = frame_of(event);
        } else {
            of.modulation.push_back(event);
        }
    }
    return notes;
}

} // namespace

TEST_CASE("Each note of a CLAP instrument has its own modulation from its first sample",
          "[engine][VOX-3][VOX-9][TEST-8][test_plugins]")
{
    Session session;
    session.map(session.velocity(), tp::param_tone, 0.25);
    // Two that start together, and one in the midst of a block.
    session.play({note(60, 0, 9600, 127), note(64, 0, 9600, 1), note(67, 2400, 4800, 127)}, 16);

    const auto notes = notes_in(session.events());
    REQUIRE(notes.size() == 3);
    std::map<std::int64_t, double> first;
    for (const auto& [id, sent] : notes) {
        CAPTURE(id, sent.key);
        REQUIRE_FALSE(sent.modulation.empty());
        CHECK(sent.modulation.front().integer("param") == tp::param_tone);
        CHECK(frame_of(sent.modulation.front()) == sent.start);
        // It stays as it is, so it is sent once.
        CHECK(sent.modulation.size() == 1);
        first[sent.key] = sent.modulation.front().real("amount");
    }
    CHECK(first[60] == Approx(0.25).margin(1e-6));
    CHECK(first[64] < 0.01);
    CHECK(first[67] == Approx(0.25).margin(1e-6));
}

TEST_CASE("A note's own envelope reaches a CLAP instrument at its frames, through its release",
          "[engine][VOX-1][VOX-3][VOX-9][PLG-23][TEST-8][test_plugins]")
{
    Session session;
    session.map(session.add_envelope(), tp::param_tone, 0.25);
    session.play({note(60, 0, 9600, 100), note(64, 2400, 9600, 100)}, 40);

    const auto notes = notes_in(session.events());
    REQUIRE(notes.size() == 2);
    for (const auto& [id, sent] : notes) {
        CAPTURE(id);
        REQUIRE(sent.modulation.size() > 2 * 4800 / PluginParameters::point_spacing);
        CHECK(frame_of(sent.modulation.front()) == sent.start);
        std::size_t before = sent.start;
        for (const auto& event : sent.modulation) {
            const std::size_t frame = frame_of(event);
            const double up = static_cast<double>(frame - sent.start) / 4800.0;
            const double down =
                frame > sent.end ? static_cast<double>(frame - sent.end) / 4800.0 : 0.0;
            CHECK(event.real("amount")
                  == Approx(0.25 * std::clamp(std::min(up, 1.0) - down, 0.0, 1.0)).margin(1e-3));
            // While it moves, as often as any parameter.
            if (up < 1.0 || (down > 0.02 && down < 1.0)) {
                CHECK(frame - before <= PluginParameters::point_spacing);
            }
            before = frame;
        }
        CHECK(sent.modulation.back().real("amount") == Approx(0.0).margin(1e-3));
    }
}

TEST_CASE("A voice's value is the Base Value, the ordinary Offsets and its own, clamped",
          "[engine][VOX-3][VOX-6][MOD-1][TEST-8][test_plugins]")
{
    Session session;
    session.map(session.add_lfo(100.0, false), tp::param_tone, 0.2);
    session.map(session.velocity(), tp::param_tone, 0.4);
    session.play({note(60, 0, 7200, 127), note(64, 2400, 7200, 64)}, 16);

    // What all have is sent without a note, and follows the most recent one.
    const auto events = session.events();
    CHECK(std::ranges::any_of(events, [](const tp::LoggedEvent& event) {
        return event.kind == "param_mod" && event.integer("note_id") < 0;
    }));
    const auto notes = notes_in(events);
    REQUIRE(notes.size() == 2);
    std::size_t clamped = 0;
    for (const auto& [id, sent] : notes) {
        CAPTURE(id);
        const double own = sent.key == 60 ? 0.4 : 0.4 * 64.0 / 127.0;
        for (const auto& event : sent.modulation) {
            const double asked = 0.5 + 0.2 * sine(100.0, frame_of(event)) + own;
            clamped += asked > 1.0 ? 1U : 0U;
            CHECK(0.5 + event.real("amount") == Approx(std::min(asked, 1.0)).margin(5e-3));
        }
    }
    CHECK(clamped > 0);
}

TEST_CASE("A per-voice Range mapping is sent as the distance from the control's value",
          "[engine][VOX-3][VOX-6][MOD-3][TEST-8][test_plugins]")
{
    Session session;
    session.project.set_amount_range(session.map(session.velocity(), tp::param_gain, 0.25),
                                     -20.0, -10.0);
    session.play({note(60, 0, 4800, 127), note(64, 0, 4800, 1)}, 8);
    std::map<std::int64_t, double> amounts;
    for (const auto& [id, sent] : notes_in(session.events())) {
        REQUIRE_FALSE(sent.modulation.empty());
        amounts[sent.key] = sent.modulation.front().real("amount");
    }
    // The control is at 0 dB.
    CHECK(amounts[60] == Approx(-10.0).margin(1e-6));
    CHECK(amounts[64] == Approx(-20.0).margin(0.2));
}

TEST_CASE("A strength that differs from voice to voice does so for each note",
          "[engine][VOX-3][TEST-8][test_plugins]")
{
    Session session;
    // The LFO stands at its lowest or highest long enough: only its size matters here.
    const AmountId vibrato =
        session.map(session.add_lfo(100.0, false), tp::param_tone, 0.0);
    session.project.add_offset(session.velocity(), AmountDestination{vibrato}, 0.1);
    session.play({note(60, 0, 7200, 127), note(64, 0, 7200, 1)}, 14);
    std::map<std::int64_t, double> largest;
    for (const auto& [id, sent] : notes_in(session.events())) {
        for (const auto& event : sent.modulation) {
            double& size = largest[sent.key];
            size = std::max(size, std::abs(event.real("amount")));
        }
    }
    CHECK(largest[60] > 0.05);
    CHECK(largest[64] < 0.1 * largest[60]);
}

TEST_CASE("An effect on the track has one value for all notes", "[engine][VOX-4][test_plugins]")
{
    Session session;
    const DeviceId effect = session.project.add_plugin_effect(
        session.keys, found_plugin(tp::Kind::recorder_effect));
    session.project.add_offset(session.velocity(),
                               PluginParameterDestination{effect, tp::param_tone}, 0.25);
    session.play({note(60, 0, 4800, 127)}, 8);
    std::size_t sent = 0;
    for (const auto& event :
         tp::events_of_kind(tp::read_recorder_log(session.log.path()), "param_mod")) {
        CHECK(event.integer("note_id") == -1);
        ++sent;
    }
    CHECK(sent > 0);
}

TEST_CASE("A voice goes on until the plugin says that its note has ended",
          "[engine][VOX-7][TEST-8][test_plugins]")
{
    const tp::ScopedEnvironment release(tp::release_env, "9600");
    Session session;
    const ModulatorId lfo = session.add_lfo(5.0, true);
    session.map(lfo, tp::param_tone, 0.25);
    // The plugin is known to say so from the first one on, which ends at 1200 + 9600.
    session.play({note(60, 0, 1200, 100), note(64, 12000, 2400, 100)}, 40);
    // At 20480, the second was let go at 14400 and is over at 24000.
    CHECK(session.engine.voice_outputs(lfo).size() == 1);
    (void)session.renderer.render(10 * block);
    CHECK(session.engine.voice_outputs(lfo).empty());

    const auto notes = notes_in(session.events());
    REQUIRE(notes.size() == 2);
    const Sent& second = notes.rbegin()->second;
    REQUIRE_FALSE(second.modulation.empty());
    // Its modulation went on in its release, and no further.
    CHECK(frame_of(second.modulation.back()) > 23000);
    CHECK(frame_of(second.modulation.back()) < 24000 + 2 * block);
}

TEST_CASE("A plugin that never says so has its voices end with their notes",
          "[engine][VOX-7][test_plugins]")
{
    Session session;
    const ModulatorId lfo = session.add_lfo(5.0, true);
    session.map(lfo, tp::param_tone, 0.25);
    session.play({note(60, 0, 1200, 100), note(64, 4800, 2400, 100)}, 12);
    CHECK(session.engine.voice_outputs(lfo).size() == 1);
    (void)session.renderer.render(6 * block);
    CHECK(session.engine.voice_outputs(lfo).empty());
}

TEST_CASE("A pitch between two semitones goes to the plugin with its note, and stays in CV",
          "[plugins][TOOL-53][TOOL-51][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(format == tp::Format::vst3);
    Session session;
    Project& project = session.project;
    project.set_instrument(session.keys, found_plugin(tp::Kind::recorder_instrument, format));
    session.engine.plugins().set_hosting(
        PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                      .plugins = {found_plugin(tp::Kind::recorder_instrument, format)},
                      .wait = 10s,
                      .loading = PluginLoading::blocking});
    // A Macro at 3 % is 0.3 V: 3.6 semitones above note 60. Its notes in turn are played on.
    const TrackId from = project.add_midi_track("From");
    const DeviceId stack = project.add_device(project.add_audio_track("Audio"), StackDevice{});
    const MacroId macro = project.add_macro(project.tracks().back().id, stack);
    Macro set = *project.macro(macro);
    set.value = 0.03;
    project.set_macro(set);
    (void)project.add_offset(macro, NotesJackDestination{.to = from, .jack = NotesJack::pitch},
                             1.0);
    for (const auto& [value, jack] : {std::pair(NoteValue::pitch, NotesJack::pitch),
                                      std::pair(NoteValue::gate, NotesJack::gate)}) {
        (void)project.add_offset(NoteValueSource{.track = from, .value = value},
                                 NotesJackDestination{.to = session.keys, .jack = jack}, 1.0);
    }
    session.engine.update(project);
    (void)session.renderer.render(4 * block);

    std::vector<tp::LoggedEvent> events = tp::read_recorder_log(session.log.path());
    std::erase_if(events, [](const tp::LoggedEvent& event) {
        return event.kind != "note_on" && event.kind != "note_expr"
               && event.kind != "note_tuning";
    });
    REQUIRE(events.size() == 2);
    CHECK(events[0].kind == "note_on");
    CHECK(events[0].integer("key") == 64);
    CHECK(events[1].integer("note_id") == events[0].integer("note_id"));
    CHECK(events[1].integer("offset") == events[0].integer("offset"));
    if (format == tp::Format::vst3) {
        CHECK(events[1].kind == "note_expr");
        CHECK(events[1].integer("expr") == 2); // VST3's tuning, of 240 semitones
        CHECK(events[1].real("value") == Approx(0.5 - 0.4 / 240.0));
    } else {
        CHECK(events[1].kind == "note_expr");
        CHECK(events[1].integer("expr") == 2); // CLAP's tuning, in semitones
        CHECK(events[1].real("value") == Approx(-0.4));
    }
}

TEST_CASE("A plugin gets the tuning with each note, which keeps its number",
          "[plugins][SCL-5][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(format == tp::Format::vst3);
    Session session;
    session.device = session.project.set_instrument(
        session.keys, found_plugin(tp::Kind::recorder_instrument, format));
    session.engine.plugins().set_hosting(
        PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                      .plugins = {found_plugin(tp::Kind::recorder_instrument, format)},
                      .wait = 10s,
                      .loading = PluginLoading::blocking});
    // The fifth of this scale is pure, and its octave too.
    session.project.set_tuning(ChosenTuning(
        TuningSettings{.scale = TuningSettings::File{"Fifths", "Fifths\n7\n100.\n200.\n300.\n"
                                                               "400.\n500.\n600.\n3/2\n"}}));
    session.play({note(60, 0, 1200, 100), note(67, 2400, 1200, 100)}, 8);
    CHECK(session.engine.plugins().tunes_notes(session.device) == true);

    std::vector<tp::LoggedEvent> events = tp::read_recorder_log(session.log.path());
    std::erase_if(events, [](const tp::LoggedEvent& event) {
        return event.kind != "note_on" && event.kind != "note_expr" && event.kind != "note_tuning";
    });
    REQUIRE(events.size() == 3);
    CHECK(events[0].integer("key") == 60);
    CHECK(events[1].integer("key") == 67);
    CHECK(events[2].kind == "note_expr");
    CHECK(events[2].integer("note_id") == events[1].integer("note_id"));
    const double off = 12.0 * std::log2(1.5) - 7.0;
    CHECK(events[2].real("value")
          == Approx(format == tp::Format::vst3 ? 0.5 + off / 240.0 : off).epsilon(1e-9));
}

TEST_CASE("A plugin that knows only keys gets them by pitch bend", "[plugins][SCL-6][test_plugins]")
{
    const tp::ScopedEnvironment midi("EVENFLOW_TEST_PLUGIN_NOTES", "midi");
    Session session;
    session.project.set_tuning(ChosenTuning(TuningSettings{.reference_hz = 480.0}));
    session.project.set_track_bend_range(session.keys, 12.0);
    session.play({note(60, 0, 1200, 100), note(64, 0, 2400, 100)}, 8);
    CHECK(session.engine.plugins().tunes_notes(session.device) == false);
    std::vector<std::vector<std::int64_t>> midi_sent;
    for (const auto& event :
         tp::events_of_kind(tp::read_recorder_log(session.log.path()), "midi")) {
        midi_sent.push_back({event.integer("status"), event.integer("data1"),
                             event.integer("data2")});
    }
    // All are 1.506 semitones up: two keys up, and bent down by 0.494 of 12.
    REQUIRE(midi_sent.size() == 6);
    CHECK(midi_sent[0][0] == 0xE1);
    const double bend =
        static_cast<double>(midi_sent[0][1] + 128 * midi_sent[0][2] - 8192) / 8192.0;
    CHECK(bend == Approx((12.0 * std::log2(480.0 / 440.0) - 2.0) / 12.0).margin(2e-4));
    CHECK(midi_sent[1][0] == 0x91);
    CHECK(midi_sent[1][1] == 62);
    CHECK(midi_sent[3][0] == 0x92);
    CHECK(midi_sent[3][1] == 66);
    CHECK(midi_sent[4][0] == 0x81);
    CHECK(midi_sent[4][1] == 62);
}
