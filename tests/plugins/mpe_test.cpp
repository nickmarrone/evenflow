// SPDX-License-Identifier: AGPL-3.0-or-later

// What an MPE controller says of single notes, on its way to an Instrument (MPE-1, MPE-5,
// MPE-6). A virtual controller plays into the engine through the loopback device (TEST-2), and
// the recorder instrument writes down what it gets in the Sandbox (TEST-28).

#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"
#include "playback_support.hpp"

#include <evenflow/app/expression_notice.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/note_curves.hpp>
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
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::set_midi_inputs;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

constexpr std::uint32_t block = 128;

struct Session {
    tp::ScopedLog log;
    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId keys = project.add_midi_track("Keys");
    DeviceId plugin;
    Engine engine;
    LoopbackDevice device{engine, AudioFormat{.sample_rate = 48'000.0,
                                              .max_block_frames = block,
                                              .input_channels = 0,
                                              .output_channels = 2,
                                              .midi_output_ports = 0,
                                              .midi_input_ports = 1}};

    explicit Session(tp::Format format, bool mpe = true)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto instrument = found_plugin(tp::Kind::recorder_instrument, format);
        plugin = project.set_instrument(keys, instrument);
        project.set_track_midi_input(keys, MidiInputSource{.monitor = InputMonitor::on});
        set_midi_inputs(engine, {{.name = "Keys", .mpe = mpe}});
        engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                   .plugins = {instrument},
                                                   .wait = 10s,
                                                   .loading = PluginLoading::blocking});
        engine.update(project);
    }
    ~Session() { device.stop(); }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    void send(std::uint64_t frame, const MidiMessage& message)
    {
        device.send_midi(0, frame, message);
    }
    // Two notes on channels of their own, the first bent by 2 semitones and pressed, the
    // second with the finger slid up.
    void play_two()
    {
        send(1000, MidiMessage::pitch_bend(1, MidiMessage::no_bend));
        send(1000, MidiMessage::note_on(1, 60, 100));
        send(1000, MidiMessage::note_on(2, 64, 90));
        send(2000, MidiMessage::pitch_bend(1, MidiMessage::no_bend + 8192 * 2 / 48));
        send(3000, MidiMessage::channel_pressure(1, 127));
        send(4000, MidiMessage::control_change(2, 74, 127));
        send(5000, MidiMessage::note_off(1, 60, 20));
        send(5000, MidiMessage::note_off(2, 64, 64));
        device.step(8000);
    }
    [[nodiscard]] std::vector<tp::LoggedEvent> events(std::initializer_list<const char*> kinds) const
    {
        std::vector<tp::LoggedEvent> all = tp::read_recorder_log(log.path());
        std::erase_if(all, [kinds](const tp::LoggedEvent& event) {
            return std::ranges::none_of(
                kinds, [&event](const char* kind) { return event.kind == kind; });
        });
        return all;
    }
};

// What the two formats call them, and how far a value is along there.
struct Names {
    std::int64_t tuning;
    std::int64_t pressure;
    std::int64_t slide;
};
Names names_in(tp::Format format)
{
    return format == tp::Format::clap
               ? Names{2, 6, 5}
               : Names{2, tp::pressure_expression, tp::slide_expression};
}
double semitones(tp::Format format, double value)
{
    return format == tp::Format::clap ? value : (value - 0.5) * 240.0;
}

std::vector<std::vector<std::int64_t>> midi_of(const std::vector<tp::LoggedEvent>& events)
{
    std::vector<std::vector<std::int64_t>> sent;
    for (const tp::LoggedEvent& event : events) {
        sent.push_back({event.integer("status"), event.integer("data1"), event.integer("data2")});
    }
    return sent;
}

} // namespace

