// SPDX-License-Identifier: AGPL-3.0-or-later

// An envelope started by notes, launches and the Retrigger control (TOOL-47), on
// the sample its trigger falls on (MOD-22), through the engine and the loopback
// device (TEST-2): it moves a CV level, whose output shows it.
//
// At 120 BPM and 48 kHz a frame is 3.36 ticks, so a multiple of 25 frames is a
// whole number of ticks: the notes below start and end on such frames.

#include "../support/arrange.hpp"
#include "../support/device.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::copy_to_timeline;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;

namespace {

constexpr double sample_rate = 48000.0;
constexpr std::uint32_t block_frames = 64;
constexpr double span = 10.0;
constexpr double shown_volts = 8.0;
// Main on outputs 0 and 1, then the CV output "Level".
constexpr std::size_t level_channel = 2;
const AudioFormat format{.sample_rate = sample_rate,
                         .max_block_frames = block_frames,
                         .input_channels = 3,
                         .output_channels = 3};

// 10 ms, in frames: each stage below is this long.
constexpr std::size_t stage = 480;

constexpr Tick tick_at(std::int64_t frame)
{
    return frame * 336 / 100;
}

MidiNote note(std::uint8_t pitch, std::int64_t from_frame, std::int64_t to_frame,
              std::uint8_t velocity = 100)
{
    return MidiNote{.pitch = pitch,
                    .start = tick_at(from_frame),
                    .length = tick_at(to_frame) - tick_at(from_frame),
                    .velocity = velocity};
}

// Up in 10 ms, down to half in 10 ms, released in 10 ms, in straight lines.
Envelope counted()
{
    return {.attack_s = 0.010,
            .decay_s = 0.010,
            .release_s = 0.010,
            .sustain = 0.5,
            .attack_curve = 0.0,
            .decay_curve = 0.0,
            .release_curve = 0.0};
}

// Where the counted envelope is `frames` after it started, held.
double held_at(std::size_t frames)
{
    if (frames <= stage) {
        return static_cast<double>(frames) / stage;
    }
    if (frames <= 2 * stage) {
        return 1.0 - 0.5 * static_cast<double>(frames - stage) / stage;
    }
    return 0.5;
}

// Where it is `frames` after it was let go at the sustain level.
double released_at(std::size_t frames)
{
    return std::max(0.0, 0.5 - 0.5 * static_cast<double>(frames) / stage);
}

// A MIDI Track and an Audio Track with a CV level device at 0 V on "Level", and
// an envelope on the MIDI Track, one for all notes, that moves the level by 8 V for
// each 1.
struct Rig {
    Rig()
        : bass(project.add_midi_track("Bass")), audio(project.add_audio_track("Audio")),
          level(project.add_device(audio, CvLevelDevice{.output = "Level"})),
          envelope(project.add_envelope(bass))
    {
        project.set_launch_quantization(LaunchQuantization::none());
        Modulator settings = project.modulator(envelope);
        settings.kind = counted();
        settings.per_voice = false;
        project.set_modulator(settings);
        (void)project.add_offset(envelope, CvLevelDestination{level}, shown_volts / (2.0 * span));
        set_cv_outputs(engine, {{"Level", level_channel, span}});
    }
    ~Rig() { loopback.stop(); }

