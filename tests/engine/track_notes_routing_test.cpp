// SPDX-License-Identifier: AGPL-3.0-or-later

// A MIDI Track that takes its notes from another MIDI Track (TRK-26). The loopback
// device records what each of them sends (TEST-2). Notes sent to the Instrument of
// another track are tested with the plugins, in tests/plugins/.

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
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t block_frames = 64;
constexpr std::uint64_t delay = block_frames; // of notes that come in (SYNC-6)

struct Ev {
    std::uint64_t frame = 0;
    std::uint8_t pitch = 0;
    std::uint8_t velocity = 0; // 0 as it ends

    friend bool operator==(const Ev&, const Ev&) = default;
};
std::ostream& operator<<(std::ostream& out, const Ev& ev)
{
    return out << "{frame " << ev.frame << " pitch " << int{ev.pitch} << " vel "
               << int{ev.velocity} << "}";
}

// MIDI Tracks "A", "B" and "C", each sending to a port of its own.
struct Rig {
    Rig()
        : device(engine, AudioFormat{.sample_rate = 48'000.0,
                                     .max_block_frames = block_frames,
                                     .input_channels = 0,
                                     .output_channels = 2,
                                     .midi_output_ports = 3,
                                     .midi_input_ports = 1})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        project.set_track_midi_output(a, MidiOutputTarget{.port = "Out A", .channel = 1});
        project.set_track_midi_output(b, MidiOutputTarget{.port = "Out B", .channel = 1});
        project.set_track_midi_output(c, MidiOutputTarget{.port = "Out C", .channel = 1});
        for (const TrackId track : {a, b, c}) {
            project.set_track_midi_input(track, MidiInputSource{.monitor = InputMonitor::off});
        }
        engine.set_midi_outputs({{"Out A"}, {"Out B"}, {"Out C"}});
        engine.set_midi_inputs({{.name = "Keys"}});
    }
    ~Rig() { device.stop(); }

    void take(TrackId track, TrackId from, InputMonitor monitor = InputMonitor::automatic)
    {
        project.set_track_midi_input(track, MidiInputSource{.monitor = monitor, .track = from});
    }
    // `track` plays what comes in on "Keys".
    void listen(TrackId track)
    {
        project.set_track_midi_input(track,
                                     MidiInputSource{.port = "Keys", .monitor = InputMonitor::on});
    }
    void press(std::uint64_t frame, std::uint8_t pitch)
    {
        device.send_midi(0, frame, MidiMessage::note_on(0, pitch, 100));
    }
    void release(std::uint64_t frame, std::uint8_t pitch)
    {
        device.send_midi(0, frame, MidiMessage::note_off(0, pitch));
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
    TrackId a = project.add_midi_track("A");
    TrackId b = project.add_midi_track("B");
    TrackId c = project.add_midi_track("C");
    Engine engine;
    LoopbackDevice device;
};

} // namespace

TEST_CASE("A MIDI Track plays the notes of the track it takes, on the same samples",
          "[engine][TRK-26]")
{
    Rig rig;
    rig.listen(rig.a);
    // Through a track that comes later in the Grid, and one that comes before it.
    rig.take(rig.c, rig.a);
    rig.take(rig.b, rig.c);
    const bool sends_itself = GENERATE(true, false);
    if (!sends_itself) {
        rig.project.set_track_midi_output(rig.a, std::nullopt);
    }
    // What the track does with its own notes does not matter to the one that takes them.
    rig.project.set_track_mute(rig.a, GENERATE(true, false));
    rig.engine.update(rig.project);

    rig.press(3, 60);
    rig.press(63, 64);
    rig.release(64, 60);
    rig.release(501, 64);
    const std::size_t step = GENERATE(as<std::size_t>{}, 64, 48, 7);
    for (std::size_t run = 0; run < 700; run += step) {
        rig.device.step(step);
    }
    const std::vector<Ev> expected{
        {3 + delay, 60, 100}, {63 + delay, 64, 100}, {64 + delay, 60, 0}, {501 + delay, 64, 0}};
    CHECK(rig.heard(1) == expected);
    CHECK(rig.heard(2) == expected);
    if (!sends_itself) {
        CHECK(rig.heard(0).empty());
    }
}