TEST_CASE("Bend, Pressure and Slide reach a plugin with their own notes",
          "[plugins][MPE-1][MPE-5][TEST-26][TEST-28][test_plugins]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(format == tp::Format::vst3);
    Session session(format);
    session.play_two();
    CHECK(session.engine.plugins().expression_way(session.plugin) == ExpressionWay::each_note);

    const auto on = session.events({"note_on"});
    REQUIRE(on.size() == 2);
    CHECK(on[0].integer("key") == 60);
    CHECK(on[1].integer("key") == 64);
    const std::int64_t first = on[0].integer("note_id");
    const std::int64_t second = on[1].integer("note_id");
    CHECK(first != second);

    const Names names = names_in(format);
    std::map<std::pair<std::int64_t, std::int64_t>, double> last;
    for (const tp::LoggedEvent& event : session.events({"note_expr"})) {
        last[{event.integer("note_id"), event.integer("expr")}] = event.real("value");
    }
    REQUIRE(last.contains({first, names.tuning}));
    CHECK(semitones(format, last[{first, names.tuning}]) == Approx(2.0).margin(0.01));
    REQUIRE(last.contains({first, names.pressure}));
    CHECK(last[{first, names.pressure}] == Approx(1.0).margin(0.001));
    REQUIRE(last.contains({second, names.slide}));
    CHECK(last[{second, names.slide}] == Approx(1.0).margin(0.001));
    CHECK_FALSE(last.contains({second, names.pressure}));
    // Nothing of it goes to all notes.
    CHECK(session.events({"midi", "param_value"}).empty());

    const auto off = session.events({"note_off"});
    REQUIRE(off.size() == 2);
    CHECK(off[0].real("velocity") == Approx(20.0 / 127.0).margin(1e-6));
}

TEST_CASE("A plugin that asks for MPE gets each note on a channel of its own",
          "[plugins][MPE-5][TEST-28][test_plugins]")
{
    const tp::ScopedEnvironment mpe("EVENFLOW_TEST_PLUGIN_NOTES", "mpe");
    Session session(tp::Format::clap);
    session.play_two();
    CHECK(session.engine.plugins().expression_way(session.plugin) == ExpressionWay::channels);
    const auto sent = midi_of(session.events({"midi"}));
    const auto find = [&sent](std::int64_t kind, std::int64_t data1) {
        return std::ranges::find_if(sent, [=](const std::vector<std::int64_t>& message) {
            return (message[0] & 0xF0) == kind && message[1] == data1;
        });
    };
    const auto first = find(0x90, 60);
    const auto second = find(0x90, 64);
    REQUIRE(first != sent.end());
    REQUIRE(second != sent.end());
    const std::int64_t one = (*first)[0] & 0x0F;
    const std::int64_t two = (*second)[0] & 0x0F;
    CHECK(one != two);
    CHECK(one != 0); // which is for all of them
    CHECK(two != 0);
    std::int64_t bend = -1;
    for (const auto& message : sent) {
        if (message[0] == (0xE0 | one)) {
            bend = message[1] + 128 * message[2];
        }
    }
    CHECK(std::abs(static_cast<double>(bend - MidiMessage::no_bend) / 8192.0 * 48.0 - 2.0) < 0.02);
    CHECK(std::ranges::count(sent, std::vector<std::int64_t>{0xD0 | one, 127, 0}) == 1);
    CHECK(std::ranges::count(sent, std::vector<std::int64_t>{0xB0 | two, 74, 127}) == 1);
    CHECK(std::ranges::count(sent, std::vector<std::int64_t>{0x80 | one, 60, 20}) == 1);
}

