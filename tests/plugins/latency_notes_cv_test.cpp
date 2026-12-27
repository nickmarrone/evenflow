// SPDX-License-Identifier: AGPL-3.0-or-later

// Latency compensation of notes and CV (LAT-1, LAT-2, CV-6): whatever a plugin on
// one track reports, what hardware MIDI ports and CV outputs send for a tick
// leaves on the same frame as the audio for it.
//
// At 120 BPM and 48 kHz a frame is 3.36 ticks, so a multiple of 25 frames is a
// whole number of ticks, and what is due on such a tick is due on that frame.

#include "../engine/device_helpers.hpp"
#include "../engine/output_tap.hpp"
#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"
#include "../support/device.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::same_bits;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_midi_outputs;
using namespace std::chrono_literals;

namespace {

// What the latent effect reports.
constexpr std::size_t latency = 256;
// Main on outputs 0 and 1, then the CV outputs.
constexpr std::size_t pitch_channel = 2;
constexpr std::size_t gate_channel = 3;
constexpr std::size_t clock_channel = 4;
constexpr std::size_t level_channel = 5;
constexpr std::size_t channels = 6;

constexpr Tick tick_at(std::int64_t frame)
{
    return frame * 336 / 100;
}

// One session with everything that leaves the engine: an Audio Track with a clip
// that clicks, and which can have a latent effect; MIDI Tracks to a CV voice and to
// a MIDI port; a clock and a CV level.
struct Session {
    explicit Session(std::uint32_t block_frames = 64)
        : format{.sample_rate = 48000.0,
                 .max_block_frames = block_frames,
                 .input_channels = channels,
                 .output_channels = channels,
                 .midi_output_ports = 1},
          device(tap, format)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                   .plugins = {found_plugin(tp::Kind::latent_effect)},
                                                   .wait = 10s,
                                                   .loading = PluginLoading::blocking});
        set_cv_outputs(engine, {{"Pitch", pitch_channel, 10.0},
                               {"Gate", gate_channel, 10.0},
                               {"Clock", clock_channel, 10.0},
                               {"Level", level_channel, 10.0}});
        set_midi_outputs(engine, {{"Synth", true}});
        (void)project.add_device(voice, PitchGateDevice{});
        set_pitch_gate_output(project, voice, &PitchGateVoiceOutputs::pitch, "Pitch");
        set_pitch_gate_output(project, voice, &PitchGateVoiceOutputs::gate, "Gate");
        project.set_track_midi_output(synth, MidiOutputTarget{.port = "Synth", .channel = 1});
        (void)project.add_device(audio, ClockDevice{.output = "Clock"});
    }
    ~Session() { device.stop(); }

    // The audio clicks, and both MIDI Tracks play a note, at these frames.
    void at(const std::vector<std::int64_t>& frames)
    {
        std::vector<float> samples(static_cast<std::size_t>(frames.back()) + 1000, 0.0f);
        for (const std::int64_t frame : frames) {
            samples[static_cast<std::size_t>(frame)] = 0.5f;
        }
        const auto file = sources.write("click.wav", float_wav_file(48000, {samples, samples}));
        launches.emplace_back(audio, project.import_audio_clip(audio, 0, file).id);
        for (const TrackId track : {voice, synth}) {
            launches.emplace_back(track, project.create_midi_clip(track, 0).id);
            std::uint8_t pitch = 72;
            for (const std::int64_t frame : frames) {
                project.add_midi_note(project.clip_at(track, 0), MidiNote{.pitch = pitch++,
                                                         .start = tick_at(frame),
                                                         .length = tick_at(100),
                                                         .velocity = 100});
            }
        }
    }
    DeviceId add_latent_effect()
    {
        return project.add_plugin_effect(audio, found_plugin(tp::Kind::latent_effect));
    }
    void launch()
    {
        device.start();
        engine.update(project);
        for (const auto& [track, clip] : launches) {
            REQUIRE(engine.launch_clip(track, clip));
        }
    }
    void run(std::size_t frames) { device.step(frames); }

    // The frames of output `channel` that differ from the one before them; if
    // `rising`, only those after a 0.
    [[nodiscard]] std::vector<std::size_t> changes(std::size_t channel, bool rising = false) const
    {
        std::vector<std::size_t> at;
        float before = 0.0f;
        const std::vector<float> out = tap.output(channel);
        for (std::size_t n = 0; n < out.size(); ++n) {
            if (out[n] != before && (!rising || before == 0.0f)) {
                at.push_back(n);
            }
            before = out[n];
        }
        return at;
    }
    [[nodiscard]] std::vector<std::size_t> notes(bool on) const
    {
        std::vector<std::size_t> at;
        for (const auto& event : device.midi_events(0)) {
            if (on ? event.message.is_note_on() : event.message.is_note_off()) {
                at.push_back(static_cast<std::size_t>(event.frame));
            }
        }
        return at;
    }

    [[nodiscard]] std::vector<std::size_t> clocks() const
    {
        std::vector<std::size_t> at;
        for (const auto& event : device.midi_events(0)) {
            if (event.message == MidiMessage::clock()) {
                at.push_back(static_cast<std::size_t>(event.frame));
            }
        }
        return at;
    }

    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId audio = project.add_audio_track("Audio");
    TrackId voice = project.add_midi_track("Voice");
    TrackId synth = project.add_midi_track("Synth");
    std::vector<std::pair<TrackId, ClipId>> launches;
    AudioFormat format;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device;
};

