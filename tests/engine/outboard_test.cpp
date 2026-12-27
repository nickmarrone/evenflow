// SPDX-License-Identifier: AGPL-3.0-or-later

// Gear that Evenflow plays and hears is in time with the mix (LAT-9 to LAT-11, SYNC-16).

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/sound_memory.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

using evenflow::test::set_hardware_inputs;
using evenflow::test::set_midi_outputs;
using evenflow::test::set_outboards;
using evenflow::test::set_outputs;

namespace {

constexpr std::uint32_t trip = 700; // of the loopback
constexpr std::size_t beat = 24'000;

// Hands the blocks on, and keeps what goes to the outputs.
struct Kept final : AudioCallback {
    explicit Kept(Engine& to) : engine(to) {}
    void prepare(const AudioFormat& format) override { engine.prepare(format); }
    void process(const AudioBlock& block) noexcept override
    {
        engine.process(block);
        for (std::size_t n = 0; n < out.size() && n < block.outputs.size(); ++n) {
            out[n].insert(out[n].end(), block.outputs[n], block.outputs[n] + block.frames);
        }
    }
    void release() noexcept override { engine.release(); }
    Engine& engine;
    std::array<std::vector<float>, 6> out;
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

// A drum at the left of Main; and notes whose gate goes out of output 3 to a "voice", a cable to
// input 3, whose sound an Audio Track has at the right of Main.
struct Rig {
    explicit Rig(std::vector<Outboard> outboards)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        std::vector<float> clicks(4 * beat, 0.0f);
        for (std::size_t n = 0; n < clicks.size(); n += beat) {
            for (std::size_t k = 0; k < 100; ++k) {
                clicks[n + k] = 0.5f;
            }
        }
        const auto file = folder.write("drum.wav", float_wav_file(48'000, {clicks}));
        drum_clip = project.import_audio_clip(drum, 0, file).id;
        note_clip = project.create_midi_clip(notes, 0).id;
        for (int n = 0; n < 4; ++n) {
            project.add_midi_note(project.clip_at(notes, 0),
                                  MidiNote{.pitch = 60,
                                           .start = n * ticks_per_quarter_note,
                                           .length = ticks_per_quarter_note / 4,
                                           .velocity = 100});
        }
        (void)project.add_device(notes, PitchGateDevice{.voices = {{.gate = "Gate"}}});
        project.set_track_pan(drum, -1.0);
        project.set_track_pan(voice, 1.0);
        project.set_hardware_input(voice, "Voice");
        project.set_input_monitor(voice, InputMonitor::on);
        set_outputs(engine, {}, {{"Gate", 2, 10.0}, {"Other", 3, 10.0}},
                           {{.name = "Sound", .left = 4, .right = {}}});
        set_hardware_inputs(engine, {{.name = "Voice", .left = 2, .right = {}},
                                    {.name = "Other", .left = 3, .right = {}}});
        set_midi_outputs(engine, {{.name = "Clock", .sync = true, .offset_ms = 0.0}});
        set_outboards(engine, std::move(outboards));
        device.start();
        engine.update(project);
        device.step(6400);
    }
    ~Rig() { device.stop(); }
    void play(std::size_t frames)
    {
        for (std::vector<float>& each : kept.out) {
            each.clear();
        }
        begins = device.frames_run();
        REQUIRE(engine.launch_clip(drum, drum_clip));
        REQUIRE(engine.launch_clip(notes, note_clip));
        device.step(frames);
    }
    // When the first clock left, from where play() began.
    [[nodiscard]] std::size_t clock() const
    {
        for (const auto& event : device.midi_events(0)) {
            if (event.message == MidiMessage::clock() && event.frame >= begins) {
                return event.frame - begins;
            }
        }
        return 0;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId drum = project.add_audio_track("Drum");
    TrackId notes = project.add_midi_track("Notes");
    TrackId voice = project.add_audio_track("Voice");
    ClipId drum_clip{};
    ClipId note_clip{};
    Engine engine;
    Kept kept{engine};
    LoopbackDevice device{kept,
                          {.sample_rate = 48'000.0,
                           .max_block_frames = 64,
                           .input_channels = 6,
                           .output_channels = 6,
                           .midi_output_ports = 1},
                          trip};
    std::uint64_t begins = 0;
};

Outboard modular()
{
    return {.name = "Modular",
            .outputs = {2},
            .midi_outputs = {"Clock"},
            .inputs = {2},
            .trip_frames = trip};
}

} // namespace

TEST_CASE("What a modular plays is in time with the mix, on the sample",
          "[engine][LAT-10][SYNC-16][TEST-24][scenario-54]")
{
    Rig rig({modular()});
    CHECK(rig.engine.compensated_latency() == trip);
    rig.play(3 * beat);
    const auto drum = hits(rig.kept.out[0]);
    REQUIRE(drum.size() == 3);
    CHECK(hits(rig.kept.out[1]) == drum);
    CHECK(hits(rig.kept.out[2]).front() == drum.front() - trip);
    CHECK(rig.clock() == drum.front() - trip);
}

TEST_CASE("Main's own latency and that of a plugin are used for an Outboard first",
          "[engine][LAT-10][LAT-3]")
{
    Rig rig({modular()});
    // A compressor that looks ahead, on Main or on the drum's track.
    const bool on_main = GENERATE(true, false);
    CAPTURE(on_main);
    EffectDevice compressor = EffectDevice::of(EffectKind::compressor);
    compressor.values[CompressorSetting::ratio] = 1.0;
    compressor.values[CompressorSetting::makeup_auto] = 0.0;
    compressor.values[CompressorSetting::makeup] = 0.0;
    compressor.values[CompressorSetting::look_ahead] = LookAheadChoice::ten_ms;
    (void)rig.project.add_device(on_main ? main_track : rig.drum, compressor);
    rig.engine.update(rig.project);
    rig.device.step(6400);
    CHECK(rig.engine.compensated_latency() == (on_main ? trip + 480 : trip));
    rig.play(3 * beat);
    const auto drum = hits(rig.kept.out[0]);
    const auto voice = hits(rig.kept.out[1]);
    REQUIRE(drum.size() == 3);
    CHECK(voice == drum);
}

TEST_CASE("An Outboard that nobody hears or that is not in time changes nothing",
          "[engine][LAT-11]")
{
    const int how = GENERATE(0, 1, 2);
    CAPTURE(how);
    Outboard outboard = modular();
    outboard.in_time = how != 0;
    outboard.inputs = {how == 1 ? 3U : 2U};
    Rig rig({outboard});
    if (how == 2) {
        rig.project.set_input_monitor(rig.voice, InputMonitor::off);
        rig.engine.update(rig.project);
        rig.device.step(6400);
    }
    CHECK_FALSE(rig.engine.leaves_early(rig.engine.connections().outboards.front()));
    CHECK(rig.engine.compensated_latency() == 0);
    rig.play(2 * beat);
    const auto drum = hits(rig.kept.out[0]);
    REQUIRE(drum.size() == 2);
    CHECK(hits(rig.kept.out[2]) == drum);
    CHECK(rig.clock() == drum.front());
    if (how == 2) {
        // Recorded, though it is not heard, it is in time again.
        rig.engine.recorder().arm(rig.voice, true);
        CHECK(rig.engine.leaves_early(rig.engine.connections().outboards.front()));
        CHECK(rig.engine.compensated_latency() == trip);
    }
}

TEST_CASE("An output in no Outboard leaves with Main's sound", "[engine][LAT-11][CV-6]")
{
    Rig rig({modular()});
    const TrackId others = rig.project.add_midi_track("Others");
    const ClipId other_clip = rig.project.create_midi_clip(others, 0).id;
    for (int n = 0; n < 2; ++n) {
        rig.project.add_midi_note(rig.project.clip_at(others, 0),
                                  MidiNote{.pitch = 60,
                                           .start = n * ticks_per_quarter_note,
                                           .length = ticks_per_quarter_note / 4,
                                           .velocity = 100});
    }
    (void)rig.project.add_device(others, PitchGateDevice{.voices = {{.gate = "Other"}}});
    rig.project.set_track_output(rig.drum, AudioOutput::to_hardware("Sound"));
    rig.project.set_track_pan(rig.drum, 0.0); // that is a mono output
    rig.engine.update(rig.project);
    rig.device.step(6400);
    REQUIRE(rig.engine.launch_clip(others, other_clip));
    rig.play(2 * beat);
    const auto drum = hits(rig.kept.out[4]);
    REQUIRE(drum.size() == 2);
    CHECK(hits(rig.kept.out[3]) == drum);
    CHECK(hits(rig.kept.out[2]).front() == drum.front() - trip);
    CHECK(hits(rig.kept.out[1]) == drum);

    // Sound to the gear leaves early too.
    Outboard with_sound = modular();
    with_sound.outputs.push_back(4);
    set_outboards(rig.engine, {with_sound});
    rig.device.step(6400);
    REQUIRE(rig.engine.transport().stop());
    REQUIRE(rig.engine.transport().stop());
    rig.device.step(6400);
    REQUIRE(rig.engine.launch_clip(others, other_clip));
    rig.play(2 * beat);
    CHECK(hits(rig.kept.out[4]).front() == hits(rig.kept.out[3]).front() - trip);
}

TEST_CASE("What is recorded of an Outboard is where it is heard in the mix",
          "[engine][LAT-10][REC-17][scenario-54]")
{
    const bool in_time = GENERATE(true, false);
    Outboard outboard = modular();
    outboard.in_time = in_time;
    Rig rig({outboard});
    rig.engine.recorder().arm(rig.voice, true);
    const auto begun = rig.engine.recorder().remember_sound(
        rig.voice, std::make_shared<SoundMemory>(1, 48'000, 1.0), trip);
    REQUIRE(begun);
    CHECK(begun->late == trip); // what the mix waits, or the way there and back
}

TEST_CASE("Outboards that share an output, a port or an input are refused", "[engine][LAT-9]")
{
    Engine engine;
    const auto refused = [&engine](Outboard one, Outboard other) {
        CHECK_THROWS_AS(set_outboards(engine, {std::move(one), std::move(other)}),
                        std::invalid_argument);
        CHECK(engine.connections().outboards.empty());
    };
    refused({.name = "A"}, {.name = "A"});
    refused({.name = "A"}, {.name = ""});
    refused({.name = "A", .outputs = {1, 2}}, {.name = "B", .outputs = {2}});
    refused({.name = "A", .midi_outputs = {"Out"}}, {.name = "B", .midi_outputs = {"Out"}});
    refused({.name = "A", .inputs = {1}}, {.name = "B", .inputs = {1}});
    refused({.name = "A"}, {.name = "B", .trip_frames = -1});
    CHECK_NOTHROW(set_outboards(engine,
        {{.name = "A", .outputs = {1}, .inputs = {1}}, {.name = "B", .outputs = {2}}}));
    CHECK(engine.connections().outboards.size() == 2);
}