TEST_CASE("An Instrument with nothing for single notes gets those of the most recent one",
          "[plugins][MPE-5][TEST-28][test_plugins]")
{
    const tp::ScopedEnvironment midi("EVENFLOW_TEST_PLUGIN_NOTES", "midi");
    Session session(tp::Format::clap);
    session.play_two();
    CHECK(session.engine.plugins().expression_way(session.plugin) == ExpressionWay::most_recent);
    const auto sent = midi_of(session.events({"midi"}));
    // The first note's Bend and Pressure are not heard: the second is the later one.
    CHECK(std::ranges::count(sent, std::vector<std::int64_t>{0xB0, 74, 127}) == 1);
    CHECK(std::ranges::none_of(sent, [](const std::vector<std::int64_t>& message) {
        return (message[0] & 0xF0) == 0xD0;
    }));

    // It is said, for what the track has of it.
    const auto said = [&session](bool mpe) {
        return evenflow::app::unexpressed(session.project.track(session.keys),
                                          session.engine.plugins(),
                                          {{.name = "Keys", .mpe = mpe}});
    };
    CHECK(said(true)
          == "The Instrument on Keys takes no expression of single notes: it has that of the "
             "latest one.");
    CHECK(said(false).empty());
    const ClipId clip = session.project.create_midi_clip(session.keys, 0).id;
    session.project.add_midi_note(
        clip, {.pitch = 60,
               .length = ticks_per_quarter_note,
               .curves = NoteCurves().with(NoteExpressionKind::slide, {{.tick = 0, .value = 1.0}})});
    CHECK_FALSE(said(false).empty());
}

