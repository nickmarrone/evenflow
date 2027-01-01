// SPDX-License-Identifier: AGPL-3.0-or-later

// The render graph on the worker pool (RT-3): tracks render in parallel, and
// the mix is the same sample for sample with one thread and with many.

#include "../support/device.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::default_render_threads;
using evenflow::engine::DeviceId;
using evenflow::engine::EffectDevice;
using evenflow::engine::EffectKind;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::MidiInputSource;
using evenflow::engine::MidiMessage;
using evenflow::engine::MidiOutputTarget;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::RenderedChannels;
using evenflow::engine::StretchMode;
using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::ticks_per_quarter_note;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::set_midi_outputs;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t rate = 48000;
const AudioFormat stereo{.sample_rate = rate, .max_block_frames = 256, .output_channels = 2};

// A fixed pseudo-random sequence, the same on every run.
struct Random {
    std::uint32_t seed;
    std::uint32_t next() noexcept
    {
        seed = seed * 1664525U + 1013904223U;
        return seed >> 8U;
    }
    // From -1 to 1.
    float sample() noexcept
    {
        return static_cast<float>(next()) / static_cast<float>(1U << 24U) * 2.0F - 1.0F;
    }
    std::size_t below(std::size_t limit) noexcept { return next() % limit; }
};

// Appends `part` to `all`, channel by channel.
void append(RenderedChannels& all, const RenderedChannels& part)
{
    all.resize(part.size());
    for (std::size_t c = 0; c < part.size(); ++c) {
        all[c].insert(all[c].end(), part[c].begin(), part[c].end());
    }
}

// Many tracks of noise, of several lengths, mono and stereo, some stretched
// (Tape and Smooth), at varied volumes and pans, some muted; then
// the mixer moves and an edit removes tracks (which fade out in the graph it
// replaces). Rendered offline on `threads` render threads.
RenderedChannels render_session(std::size_t threads)
{
    constexpr std::size_t track_count = 48;
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    project.set_launch_quantization(LaunchQuantization::none());
    Random random{20261211};
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;
    for (std::size_t t = 0; t < track_count; ++t) {
        const std::string name = "noise" + std::to_string(t);
        tracks.push_back(project.add_audio_track(name));
        const std::size_t frames = 2000 + random.below(12000);
        std::vector<std::vector<float>> channels(1 + t % 2);
        for (std::vector<float>& channel : channels) {
            const float scale = t % 3 == 0 ? 1.0F : t % 3 == 1 ? 1e-3F : 1e-6F;
            for (std::size_t n = 0; n < frames; ++n) {
                channel.push_back(random.sample() * scale);
            }
        }
        const auto file = sources.write(name + ".wav", float_wav_file(rate, channels));
        const bool stretched = t % 12 == 5 || t % 12 == 7;
        clips.push_back(project.import_audio_clip(tracks.back(), 0, file, stretched).id);
        if (t % 12 == 5) {
            project.set_clip_stretch_mode(project.clip_at(tracks.back(), 0),
                StretchMode::high_quality);
        } else if (t % 12 == 7) {
            project.set_clip_stretch_mode(project.clip_at(tracks.back(), 0), StretchMode::repitch);
        }
        project.set_track_volume(tracks.back(), -static_cast<double>(random.below(240)) / 10.0);
        project.set_track_pan(tracks.back(), static_cast<double>(random.below(201)) / 100.0 - 1.0);
        project.set_track_mute(tracks.back(), t % 11 == 3);
    }

    Engine engine;
    engine.set_render_threads(threads);
    engine.transport().set_tempo(Tempo::from_bpm(100.0));
    engine.update(project);
    OfflineRenderer renderer(engine, stereo);
    REQUIRE(engine.render_threads() == threads);
    for (std::size_t t = 0; t < track_count; ++t) {
        REQUIRE(engine.launch_clip(tracks[t], clips[t]));
    }
    RenderedChannels played;
    append(played, renderer.render(3000));

    // The mixer moves mid-play: gains ramp on every thread at once.
    for (std::size_t t = 0; t < track_count; t += 4) {
        project.set_track_volume(tracks[t], -static_cast<double>(random.below(120)) / 10.0);
        project.set_track_pan(tracks[t], static_cast<double>(random.below(201)) / 100.0 - 1.0);
    }
    project.set_track_mute(tracks[3], false);
    engine.update_mixer(project);
    append(played, renderer.render(3000));

    // Soloed tracks, then an edit that takes tracks away: they fade out in
    // the graph that played them while the new one plays the rest.
    project.set_track_solo(tracks[1], true, false);
    project.set_track_solo(tracks[10], true, false);
    project.set_track_solo(tracks[17], true, false);
    project.set_track_solo(tracks[30], true, false);
    engine.update_mixer(project);
    append(played, renderer.render(2000));
    project.remove_track(tracks[10]);
    project.remove_track(tracks[1]);
    engine.update(project);
    append(played, renderer.render(3000));
    project.set_track_solo(tracks[17], false);
    project.set_track_solo(tracks[30], false);
    engine.update_mixer(project);
    append(played, renderer.render(4000));
    return played;
}