    // What starts it is patched to its gate (TOOL-47).
    void set_gate(const std::optional<ModulationSource>& source)
    {
        project.set_gate(envelope, source);
    }
    ClipId clip(TrackId track, const std::vector<MidiNote>& notes)
    {
        const ClipId id = project.create_midi_clip(track, 0).id;
        for (const MidiNote& each : notes) {
            project.add_midi_note(project.clip_at(track, 0), each);
        }
        return id;
    }
    void update() { engine.update(project); }
    void run(std::size_t frames)
    {
        loopback.step(frames + (ran == 0 ? block_frames : 0));
        ran += frames;
    }
    // The envelope's value at a frame, as the level shows it.
    [[nodiscard]] double value(std::size_t frame) const
    {
        return static_cast<double>(tap.output(level_channel, frame)) * span / shown_volts;
    }
    template <class Expected>
    [[nodiscard]] double error(std::size_t from, std::size_t to, Expected&& expected) const
    {
        double largest = 0.0;
        for (std::size_t n = from; n < to; ++n) {
            largest = std::max(largest, std::abs(value(n) - expected(n)));
        }
        return largest;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId bass;
    TrackId audio;
    DeviceId level;
    ModulatorId envelope;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice loopback{tap, format};
    std::size_t ran = 0;
};

// As near as a sample can say a voltage, in the envelope's units.
constexpr double near = 1e-5;

} // namespace

TEST_CASE("Each note on its track starts an envelope, on its sample", "[engine][TOOL-47][MOD-22]")
{
    // The acceptance of MOD-22: a note inside a block, its start and its end.
    Rig rig;
    CHECK(rig.project.gates_into(rig.envelope)
          == std::vector<ModulationSource>{
              NoteValueSource{.track = rig.bass, .value = NoteValue::gate}});
    const ClipId clip = rig.clip(rig.bass, {note(60, 1025, 3000)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.bass, clip));
    rig.run(4000);
    CHECK(rig.error(0, 1026, [](std::size_t) { return 0.0; }) < near);
    CHECK(rig.error(1025, 3001, [](std::size_t n) { return held_at(n - 1025); }) < near);
    CHECK(rig.error(3000, 4000, [](std::size_t n) { return released_at(n - 3000); }) < near);
}

TEST_CASE("An envelope can take its notes from another track", "[engine][TOOL-47]")
{
    Rig rig;
    const TrackId lead = rig.project.add_midi_track("Lead");
    rig.set_gate(NoteValueSource{.track = lead, .value = NoteValue::gate});
    const ClipId own = rig.clip(rig.bass, {note(60, 0, 3000)});
    const ClipId other = rig.clip(lead, {note(60, 500, 3000)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.bass, own));
    REQUIRE(rig.engine.launch_clip(lead, other));
    rig.run(2000);
    CHECK(rig.error(0, 501, [](std::size_t) { return 0.0; }) < near);
    CHECK(rig.error(500, 2000, [](std::size_t n) { return held_at(n - 500); }) < near);
}

TEST_CASE("A launch starts an envelope and a stop lets it go", "[engine][TOOL-47][MOD-22]")
{
    Rig rig;
    rig.set_gate(LaunchSource{rig.bass});
    const ClipId clip = rig.clip(rig.bass, {});
    rig.update();
    rig.run(640);
    // What is asked for now is played after the block the device is ahead by.
    const std::size_t started = 640 + block_frames;
    REQUIRE(rig.engine.launch_clip(rig.bass, clip));
    rig.run(1920);
    CHECK(rig.error(0, started + 1, [](std::size_t) { return 0.0; }) < near);
    CHECK(rig.error(started, 2560, [&](std::size_t n) { return held_at(n - started); }) < near);
    const std::size_t stopped = 2560 + block_frames;
    REQUIRE(rig.engine.stop_track(rig.bass));
    rig.run(1280);
    CHECK(rig.error(stopped, 3840, [&](std::size_t n) { return released_at(n - stopped); })
          < near);
}

TEST_CASE("A clip of the Timeline starts an envelope and its end lets it go, but no cut in it does",
          "[engine][TLN-10][TLN-8][TOOL-47]")
{
    Rig rig;
    rig.set_gate(LaunchSource{rig.bass});
    const ClipId source = rig.clip(rig.bass, {});
    const ClipId clip = copy_to_timeline(rig.project, source, rig.bass, tick_at(1000));
    rig.project.set_midi_clip_loop(clip, false);
    rig.project.set_midi_clip_region(clip, 0, tick_at(1200));
    const ClipId rest = copy_to_timeline(rig.project, clip, rig.bass, tick_at(2200));
    rig.project.set_midi_clip_region(rest, tick_at(1200), tick_at(2000));
    rig.update();
    REQUIRE(rig.engine.transport().play());
    rig.run(4000);
    CHECK(rig.error(0, 1001, [](std::size_t) { return 0.0; }) < near);
    CHECK(rig.error(1000, 3000, [](std::size_t n) { return held_at(n - 1000); }) < near);
    CHECK(rig.error(3000, 4000, [](std::size_t n) { return released_at(n - 3000); }) < near);
}

TEST_CASE("The Retrigger control starts an envelope and holds it while held", "[engine][TOOL-47]")
{
    Rig rig;
    rig.set_gate(std::nullopt);
    rig.update();
    REQUIRE(rig.engine.transport().play()); // which does nothing here
    rig.run(640);
    const std::size_t pressed = 640 + block_frames;
    REQUIRE(rig.engine.retrigger(rig.envelope, true));
    rig.run(1920);
    CHECK(rig.error(0, pressed + 1, [](std::size_t) { return 0.0; }) < near);
    CHECK(rig.error(pressed, 2560, [&](std::size_t n) { return held_at(n - pressed); }) < near);
    const std::size_t let_go = 2560 + block_frames;
    REQUIRE(rig.engine.retrigger(rig.envelope, false));
    rig.run(640);
    CHECK(rig.error(let_go, 3200, [&](std::size_t n) { return released_at(n - let_go); }) < near);
}

TEST_CASE("Stopping all sound lets go of what notes and launches hold", "[engine][TOOL-47][TR-14]")
{
    Rig rig;
    if (GENERATE(false, true)) {
        rig.set_gate(LaunchSource{rig.bass});
    }
    const ClipId clip = rig.clip(rig.bass, {note(60, 0, 40'000)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.bass, clip));
    rig.run(3200);
    REQUIRE(rig.value(3100) == Approx(0.5));
    rig.engine.stop_all_sound();
    rig.run(24'000);
    CHECK(rig.error(26'000, 27'200, [](std::size_t) { return 0.0; }) < near);
    // And a note after that starts it as ever.
    REQUIRE(rig.engine.launch_clip(rig.bass, clip));
    rig.run(3200);
    CHECK(rig.value(30'000) == Approx(0.5));
}