TEST_CASE("A clip plays the curves of its notes into a plugin",
          "[plugins][MPE-2][MPE-5][TEST-28][test_plugins]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(format == tp::Format::vst3);
    Session session(format, false);
    const ClipId clip = session.project.create_midi_clip(session.keys, 0).id;
    session.project.add_midi_note(
        session.project.clip_at(session.keys, 0),
        {.pitch = 60,
         .start = 0,
         .length = ticks_per_quarter_note,
         .release = 33,
         .curves = NoteCurves().with(NoteExpressionKind::bend,
                                     {{.tick = 0, .value = 0.0},
                                      {.tick = ticks_per_quarter_note, .value = 12.0}})});
    session.engine.update(session.project);
    REQUIRE(session.engine.launch_clip(session.keys, clip));
    session.device.step(30'000);

    const Names names = names_in(format);
    const auto on = session.events({"note_on"});
    REQUIRE(on.size() >= 1);
    const auto frame_of = [](const tp::LoggedEvent& event) {
        return static_cast<double>(event.integer("block") * block + event.integer("offset"));
    };
    std::size_t told = 0;
    double off = 0.0;
    for (const tp::LoggedEvent& event : session.events({"note_expr"})) {
        if (event.integer("note_id") == on[0].integer("note_id")
            && event.integer("expr") == names.tuning) {
            // 12 semitones in the 24 000 frames of a beat.
            const double due = (frame_of(event) - frame_of(on[0])) / 24'000.0 * 12.0;
            off = std::max(off, std::abs(semitones(format, event.real("value")) - due));
            ++told;
        }
    }
    CHECK(told > 100);
    CHECK(off < 0.1);
    const auto ends = session.events({"note_off"});
    REQUIRE(ends.size() >= 1);
    CHECK(ends[0].real("velocity") == Approx(33.0 / 127.0).margin(1e-6));
}

TEST_CASE("Modulation moves the volume, pan and tuning of each note of a VST3 plugin",
          "[plugins][MPE-6][VOX-3][TEST-28][test_plugins]")
{
    Session session(tp::Format::vst3, false);
    session.device.step(block);
    const auto parameters = session.engine.plugins().parameters(session.plugin);
    const auto tuning = std::ranges::find(parameters, std::string("Each note's tuning (semitones)"),
                                          &PluginParameter::name);
    REQUIRE(tuning != parameters.end());
    CHECK(tuning->per_note);
    CHECK(std::ranges::count_if(parameters, &PluginParameter::per_note) == 3);

    // By its velocity each note is so much higher: 12 semitones at the most.
    session.project.add_offset(NoteValueSource{.track = session.keys, .value = NoteValue::velocity},
                               PluginParameterDestination{session.plugin, tuning->id},
                               12.0 / (tuning->max - tuning->min));
    const ClipId clip = session.project.create_midi_clip(session.keys, 0).id;
    for (const auto& [pitch, velocity] : {std::pair{60, 127}, std::pair{64, 64}}) {
        session.project.add_midi_note(session.project.clip_at(session.keys, 0),
                                      {.pitch = static_cast<std::uint8_t>(pitch),
                                       .start = 0,
                                       .length = ticks_per_quarter_note,
                                       .velocity = static_cast<std::uint8_t>(velocity)});
    }
    session.engine.update(session.project);
    REQUIRE(session.engine.launch_clip(session.keys, clip));
    session.device.step(12'000);

    std::map<std::int64_t, std::int64_t> velocities; // by note
    for (const tp::LoggedEvent& event : session.events({"note_on"})) {
        velocities[event.integer("note_id")] = std::llround(event.real("velocity") * 127.0);
    }
    REQUIRE(velocities.size() == 2);
    std::map<std::int64_t, double> last;
    for (const tp::LoggedEvent& event : session.events({"note_expr"})) {
        if (event.integer("expr") == names_in(tp::Format::vst3).tuning) {
            last[event.integer("note_id")] = semitones(tp::Format::vst3, event.real("value"));
        }
    }
    REQUIRE(last.size() == 2);
    for (const auto& [id, velocity] : velocities) {
        CAPTURE(velocity);
        CHECK(last[id] == Approx(12.0 * static_cast<double>(velocity) / 127.0).margin(0.05));
    }
}

TEST_CASE("Where a clip stops within a note's curves, the next note has none of them",
          "[plugins][MPE-8][TEST-28][test_plugins]")
{
    const tp::ScopedEnvironment midi("EVENFLOW_TEST_PLUGIN_NOTES", "midi");
    Session session(tp::Format::clap, false);
    using Kind = NoteExpressionKind;
    const ClipId curved = session.project.create_midi_clip(session.keys, 0).id;
    session.project.add_midi_note(
        curved, {.pitch = 60,
                 .length = 4 * ticks_per_quarter_note,
                 .curves = NoteCurves()
                               .with(Kind::pressure, {{.tick = 0, .value = 1.0}})
                               .with(Kind::bend, {{.tick = 0, .value = 0.0},
                                                  {.tick = 4 * ticks_per_quarter_note,
                                                   .value = 2.0}})});
    (void)session.project.add_scene();
    const ClipId plain = session.project.create_midi_clip(session.keys, 1).id;
    session.project.add_midi_note(plain, {.pitch = 62, .length = ticks_per_quarter_note});
    session.engine.update(session.project);
    REQUIRE(session.engine.launch_clip(session.keys, curved));
    session.device.step(20'000);
    REQUIRE(session.engine.stop_track(session.keys));
    session.device.step(5'000);
    const std::size_t before = session.events({"midi"}).size();
    REQUIRE(session.engine.launch_clip(session.keys, plain));
    session.device.step(5'000);

    auto sent = midi_of(session.events({"midi"}));
    const auto last_bend = std::ranges::find_if(
        sent.begin(), sent.begin() + static_cast<std::ptrdiff_t>(before),
        [](const std::vector<std::int64_t>& message) { return message[0] == 0xE0; });
    CHECK(last_bend != sent.begin() + static_cast<std::ptrdiff_t>(before));
    sent.erase(sent.begin(), sent.begin() + static_cast<std::ptrdiff_t>(before));
    // Before it starts, and nothing afterwards.
    const auto on = std::ranges::find(sent, std::vector<std::int64_t>{0x90, 62, 100});
    REQUIRE(on != sent.end());
    CHECK(std::find(sent.begin(), on, std::vector<std::int64_t>{0xE0, 0, 64}) != on);
    CHECK(std::find(sent.begin(), on, std::vector<std::int64_t>{0xD0, 0, 0}) != on);
    CHECK(std::none_of(on, sent.end(), [](const std::vector<std::int64_t>& message) {
        return message[0] == 0xE0 || message[0] == 0xD0;
    }));
}
