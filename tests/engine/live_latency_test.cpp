// SPDX-License-Identifier: AGPL-3.0-or-later

// What is played live is not held back for the other tracks (LAT-8): its track's clips wait
// before its Devices instead, and stay in time.

#include "../support/arrange.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

constexpr std::size_t late = 2000;

// `Live` takes a microphone and plays a clip, hard left. `Other` plays the same clip hard
// right. `Early` has a delay of -2000 samples, so all others wait that long for it.
struct Rig {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId live = project.add_audio_track("Live");
    TrackId other = project.add_audio_track("Other");
    TrackId early = project.add_audio_track("Early");
    ClipId live_clip{};
    ClipId other_clip{};
    Engine engine;
    OfflineRenderer renderer{engine,
                             {.sample_rate = 48000.0,
                              .max_block_frames = 64,
                              .input_channels = 1,
                              .output_channels = 2}};

    explicit Rig(const std::vector<float>& sound, InputMonitor monitor = InputMonitor::on)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto file = sources.write("sound.wav", float_wav_file(48'000, {sound}));
        live_clip = project.import_audio_clip(live, 0, file).id;
        other_clip = project.import_audio_clip(other, 0, file).id;
        project.set_track_pan(live, -1.0);
        project.set_track_pan(other, 1.0);
        project.set_track_delay(early, {.amount = -static_cast<double>(late),
                                        .unit = TrackDelay::Unit::samples});
        project.set_hardware_input(live, "Mic");
        project.set_input_monitor(live, monitor);
        engine.set_hardware_inputs({{.name = "Mic", .left = 0, .right = {}}});
        engine.update(project);
    }
    RenderedChannels run(std::size_t frames, float level = 0.0f)
    {
        return renderer.render({std::vector<float>(frames, level)});
    }
    void launch()
    {
        REQUIRE(engine.launch_clip(live, live_clip));
        REQUIRE(engine.launch_clip(other, other_clip));
    }
};

std::vector<float> tone(std::size_t frames)
{
    std::vector<float> sound(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        sound[n] = static_cast<float>(
            0.5 * std::sin(2.0 * std::numbers::pi * 480.0 * static_cast<double>(n) / 48000.0));
    }
    return sound;
}

} // namespace

