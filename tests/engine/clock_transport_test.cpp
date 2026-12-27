// SPDX-License-Identifier: AGPL-3.0-or-later

// The transport as the clock source drives it: its Start, Stop, Continue and Song
// Position (SYNC-12), in time with its clocks, and without them once they stop
// coming (SYNC-13).

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/incoming_clock.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/problem.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

using Catch::Approx;
using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::IncomingClock;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::MidiMessage;
using evenflow::engine::MidiNote;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::ProblemKind;
using evenflow::engine::Project;
using evenflow::engine::SceneId;
using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TrackId;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

namespace {

constexpr double rate = 48'000.0;
constexpr std::uint32_t block_frames = 64;
constexpr Tick bar = 4 * ticks_per_quarter_note;
constexpr MidiMessage note_on = MidiMessage::note_on(0, 60, 100);
constexpr MidiMessage note_off = MidiMessage::note_off(0, 60);

// An engine that follows its only input port, with a clip that plays a short note
// on every quarter note of its one bar, for ever, out of a port that sends clock.
struct Rig {
    explicit Rig(double offset_ms = 0.0)
        : device(engine, AudioFormat{.sample_rate = rate,
                                     .max_block_frames = block_frames,
                                     .input_channels = 0,
                                     .output_channels = 2,
                                     .midi_output_ports = 1,
                                     .midi_input_ports = 1})
    {
        project.set_launch_quantization(LaunchQuantization{});
        track = project.add_midi_track("Notes");
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Out", .channel = 1});
        clip = project.create_midi_clip(track, 0).id;
        for (int beat = 0; beat < 4; ++beat) {
            project.add_midi_note(project.clip_at(track, 0),
                                  MidiNote{.pitch = 60,
                                           .start = beat * ticks_per_quarter_note,
                                           .length = ticks_per_quarter_note / 8,
                                           .velocity = 100});
        }
        set_midi_outputs(engine, {{.name = "Out", .sync = true}});
        set_midi_inputs(engine, {{.name = "In", .offset_ms = offset_ms, .sync = true}});
        device.start();
        engine.update(project);
        device.step(block_frames);
    }
    ~Rig() { device.stop(); }

    // `message` comes in on `frame`.
    void send(std::uint64_t frame, MidiMessage message)
    {
        // The device brings it one buffer later than it is sent.
        device.send_midi(0, frame - block_frames, message);
    }
    void run_to(std::uint64_t frame)
    {
        REQUIRE(frame >= device.frames_run());
        device.step(frame - device.frames_run());
    }
    [[nodiscard]] bool playing() { return engine.transport().state().playing; }
    [[nodiscard]] Tick tick() { return engine.transport().state().tick; }
    [[nodiscard]] std::vector<std::uint64_t> sent(MidiMessage message) const
    {
        std::vector<std::uint64_t> frames;
        for (const auto& event : device.midi_events(0)) {
            if (event.message == message) {
                frames.push_back(event.frame);
            }
        }
        return frames;
    }
    [[nodiscard]] int lost_syncs()
    {
        int count = 0;
        while (const auto problem = engine.pop_problem()) {
            count += problem->kind == ProblemKind::lost_sync ? 1 : 0;
        }
        return count;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    LoopbackDevice device;
    TrackId track{};
    ClipId clip{};
};

// What sends the clock: each of its clocks at the tempo of the moment.
struct Source {
    Rig& rig;
    double at;        // the frame of the next clock
    double bpm = 120.0;
    double jitter_ms = 0.0;
    Tick tick = 0;    // of the next clock
    std::mt19937 random{1}; // NOLINT: the same each time

