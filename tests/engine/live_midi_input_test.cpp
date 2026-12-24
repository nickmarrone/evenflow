// SPDX-License-Identifier: AGPL-3.0-or-later

// Notes that come in on a MIDI input port, played through the MIDI Tracks that
// listen to it (MID-40, TRK-10, TRK-11). The loopback device brings them on an
// exact device frame and records what the tracks send (TEST-2).

#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::IncompatibleSlot;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::MidiInputPort;
using evenflow::engine::MidiInputSource;
using evenflow::engine::MidiMessage;
using evenflow::engine::InputMonitor;
using evenflow::engine::MidiNote;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::Project;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TrackId;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t block_frames = 64;
// A message arriving on frame n is played on n + delay (SYNC-6).
constexpr std::uint64_t delay = block_frames;

// A note that starts (velocity above 0) or ends.
struct Ev {
    std::uint64_t frame = 0;
    std::uint8_t pitch = 0;
    std::uint8_t velocity = 0;

    friend bool operator==(const Ev&, const Ev&) = default;
};
std::ostream& operator<<(std::ostream& out, const Ev& ev)
{
    return out << "{frame " << ev.frame << " pitch " << int{ev.pitch} << " vel "
               << int{ev.velocity} << "}";
}

// Two MIDI Tracks, "one" sending to port "Out 1" and "two" to "Out 2", and two
// MIDI input ports, "Keys" and "Pads".
struct Rig {
    Rig()
        : device(engine, AudioFormat{.sample_rate = 48'000.0,
                                     .max_block_frames = block_frames,
                                     .input_channels = 0,
                                     .output_channels = 2,
                                     .midi_output_ports = 2,
                                     .midi_input_ports = 2})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_track_midi_output(one, MidiOutputTarget{.port = "Out 1", .channel = 1});
        project.set_track_midi_output(two, MidiOutputTarget{.port = "Out 2", .channel = 1});
        engine.set_midi_outputs({{"Out 1"}, {"Out 2"}});
        engine.set_midi_inputs({{.name = "Keys"}, {.name = "Pads"}});
    }
    ~Rig() { device.stop(); }

    // What `track` listens to from now on.
    void listen(TrackId track, InputMonitor monitor, std::optional<std::string> port = {},
                std::optional<std::uint8_t> channel = {})
    {
        project.set_track_midi_input(
            track, MidiInputSource{.port = std::move(port), .channel = channel, .monitor = monitor});
        engine.update(project);
    }
    // A note arriving on `port`, held from frame `from` to `to`.
    void play(std::uint32_t port, std::uint64_t from, std::uint64_t to, std::uint8_t pitch,
              std::uint8_t channel = 1)
    {
        const auto wire = static_cast<std::uint8_t>(channel - 1);
        device.send_midi(port, from, MidiMessage::note_on(wire, pitch, 100));
        device.send_midi(port, to, MidiMessage::note_off(wire, pitch));
    }
    void press(std::uint32_t port, std::uint64_t frame, std::uint8_t pitch)
    {
        device.send_midi(port, frame, MidiMessage::note_on(0, pitch, 100));
    }

    [[nodiscard]] std::vector<Ev> heard(std::uint32_t output) const
    {
        std::vector<Ev> events;
        for (const auto& event : device.midi_events(output)) {
            const MidiMessage& m = event.message;
            REQUIRE((m.is_note_on() || m.is_note_off()));
            events.push_back(
                Ev{event.frame, m.data1, m.is_note_on() ? m.data2 : std::uint8_t{0}});
        }
        return events;
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId one = project.add_midi_track("One");
    TrackId two = project.add_midi_track("Two");
    Engine engine;
    LoopbackDevice device;
};

} // namespace

