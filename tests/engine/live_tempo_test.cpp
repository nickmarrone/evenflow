// SPDX-License-Identifier: AGPL-3.0-or-later

// A stretched clip at its own tempo plays its file bit-identically (AUD-32),
// and the tempo can move while clips play without clicks and without a lasting
// change (AUD-33), in both Stretch modes. Rendered offline through the engine.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::StretchMode;
using evenflow::engine::Tempo;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

using Samples = std::vector<float>;
using Channels = std::vector<Samples>;

constexpr std::uint32_t rate = 48000;
constexpr std::uint32_t block = 512;
// Two bars of 4/4 at 120 BPM.
constexpr std::size_t frames_at_120 = 192'000;

const char* name(StretchMode mode)
{
    return mode == StretchMode::repitch ? "Repitch" : "High quality";
}

// Noise from a fixed seed, at most half scale: every frame differs from its
// neighbours, so a frame played from the wrong place, interpolated or
// filtered cannot pass for the right one.
Samples noise(std::size_t frames, std::uint32_t seed)
{
    Samples samples(frames);
    std::uint32_t state = seed;
    for (float& sample : samples) {
        state = state * 1'664'525u + 1'013'904'223u;
        sample = static_cast<float>(static_cast<double>(state >> 8) / 16'777'216.0 - 0.5);
    }
    return samples;
}

// A sine of `frequency` at half scale.
Samples tone(double frequency, std::size_t frames)
{
    Samples samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * frequency
                                                       * static_cast<double>(n) / rate));
    }
    return samples;
}

// One Audio Track holding one clip of `source`, imported with a fit (so
// stretched and looping over the whole file), in `mode`, launched at once.
struct Stretched {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = evenflow::test::add_unity_track(project, "Audio 1");
    ClipId clip{};
    Engine engine;
    OfflineRenderer renderer;
    Channels heard;

    Stretched(const Channels& source, StretchMode mode)
        : renderer(engine, AudioFormat{.sample_rate = rate,
                                       .max_block_frames = block,
                                       .output_channels = 2})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto file = sources.write("loop.wav", float_wav_file(rate, source));
        clip = project.import_audio_clip(track, 0, file, true).id;
        project.set_clip_stretch_mode(project.clip_at(track, 0), mode);
        heard.resize(2);
    }

    void edited() { engine.update(project); }

    // Renders `frames` more frames into `heard`.
    void take(std::size_t frames)
    {
        const auto part = renderer.render(frames);
        for (std::size_t c = 0; c < 2; ++c) {
            heard[c].insert(heard[c].end(), part[c].begin(), part[c].end());
        }
    }
};

// The first frame in [from, to) where `heard` is not `source` read from frame
// `offset` on (round a loop of the whole source if `loops`, else silence after
// its end), or `to` if there is none.
std::size_t first_difference(const Samples& heard, const Samples& source, std::size_t from,
                             std::size_t to, std::size_t offset, bool loops)
{
    for (std::size_t g = from; g < to; ++g) {
        const std::size_t at = g - from + offset;
        const float expected = loops ? source[at % source.size()]
                               : at < source.size() ? source[at]
                                                    : 0.0f;
        if (heard[g] != expected) {
            return g;
        }
    }
    return to;
}

// The largest second difference, |x[n-1] - 2 x[n] + x[n+1]|, over [from, to):
// what is left of the signal after a high-pass filter. It passes the top of
// the spectrum at a gain of 4 and a tone of frequency f at (2 pi f / rate)^2,
// so a 220 Hz tone at half scale keeps under 0.001 of it while a step of
// height d in the sound shows as d.
double largest_second_difference(const Samples& samples, std::size_t from, std::size_t to)
{
    double largest = 0.0;
    for (std::size_t n = std::max<std::size_t>(from, 1); n + 1 < std::min(to, samples.size());
         ++n) {
        const double second = static_cast<double>(samples[n - 1])
                              - 2.0 * static_cast<double>(samples[n])
                              + static_cast<double>(samples[n + 1]);
        largest = std::max(largest, std::abs(second));
    }
    return largest;
}

// The quietest 10 ms window's peak over [from, to).
float quietest_peak(const Samples& samples, std::size_t from, std::size_t to)
{
    float quietest = 1.0f;
    for (std::size_t start = from; start + 480 <= to; start += 480) {
        float peak = 0.0f;
        for (std::size_t n = start; n < start + 480; ++n) {
            peak = std::max(peak, std::abs(samples[n]));
        }
        quietest = std::min(quietest, peak);
    }
    return quietest;
}

} // namespace