std::vector<float> delayed(const std::vector<float>& samples, std::size_t frames)
{
    std::vector<float> late(samples.size(), 0.0f);
    std::copy(samples.begin(), samples.end() - static_cast<std::ptrdiff_t>(frames),
              late.begin() + static_cast<std::ptrdiff_t>(frames));
    return late;
}

} // namespace

TEST_CASE("A gate and an audio click for the same tick leave on the same sample despite a "
          "latent plugin",
          "[engine][LAT-1][LAT-4][CV-6][SYNC-2][SYNC-6][RT-1][test_plugins][TEST-5]")
{
    const std::uint32_t block_frames = GENERATE(32u, 64u, 512u, 1000u);
    const std::size_t plugins = GENERATE(0u, 1u, 2u);
    const bool on_return = GENERATE(false, true); // which the audio also goes through
    CAPTURE(block_frames, plugins, on_return);
    Session session(block_frames);
    session.at({1000, 2000, 24000});
    TrackId behind = session.audio;
    if (on_return) {
        behind = session.project.add_return("Return");
        session.project.set_send_level(session.audio, behind, 0.0);
    }
    for (std::size_t n = 0; n < plugins; ++n) {
        (void)session.project.add_plugin_effect(behind, found_plugin(tp::Kind::latent_effect));
    }
    session.launch();
    CHECK(session.engine.compensated_latency() == plugins * latency);
    session.run(30'000);

    const std::size_t late = plugins * latency;
    const std::vector<std::size_t> expected{1000 + late, 2000 + late, 24000 + late};
    CHECK(session.changes(0, true) == expected); // the click
    CHECK(session.changes(gate_channel, true) == expected);
    CHECK(session.changes(pitch_channel) == expected);
    CHECK(session.notes(true) == expected);
    CHECK(session.notes(false)
          == std::vector<std::size_t>{1100 + late, 2100 + late, 24100 + late});
    // Four pulses to a quarter note, which is 24 000 frames, from tick 0 on.
    CHECK(session.changes(clock_channel, true)
          == std::vector<std::size_t>{late, 6000 + late, 12000 + late, 18000 + late,
                                      24000 + late});
    // MIDI clock: 24 to a quarter note (SYNC-2).
    std::vector<std::size_t> clocks;
    for (std::size_t frame = late; frame < 30'000; frame += 1000) {
        clocks.push_back(frame);
    }
    CHECK(session.clocks() == clocks);
}

TEST_CASE("What modulation adds to a CV level and to a pitch is as late as the audio",
          "[engine][LAT-1][CV-6][MOD-14][test_plugins][TEST-5]")
{
    const auto play = [](bool latent) {
        Session session;
        session.at({1000});
        if (latent) {
            (void)session.add_latent_effect();
        }
        const ModulatorId lfo = session.project.add_lfo(session.audio);
        session.project.set_lfo_rate(lfo, 20.0);
        const DeviceId level = session.project.add_device(
            session.audio, CvLevelDevice{.output = "Level", .level_volts = 0.0});
        (void)session.project.add_offset(lfo, CvLevelDestination{level}, 0.2);
        (void)session.project.add_offset(
            lfo, VoicePitchDestination{pitch_gate_id(session.project, session.voice), 0}, 0.1);
        session.launch();
        session.run(8000);
        return std::pair{session.tap.output(level_channel), session.tap.output(pitch_channel)};
    };
    const auto [level, pitch] = play(false);
    const auto [late_level, late_pitch] = play(true);
    REQUIRE(std::ranges::max(level) > 0.1f);
    CHECK(same_bits(late_level, delayed(level, latency)));
    CHECK(same_bits(late_pitch, delayed(pitch, latency)));
}

TEST_CASE("The control of a CV level still acts at once behind a latent plugin",
          "[engine][CV-6][CV-20][test_plugins][TEST-5]")
{
    Session session;
    session.at({1000});
    (void)session.add_latent_effect();
    // With a clock on the same output, whose pulses wait while the level does not.
    const bool shared = GENERATE(false, true);
    CAPTURE(shared);
    (void)session.project.add_device(
        session.audio,
        CvLevelDevice{.output = shared ? "Clock" : "Level", .level_volts = 2.0});
    session.launch();
    session.run(2000);
    const std::vector<float> out = session.tap.output(shared ? clock_channel : level_channel);
    CHECK(out.front() == 0.2f);
    CHECK(out[latency - 1] == 0.2f);
    CHECK(out[latency] == (shared ? 0.7f : 0.2f));
}

TEST_CASE("CV holds and no note is lost when the latency changes while they play",
          "[engine][LAT-2][CV-6][RT-2][MID-11][test_plugins][TEST-5]")
{
    const bool grows = GENERATE(true, false);
    CAPTURE(grows);
    Session session;
    session.at({1000, 2000, 6000});
    (void)session.add_latent_effect();
    const DeviceId second = grows ? DeviceId{} : session.add_latent_effect();
    session.launch();
    // In the middle of the second note, as the outputs hear it.
    const std::size_t before = (grows ? 1 : 2) * latency;
    const std::size_t change = 64 * ((2050 + before) / 64);
    session.run(change);
    if (grows) {
        (void)session.add_latent_effect();
    } else {
        session.project.remove_device(session.audio, second);
    }
    session.engine.update(session.project);
    session.run(8000 - change);

    const std::size_t after = (grows ? 2 : 1) * latency;
    // The gate stays up for the longer, or falls as soon as its end is overdue.
    const std::size_t end = std::max(change, 2100 + after);
    CHECK(session.changes(gate_channel)
          == std::vector<std::size_t>{1000 + before, 1100 + before, 2000 + before, end,
                                      6000 + after, 6100 + after});
    CHECK(session.changes(pitch_channel)
          == std::vector<std::size_t>{1000 + before, 2000 + before, 6000 + after});
    CHECK(session.notes(true)
          == std::vector<std::size_t>{1000 + before, 2000 + before, 6000 + after});
    CHECK(session.notes(false)
          == std::vector<std::size_t>{1100 + before, end, 6100 + after});
}

TEST_CASE("Stopping the engine ends the notes and CV that latency holds back at once",
          "[engine][CV-7][MID-11][LAT-1][test_plugins][TEST-5]")
{
    Session session;
    session.at({1000, 1150});
    (void)session.add_latent_effect();
    session.launch();
    // The first note sounds; its end and the second note wait.
    session.run(64 * 20);
    REQUIRE(session.notes(true) == std::vector<std::size_t>{1000 + latency});
    session.engine.release();
    session.run(64 * 20);
    CHECK(session.notes(true) == std::vector<std::size_t>{1000 + latency});
    const std::vector<std::size_t> ends = session.notes(false);
    REQUIRE_FALSE(ends.empty());
    CHECK(ends.front() == 64 * 20);
    CHECK(session.tap.output(gate_channel, 64 * 20 - 1) == 0.5f);
    CHECK(session.tap.output(gate_channel, 64 * 20) == 0.0f);
    CHECK(session.tap.output(pitch_channel, 64 * 20) == 0.0f);
}