TEST_CASE("Taken notes play along with the track's own clip", "[engine][TRK-26][MID-11]")
{
    Rig rig;
    rig.take(rig.b, rig.a);
    const Tick quarter = ticks_per_quarter_note;
    const ClipId from = rig.project.create_midi_clip(rig.a, 0).id;
    rig.project.add_midi_note(rig.project.clip_at(rig.a, 0),
        MidiNote{.pitch = 60, .start = 0, .length = quarter, .velocity = 90});
    const ClipId own = rig.project.create_midi_clip(rig.b, 0).id;
    rig.project.add_midi_note(rig.project.clip_at(rig.b, 0),
        MidiNote{.pitch = 48, .start = quarter, .length = quarter, .velocity = 80});
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.a, from));
    REQUIRE(rig.engine.launch_clip(rig.b, own));
    rig.device.step(50'000); // two beats and a little at 120 BPM
    CHECK(rig.heard(0) == std::vector<Ev>{{0, 60, 90}, {24'000, 60, 0}});
    CHECK(rig.heard(1)
          == std::vector<Ev>{{0, 60, 90}, {24'000, 60, 0}, {24'000, 48, 80}, {48'000, 48, 0}});
}

TEST_CASE("Off does not hear a taken track; Auto and On always do", "[engine][TRK-26][TRK-11]")
{
    Rig rig;
    rig.listen(rig.a);
    const InputMonitor monitor =
        GENERATE(InputMonitor::automatic, InputMonitor::on, InputMonitor::off);
    rig.take(rig.b, rig.a, monitor);
    rig.engine.update(rig.project);
    rig.engine.set_selected_track(GENERATE(0, 1) == 0 ? std::optional(rig.a) : std::nullopt);
    rig.press(10, 60);
    rig.release(20, 60);
    rig.device.step(256);
    CHECK(rig.heard(0).size() == 2);
    CHECK(rig.heard(1).size() == (monitor == InputMonitor::off ? 0 : 2));
}

TEST_CASE("A held note ends when the track it is from is taken no more", "[engine][TRK-26][MID-11]")
{
    Rig rig;
    rig.listen(rig.a);
    rig.take(rig.b, rig.a);
    rig.take(rig.c, rig.b);
    rig.engine.update(rig.project);
    rig.press(0, 60);
    rig.device.step(640);
    REQUIRE(rig.heard(2) == std::vector<Ev>{{delay, 60, 100}});

    SECTION("another input")
    {
        rig.project.set_track_midi_input(rig.b, MidiInputSource{.monitor = InputMonitor::off});
    }
    SECTION("another monitor") { rig.take(rig.b, rig.a, InputMonitor::off); }
    SECTION("the track deleted") { rig.project.remove_track(rig.a); }
    SECTION("what that track hears") { rig.project.set_track_midi_input(rig.a, {}); }
    rig.engine.update(rig.project);
    rig.device.step(64);
    const std::vector<Ev> expected{{delay, 60, 100}, {640, 60, 0}};
    CHECK(rig.heard(1) == expected);
    CHECK(rig.heard(2) == expected);
    // It ends once.
    rig.release(704, 60);
    rig.device.step(256);
    CHECK(rig.heard(1) == expected);
    CHECK(rig.heard(2) == expected);
}

TEST_CASE("An edit elsewhere leaves a taken note held", "[engine][TRK-26][MID-11]")
{
    Rig rig;
    rig.listen(rig.a);
    rig.take(rig.b, rig.a);
    rig.engine.update(rig.project);
    rig.press(0, 60);
    rig.device.step(640);
    rig.project.set_track_volume(rig.c, -6.0);
    (void)rig.project.add_midi_track("D");
    rig.engine.update(rig.project);
    rig.device.step(640);
    CHECK(rig.heard(1) == std::vector<Ev>{{delay, 60, 100}});
}
