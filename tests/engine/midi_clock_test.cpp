// SPDX-License-Identifier: AGPL-3.0-or-later

// MIDI clock out (SYNC-1, SYNC-2) through the engine, observed on the loopback
// device's MIDI ports (TEST-2): which messages leave, in which order, and on
// which frames.

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_clock.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/transport.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <ostream>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::MidiBuffer;
using evenflow::engine::MidiClock;
using evenflow::engine::MidiMessage;
using evenflow::engine::MidiNote;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::Project;
using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::TickPosition;
using evenflow::engine::TickRate;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TrackId;
using evenflow::engine::TransportBlock;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_outputs;

namespace evenflow::engine {
// For the messages of a failed check.
static std::ostream& operator<<(std::ostream& out, const LoopbackDevice::MidiRecord& record)
{
    return out << record.frame << ": " << std::hex << int{record.message.status} << " "
               << int{record.message.data1} << " " << int{record.message.data2} << std::dec;
}
static bool operator==(const LoopbackDevice::MidiRecord& a, const LoopbackDevice::MidiRecord& b)
{
    return a.frame == b.frame && a.message == b.message;
}
} // namespace evenflow::engine

namespace {

using Records = std::vector<LoopbackDevice::MidiRecord>;

constexpr std::uint32_t synced = 0;
constexpr std::uint32_t plain = 1;
constexpr std::int64_t sample_rate = 48000;

// The first frame at or after clock `n` from the beginning (TR-6): a clock lasts
// 60 / 24 seconds over the BPM, so at h hundredths of a BPM it is
// ceil(n * 250 * rate / h).
std::uint64_t frame_of_clock(std::int64_t n, std::int32_t hundredths_of_bpm = 12'000)
{
    return static_cast<std::uint64_t>((n * 250 * sample_rate + hundredths_of_bpm - 1)
                                      / hundredths_of_bpm);
}

// Two MIDI output ports, the first with its clock on.
struct Rig {
    explicit Rig(std::uint32_t block_frames = 64)
        : device(engine, AudioFormat{.sample_rate = static_cast<double>(sample_rate),
                                     .max_block_frames = block_frames,
                                     .input_channels = 0,
                                     .output_channels = 2,
                                     .midi_output_ports = 2})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        sync(true);
        engine.update(project);
        device.start();
    }
    ~Rig() { device.stop(); }

    void sync(bool on) { set_midi_outputs(engine, {{"Synced", on}, {"Plain"}}); }
    void play() { REQUIRE(engine.transport().play()); }
    void stop() { REQUIRE(engine.transport().stop()); }
    void run(std::size_t frames) { device.step(frames); }
    [[nodiscard]] const Records& sent() const { return device.midi_events(synced); }
    // What was sent other than clocks.
    [[nodiscard]] Records commands() const
    {
        Records others;
        std::ranges::copy_if(sent(), std::back_inserter(others), [](const auto& record) {
            return record.message != MidiMessage::clock();
        });
        return others;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    LoopbackDevice device;
};

} // namespace

TEST_CASE("The messages of a MIDI clock have their size on the wire", "[engine][SYNC-1]")
{
    CHECK(MidiMessage::clock().size() == 1);
    CHECK(MidiMessage::start().size() == 1);
    CHECK(MidiMessage::continue_playing().size() == 1);
    CHECK(MidiMessage::stop().size() == 1);
    CHECK(MidiMessage::song_position(0).size() == 3);
    CHECK(MidiMessage::song_position(130) == MidiMessage{0xF2, 2, 1});
    CHECK(MidiMessage::song_position(16383) == MidiMessage{0xF2, 127, 127});
    // Counted from 0 again where the message has no more room.
    CHECK(MidiMessage::song_position(16384 + 5) == MidiMessage::song_position(5));
}

TEST_CASE("A port with Sync on sends 24 clocks for each quarter note, from Start",
          "[engine][SYNC-1][SYNC-2][TR-6]")
{
    const std::int32_t tempo = GENERATE(12'000, 9'731, 99'900, 2'000);
    const std::uint32_t block_frames = GENERATE(64U, 1000U, 4096U);
    CAPTURE(tempo, block_frames);
    Rig rig(block_frames);
    rig.engine.transport().set_tempo(Tempo::from_hundredths_of_bpm(tempo));
    rig.run(100);
    CHECK(rig.sent().empty()); // none while stopped

    const std::uint64_t from = rig.device.frames_run();
    rig.play();
    const std::uint64_t frames = 3 * 24 * frame_of_clock(1, tempo);
    rig.run(frames);
    const Records& sent = rig.sent();
    REQUIRE(sent.size() > 70);
    CHECK(sent[0] == LoopbackDevice::MidiRecord{from, MidiMessage::start()});
    std::int64_t clocks = 0;
    while (frame_of_clock(clocks, tempo) < frames) {
        ++clocks;
    }
    REQUIRE(sent.size() == static_cast<std::size_t>(clocks) + 1);
    for (std::int64_t n = 0; n < clocks; ++n) {
        CHECK(sent[static_cast<std::size_t>(n) + 1]
              == LoopbackDevice::MidiRecord{from + frame_of_clock(n, tempo),
                                            MidiMessage::clock()});
    }
    CHECK(rig.device.midi_events(plain).empty());
}

TEST_CASE("MIDI clock stops with the transport and continues on the next sixteenth",
          "[engine][SYNC-1]")
{
    // At 120 BPM a clock lasts 1 000 frames and a sixteenth 6 000.
    Rig rig;
    rig.play();
    rig.run(6400);
    rig.stop();
    rig.run(640);
    REQUIRE(rig.sent().size() == 1 + 7 + 1);
    CHECK(rig.sent().back() == LoopbackDevice::MidiRecord{6400, MidiMessage::stop()});

    // 6 400 frames in: the next sixteenth is the third one, at 12 000.
    rig.device.clear_midi_events();
    rig.play();
    rig.run(6400);
    const std::uint64_t at = 7040;
    CHECK(rig.sent()
          == Records{{at, MidiMessage::song_position(2)},
                     {at + 600, MidiMessage::clock()},
                     {at + 1600, MidiMessage::clock()},
                     {at + 2600, MidiMessage::clock()},
                     {at + 3600, MidiMessage::clock()},
                     {at + 4600, MidiMessage::clock()},
                     {at + 5600, MidiMessage::continue_playing()},
                     {at + 5600, MidiMessage::clock()}});

    // Back to where that began, and then to the beginning (TR-21), it is Start again.
    rig.stop();
    rig.stop();
    rig.stop();
    rig.run(64);
    rig.device.clear_midi_events();
    rig.play();
    rig.run(64);
    const std::uint64_t again = at + 6400 + 64;
    CHECK(rig.sent()
          == Records{{again, MidiMessage::start()}, {again, MidiMessage::clock()}});
}

TEST_CASE("Stopped before Continue was due, MIDI clock sends no Stop", "[engine][SYNC-1]")
{
    Rig rig;
    rig.play();
    rig.run(64);
    rig.stop();
    rig.run(64);
    rig.device.clear_midi_events();
    rig.play();
    rig.run(1280);
    rig.stop();
    rig.run(6400);
    CHECK(rig.commands() == Records{{128, MidiMessage::song_position(1)}});
}

TEST_CASE("A jump while playing stops what follows the clock and places it again",
          "[engine][SYNC-1]")
{
    Rig rig;
    rig.play();
    rig.run(640);
    // Within one block: back to the beginning, and playing on.
    rig.stop();
    rig.stop();
    rig.play();
    rig.run(64);
    CHECK(rig.sent()
          == Records{{0, MidiMessage::start()},
                     {0, MidiMessage::clock()},
                     {640, MidiMessage::stop()},
                     {640, MidiMessage::start()},
                     {640, MidiMessage::clock()}});
}

TEST_CASE("Sync switched on while playing joins, and switched off stops", "[engine][SYNC-1][SYNC-4]")
{
    Rig rig;
    rig.sync(false);
    rig.play();
    rig.run(6400);
    CHECK(rig.sent().empty());
    rig.sync(true);
    rig.run(6400);
    CHECK(rig.commands()
          == Records{{6400, MidiMessage::song_position(2)},
                     {12000, MidiMessage::continue_playing()}});
    rig.sync(false);
    rig.run(6400);
    CHECK(rig.sent().back() == LoopbackDevice::MidiRecord{12800, MidiMessage::stop()});
    // An edit changes nothing.
    rig.sync(true);
    rig.run(12800);
    rig.device.clear_midi_events();
    rig.engine.update(rig.project);
    rig.run(6400);
    CHECK(rig.commands().empty());
    CHECK(rig.sent().size() >= 6);
}

TEST_CASE("A clock leaves before the notes of its tick", "[engine][SYNC-1][MID-11]")
{
    Rig rig;
    const TrackId track = rig.project.add_midi_track("Synth");
    rig.project.set_track_midi_output(track, MidiOutputTarget{.port = "Synced", .channel = 1});
    const auto clip = rig.project.create_midi_clip(track, 0).id;
    rig.project.add_midi_note(rig.project.clip_at(track, 0), MidiNote{.pitch = 60,
                                                 .start = 0,
                                                 .length = ticks_per_quarter_note / 24,
                                                 .velocity = 100});
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(track, clip));
    rig.run(1280);
    const Records& sent = rig.sent();
    REQUIRE(sent.size() == 5);
    CHECK(sent[0].message == MidiMessage::start());
    CHECK(sent[1].message == MidiMessage::clock());
    CHECK(sent[2].message.is_note_on());
    CHECK(sent[3] == LoopbackDevice::MidiRecord{1000, MidiMessage::clock()});
    CHECK(sent[4].message.is_note_off());
}

