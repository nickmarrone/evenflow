// SPDX-License-Identifier: AGPL-3.0-or-later

// Stop all sound (TR-14): whatever sounds is silent at once and stays so, gates fall,
// pitches hold, and MIDI outputs are told.

#include "device_helpers.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

constexpr std::uint32_t block_frames = 64;

float loudest(const RenderedChannels& heard)
{
    float most = 0.0f;
    for (const std::vector<float>& side : heard) {
        for (const float sample : side) {
            most = std::max(most, std::abs(sample));
        }
    }
    return most;
}

float largest_step(const RenderedChannels& heard)
{
    float most = 0.0f;
    for (const std::vector<float>& side : heard) {
        for (std::size_t n = 1; n < side.size(); ++n) {
            most = std::max(most, std::abs(side[n] - side[n - 1]));
        }
    }
    return most;
}

} // namespace

TEST_CASE("Stop all sound silences a runaway delay and a frozen reverb, and they stay silent",
          "[engine][TR-14]")
{
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer{
        engine,
        {.sample_rate = 48000.0, .max_block_frames = block_frames, .output_channels = 2}};
    project.set_launch_quantization(LaunchQuantization::none());
    std::vector<float> tone(48000);
    for (std::size_t n = 0; n < tone.size(); ++n) {
        tone[n] = 0.3f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 200.0
                                                     * static_cast<double>(n) / 48000.0));
    }
    const TrackId track = project.add_audio_track("Tone");
    const ClipId clip =
        project.import_audio_clip(track, 0, sources.write("tone.wav", float_wav_file(48000, {tone})))
            .id;
    // One on the track, or on Main.
    const TrackId with_delay = GENERATE_COPY(track, main_track);
    const DeviceId delay = project.add_device(with_delay, EffectDevice::of(EffectKind::delay));
    project.set_effect_setting(with_delay, delay, DelaySetting::feedback, 110.0);
    const DeviceId reverb = project.add_device(track, EffectDevice::of(EffectKind::reverb));
    engine.update(project);
    REQUIRE(engine.launch_clip(track, clip));
    (void)renderer.render(48000);
    project.set_effect_setting(track, reverb, ReverbSetting::freeze, 1.0);
    engine.update(project);
    const RenderedChannels before = renderer.render(48000 * 4);
    REQUIRE(loudest(before) > 0.1f);

    engine.stop_all_sound();
    const RenderedChannels fading = renderer.render(960); // 20 ms
    CHECK(largest_step(fading) < 1.5f * largest_step(before));
    CHECK(loudest(renderer.render(48000 * 3)) == 0.0f);
    CHECK_FALSE(engine.transport().state().playing);
    CHECK_FALSE(engine.playback(track).clip.has_value());

    // It stays silent as the transport starts again, and a new launch is heard.
    REQUIRE(engine.transport().play());
    CHECK(loudest(renderer.render(48000)) == 0.0f);
    REQUIRE(engine.launch_clip(track, clip));
    CHECK(loudest(renderer.render(48000)) > 0.1f);
}

TEST_CASE("Stop all sound while nothing plays leaves the transport where it is", "[engine][TR-14]")
{
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer{
        engine,
        {.sample_rate = 48000.0, .max_block_frames = block_frames, .output_channels = 2}};
    engine.update(project);
    REQUIRE(engine.transport().play());
    (void)renderer.render(4800);
    REQUIRE(engine.transport().stop());
    (void)renderer.render(480);
    const Tick at = engine.transport().state().tick;
    REQUIRE(at > 0);
    engine.stop_all_sound();
    (void)renderer.render(4800);
    CHECK(engine.transport().state().tick == at);
    CHECK_FALSE(engine.transport().state().playing);
}

TEST_CASE("Stop all sound drops a launch that waits", "[engine][TR-14]")
{
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer{
        engine,
        {.sample_rate = 48000.0, .max_block_frames = block_frames, .output_channels = 2}};
    const TrackId track = project.add_midi_track("Notes");
    const ClipId clip = project.create_midi_clip(track, 0).id;
    engine.update(project);
    REQUIRE(engine.transport().play());
    (void)renderer.render(4800);
    REQUIRE(engine.launch_clip(track, clip)); // for the next bar
    (void)renderer.render(480);
    REQUIRE(engine.playback(track).pending == clip);
    engine.stop_all_sound();
    (void)renderer.render(480);
    REQUIRE(engine.transport().play());
    (void)renderer.render(48000 * 4);
    CHECK_FALSE(engine.playback(track).clip.has_value());
}

TEST_CASE("Stop all sound drops gates, holds pitches, and tells every MIDI output",
          "[engine][TR-14][CV-7]")
{
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = project.add_midi_track("Bass");
    (void)project.add_device(track, PitchGateDevice{});
    set_pitch_gate_output(project, track, &PitchGateVoiceOutputs::pitch, "Pitch");
    set_pitch_gate_output(project, track, &PitchGateVoiceOutputs::gate, "Gate");
    engine.set_cv_outputs({{"Pitch", 2, 10.0}, {"Gate", 3, 10.0}});
    engine.set_midi_outputs({{"One"}, {"Two"}});
    engine.prepare({.sample_rate = 48000.0,
                    .max_block_frames = block_frames,
                    .input_channels = 0,
                    .output_channels = 4,
                    .midi_output_ports = 2});
    const ClipId clip = project.create_midi_clip(track, 0).id;
    project.add_midi_note(project.clip_at(track, 0),
        {.pitch = 72, .start = 0, .length = 240'000, .velocity = 100});
    engine.update(project);
    REQUIRE(engine.launch_clip(track, clip));

    std::vector<std::vector<float>> storage(4, std::vector<float>(block_frames, 0.0f));
    std::vector<float*> outputs;
    for (std::vector<float>& channel : storage) {
        outputs.push_back(channel.data());
    }
    MidiBuffer one;
    MidiBuffer two;
    MidiBuffer* const ports[] = {&one, &two};
    std::vector<std::vector<MidiMessage>> sent(2);
    const auto run = [&](int blocks) {
        for (int n = 0; n < blocks; ++n) {
            engine.process(
                {.inputs = {}, .outputs = outputs, .frames = block_frames, .midi_outputs = ports});
            for (std::size_t port = 0; port < 2; ++port) {
                for (const MidiEvent& event : ports[port]->events()) {
                    sent[port].push_back(event.message);
                }
            }
        }
    };
    run(20);
    REQUIRE(storage[2].back() == 0.1f); // an octave above the reference note: 1 V of 10
    REQUIRE(storage[3].back() == 0.5f);
    sent.assign(2, {});
    engine.stop_all_sound();
    run(1);
    CHECK(storage[3].back() == 0.0f);
    run(100);
    CHECK(storage[2].back() == 0.1f);
    CHECK(storage[3].back() == 0.0f);
    for (const std::vector<MidiMessage>& port : sent) {
        for (std::uint8_t channel = 0; channel < 16; ++channel) {
            const auto status = static_cast<std::uint8_t>(0xB0U | channel);
            CHECK(std::ranges::count(port, MidiMessage{status, 123, 0}) == 1);
            CHECK(std::ranges::count(port, MidiMessage{status, 120, 0}) == 1);
        }
    }
}