TEST_CASE("A monitor on Auto lets a MIDI Track be heard while it is selected or armed",
          "[engine][TRK-11][TRK-35][TRK-37]")
{
    Rig rig;
    rig.listen(rig.one, InputMonitor::automatic);
    rig.listen(rig.two, InputMonitor::automatic);
    rig.engine.set_selected_track(rig.one);
    rig.engine.arm(rig.two, true);
    const auto notes = [&rig] {
        const std::uint64_t now = rig.device.frames_run();
        rig.device.clear_midi_events();
        rig.play(0, now, now + 100, 60);
        rig.device.step(8 * block_frames);
        return std::pair{rig.heard(0).size(), rig.heard(1).size()};
    };
    CHECK(notes() == std::pair{std::size_t{2}, std::size_t{2}});
    rig.engine.set_selected_track(std::nullopt);
    CHECK(notes() == std::pair{std::size_t{0}, std::size_t{2}});
    rig.engine.disarm_all();
    CHECK(notes() == std::pair{std::size_t{0}, std::size_t{0}});
    rig.engine.set_selected_track(rig.two);
    CHECK(notes() == std::pair{std::size_t{0}, std::size_t{2}});
    rig.engine.arm(rig.two, true);
    rig.listen(rig.two, InputMonitor::off);
    CHECK(notes() == std::pair{std::size_t{0}, std::size_t{0}});
}