TEST_CASE("A song position counts on past the room the message has", "[engine][SYNC-1]")
{
    MidiClock clock;
    MidiBuffer port;
    const Tick sixteenth = MidiClock::ticks_per_sixteenth;
    const Tick tick = 16384 * sixteenth + 1;
    const TransportBlock block(true, TickPosition{.tick = tick, .fraction = 0},
                               TickRate(48'000, Tempo{}), 1, tick, tick + 1, {.starts = true});
    clock.process(block, true, port);
    REQUIRE(port.size() == 1);
    CHECK(port.events()[0].message == MidiMessage::song_position(1));
}

TEST_CASE("As the engine stops, so does what follows its clock", "[engine][SYNC-1][CV-7]")
{
    Engine engine;
    TempFolder folder;
    const Project project{folder.path(), 1};
    set_midi_outputs(engine, {{"Synced", true}});
    engine.prepare(AudioFormat{.sample_rate = 48000.0,
                               .max_block_frames = 64,
                               .input_channels = 0,
                               .output_channels = 0,
                               .midi_output_ports = 1});
    engine.update(project);
    REQUIRE(engine.transport().play());
    MidiBuffer port;
    MidiBuffer* const ports[] = {&port};
    const evenflow::engine::AudioBlock block{
        .inputs = {}, .outputs = {}, .frames = 64, .midi_outputs = ports};
    engine.process(block);
    CHECK(port.size() == 2);
    engine.release();
    engine.process(block);
    REQUIRE(port.size() == 1);
    CHECK(port.events()[0].message == MidiMessage::stop());
    engine.process(block);
    CHECK(port.size() == 0);
}

TEST_CASE("A locate while playing sends Stop, the new place and Continue, or Start, and every clock",
          "[engine][SYNC-14][SYNC-1]")
{
    Rig rig;
    rig.play();
    rig.run(9'600);
    // Between two sixteenths: it goes on at the second.
    constexpr Tick sixteenth = ticks_per_quarter_note / 4;
    REQUIRE(rig.engine.transport().locate(40 * sixteenth + 1));
    rig.run(9'600);
    REQUIRE(rig.engine.transport().locate(0));
    rig.run(9'600);
    constexpr std::uint64_t first = 9'600 + 64;
    constexpr std::uint64_t second = 19'200 + 64;
    const TickRate rate(sample_rate, Tempo{});
    const auto clocks_from = [&](Records& into, std::uint64_t frame, Tick tick, std::uint64_t end) {
        constexpr Tick clock = ticks_per_quarter_note / 24;
        for (Tick next = (tick + clock - 1) / clock * clock;; next += clock) {
            const std::uint64_t at =
                frame + static_cast<std::uint64_t>(rate.samples_until({.tick = tick}, next));
            if (at >= end) {
                break;
            }
            if (tick != 0 && next == 41 * sixteenth) {
                into.push_back({at, MidiMessage::continue_playing()});
            }
            into.push_back({at, MidiMessage::clock()});
        }
    };
    Records expected{{0, MidiMessage::start()}};
    clocks_from(expected, 0, 0, first);
    expected.push_back({first, MidiMessage::stop()});
    expected.push_back({first, MidiMessage::song_position(41)});
    clocks_from(expected, first, 40 * sixteenth + 1, second);
    expected.push_back({second, MidiMessage::stop()});
    expected.push_back({second, MidiMessage::start()});
    clocks_from(expected, second, 0, 28'800);
    CHECK(rig.sent() == expected);
}

TEST_CASE("Each return of the loop sends Stop, the place and Continue, and no clock is lost",
          "[engine][SYNC-14][TR-19][scenario-33]")
{
    Rig rig;
    constexpr Tick quarter = ticks_per_quarter_note;
    rig.project.set_loop_range({.start = quarter, .end = 2 * quarter});
    rig.project.set_loops(true);
    rig.engine.update(rig.project);
    rig.play();
    rig.run(96'000);
    Records expected{{0, MidiMessage::start()}};
    for (std::int64_t clock = 0; clock < 4 * 24; ++clock) {
        const std::uint64_t frame = frame_of_clock(clock);
        if (clock >= 48 && clock % 24 == 0) {
            expected.push_back({frame, MidiMessage::stop()});
            expected.push_back({frame, MidiMessage::song_position(4)});
            expected.push_back({frame, MidiMessage::continue_playing()});
        }
        expected.push_back({frame, MidiMessage::clock()});
    }
    CHECK(rig.sent() == expected);
}
