// SPDX-License-Identifier: AGPL-3.0-or-later

// A clip whose file is at another sample rate than the device's plays at the
// right speed and pitch (AUD-5), rendered offline through the engine.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

std::size_t frames_until_silent(const std::vector<float>& samples)
{
    std::size_t last = 0;
    for (std::size_t n = 0; n < samples.size(); ++n) {
        if (std::abs(samples[n]) > 1.0e-4f) {
            last = n + 1;
        }
    }
    return last;
}

} // namespace

TEST_CASE("A clip at another sample rate plays for the same time", "[engine][AUD-5]")
{
    // 0.1 s of a constant at 44.1 kHz, played by a 48 kHz device.
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    const auto track = evenflow::test::add_unity_track(project, "Audio 1");
    const auto file = sources.write(
        "dc.wav", float_wav_file(44100, {std::vector<float>(4410, 0.5f)}));
    const auto clip = project.import_audio_clip(track, 0, file).id;

    Engine engine;
    const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = 256, .output_channels = 2};
    OfflineRenderer renderer(engine, format);
    engine.update(project);
    REQUIRE(engine.launch_clip(track, clip));

    const auto out = renderer.render(6000);
    // 4410 frames at 44.1 kHz last 0.1 s: 4800 frames at 48 kHz.
    const std::size_t length = frames_until_silent(out[0]);
    CHECK(length >= 4795);
    CHECK(length <= 4805);
    CHECK(out[0][2400] == Catch::Approx(0.5).margin(1.0e-3));
    // Mono plays on both sides.
    CHECK(out[1][2400] == Catch::Approx(0.5).margin(1.0e-3));
}

TEST_CASE("A converted clip keeps its pitch", "[engine][AUD-5]")
{
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    const auto track = evenflow::test::add_unity_track(project, "Audio 1");
    std::vector<float> tone(22050);
    for (std::size_t n = 0; n < tone.size(); ++n) {
        tone[n] = static_cast<float>(
            0.5 * std::sin(2.0 * std::numbers::pi * 1000.0 * static_cast<double>(n) / 22050.0));
    }
    const auto file = sources.write("tone.wav", float_wav_file(22050, {tone}));
    const auto clip = project.import_audio_clip(track, 0, file).id;

    Engine engine;
    const AudioFormat format{.sample_rate = 96000.0, .max_block_frames = 512, .output_channels = 2};
    OfflineRenderer renderer(engine, format);
    engine.update(project);
    REQUIRE(engine.launch_clip(track, clip));
    const auto out = renderer.render(70000);

    // The tone is still 1 kHz: count upward zero crossings in half a second.
    std::size_t crossings = 0;
    for (std::size_t n = 20000; n + 1 < 20000 + 48000; ++n) {
        if (out[0][n] <= 0.0f && out[0][n + 1] > 0.0f) {
            ++crossings;
        }
    }
    CHECK(crossings >= 498);
    CHECK(crossings <= 502);
}

TEST_CASE("Changing the clips while a converted clip plays does not restart it", "[engine][AUD-5]")
{
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    const auto track = evenflow::test::add_unity_track(project, "Audio 1");
    const auto file = sources.write(
        "dc.wav", float_wav_file(44100, {std::vector<float>(44100, 0.5f)}));
    const auto clip = project.import_audio_clip(track, 0, file).id;
    const auto other = sources.write(
        "other.wav", float_wav_file(44100, {std::vector<float>(100, 0.25f)}));

    Engine engine;
    const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = 256, .output_channels = 2};
    OfflineRenderer renderer(engine, format);
    engine.update(project);
    REQUIRE(engine.launch_clip(track, clip));
    (void)renderer.render(1000);
    const double progress = engine.playback(track).progress;

    // An edit elsewhere in the Project: the playing clip plays on.
    (void)project.import_audio_clip(track, 1, other);
    engine.update(project);
    (void)renderer.render(256);
    CHECK(engine.playback(track).clip == clip);
    CHECK(engine.playback(track).progress > progress);
}