TEST_CASE("Notes that come in play one buffer after the sample they arrived on",
          "[engine][MID-40][SYNC-6]")
{
    Rig rig;
    rig.listen(rig.one, InputMonitor::on);
    rig.device.start();
    rig.play(0, 0, 63, 60);
    rig.play(0, 64, 65, 62);
    rig.play(0, 200, 1'000, 64);
    // However the blocks fall, the delay is the same.
    const std::size_t step = GENERATE(as<std::size_t>{}, 64, 48, 7, 1);
    for (std::size_t run = 0; run < 1'200; run += step) {
        rig.device.step(step);
    }
    CHECK(rig.heard(0)
          == std::vector<Ev>{{0 + delay, 60, 100}, {63 + delay, 60, 0}, {64 + delay, 62, 100},
                             {65 + delay, 62, 0}, {200 + delay, 64, 100}, {1'000 + delay, 64, 0}});
}

TEST_CASE("A note on without velocity ends a note that came in", "[engine][MID-40]")
{
    Rig rig;
    rig.listen(rig.one, InputMonitor::on);
    rig.press(0, 10, 60);
    rig.device.send_midi(0, 20, MidiMessage::note_on(0, 60, 0));
    // Not notes: they play nothing.
    rig.device.send_midi(0, 30, MidiMessage{.status = 0xB0, .data1 = 1, .data2 = 64});
    rig.device.send_midi(0, 31, MidiMessage{.status = 0xE0, .data1 = 0, .data2 = 64});
    rig.device.step(256);
    CHECK(rig.heard(0) == std::vector<Ev>{{10 + delay, 60, 100}, {20 + delay, 60, 0}});
}

TEST_CASE("A track hears the port and channel it listens to", "[engine][TRK-10]")
{
    Rig rig;
    rig.play(0, 10, 20, 60, 1);
    rig.play(1, 12, 22, 61, 1);
    rig.play(0, 14, 24, 62, 16);
    rig.play(1, 16, 26, 63, 16);

    std::optional<std::string> port;
    std::optional<std::uint8_t> channel;
    std::vector<std::uint8_t> pitches;
    SECTION("every port and channel") { pitches = {60, 61, 62, 63}; }
    SECTION("one port, every channel")
    {
        port = "Pads";
        pitches = {61, 63};
    }
    SECTION("every port, one channel")
    {
        channel = 16;
        pitches = {62, 63};
    }
    SECTION("one port, one channel")
    {
        port = "Keys";
        channel = 1;
        pitches = {60};
    }
    SECTION("a port the device does not have") { port = "Gone"; }
    rig.listen(rig.one, InputMonitor::on, port, channel);
    rig.device.step(256);

    std::vector<Ev> expected;
    for (const std::uint8_t pitch : pitches) {
        expected.push_back({10 + 2 * (pitch - std::uint64_t{60}) + delay, pitch, 100});
    }
    for (const std::uint8_t pitch : pitches) {
        expected.push_back({20 + 2 * (pitch - std::uint64_t{60}) + delay, pitch, 0});
    }
    CHECK(rig.heard(0) == expected);
}

TEST_CASE("No track hears a port whose Track switch is off", "[engine][TRK-10][SYNC-4]")
{
    Rig rig;
    rig.engine.set_midi_inputs({{.name = "Keys", .track = false}, {.name = "Pads"}});
    rig.listen(rig.one, InputMonitor::on);
    rig.listen(rig.two, InputMonitor::on, "Keys");
    rig.play(0, 10, 20, 60);
    rig.play(1, 10, 20, 61);
    rig.device.step(256);
    CHECK(rig.heard(0) == std::vector<Ev>{{10 + delay, 61, 100}, {20 + delay, 61, 0}});
    CHECK(rig.heard(1).empty());
}

TEST_CASE("Auto monitoring follows the selected track", "[engine][TRK-11]")
{
    Rig rig;
    // Auto is what a new track starts with.
    rig.engine.update(rig.project);
    rig.play(0, 0, 10, 60);
    rig.device.step(128);
    CHECK(rig.heard(0).empty());
    CHECK(rig.heard(1).empty());

    rig.engine.set_selected_track(rig.one);
    rig.play(0, 128, 140, 61);
    rig.press(0, 150, 62);
    rig.device.step(128);
    CHECK(rig.heard(0)
          == std::vector<Ev>{{128 + delay, 61, 100}, {140 + delay, 61, 0}, {150 + delay, 62, 100}});
    CHECK(rig.heard(1).empty());

    // The note still held ends on the track that is no longer selected, and the
    // next ones play on the other.
    rig.device.clear_midi_events();
    rig.engine.set_selected_track(rig.two);
    rig.play(0, 256, 270, 63);
    rig.device.step(128);
    CHECK(rig.heard(0) == std::vector<Ev>{{256, 62, 0}});
    CHECK(rig.heard(1) == std::vector<Ev>{{256 + delay, 63, 100}, {270 + delay, 63, 0}});

    rig.device.clear_midi_events();
    rig.engine.set_selected_track(std::nullopt);
    rig.play(0, 384, 390, 64);
    rig.device.step(128);
    CHECK(rig.heard(0).empty());
    CHECK(rig.heard(1).empty());
}

TEST_CASE("On is heard whatever is selected, and Off never", "[engine][TRK-11]")
{
    Rig rig;
    rig.listen(rig.one, InputMonitor::on);
    rig.listen(rig.two, InputMonitor::off);
    rig.engine.set_selected_track(rig.two);
    rig.play(0, 10, 20, 60);
    rig.device.step(256);
    CHECK(rig.heard(0) == std::vector<Ev>{{10 + delay, 60, 100}, {20 + delay, 60, 0}});
    CHECK(rig.heard(1).empty());
}

TEST_CASE("Notes that come in play along with the track's clip", "[engine][MID-40]")
{
    Rig rig;
    const ClipId clip = rig.project.create_midi_clip(rig.one, 0).id;
    // At 120 BPM a quarter note is 24 000 frames: the clip's note runs from
    // frame 1 000 to 3 000.
    rig.project.add_midi_note(rig.project.clip_at(rig.one, 0),
                              MidiNote{.pitch = 60,
                                       .start = ticks_per_quarter_note / 24,
                                       .length = ticks_per_quarter_note / 12,
                                       .velocity = 90});
    rig.listen(rig.one, InputMonitor::on);
    REQUIRE(rig.engine.launch_clip(rig.one, clip));
    rig.play(0, 990 - delay, 1'010 - delay, 64);
    // The clip's own pitch, held beyond the end of the clip's note.
    rig.play(0, 2'000 - delay, 4'000 - delay, 60);
    rig.device.step(5'000);
    CHECK(rig.heard(0)
          == std::vector<Ev>{{990, 64, 100}, {1'000, 60, 90}, {1'010, 64, 0}, {2'000, 60, 0},
                             {2'000, 60, 100}, {4'000, 60, 0}});
}

TEST_CASE("An edit leaves a held note alone unless it changes what the track hears",
          "[engine][MID-40][RT-2]")
{
    Rig rig;
    rig.listen(rig.one, InputMonitor::on);
    rig.press(0, 0, 60);
    rig.device.step(128);
    rig.project.rename_track(rig.one, "Lead");
    rig.engine.update(rig.project);
    rig.device.step(128);
    REQUIRE(rig.heard(0) == std::vector<Ev>{{delay, 60, 100}});

    SECTION("its monitor") { rig.listen(rig.one, InputMonitor::off); }
    SECTION("its port") { rig.listen(rig.one, InputMonitor::on, "Keys"); }
    SECTION("its channel") { rig.listen(rig.one, InputMonitor::on, {}, std::uint8_t{1}); }
    SECTION("the port's Track switch")
    {
        rig.engine.set_midi_inputs({{.name = "Keys", .track = false}, {.name = "Pads"}});
    }
    SECTION("where its notes go")
    {
        rig.project.set_track_midi_output(rig.one, std::nullopt);
        rig.engine.update(rig.project);
    }
    SECTION("the track goes")
    {
        rig.project.remove_track(rig.one);
        rig.engine.update(rig.project);
    }
    rig.device.step(128);
    CHECK(rig.heard(0) == std::vector<Ev>{{delay, 60, 100}, {256, 60, 0}});
}

TEST_CASE("A held note that came in ends when the engine is released", "[engine][MID-40][MID-11]")
{
    Rig rig;
    rig.listen(rig.one, InputMonitor::on);
    rig.press(0, 0, 60);
    rig.device.step(128);
    rig.engine.release();
    rig.device.step(64);
    CHECK(rig.heard(0) == std::vector<Ev>{{delay, 60, 100}, {128, 60, 0}});
}

TEST_CASE("MIDI inputs and what a track listens to are checked", "[engine][TRK-10]")
{
    Rig rig;
    CHECK_THROWS_AS(rig.engine.set_midi_inputs({{.name = ""}}), std::invalid_argument);
    CHECK_THROWS_AS(rig.engine.set_midi_inputs({{.name = "A"}, {.name = "A"}}),
                    std::invalid_argument);
    std::vector<MidiInputPort> many;
    for (std::size_t n = 0; n <= Engine::max_midi_inputs; ++n) {
        many.push_back({.name = std::to_string(n)});
    }
    CHECK_THROWS_AS(rig.engine.set_midi_inputs(many), std::invalid_argument);

    Project& project = rig.project;
    CHECK(project.track(rig.one).midi_input == MidiInputSource{});
    CHECK_THROWS_AS(project.set_track_midi_input(rig.one, {.port = "", .channel = {}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_midi_input(rig.one, {.port = {}, .channel = std::uint8_t{0}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(
        project.set_track_midi_input(rig.one, {.port = {}, .channel = std::uint8_t{17}}),
        std::invalid_argument);
    CHECK(project.track(rig.one).midi_input == MidiInputSource{});
    const TrackId audio = project.add_audio_track("Audio");
    CHECK_THROWS_AS(project.set_track_midi_input(audio, {}), IncompatibleSlot);

    const MidiInputSource input{.port = "Pads", .channel = 4, .monitor = InputMonitor::off};
    project.set_track_midi_input(rig.one, input);
    CHECK(project.track(project.duplicate_track(rig.one)).midi_input == input);
}

// ---- What controllers send (MID-41) ----------------------------------------------

namespace {

struct Sent {
    std::uint64_t frame = 0;
    MidiMessage message;
    friend bool operator==(const Sent&, const Sent&) = default;
};
std::ostream& operator<<(std::ostream& out, const Sent& sent)
{
    return out << "{frame " << sent.frame << ": " << int{sent.message.status} << ' '
               << int{sent.message.data1} << ' ' << int{sent.message.data2} << "}";
}

std::vector<Sent> sent(const Rig& rig, std::uint32_t output)
{
    std::vector<Sent> all;
    for (const auto& event : rig.device.midi_events(output)) {
        all.push_back({event.frame, event.message});
    }
    return all;
}

} // namespace

TEST_CASE("What a controller sends goes where the notes go, on the frame it is due",
          "[engine][MID-41][SYNC-6]")
{
    Rig rig;
    rig.project.set_track_midi_output(rig.one, MidiOutputTarget{.port = "Out 1", .channel = 5});
    rig.listen(rig.one, InputMonitor::on, "Keys", 3);
    // The other track takes the first one's notes, and has the rest with them.
    rig.project.set_track_midi_input(
        rig.two, MidiInputSource{.monitor = InputMonitor::on, .track = rig.one});
    rig.engine.update(rig.project);
    rig.device.step(block_frames);
    rig.device.clear_midi_events();
    const std::uint64_t now = rig.device.frames_run();
    const auto at = [&](std::uint64_t frame, const MidiMessage& message) {
        rig.device.send_midi(0, now + frame, message);
    };
    at(10, MidiMessage::pitch_bend(2, 12'345));
    at(20, MidiMessage::note_on(2, 60, 100));
    at(20, MidiMessage::control_change(2, 1, 77));
    at(70, MidiMessage::channel_pressure(2, 33));
    at(71, MidiMessage::program_change(2, 9));
    at(72, MidiMessage{0xA2, 60, 50});              // pressure on one key: not yet
    at(73, MidiMessage::control_change(4, 1, 99));  // on another channel
    at(90, MidiMessage::note_off(2, 60));
    rig.device.step(8 * block_frames);
    const auto expected = [&](std::uint8_t channel) {
        const std::uint64_t due = now + delay;
        return std::vector<Sent>{{due + 10, MidiMessage::pitch_bend(channel, 12'345)},
                                 {due + 20, MidiMessage::note_on(channel, 60, 100)},
                                 {due + 20, MidiMessage::control_change(channel, 1, 77)},
                                 {due + 70, MidiMessage::channel_pressure(channel, 33)},
                                 {due + 71, MidiMessage::program_change(channel, 9)},
                                 {due + 90, MidiMessage::note_off(channel, 60)}};
    };
    CHECK(sent(rig, 0) == expected(4));
    CHECK(sent(rig, 1) == expected(0));
}

TEST_CASE("No bend, pressure or pedal is left hanging where a track sends no more",
          "[engine][MID-41][MID-11]")
{
    Rig rig;
    rig.listen(rig.one, InputMonitor::on);
    rig.device.step(block_frames);
    const std::uint64_t now = rig.device.frames_run();
    rig.device.send_midi(0, now, MidiMessage::pitch_bend(0, 0));
    rig.device.send_midi(0, now, MidiMessage::channel_pressure(0, 80));
    rig.device.send_midi(0, now, MidiMessage::control_change(0, 64, 127));
    rig.device.send_midi(0, now, MidiMessage::control_change(0, 1, 50));
    rig.device.step(4 * block_frames);
    rig.device.clear_midi_events();
    const int how = GENERATE(0, 1, 2);
    CAPTURE(how);
    if (how == 0) { // it does not hear them any more
        rig.listen(rig.one, InputMonitor::off);
    } else if (how == 1) { // it sends elsewhere
        rig.project.set_track_midi_output(rig.one, MidiOutputTarget{.port = "Out 2", .channel = 1});
        rig.engine.update(rig.project);
    } else {
        rig.project.remove_track(rig.one);
        rig.engine.update(rig.project);
    }
    rig.device.step(4 * block_frames);
    std::vector<MidiMessage> rested;
    for (const Sent& each : sent(rig, 0)) {
        rested.push_back(each.message);
    }
    // The modulation wheel stays where it was put.
    CHECK(rested
          == std::vector<MidiMessage>{MidiMessage::pitch_bend(0, MidiMessage::no_bend),
                                      MidiMessage::channel_pressure(0, 0),
                                      MidiMessage::control_change(0, 64, 0)});
    CHECK(sent(rig, 1).empty());
}
