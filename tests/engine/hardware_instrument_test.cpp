// SPDX-License-Identifier: AGPL-3.0-or-later

// Gear outside the computer as a track's Instrument (HWD-1 to HWD-3, HWD-7 to HWD-12): its notes go
// out, its sound comes in, and that is in time with the mix.

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/preset.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

using evenflow::test::set_hardware_inputs;
using evenflow::test::set_midi_outputs;
using evenflow::test::set_outboards;
using evenflow::test::set_outputs;

namespace {

constexpr std::int64_t trip = 700; // of the loopback
constexpr std::size_t beat = 24'000;
constexpr std::size_t to_synth = 5; // the channel, out and in, that the synthesizer is on

// Hands the blocks on, keeps what goes to the outputs, and is the synthesizer: while a note
// on channel 3 of the port is held it sends a voltage, `slow` frames late.
struct Synth final : AudioCallback {
    explicit Synth(Engine& to) : engine(to) {}
    void prepare(const AudioFormat& format) override { engine.prepare(format); }
    void process(const AudioBlock& block) noexcept override
    {
        engine.process(block);
        const auto events = block.midi_outputs[0]->events();
        std::size_t next = 0;
        for (std::uint32_t n = 0; n < block.frames; ++n) {
            for (; next < events.size() && events[next].frame <= n; ++next) {
                const MidiMessage& message = events[next].message;
                if (message.channel() == 2 && message.is_note_on()) {
                    ++held;
                    pitches.push_back(message.data1);
                } else if (message.channel() == 2 && message.is_note_off()) {
                    --held;
                }
            }
            line.push_back(held > 0 ? 0.5f : 0.0f);
            block.outputs[to_synth][n] = line.size() > slow ? line[line.size() - 1 - slow] : 0.0f;
        }
        for (std::size_t n = 0; n < out.size() && n < block.outputs.size(); ++n) {
            out[n].insert(out[n].end(), block.outputs[n], block.outputs[n] + block.frames);
        }
    }
    void release() noexcept override { engine.release(); }
    Engine& engine;
    std::array<std::vector<float>, 6> out;
    std::size_t slow = 0;
    int held = 0;
    std::vector<int> pitches;
    std::deque<float> line;
};

// The frames at which it rises above a third.
std::vector<std::size_t> hits(const std::vector<float>& sound)
{
    std::vector<std::size_t> all;
    for (std::size_t n = 0; n < sound.size(); ++n) {
        if (sound[n] > 0.3f && (n == 0 || sound[n - 1] <= 0.3f)) {
            all.push_back(n);
        }
    }
    return all;
}

EffectDevice hardware(double time_ms = 0.0)
{
    EffectDevice made = EffectDevice::of(EffectKind::hardware_instrument);
    made.values[HardwareInstrumentSetting::time] = time_ms;
    made.cables = {.midi_port = "Synth", .channel = 3, .input = "Synth in"};
    return made;
}

// A drum at the left of Main, and at its right a track with notes on the same beats.
struct Rig {
    explicit Rig(Device instrument, std::vector<Outboard> outboards = {})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        std::vector<float> clicks(4 * beat, 0.0f);
        for (std::size_t n = 0; n < clicks.size(); n += beat) {
            std::fill_n(clicks.begin() + static_cast<std::ptrdiff_t>(n), 100, 0.5f);
        }
        const auto file = folder.write("drum.wav", float_wav_file(48'000, {clicks}));
        drum_clip = project.import_audio_clip(drum, 0, file).id;
        note_clip = project.create_midi_clip(notes, 0).id;
        for (int n = 0; n < 4; ++n) {
            project.add_midi_note(project.clip_at(notes, 0),
                                  MidiNote{.pitch = static_cast<std::uint8_t>(60 + n),
                                           .start = n * ticks_per_quarter_note,
                                           .length = ticks_per_quarter_note / 4,
                                           .velocity = 100});
        }
        device_id = project.add_device(notes, std::move(instrument));
        project.set_track_pan(drum, -1.0);
        project.set_track_pan(notes, 1.0);
        set_outputs(engine, {}, {{"Gate", 2, 10.0}}, {});
        join_inputs(true);
        join_port(true);
        set_outboards(engine, std::move(outboards));
        device.start();
        engine.update(project);
        device.step(6400);
    }
    ~Rig() { device.stop(); }
    void join_inputs(bool there)
    {
        std::vector<HardwareInput> all{
            {.name = "Voice", .left = 2, .right = {}, .trip_frames = trip}};
        if (there) {
            all.push_back(
                {.name = "Synth in", .left = to_synth, .right = {}, .trip_frames = trip});
        }
        set_hardware_inputs(engine, std::move(all));
    }
    void join_port(bool there)
    {
        set_midi_outputs(engine, {{.name = there ? "Synth" : "Another",
                                  .sync = false,
                                  .offset_ms = 0.0}});
    }
    void play(std::size_t frames)
    {
        for (std::vector<float>& each : synth.out) {
            each.clear();
        }
        REQUIRE(engine.launch_clip(drum, drum_clip));
        REQUIRE(engine.launch_clip(notes, note_clip));
        device.step(frames);
    }
    [[nodiscard]] std::vector<std::size_t> drums() const { return hits(synth.out[0]); }
    [[nodiscard]] std::vector<std::size_t> played() const { return hits(synth.out[1]); }

    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId drum = project.add_audio_track("Drum");
    TrackId notes = project.add_midi_track("Notes");
    DeviceId device_id{};
    ClipId drum_clip{};
    ClipId note_clip{};
    Engine engine;
    Synth synth{engine};
    LoopbackDevice device{synth,
                          {.sample_rate = 48'000.0,
                           .max_block_frames = 64,
                           .input_channels = 6,
                           .output_channels = 6,
                           .midi_output_ports = 1},
                          static_cast<std::uint32_t>(trip)};
};

} // namespace

TEST_CASE("A Hardware Instrument is in time with the mix, on the sample",
          "[engine][HWD-1][HWD-7][HWD-8][TEST-24][scenario-55]")
{
    // The synthesizer takes some time itself, or none.
    const std::size_t slow = GENERATE(0U, 36U);
    Rig rig(hardware(static_cast<double>(slow) / 48.0));
    rig.synth.slow = slow;
    CHECK(rig.engine.compensated_latency() == static_cast<std::size_t>(trip) + slow);
    rig.play(3 * beat);
    const auto drums = rig.drums();
    REQUIRE(drums.size() == 3);
    // The input opens over 5 ms as it is first heard, so it was open before.
    CHECK(rig.played() == drums);
    CHECK(rig.synth.pitches == std::vector<int>{60, 61, 62});
}

TEST_CASE("The pitch and gate device brings its voice in, in time",
          "[engine][HWD-2][HWD-7]")
{
    PitchGateDevice gates{.voices = {{.gate = "Gate"}}};
    SECTION("with an input")
    {
        gates.audio_input = "Voice";
        Rig rig(gates);
        CHECK(rig.engine.compensated_latency() == static_cast<std::size_t>(trip));
        rig.play(3 * beat);
        REQUIRE(rig.drums().size() == 3);
        CHECK(rig.played() == rig.drums());
        // Its Gain is a Destination, and moves without a new graph.
        CHECK(rig.project.has(EffectSettingDestination{rig.device_id, 0}));
        CHECK_FALSE(rig.project.has(EffectSettingDestination{rig.device_id, 1}));
    }
    SECTION("and without one it does what it did")
    {
        Rig rig(gates);
        CHECK(rig.engine.compensated_latency() == 0);
        rig.play(2 * beat);
        CHECK(rig.played().empty());
        CHECK(hits(rig.synth.out[2]) == rig.drums());
    }
}

TEST_CASE("Without an input a Hardware Instrument plays with Main's sound", "[engine][HWD-1]")
{
    EffectDevice device = hardware();
    device.cables.input.reset();
    Rig rig(device);
    CHECK(rig.engine.compensated_latency() == 0);
    rig.play(2 * beat);
    CHECK(hits(rig.synth.out[to_synth]) == rig.drums());
    CHECK(rig.played().empty());
}

TEST_CASE("Notes played live leave at once", "[engine][HWD-9][LAT-8][scenario-54]")
{
    Rig rig(hardware());
    const std::uint64_t now = rig.device.frames_run();
    REQUIRE(rig.engine.preview_note(rig.notes, 72, 100));
    rig.device.step(96'000);
    std::optional<std::uint64_t> left;
    for (const auto& event : rig.device.midi_events(0)) {
        if (event.message.is_note_on()) {
            left = left.value_or(event.frame);
        }
    }
    CHECK(left == now);
    CHECK(rig.synth.held == 0);
}

TEST_CASE("What the gear takes to answer a note is measured", "[engine][HWD-8]")
{
    Rig rig(hardware());
    rig.synth.slow = 240;
    const bool answers = GENERATE(true, false);
    CAPTURE(answers);
    if (!answers) {
        rig.project.change_device<EffectDevice>(
            rig.notes, rig.device_id, [](EffectDevice& device) { device.cables.channel = 9; });
        rig.engine.update(rig.project);
    }
    CHECK_FALSE(rig.engine.begin_answer_test(rig.notes, "No input"));
    REQUIRE(rig.engine.begin_answer_test(rig.notes, "Synth in"));
    CHECK_FALSE(rig.engine.begin_answer_test(rig.notes, "Synth in"));
    rig.device.step(48'000 * 13 / 10);
    REQUIRE(rig.engine.answer_test().state() == AnswerTest::State::done);
    if (answers) {
        CHECK(rig.engine.answer_test().frames() == static_cast<std::uint32_t>(trip) + 240);
        CHECK(rig.synth.pitches == std::vector<int>{60});
    } else {
        CHECK_FALSE(rig.engine.answer_test().frames().has_value());
    }
    // It ends when the transport starts, and does not begin while that runs.
    REQUIRE(rig.engine.begin_answer_test(rig.notes, "Synth in"));
    rig.play(1000);
    CHECK(rig.engine.answer_test().state() == AnswerTest::State::stopped);
    CHECK_FALSE(rig.engine.begin_answer_test(rig.notes, "Synth in"));
}

TEST_CASE("An answer is told from the noise before it", "[engine][HWD-8]")
{
    std::vector<float> heard(2000, 0.0f);
    for (std::size_t n = 0; n < heard.size(); ++n) {
        heard[n] = n % 2 == 0 ? 0.01f : -0.01f;
    }
    CHECK_FALSE(find_answer(heard, 1000).has_value());
    heard[1500] = 0.03f; // too soft
    CHECK_FALSE(find_answer(heard, 1000).has_value());
    heard[1600] = -0.5f;
    CHECK(find_answer(heard, 1000) == 600U);
    CHECK_FALSE(find_answer(std::vector<float>(2000, 0.0f), 1000).has_value());
}

TEST_CASE("Switched off or taken away, it ends its notes and is silent",
          "[engine][HWD-3][MID-11]")
{
    Rig rig(hardware());
    rig.play(1000); // in the middle of the first note
    REQUIRE(rig.synth.held == 1);
    SECTION("off")
    {
        rig.project.change_device<EffectDevice>(
            rig.notes, rig.device_id, [](EffectDevice& device) { device.enabled = false; });
    }
    SECTION("gone")
    {
        rig.project.remove_device(rig.notes, rig.device_id);
    }
    SECTION("on another channel")
    {
        rig.project.change_device<EffectDevice>(
            rig.notes, rig.device_id, [](EffectDevice& device) { device.cables.channel = 5; });
    }
    rig.engine.update(rig.project);
    rig.device.step(2000);
    CHECK(rig.synth.held == 0);
    rig.synth.out[1].clear();
    rig.device.step(2 * beat);
    CHECK(rig.played().empty());
    CHECK(rig.synth.pitches.size() == 1);
}

TEST_CASE("What is missing is waited for, and used again when it is back",
          "[engine][HWD-11][scenario-55]")
{
    Rig rig(hardware());
    const bool port = GENERATE(true, false);
    CAPTURE(port);
    const auto join = [&](bool there) {
        if (port) {
            rig.join_port(there);
        } else {
            rig.join_inputs(there);
        }
        rig.device.step(6400);
    };
    join(false);
    CHECK(rig.engine.compensated_latency() == static_cast<std::size_t>(trip)); // as before
    rig.play(2 * beat);
    CHECK(rig.played().empty());
    REQUIRE(rig.engine.stop_all());
    rig.device.step(6400);
    join(true);
    rig.play(2 * beat);
    REQUIRE(rig.drums().size() == 2);
    CHECK(rig.played() == rig.drums());
}

TEST_CASE("In an Outboard its time counts, and not the Device's own", "[engine][HWD-10][LAT-9]")
{
    const Outboard outboard{.name = "Rack",
                            .outputs = {},
                            .midi_outputs = {"Synth"},
                            .inputs = {to_synth},
                            .in_time = GENERATE(true, false),
                            .trip_frames = trip};
    Rig rig(hardware(50.0), {outboard});
    CHECK(rig.engine.compensated_latency() == static_cast<std::size_t>(trip));
    rig.play(2 * beat);
    REQUIRE(rig.drums().size() == 2);
    CHECK(rig.played() == rig.drums());
}

TEST_CASE("A Layer has a Hardware Instrument of its own", "[engine][HWD-1][STK-20]")
{
    StackDevice stack = StackDevice::of(StackRole::instrument);
    stack.layers.resize(1);
    stack.layers[0].zones.keys = {.low = 61, .high = 127};
    stack.layers[0].devices.emplace_back(hardware());
    Rig rig(std::move(stack));
    rig.play(3 * beat);
    CHECK(rig.synth.pitches == std::vector<int>{61, 62});
    const auto drums = rig.drums();
    REQUIRE(drums.size() == 3);
    CHECK(rig.played() == std::vector<std::size_t>{drums[1], drums[2]});
}

TEST_CASE("Clear sound closes the return for a moment, and sends All Notes Off",
          "[engine][HWD-12]")
{
    Rig rig(hardware());
    rig.play(2000);
    REQUIRE(rig.synth.held == 1);
    REQUIRE(rig.engine.clear_sound(rig.notes, rig.device_id));
    rig.device.step(320); // it closes without a click
    rig.synth.out[1].clear();
    rig.device.step(600);
    CHECK(std::ranges::all_of(rig.synth.out[1], [](float sample) { return sample == 0.0f; }));
    CHECK(std::ranges::any_of(rig.device.midi_events(0), [](const auto& event) {
        return event.message == MidiMessage{0xB2, 123, 0};
    }));
}

TEST_CASE("A Hardware Instrument is kept in the Project, and has presets and states",
          "[engine][HWD-11][HWD-12][DEV-1]")
{
    const TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_midi_track("Synth");
    EffectDevice device = hardware(-3.5);
    device.values[HardwareInstrumentSetting::gain] = 12.0;
    const DeviceId id = project.add_device(track, device);
    project.change_device<EffectDevice>(track, id,
                                        [](EffectDevice& changed) { changed.switch_state(); });
    CHECK(project.track(track).has_sound());
    CHECK(takes_instrument_position(*project.track(track).device(id)));
    CHECK_FALSE(is_audio_effect(*project.track(track).device(id)));
    const DeviceId effect =
        project.add_device(track, EffectDevice::of(EffectKind::utility)); // after it
    CHECK(id_of(project.track(track).devices.front()) == id);
    CHECK(id_of(project.track(track).devices.back()) == effect);
    CHECK(project.has(EffectSettingDestination{id, HardwareInstrumentSetting::gain}));
    CHECK_FALSE(
        project.has(EffectSettingDestination{id, HardwareInstrumentSetting::time}));

    PitchGateDevice gates;
    gates.audio_input = "Voice";
    gates.input_gain_db = -std::numeric_limits<double>::infinity();
    gates.input_time_ms = 2.5;
    (void)project.add_device(project.add_midi_track("Modular"), gates);
    save_project(project);
    const Project read = open_project(folder.path());
    CHECK(read.tracks() == project.tracks());

    const Preset preset = make_preset(project, id, {});
    const auto& kept = std::get<EffectDevice>(*preset.device());
    CHECK(kept.cables == device.cables);

    // It is for a MIDI Track, and an effect is joined to nothing.
    CHECK_THROWS(project.add_device(project.add_audio_track("Audio"), hardware()));
    EffectDevice joined = EffectDevice::of(EffectKind::utility);
    joined.cables.midi_port = "Synth";
    CHECK_THROWS(project.add_device(track, joined));
}