    [[nodiscard]] double period() const { return rate * 60.0 / (24.0 * bpm); }
    void clocks(int count)
    {
        std::uniform_real_distribution<double> early_or_late(-jitter_ms, jitter_ms);
        for (int n = 0; n < count; ++n) {
            const double frame = at + early_or_late(random) * rate / 1000.0;
            rig.send(static_cast<std::uint64_t>(std::llround(frame)), MidiMessage::clock());
            at += period();
            tick += IncomingClock::ticks_per_clock;
        }
    }
    void message(MidiMessage message) const
    {
        rig.send(static_cast<std::uint64_t>(std::llround(at)), message);
    }
    void start()
    {
        message(MidiMessage::start());
        tick = 0;
    }
    // The transport's lead over the source, in milliseconds, at the next block.
    [[nodiscard]] double lead_ms() const
    {
        const double clocks_left =
            (at - static_cast<double>(rig.device.frames_run())) / period();
        const double tick_now =
            static_cast<double>(tick)
            - clocks_left * static_cast<double>(IncomingClock::ticks_per_clock);
        return (static_cast<double>(rig.tick()) - tick_now)
               / static_cast<double>(ticks_per_quarter_note) * 60'000.0 / bpm;
    }
    // Until just before the next clock.
    void run() const { rig.run_to(static_cast<std::uint64_t>(at) - 100); }
};

} // namespace

TEST_CASE("The transport starts on the source's first clock after Start",
          "[engine][midi][SYNC-12]")
{
    Rig rig;
    // Clocks alone start nothing.
    Source source{.rig = rig, .at = 1000.0};
    source.clocks(48);
    source.run();
    CHECK_FALSE(rig.playing());
    CHECK(rig.tick() == 0);

    source.start();
    const auto first = static_cast<std::uint64_t>(source.at);
    source.clocks(48);
    rig.run_to(first - 64);
    CHECK_FALSE(rig.playing());
    source.run();
    CHECK(rig.playing());
    // What it sends on starts on the very frame, and so does each beat.
    CHECK(rig.sent(MidiMessage::start()).size() == 1);
    const auto clocks = rig.sent(MidiMessage::clock());
    REQUIRE(clocks.size() >= 47);
    CHECK(clocks[0] == first);
    CHECK(clocks[24] == first + 24'000);
    CHECK(std::abs(source.lead_ms()) < 0.1);
}

TEST_CASE("Stop stops the transport and Continue goes on from there", "[engine][midi][SYNC-12]")
{
    Rig rig;
    Source source{.rig = rig, .at = 1000.0};
    source.start();
    source.clocks(30);
    source.message(MidiMessage::stop());
    source.run();
    CHECK(rig.playing());
    rig.run_to(static_cast<std::uint64_t>(source.at) + 200);
    CHECK_FALSE(rig.playing());
    const Tick stopped = rig.tick();
    CHECK(std::abs(stopped - 30 * IncomingClock::ticks_per_clock) < 300);
    // A second Stop does not go back to the beginning, as a press of the button does.
    source.at += 5000.0;
    source.message(MidiMessage::stop());
    source.at += 5000.0;
    source.message(MidiMessage::continue_playing());
    source.run();
    CHECK(rig.tick() == stopped);
    const auto resumed = static_cast<std::uint64_t>(source.at);
    const std::size_t clocks_before = rig.sent(MidiMessage::clock()).size();
    source.clocks(24);
    source.run();
    CHECK(rig.playing());
    CHECK(std::abs(source.lead_ms()) < 0.1);
    CHECK(rig.sent(MidiMessage::clock()).at(clocks_before) == resumed);
}

TEST_CASE("Song Position places the transport, and launches take their boundary from it",
          "[engine][midi][SYNC-12][TR-12]")
{
    Rig rig;
    Source source{.rig = rig, .at = 1000.0};
    // The third beat of the second bar.
    source.message(MidiMessage::song_position(24));
    rig.run_to(1200);
    CHECK_FALSE(rig.playing());
    CHECK(rig.tick() == bar + bar / 2);

    source.at = 2000.0;
    source.message(MidiMessage::continue_playing());
    source.tick = bar + bar / 2;
    source.clocks(24);
    source.run();
    CHECK(std::abs(source.lead_ms()) < 0.1);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    source.clocks(48);
    source.run();
    // Half a bar after it started.
    const auto notes = rig.sent(note_on);
    REQUIRE_FALSE(notes.empty());
    CHECK(static_cast<double>(notes[0]) == Approx(2000.0 + 48'000.0).margin(3.0));
}

TEST_CASE("A launch while the source is stopped waits for it to start",
          "[engine][midi][TR-3][SYNC-12]")
{
    Rig rig;
    Source source{.rig = rig, .at = 40'000.0};
    SECTION("a clip")
    {
        REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    }
    SECTION("a Scene")
    {
        const SceneId scene = rig.project.scenes().at(0).id;
        REQUIRE(rig.engine.launch_scene(scene));
    }
    SECTION("a clip without launch quantization")
    {
        rig.project.set_launch_quantization(LaunchQuantization::none());
        rig.engine.update(rig.project);
        REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    }
    rig.device.step(20'000);
    CHECK_FALSE(rig.playing());
    CHECK(rig.engine.playback(rig.track).pending == rig.clip);
    // An edit meanwhile changes nothing.
    rig.engine.update(rig.project);

    source.start();
    source.clocks(48);
    source.run();
    CHECK(rig.engine.playback(rig.track).clip == rig.clip);
    const auto notes = rig.sent(note_on);
    REQUIRE(notes.size() == 2);
    CHECK(notes[0] == 40'000);
    CHECK(notes[1] == 64'000);
}

TEST_CASE("Stop cancels a launch that waits for the source, and Play does not wait",
          "[engine][midi][TR-2][TR-3][SYNC-12]")
{
    Rig rig;
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    rig.device.step(1000);
    REQUIRE(rig.engine.playback(rig.track).pending == rig.clip);
    SECTION("Stop")
    {
        REQUIRE(rig.engine.transport().stop());
        rig.device.step(1000);
        CHECK_FALSE(rig.engine.playback(rig.track).pending);
        Source source{.rig = rig, .at = 5000.0};
        source.start();
        source.clocks(24);
        source.run();
        CHECK(rig.playing());
        CHECK(rig.sent(note_on).empty());
    }
    SECTION("Play")
    {
        REQUIRE(rig.engine.transport().play());
        rig.device.step(1000);
        CHECK(rig.playing());
        CHECK(rig.sent(note_on).size() == 1);
    }
    SECTION("the source is turned off")
    {
        set_midi_inputs(rig.engine, {{.name = "In"}});
        rig.device.step(1000);
        CHECK_FALSE(rig.playing());
        CHECK_FALSE(rig.engine.playback(rig.track).pending);
        REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
        rig.device.step(1000);
        CHECK(rig.sent(note_on).size() == 1);
    }
}

TEST_CASE("Played again while the source plays, the transport joins it", "[engine][midi][SYNC-12]")
{
    Rig rig;
    Source source{.rig = rig, .at = 1000.0};
    source.start();
    source.clocks(48);
    source.run();
    REQUIRE(rig.engine.transport().stop());
    source.clocks(48);
    source.run();
    REQUIRE_FALSE(rig.playing());
    const std::size_t launched = rig.sent(note_on).size();
    SECTION("with Play")
    {
        REQUIRE(rig.engine.transport().play());
    }
    SECTION("with a launch")
    {
        REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    }
    source.clocks(24);
    source.run();
    CHECK(rig.playing());
    CHECK(std::abs(source.lead_ms()) < 0.1);
    CHECK(rig.sent(note_on).size() == launched + (rig.engine.playback(rig.track).clip ? 1 : 0));
}

TEST_CASE("The transport stays in time with the source's clocks", "[engine][midi][SYNC-12]")
{
    Rig rig;
    Source source{.rig = rig, .at = 1000.0, .bpm = 97.3, .jitter_ms = 1.0};
    source.start();
    source.clocks(48);
    source.run();
    // Ten minutes, in which a tempo a few hundredths of a BPM off is seconds away.
    for (int beat = 0; beat < 970; ++beat) {
        source.clocks(24);
        source.run();
        REQUIRE(std::abs(source.lead_ms()) < 2.0);
    }
    // It never had to begin again for that.
    CHECK(rig.sent(MidiMessage::start()).size() == 1);
    CHECK(rig.sent(MidiMessage::stop()).empty());
    CHECK(rig.sent(MidiMessage::clock()).size() == 972U * 24U);
}

TEST_CASE("Play without a Start keeps in time with the nearest clock", "[engine][midi][SYNC-12]")
{
    Rig rig;
    Source source{.rig = rig, .at = 1000.0, .bpm = 110.0};
    source.clocks(48);
    source.run();
    REQUIRE(rig.engine.transport().play());
    source.clocks(48);
    source.run();
    const auto off = [&] {
        constexpr double per_clock = IncomingClock::ticks_per_clock;
        // Both are 100 frames or so before a clock.
        const double clocks =
            (source.at - static_cast<double>(rig.device.frames_run())) / source.period();
        const double apart = static_cast<double>(rig.tick()) / per_clock + clocks;
        return (apart - std::round(apart)) * 60'000.0 / (110.0 * 24.0);
    };
    CHECK(std::abs(off()) < 0.2);
    CHECK(static_cast<double>(rig.tick()) == Approx(2.0 * ticks_per_quarter_note).margin(2000.0));
    source.clocks(24 * 200);
    source.run();
    CHECK(std::abs(off()) < 1.1);
}

TEST_CASE("Start while playing begins again, and what played stops", "[engine][midi][SYNC-12]")
{
    Rig rig;
    Source source{.rig = rig, .at = 1000.0};
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    source.start();
    source.clocks(26);
    source.run();
    CHECK(rig.sent(note_on).size() == 2);
    CHECK(rig.engine.playback(rig.track).clip == rig.clip);
    const auto again = static_cast<std::uint64_t>(source.at);
    source.start();
    source.clocks(48);
    source.run();
    CHECK(rig.playing());
    CHECK(std::abs(source.lead_ms()) < 0.1);
    CHECK(rig.sent(note_on).size() == 2);
    CHECK(rig.sent(note_off).size() == 2);
    CHECK_FALSE(rig.engine.playback(rig.track).clip);
    const auto starts = rig.sent(MidiMessage::start());
    REQUIRE(starts.size() == 2);
    CHECK(again - starts[1] < block_frames);
}

TEST_CASE("Song Position while playing moves the boundaries, not the clips",
          "[engine][midi][SYNC-12][TR-12]")
{
    Rig rig;
    Source source{.rig = rig, .at = 1000.0};
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    source.start();
    source.clocks(36);
    // Where it is already: nothing new.
    source.message(MidiMessage::song_position(6));
    source.clocks(12);
    source.run();
    CHECK(rig.sent(MidiMessage::stop()).empty());
    // From the third beat to the last beat of the ninth bar.
    source.message(MidiMessage::song_position(8 * 16 + 12));
    source.tick = 8 * bar + bar * 3 / 4;
    source.clocks(12);
    source.run();
    CHECK(std::abs(source.lead_ms()) < 0.1);
    CHECK(rig.engine.playback(rig.track).clip == rig.clip);
    REQUIRE(rig.engine.stop_track(rig.track));
    source.clocks(24 * 4);
    source.run();
    // The clip went on with its beat until the bar ended.
    const auto notes = rig.sent(note_on);
    REQUIRE(notes.size() == 3);
    CHECK(static_cast<double>(notes[2]) == Approx(1000.0 + 2 * 24'000.0).margin(3.0));
    CHECK(rig.sent(note_off).size() == 3);
    CHECK_FALSE(rig.engine.playback(rig.track).clip);
}

TEST_CASE("Without its clock the transport plays on, and says so", "[engine][midi][SYNC-13]")
{
    Rig rig;
    Source source{.rig = rig, .at = 1000.0, .bpm = 100.0};
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    source.start();
    source.clocks(24 * 8);
    source.run();
    CHECK(rig.lost_syncs() == 0);
    const double last = source.at - source.period();
    const auto run_past = [&](double seconds) {
        rig.run_to(static_cast<std::uint64_t>(last + seconds * rate));
    };
    run_past(0.99);
    CHECK(rig.lost_syncs() == 0);
    CHECK_FALSE(rig.engine.transport().state().clock_lost);
    run_past(1.01);
    CHECK(rig.engine.transport().state().clock_lost);
    run_past(30.0);
    CHECK(rig.lost_syncs() == 1);
    CHECK(rig.playing());
    CHECK(rig.engine.transport().state().tempo.bpm() == Approx(100.0).margin(0.02));
    // 8 beats less a clock at 100 BPM, and 30 seconds of it.
    const double beats = 8.0 - 1.0 / 24.0 + 50.0;
    CHECK(static_cast<double>(rig.tick()) / ticks_per_quarter_note == Approx(beats).margin(0.02));

    // It comes back a little off, 5 ms later than the transport is.
    source.at = last + 1200.0 * source.period() + 240.0 + 24 * source.period();
    source.tick = Tick{8 * 24 - 1 + 1200 + 24} * IncomingClock::ticks_per_clock;
    source.clocks(96);
    source.run();
    CHECK_FALSE(rig.engine.transport().state().clock_lost);
    CHECK(rig.lost_syncs() == 0);
    CHECK(std::abs(source.lead_ms()) < 0.2);
    CHECK(rig.sent(MidiMessage::start()).size() == 1);
    CHECK(rig.sent(MidiMessage::stop()).empty());
    // Nothing was skipped or played twice on the way: a beat every 28 800 frames or so.
    const auto notes = rig.sent(note_on);
    for (std::size_t n = 1; n < notes.size(); ++n) {
        REQUIRE(static_cast<double>(notes[n] - notes[n - 1]) == Approx(28'800.0).margin(300.0));
    }
}

TEST_CASE("A clock that stops while the transport does is not lost", "[engine][midi][SYNC-13]")
{
    Rig rig;
    Source source{.rig = rig, .at = 1000.0};
    source.start();
    source.clocks(48);
    source.message(MidiMessage::stop());
    rig.run_to(300'000);
    REQUIRE_FALSE(rig.playing());
    // Nor is one that has not come since the transport started on its own.
    REQUIRE(rig.engine.transport().play());
    rig.run_to(600'000);
    CHECK(rig.playing());
    CHECK_FALSE(rig.engine.transport().state().clock_lost);
    CHECK(rig.lost_syncs() == 0);
}

TEST_CASE("The source's offset moves the transport", "[engine][midi][SYNC-3][SYNC-12]")
{
    const double offset_ms = GENERATE(-20.0, 20.0);
    Rig rig{offset_ms};
    Source source{.rig = rig, .at = 10'000.0};
    source.start();
    source.clocks(24 * 8);
    source.run();
    CHECK(source.lead_ms() == Approx(-offset_ms).margin(0.2));
    const auto clocks = rig.sent(MidiMessage::clock());
    REQUIRE_FALSE(clocks.empty());
    // Later than it came to the frame, but never earlier.
    CHECK(clocks[0] == (offset_ms > 0.0 ? 10'960U : 10'000U));
}

TEST_CASE("An Evenflow follows another through a jump of its tempo",
          "[engine][midi][SYNC-11][SYNC-12][acceptance][scenario-7]")
{
    // Acceptance scenario 7.
    Rig leader;
    set_midi_inputs(leader.engine, {});
    leader.device.step(3'000);
    REQUIRE(leader.engine.launch_clip(leader.track, leader.clip));
    leader.device.step(8 * 24'000);
    leader.engine.transport().set_tempo(Tempo::from_bpm(90.0));
    const std::uint64_t jump = leader.device.frames_run();
    leader.device.step(16 * 32'000);
    REQUIRE(leader.engine.transport().stop());
    leader.device.step(1000);

    Rig follower;
    REQUIRE(follower.engine.launch_clip(follower.track, follower.clip));
    constexpr std::uint64_t later = 1000;
    for (const auto& event : leader.device.midi_events(0)) {
        if (event.message.is_clock_message()) {
            follower.send(event.frame + later, event.message);
        }
    }
    follower.run_to(jump + later + 2 * 32'000);
    for (int n = 0; n < 1000; ++n) {
        REQUIRE(follower.engine.transport().state().tempo.bpm() == Approx(90.0).margin(0.02));
        follower.device.step(250);
    }
    follower.run_to(leader.device.frames_run() + later);
    CHECK_FALSE(follower.playing());

    // Note for note the same, within 2 ms but for the two beats after the jump.
    const auto led = leader.sent(note_on);
    const auto followed = follower.sent(note_on);
    REQUIRE(led.size() == followed.size());
    for (std::size_t n = 0; n < led.size(); ++n) {
        const auto off = static_cast<double>(followed[n]) - static_cast<double>(led[n] + later);
        const bool settling = led[n] >= jump && led[n] < jump + 2 * 32'000;
        CAPTURE(n, off);
        CHECK(std::abs(off) < (settling ? 4800.0 : 96.0));
    }
}

TEST_CASE("The loop range does nothing while a clock is followed", "[engine][midi][SYNC-15]")
{
    Rig rig;
    rig.project.set_loop_range({.start = 0, .end = ticks_per_quarter_note});
    rig.project.set_loops(true);
    rig.engine.update(rig.project);
    Source source{rig, 1'024.0};
    source.clocks(24);
    source.start();
    source.clocks(4 * 24);
    rig.run_to(static_cast<std::uint64_t>(source.at) - 500);
    CHECK(rig.playing());
    CHECK(rig.tick() > 3 * ticks_per_quarter_note);
}