TEST_CASE("A live input is heard at once, however late another track is", "[engine][LAT-8]")
{
    Rig rig(std::vector<float>(96'000, 0.0f));
    CHECK(rig.engine.compensated_latency() == late);
    (void)rig.run(4800);
    const RenderedChannels out = rig.run(640, 0.5f);
    // The first block may still fade in.
    CHECK(out[0][0] == 0.5f);
    CHECK(out[0].back() == 0.5f);
}

TEST_CASE("The clips of a live track stay in time with those of the others", "[engine][LAT-8]")
{
    // In a Group too.
    const bool grouped = GENERATE(false, true);
    CAPTURE(grouped);
    std::vector<float> clicks(96'000, 0.0f);
    for (std::size_t n = 0; n < clicks.size(); n += 12'000) {
        clicks[n] = 1.0f;
    }
    Rig rig(clicks);
    if (grouped) {
        const TrackId group = rig.project.add_group("Group");
        set_track_group(rig.project, rig.live, group);
        rig.engine.update(rig.project);
    }
    rig.launch();
    const RenderedChannels out = rig.run(48'000);
    std::vector<std::size_t> left;
    std::vector<std::size_t> right;
    for (std::size_t n = 0; n < out[0].size(); ++n) {
        if (out[0][n] > 0.3f) {
            left.push_back(n);
        }
        if (out[1][n] > 0.3f) {
            right.push_back(n);
        }
    }
    REQUIRE(right.size() >= 3);
    CHECK(right.front() == late);
    CHECK(left == right);
}

TEST_CASE("Going live leaves no gap, and going back waits until nothing plays",
          "[engine][LAT-8][LAT-2]")
{
    // Heard while it is armed; what its clip plays is heard until then.
    Rig rig(tone(192'000), InputMonitor::automatic);
    rig.launch();
    (void)rig.run(9600);
    rig.engine.arm(rig.live, true);
    const auto same = [](const RenderedChannels& out) {
        double furthest = 0.0;
        for (std::size_t n = 0; n < out[0].size(); ++n) {
            furthest = std::max(furthest, std::abs(static_cast<double>(out[0][n])
                                                   - static_cast<double>(out[1][n])));
        }
        return furthest;
    };
    // The clip is what it was, sample for sample beside that of the other track.
    CHECK(same(rig.run(9600)) < 1e-6);

    rig.engine.arm(rig.live, false);
    CHECK(same(rig.run(9600)) < 1e-6);
    CHECK_FALSE(rig.engine.poll_plugins()); // it still plays
    rig.engine.transport().stop();
    (void)rig.run(9600);
    CHECK(rig.engine.poll_plugins()); // now it goes back
    CHECK_FALSE(rig.engine.poll_plugins());
}

TEST_CASE("Without anything live the tracks wait after their chains as before", "[engine][LAT-8]")
{
    Rig heard(tone(48'000), InputMonitor::off);
    Rig other(tone(48'000), InputMonitor::on);
    heard.launch();
    other.launch();
    // The same sound either way, with nothing on the input.
    CHECK(heard.run(24'000) == other.run(24'000));
}

TEST_CASE("Notes played live leave at once, and those of a clip on the same track in time",
          "[engine][LAT-8][TRK-11]")
{
    // On a MIDI port, or as voltages of a pitch and gate device.
    const bool volts = GENERATE(false, true);
    // With a Device on Main they leave later than what goes into Main.
    const std::size_t on_main = GENERATE(std::size_t{0}, std::size_t{480});
    CAPTURE(volts, on_main);
    TempFolder folder;
    Project project{folder.path()};
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId notes = project.add_midi_track("Notes");
    const TrackId early = project.add_audio_track("Early");
    project.set_track_delay(early, {.amount = -static_cast<double>(late),
                                    .unit = TrackDelay::Unit::samples});
    if (on_main > 0) {
        const DeviceId device =
            project.add_device(main_track, EffectDevice::of(EffectKind::compressor));
        project.set_effect_setting(main_track, device, CompressorSetting::look_ahead,
                                   static_cast<double>(LookAheadChoice::ten_ms));
    }
    if (volts) {
        PitchGateDevice device;
        device.voices.front().gate = "Gate";
        (void)project.add_device(notes, device);
    } else {
        project.set_track_midi_output(notes, MidiOutputTarget{.port = "Port", .channel = 1});
    }
    const ClipId clip = project.create_midi_clip(notes, 0).id;
    // At a quarter note, which is frame 24 000.
    project.add_midi_note(project.clip_at(notes, 0), MidiNote{.pitch = 60,
                                                              .start = ticks_per_quarter_note,
                                                              .length = ticks_per_quarter_note / 4,
                                                              .velocity = 100});
    Engine engine;
    engine.set_cv_outputs({{"Gate", 2, 10.0}});
    engine.set_midi_outputs({{"Port", false, 0.0}});
    engine.set_midi_inputs({{.name = "Keys"}});
    Tap tap{engine};
    LoopbackDevice device{tap, AudioFormat{.sample_rate = 48'000.0,
                                           .max_block_frames = 64,
                                           .input_channels = 3,
                                           .output_channels = 3,
                                           .midi_output_ports = 1,
                                           .midi_input_ports = 1}};
    device.start();
    engine.set_selected_track(notes); // that alone makes it live
    engine.update(project);
    REQUIRE(engine.compensated_latency() == late + on_main);
    REQUIRE(engine.launch_clip(notes, clip));
    device.send_midi(0, 6400, MidiMessage::note_on(0, 72, 100));
    device.send_midi(0, 9600, MidiMessage::note_off(0, 72));
    device.step(48'000);
    std::vector<std::size_t> starts;
    if (volts) {
        const std::vector<float> out = tap.output(2);
        for (std::size_t n = 1; n < out.size(); ++n) {
            if (out[n - 1] < 0.1f && out[n] > 0.1f) {
                starts.push_back(n);
            }
        }
    } else {
        for (const auto& event : device.midi_events(0)) {
            if (event.message.is_note_on()) {
                starts.push_back(static_cast<std::size_t>(event.frame));
            }
        }
    }
    device.stop();
    // One buffer after it arrived (SYNC-6).
    CHECK(starts == std::vector<std::size_t>{6400 + 64, 24'000 + late + on_main});
}

TEST_CASE("A live track waits for a Return it sends to and for Main's Devices, and says so",
          "[engine][LAT-8]")
{
    Rig rig(std::vector<float>(4800, 0.0f));
    // 10 ms of look-ahead, which are 480 frames.
    const auto look_ahead = [&rig](TrackId on) {
        const DeviceId device =
            rig.project.add_device(on, EffectDevice::of(EffectKind::compressor));
        rig.project.set_effect_setting(on, device, CompressorSetting::ratio, 1.0);
        rig.project.set_effect_setting(on, device, CompressorSetting::look_ahead,
                                       static_cast<double>(LookAheadChoice::ten_ms));
    };
    const TrackId effect = rig.project.add_return("Comp");
    look_ahead(effect);
    rig.engine.update(rig.project);
    CHECK(rig.engine.held_back(rig.live).empty()); // it sends nothing there

    rig.project.set_send_level(rig.live, effect, 0.0);
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.held_back(rig.live).size() == 1);
    CHECK(rig.engine.held_back(rig.live)[0].frames == 480);
    CHECK(rig.engine.held_back(rig.live)[0].by == effect);
    CHECK(rig.engine.held_back(rig.other).empty()); // which is not live
    (void)rig.run(4800);
    const RenderedChannels out = rig.run(960, 0.25f);
    CHECK(out[0][479] == 0.0f);
    CHECK(out[0][481] > 0.2f);

    look_ahead(main_track);
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.held_back(rig.live).size() == 2);
    CHECK(rig.engine.held_back(rig.live)[1].frames == 480);
    CHECK(rig.engine.held_back(rig.live)[1].by == TrackId{});
}