TEST_CASE("A stretched clip at its own tempo plays its file bit-identically",
          "[engine][AUD-32][AUD-30]")
{
    const StretchMode mode = GENERATE(StretchMode::repitch, StretchMode::high_quality);
    INFO(name(mode));

    SECTION("stereo, looping, at the Project's tempo")
    {
        const Channels source{noise(frames_at_120, 1), noise(frames_at_120, 2)};
        Stretched grid(source, mode);
        grid.edited();
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        grid.take(2 * frames_at_120 + 50'000); // round the loop twice, and on
        for (std::size_t c = 0; c < 2; ++c) {
            INFO("channel " << c);
            CHECK(first_difference(grid.heard[c], source[c], 0, grid.heard[c].size(), 0, true)
                  == grid.heard[c].size());
        }
    }
    SECTION("mono, once through, at a tempo that is not a round number of ticks a frame")
    {
        // Two bars at 100 BPM: 230 400 frames, fitted as such and played at
        // 100 BPM, 2.8 ticks a frame.
        const Samples mono = noise(230'400, 3);
        Stretched grid({mono}, mode);
        grid.project.set_clip_loop(grid.project.clip_at(grid.track, 0), false);
        grid.edited();
        grid.engine.transport().set_tempo(Tempo::from_bpm(100.0));
        REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
        grid.take(mono.size() + 10'000);
        for (std::size_t c = 0; c < 2; ++c) {
            INFO("channel " << c);
            CHECK(first_difference(grid.heard[c], mono, 0, grid.heard[c].size(), 0, false)
                  == grid.heard[c].size());
        }
    }
}

TEST_CASE("A tempo ramp while clips play makes no click and leaves no lasting change",
          "[engine][AUD-33][AUD-32][AUD-30]")
{
    const StretchMode mode = GENERATE(StretchMode::repitch, StretchMode::high_quality);
    INFO(name(mode));
    // A low tone: a click shows up against it as high frequencies the tone
    // itself hardly has. Four bars of it, so that the ramp is over before the
    // clip reaches its loop's end.
    const Samples source = tone(220.0, 2 * frames_at_120);

    // Clicks are measured against the same clip at constant tempo at the
    // ramp's two ends: whatever high frequencies the Stretch mode makes of the
    // tone on its own (Repitch raises the tone's pitch with the tempo; High
    // quality adds some of its own), the ramp may make up to twice as much,
    // and no more. A step in the sound of a hundredth of full scale (-40 dB)
    // is ten times that, whichever mode.
    double reference = 0.0;
    for (const double bpm : {90.0, 150.0}) {
        Stretched steady({source}, mode);
        steady.edited();
        steady.engine.transport().set_tempo(Tempo::from_bpm(bpm));
        REQUIRE(steady.engine.launch_clip(steady.track, steady.clip));
        steady.take(rate);
        reference = std::max(reference,
                             largest_second_difference(steady.heard[0], rate / 4, rate));
    }
    INFO("at constant tempo, second differences up to " << reference);
    CHECK(reference < 0.001);

    Stretched grid({source}, mode);
    grid.edited();
    REQUIRE(grid.engine.launch_clip(grid.track, grid.clip));
    // Where in the file the clip is: one frame a frame at 120 BPM.
    double position = 0.0;
    const auto play_at = [&](double bpm) {
        const Tempo tempo = Tempo::from_bpm(bpm);
        grid.engine.transport().set_tempo(tempo);
        grid.take(block);
        position += tempo.bpm() / 120.0 * block;
    };
    // Half a second at the clip's own tempo; then, a new tempo every block,
    // up to 150 BPM over a second, down through 120 to 93 over two, back up
    // to 120 over one; then a second and a half at 120 again.
    const std::size_t blocks_a_second = rate / block;
    const auto ramp = [&](double from, double to, std::size_t seconds) {
        const std::size_t steps = seconds * blocks_a_second;
        for (std::size_t n = 1; n <= steps; ++n) {
            play_at(from + (to - from) * static_cast<double>(n) / static_cast<double>(steps));
        }
    };
    for (std::size_t n = 0; n < blocks_a_second / 2; ++n) {
        play_at(120.0);
    }
    const std::size_t ramp_from = grid.heard[0].size();
    ramp(120.0, 150.0, 1);
    ramp(150.0, 93.0, 2);
    ramp(93.0, 120.0, 1);
    const std::size_t ramp_to = grid.heard[0].size();
    const double back_at = position;
    // The ramp leaves the clip between two frames of its file, so playing it
    // as stored again means coming back onto whole frames.
    REQUIRE(std::abs(back_at - std::round(back_at)) > 0.01);
    for (std::size_t n = 0; n < 3 * blocks_a_second / 2; ++n) {
        play_at(120.0);
    }
    const Samples& heard = grid.heard[0];

    SECTION("no click")
    {
        const double ramped = largest_second_difference(heard, ramp_from - block, heard.size());
        INFO("during and after the ramp, second differences up to " << ramped);
        CHECK(ramped <= 2.0 * reference);
        // Nor a gap: it sounds throughout.
        CHECK(quietest_peak(heard, 0, heard.size()) > 0.3f);
    }
    SECTION("before the ramp, and from shortly after it, the file as stored")
    {
        CHECK(first_difference(heard, source, 0, ramp_from, 0, true) == ramp_from);
        // Back at 120 BPM, after 100 ms to settle, the clip plays the file
        // again, as stored, from its musical position rounded to a frame.
        const std::size_t from = ramp_to + rate / 10;
        const double expected =
            back_at + static_cast<double>(from - ramp_to); // one frame a frame again
        bool nulls = false;
        for (const double offset : {-1.0, 0.0, 1.0}) {
            const auto at = static_cast<std::size_t>(std::llround(expected + offset));
            if (first_difference(heard, source, from, heard.size(), at, true) == heard.size()) {
                nulls = true;
            }
        }
        INFO("expected to play frame " << std::fmod(expected, static_cast<double>(source.size())) << " at "
                                         << from);
        CHECK(nulls);
    }
}
