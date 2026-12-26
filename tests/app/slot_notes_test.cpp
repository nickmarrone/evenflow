// SPDX-License-Identifier: AGPL-3.0-or-later

// Add notes to the clip of a Slot (GRID-76): each at the place of the clip that is heard when
// it is played.

#include "recording_bench.hpp"
#include "../support/device.hpp"

#include <evenflow/app/slot_notes.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <vector>

using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;

using namespace evenflow::test;

namespace {

constexpr Tick bar = 4 * beat;

// An armed MIDI Track with a clip of one bar, a note on its first beat, in its first Slot.
struct Loop {
    Bench bench;
    TrackId keys{};
    ClipId clip{};
    std::uint64_t begun = 0; // on which frame the transport started

    explicit Loop(std::uint32_t buffer = 128, const LoopbackDevice::Latency& latency = {})
        : bench(buffer, latency)
    {
        set_midi_inputs(bench.engine, {{.name = "Keyboard"}});
        set_midi_outputs(bench.engine, {{.name = "Out"}});
        (void)bench.session->editor().edit("Keys", [&] {
            keys = project().add_midi_track("Keys");
            project().set_track_midi_input(keys, MidiInputSource{.port = "Keyboard"});
            project().set_track_midi_output(keys, MidiOutputTarget{.port = "Out", .channel = 1});
            clip = project().create_midi_clip(keys, 0).id;
            project().add_midi_note(clip, {.pitch = 36, .start = 0, .length = beat / 4});
        });
        bench.run(256);
        bench.engine.recorder().arm(keys, true);
    }
    Project& project() { return bench.project(); }
    SlotNotes& notes() { return bench.session->slot_notes(); }
    const std::vector<MidiNote>& there() { return project().track(keys).slots[0].clip.midi()->notes; }
    void start()
    {
        begun = bench.device->frames_run();
        notes().press(keys, 0); // which launches it, and that starts the transport
    }
    void key(double beats, std::uint8_t pitch, std::uint8_t velocity)
    {
        bench.device->send_midi(0,
                                begun + bench.device->output_latency_frames()
                                    + static_cast<std::uint64_t>(beats * 24'000.0),
                                velocity > 0 ? MidiMessage::note_on(0, pitch, velocity)
                                             : MidiMessage::note_off(0, pitch));
    }
    void note(double from, double to, std::uint8_t pitch, std::uint8_t velocity = 90)
    {
        key(from, pitch, velocity);
        key(to, pitch, 0);
    }
    // The beats, since the start, on which that pitch began to sound at the port.
    std::vector<double> heard(std::uint8_t pitch)
    {
        std::vector<double> beats;
        for (const LoopbackDevice::MidiRecord& event : bench.device->midi_events(0)) {
            if (event.message.is_note_on() && event.message.data1 == pitch) {
                beats.push_back((static_cast<double>(event.frame) - static_cast<double>(begun))
                                / 24'000.0);
            }
        }
        return beats;
    }
};

bool near(double a, double b) { return std::abs(a - b) < 0.01; }
bool near(Tick a, Tick b) { return std::abs(a - b) < beat / 100; }

} // namespace

TEST_CASE("Notes added to a clip in one pass are heard in the next on their places",
          "[app][GRID-76]")
{
    const std::uint32_t buffer = GENERATE(64u, 1'024u);
    Loop loop(buffer, {.input = 300, .output = 500});
    CHECK(loop.notes().can_add(loop.keys, 0));
    CHECK_FALSE(loop.notes().can_add(loop.keys, 1));
    CHECK_FALSE(loop.notes().can_add(loop.bench.song, 0));
    loop.start();
    loop.note(1.5, 2.0, 60);
    loop.note(5.0, 5.5, 64, 70); // in the second pass
    // New notes are handed over at most every 100 ms, in which the bench plays the lot.
    for (int beats = 0; beats < 10; beats += 2) {
        loop.bench.run(second);
        std::this_thread::sleep_for(std::chrono::milliseconds(110));
    }
    CHECK(loop.notes().adds(loop.keys, 0));
    CHECK(loop.there().size() == 1); // the document has them once it ends
    const std::vector<double> first = loop.heard(60);
    const std::vector<double> second_one = loop.heard(64);
    CAPTURE(buffer, first, second_one, loop.heard(36));
    CHECK(std::ranges::count_if(first, [](double at) { return near(at, 5.5); }) == 1);
    CHECK(std::ranges::count_if(first, [](double at) { return near(at, 9.5); }) == 1);
    CHECK(std::ranges::count_if(second_one, [](double at) { return near(at, 9.0); }) == 1);

    loop.notes().press(loop.keys, 0);
    CHECK_FALSE(loop.notes().adds(loop.keys, 0));
    REQUIRE(loop.there().size() == 3);
    CHECK(near(loop.there()[1].start, beat));
    CHECK(near(loop.there()[1].length, beat / 2));
    CHECK(loop.there()[1].velocity == 70);
    CHECK(near(loop.there()[2].start, 3 * beat / 2));
    CHECK(near(loop.there()[2].length, beat / 2));
    CHECK(loop.bench.session->history().undo_name() == "Add Notes");
    loop.bench.session->editor().undo();
    CHECK(loop.there().size() == 1);
    CHECK(loop.bench.engine.playback(loop.keys).clip == loop.clip);
}

TEST_CASE("Controllers moved while notes are added are the clip's too", "[app][GRID-76][MID-43]")
{
    Loop loop;
    loop.start();
    const auto wheel = [&](double beats, std::uint8_t value) {
        loop.bench.device->send_midi(0,
                                     loop.begun + loop.bench.device->output_latency_frames()
                                         + static_cast<std::uint64_t>(beats * 24'000.0),
                                     MidiMessage::control_change(0, 1, value));
    };
    wheel(1.0, 10);
    wheel(2.0, 20);
    wheel(3.0, 30); // held on into the second pass, up to its first beat
    wheel(4.5, 40);
    loop.bench.run(3 * second);
    loop.notes().press(loop.keys, 0);
    const MidiClip& clip = *loop.project().track(loop.keys).slots[0].clip.midi();
    CHECK(clip.notes.size() == 1);
    REQUIRE(clip.controllers.size() == 1);
    const ControllerCurve& curve = clip.controllers[0];
    CHECK(curve.value_at(beat / 4) == 30);
    CHECK(curve.value_at(beat + beat / 2) == 10);
    CHECK(curve.value_at(2 * beat + beat / 2) == 20);
    CHECK(curve.value_at(3 * beat + beat / 2) == 30);
    loop.bench.session->editor().undo();
    CHECK(loop.project().track(loop.keys).slots[0].clip.midi()->controllers.empty());
}

TEST_CASE("A note held across the end of the loop ends there", "[app][GRID-76]")
{
    Loop loop;
    loop.start();
    loop.note(3.0, 5.0, 60);
    loop.bench.run(3 * second);
    loop.notes().press(loop.keys, 0);
    REQUIRE(loop.there().size() == 2);
    CHECK(near(loop.there()[1].start, 3 * beat));
    CHECK(loop.there()[1].end() == bar);
}

TEST_CASE("A note of the same pitch gives way to one that is added", "[app][GRID-76][MID-25]")
{
    Loop loop;
    (void)loop.bench.session->editor().edit("Long", [&] {
        loop.project().add_midi_note(loop.clip, {.pitch = 60, .start = beat, .length = 2 * beat});
    });
    loop.start();
    loop.note(2.0, 2.5, 60, 40);
    loop.bench.run(2 * second);
    loop.notes().press(loop.keys, 0);
    REQUIRE(loop.there().size() == 3);
    CHECK(valid_notes(loop.there()));
    CHECK(near(loop.there()[1].length, beat));
    CHECK(loop.there()[2].velocity == 40);
}

TEST_CASE("What is played goes where the clip is after a nudge, a launch and at another tempo",
          "[app][GRID-76][GRID-52]")
{
    Loop loop;
    loop.start();
    loop.bench.run(second); // two beats
    const int how = GENERATE(0, 1, 2);
    CAPTURE(how);
    if (how == 0) { // a beat on
        (void)loop.bench.session->editor().edit("Beats", [&] {
            loop.project().set_launch_quantization({.grid = QuantizationGrid::quarter_note});
        });
        loop.bench.run(256);
        REQUIRE(loop.bench.engine.nudge(loop.keys, beat));
    } else if (how == 1) { // from the start, on the next beat
        (void)loop.bench.session->editor().edit("Beats", [&] {
            loop.project().set_launch_quantization({.grid = QuantizationGrid::quarter_note});
        });
        loop.bench.run(256);
        REQUIRE(loop.bench.engine.launch_clip(loop.keys, loop.clip));
    } else {
        loop.bench.session->set_tempo(Tempo::from_bpm(60.0));
    }
    loop.bench.run(second);
    // Wherever that is, by what the clip itself sounds like: its note is on its start.
    const std::uint64_t now = loop.bench.device->frames_run() + 4'800;
    loop.bench.device->send_midi(0, now, MidiMessage::note_on(0, 60, 90));
    loop.bench.device->send_midi(0, now + 4'800, MidiMessage::note_off(0, 60));
    loop.bench.run(second / 2);
    // The clip has it a tenth of a second later, by the clock on the wall.
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    loop.bench.run(9 * second);
    const std::vector<double> own = loop.heard(36);
    const std::vector<double> added = loop.heard(60);
    loop.notes().press(loop.keys, 0);
    REQUIRE(loop.there().size() == 2);
    REQUIRE(own.size() >= 2);
    REQUIRE(added.size() >= 3); // as it was played, and in the passes since
    const auto before = std::ranges::lower_bound(own, added.back());
    REQUIRE(before != own.begin());
    const double beats = (added.back() - *std::prev(before)) * (how == 2 ? 0.5 : 1.0);
    CHECK(near(static_cast<double>(loop.there()[1].start) / static_cast<double>(beat), beats));
    // And as far into the clip as it was when it was played.
    const double played = (static_cast<double>(now) - static_cast<double>(loop.begun)) / 24'000.0;
    const double pass = how == 2 ? 8.0 : 4.0;
    CHECK(near(std::remainder(added.back() - played, pass), 0.0));
}

TEST_CASE("Nothing is added while the clip does not play, nor once the track is disarmed",
          "[app][GRID-76][UI-154]")
{
    Loop loop;
    loop.bench.session->edit_lock().set(true);
    loop.start();
    CHECK_FALSE(loop.notes().adds(loop.keys, 0));
    loop.bench.session->edit_lock().set(false);
    loop.start();
    loop.bench.run(second);
    REQUIRE(loop.bench.engine.stop_track(loop.keys));
    loop.note(5.0, 5.5, 62);
    loop.bench.run(3 * second);
    CHECK(loop.notes().adds(loop.keys, 0));
    CHECK_FALSE(loop.notes().busy());
    loop.bench.engine.recorder().arm(loop.keys, false);
    loop.bench.run(256);
    CHECK_FALSE(loop.notes().adds(loop.keys, 0));
    CHECK(loop.there().size() == 1);
}
