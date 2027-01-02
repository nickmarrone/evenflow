// SPDX-License-Identifier: AGPL-3.0-or-later

// Where several things come within one block, each of which begins another part of it: a place
// that is gone to, the end of the loop range, a stop, another tempo or time signature, a Scene.

#include "../support/arrange.hpp"
#include "../support/device.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t long_block = 4'096;

// A MIDI Track that plays to "Synth", and a pad of "Desk" that plays and stops.
struct Rig {
    explicit Rig(std::uint32_t block)
        : device(engine, {.sample_rate = static_cast<double>(rate),
                          .max_block_frames = block,
                          .input_channels = 0,
                          .output_channels = 2,
                          .midi_output_ports = 1,
                          .midi_input_ports = 1})
    {
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 1});
        DeviceConnections connections = engine.connections();
        connections.midi_outputs = {{"Synth"}};
        connections.midi_inputs = {{.name = "Desk", .remote = true}};
        connections.triggers = {{.id = 1,
                                 .port = "Desk",
                                 .control = {.kind = ControlKind::note, .number = 36},
                                 .does = ControlTrigger::Does::play_or_stop}};
        engine.connect(std::move(connections));
        // A note on every sixteenth of eight bars, and each of another pitch.
        const ClipId clip = project.create_midi_clip(track, 0).id;
        project.set_midi_clip_length(clip, 8 * bar);
        for (std::uint8_t n = 0; n < 8 * 16; ++n) {
            project.add_midi_note(clip, {.pitch = n,
                                         .start = n * (quarter / 4),
                                         .length = quarter / 4,
                                         .velocity = 90});
        }
        project.set_midi_clip_loop(copy_to_timeline(project, clip, track, 0), false);
    }
    ~Rig() { device.stop(); }

    void loop(Tick start, Tick end)
    {
        project.set_loop_range({.start = start, .end = end});
        project.set_loops(true);
    }
    void play(Tick from)
    {
        engine.update(project);
        device.start();
        REQUIRE(engine.transport().locate(from));
        REQUIRE(engine.transport().play());
    }
    void press(std::int64_t frame)
    {
        device.send_midi(0, static_cast<std::uint64_t>(frame), MidiMessage::note_on(0, 36, 100));
    }
    void step(std::int64_t frames) { device.step(static_cast<std::size_t>(frames)); }
    bool plays() { return engine.transport().state().playing; }
    [[nodiscard]] std::vector<Event> heard() const
    {
        std::vector<Event> events;
        for (const auto& event : device.midi_events(0)) {
            const bool on = event.message.is_note_on();
            events.push_back({static_cast<std::int64_t>(event.frame), on, event.message.data1,
                              on ? event.message.data2 : 0});
        }
        std::ranges::sort(events);
        return events;
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Notes");
    Engine engine;
    LoopbackDevice device;
};

// The frame on which the pad stopped it, from the end of the note that was held. What a button
// does comes a buffer late, whatever else is in the block.
std::int64_t stopped_on(Rig& rig, std::int64_t pressed)
{
    rig.play(bar);
    rig.press(pressed);
    rig.step(pressed + 4 * std::int64_t{long_block});
    CHECK_FALSE(rig.plays());
    const std::vector<Event> heard = rig.heard();
    REQUIRE_FALSE(heard.empty());
    CHECK_FALSE(heard.back().on);
    return heard.back().frame;
}

} // namespace

TEST_CASE("A button stops on its frame, whatever comes before it in the same block",
          "[engine][MAP-10][TR-19][TMP-3]")
{
    // Into a block that begins 1 000 frames before the bar line, so many frames after the line.
    const std::int64_t line = 23 * std::int64_t{long_block} + 1'792; // a bar at 120 BPM
    REQUIRE(line == 2 * rate);
    const std::int64_t after = GENERATE(0, 1, 700, 2'000);
    CAPTURE(after);
    const std::int64_t pressed = line - long_block + after;
    // The stop is at the first tick from that frame on, which sounds on it or on the next (TR-6).
    const auto on_time = [&](std::int64_t stopped) {
        CAPTURE(stopped);
        CHECK(stopped >= line + after);
        CHECK(stopped <= line + after + 1);
    };

    SECTION("nothing does")
    {
        Rig rig(long_block);
        on_time(stopped_on(rig, pressed));
    }
    SECTION("the loop goes round")
    {
        Rig rig(long_block);
        rig.loop(bar, 2 * bar);
        on_time(stopped_on(rig, pressed));
    }
    SECTION("the tempo changes")
    {
        Rig rig(long_block);
        rig.project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                                       {.tick = 2 * bar, .tempo = Tempo::from_bpm(61.0)}});
        on_time(stopped_on(rig, pressed));
    }
}

TEST_CASE("A place that stops does so just before the end of the loop too",
          "[engine][TLN-17][TR-19]")
{
    const std::uint32_t block = GENERATE(16U, 441U, long_block);
    CAPTURE(block);
    Rig rig(block);
    const Tick place = 2 * bar - 50;
    rig.project.set_place_stops(rig.project.add_place(place, "End"), true);
    rig.loop(bar, 2 * bar);
    rig.play(bar);
    rig.step(3 * rate);
    CHECK_FALSE(rig.plays());
    // On the first frame at or after it; one is 3.36 ticks long.
    CHECK(rig.engine.transport().state().tick >= place);
    CHECK(rig.engine.transport().state().tick < place + 4);
}

TEST_CASE("What comes close together is heard the same in blocks of any length",
          "[engine][TLN-15][TR-19][TMP-3]")
{
    // All within 30 ms: another tempo, the end of the loop, a time signature, then a place.
    const auto hear = [](std::uint32_t block) {
        Rig rig(block);
        rig.project.set_tempo_changes(
            {{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
             {.tick = bar + 30, .tempo = Tempo::from_bpm(133.0)},
             {.tick = 2 * bar - 40, .tempo = Tempo::from_bpm(97.0)}});
        rig.project.set_place_stops(rig.project.add_place(6 * bar + 300, "End"), true);
        rig.loop(bar, 2 * bar);
        rig.play(bar + quarter);
        rig.step(5 * rate); // twice round
        REQUIRE(rig.engine.transport().go(6 * bar - 30, LaunchQuantization{}));
        rig.step(5 * rate);
        CHECK_FALSE(rig.plays());
        CHECK(rig.engine.transport().state().tick == 6 * bar + 300);
        return rig.heard();
    };
    const std::vector<Event> expected = hear(48); // at most one of them in a block
    CHECK(expected.size() > 60);
    for (const std::uint32_t block : {480U, 1'000U, long_block}) {
        CAPTURE(block);
        CHECK(hear(block) == expected);
    }
}