// What six tracks with MIDI effects send, each on its own channel.
std::vector<std::pair<std::uint64_t, MidiMessage>> play_effects(std::size_t threads)
{
    constexpr Tick quarter = ticks_per_quarter_note;
    const TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    engine.set_render_threads(threads);
    LoopbackDevice device(engine, {.sample_rate = 48'000.0,
                                   .max_block_frames = 128,
                                   .input_channels = 0,
                                   .output_channels = 2,
                                   .midi_output_ports = 1});
    set_midi_outputs(engine, {{"Synth"}});
    std::vector<TrackId> tracks;
    std::vector<DeviceId> chords;
    for (int t = 0; t < 6; ++t) {
        const TrackId track = tracks.emplace_back(project.add_midi_track("Notes"));
        project.set_track_midi_output(
            track, MidiOutputTarget{.port = "Synth", .channel = static_cast<std::uint8_t>(t + 1)});
        chords.push_back(project.add_device(track, EffectDevice::of(EffectKind::chord)));
        if (t % 2 == 0) {
            (void)project.add_device(track, EffectDevice::of(EffectKind::arpeggiator));
        }
        (void)project.add_device(track, EffectDevice::of(EffectKind::velocity));
        const ClipId clip = project.create_midi_clip(track, 0).id;
        project.set_midi_clip_length(clip, 4 * quarter);
        for (int n = 0; n < 8; ++n) {
            project.add_midi_note(clip, {.pitch = static_cast<std::uint8_t>(40 + 5 * n + t),
                                         .start = n * quarter / 2,
                                         .length = quarter,
                                         .velocity = static_cast<std::uint8_t>(60 + 7 * n)});
        }
        project.place_clip(track, project.as_on_timeline(clip), 0);
    }
    // One hears another, which is then dealt with in its turn.
    project.set_track_midi_input(tracks[5], MidiInputSource{.track = tracks[1]});
    engine.update(project);
    device.start();
    REQUIRE(engine.transport().play());
    device.step(48'000);
    // Notes sound on across an edit of the effects.
    project.remove_device(tracks[2], chords[2]);
    engine.update(project);
    device.step(24'000);
    (void)engine.transport().stop();
    device.step(4'800);
    std::vector<std::pair<std::uint64_t, MidiMessage>> heard;
    for (const LoopbackDevice::MidiRecord& each : device.midi_events(0)) {
        heard.emplace_back(each.frame, each.message);
    }
    device.stop();
    return heard;
}

} // namespace

TEST_CASE("An offline render is the same with 1 render thread and with 15", "[engine][RT-3][SIG-4]")
{
    const RenderedChannels one = render_session(1);
    const RenderedChannels fifteen = render_session(15);
    REQUIRE(one.size() == 2);
    REQUIRE(one[0].size() == 15000);
    // Something played, on both sides, and every sample is the same.
    CHECK(std::ranges::any_of(one[0], [](float sample) { return sample != 0.0F; }));
    CHECK(std::ranges::any_of(one[1], [](float sample) { return sample != 0.0F; }));
    CHECK(one[0] == fifteen[0]);
    CHECK(one[1] == fifteen[1]);
}

TEST_CASE("The render threads default to one per core less one and can be lowered",
          "[engine][RT-3]")
{
    Engine engine;
    // Nothing renders before the engine is prepared.
    CHECK(engine.render_threads() == 1);
    {
        OfflineRenderer renderer(engine, stereo);
        CHECK(engine.render_threads() == default_render_threads());
        // Fewer take effect at once.
        engine.set_render_threads(1);
        CHECK(engine.render_threads() == 1);
        (void)renderer.render(512);
        // Back to the default, which is started already.
        engine.set_render_threads(0);
        CHECK(engine.render_threads() == default_render_threads());
    }
    // More than were started start at the next prepare().
    engine.set_render_threads(default_render_threads() + 2);
    CHECK(engine.render_threads() == default_render_threads());
    OfflineRenderer renderer(engine, stereo);
    CHECK(engine.render_threads() == default_render_threads() + 2);
}

TEST_CASE("What MIDI effects make of the notes is the same on one thread and on several",
          "[engine][RT-3][MFX-1][PERF-23]")
{
    const auto one = play_effects(1);
    const auto several = play_effects(4);
    REQUIRE(one.size() > 100);
    CHECK(one == several);
}
