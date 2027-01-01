// SPDX-License-Identifier: AGPL-3.0-or-later

// The sound that the browser plays beside the Project (BRW-8).

#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/sound_preview.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t rate = 48'000;

std::shared_ptr<const AudioData> steady(std::size_t frames, float level)
{
    return std::make_shared<const AudioData>(
        rate, std::vector<std::vector<float>>{std::vector<float>(frames, level)});
}

struct Rig {
    explicit Rig(std::uint32_t block = 128)
        : renderer(engine, {.sample_rate = rate, .max_block_frames = block, .output_channels = 4})
    {
        engine.sound_preview().set_volume(1.0);
        engine.update(project);
    }
    void cue()
    {
        DeviceConnections device = engine.connections();
        device.cue = MainOutputs{.left = 2, .right = 3};
        engine.connect(std::move(device));
    }
    Project project{{}, 1};
    Engine engine;
    OfflineRenderer renderer;
};

// Where it is heard first, or the end.
std::size_t first_heard(const std::vector<float>& sound)
{
    return static_cast<std::size_t>(
        std::ranges::find_if(sound, [](float value) { return value != 0.0F; }) - sound.begin());
}

} // namespace

TEST_CASE("A preview is heard on the cue output, and without one on Main", "[engine][BRW-8][CUE-3]")
{
    Rig rig;
    const bool cues = GENERATE(false, true);
    CAPTURE(cues);
    if (cues) {
        rig.cue();
        rig.engine.cue_output().set_mix(1.0); // it is heard whatever the mix
        (void)rig.renderer.render(48'000);
    }
    rig.engine.sound_preview().play(steady(1000, 0.5F), true); // no beat to wait for
    CHECK(rig.engine.sound_preview().busy());
    const auto heard = rig.renderer.render(2000);
    const std::size_t on = cues ? 2 : 0;
    CHECK(heard[on][0] == 0.5F);
    CHECK(heard[on + 1][999] == 0.5F);
    CHECK(heard[on][1000] == 0.0F);
    CHECK(first_heard(heard[cues ? 0 : 2]) == 2000);
    CHECK_FALSE(rig.engine.sound_preview().busy());

    rig.engine.sound_preview().set_volume(0.5);
    rig.engine.sound_preview().play(steady(1000, 0.5F), false);
    CHECK(rig.renderer.render(128)[on][5] == 0.25F);
}

TEST_CASE("A preview starts on the beat", "[engine][BRW-8]")
{
    const std::uint32_t block = GENERATE(64U, 441U, 1024U);
    CAPTURE(block);
    Rig rig(block);
    rig.project.set_tempo(Tempo::from_bpm(120.0));
    rig.engine.update(rig.project);
    rig.engine.transport().play();
    (void)rig.renderer.render(30'000); // the next beat is at 48 000
    const std::uint64_t from = rig.renderer.frames_rendered();
    rig.engine.sound_preview().play(steady(500, 0.5F), true);
    const auto heard = rig.renderer.render(30'000);
    CHECK(from + first_heard(heard[0]) == 48'000);
    CHECK(heard[0][48'000 - from + 499] == 0.5F);
    CHECK(heard[0][48'000 - from + 500] == 0.0F);

    // And at once if it is not asked to wait.
    rig.engine.sound_preview().play(steady(500, 0.5F), false);
    CHECK(first_heard(rig.renderer.render(1000)[0]) == 0);
}

TEST_CASE("The next preview takes the place of the last one, without a click", "[engine][BRW-8]")
{
    Rig rig;
    rig.engine.sound_preview().play(steady(48'000, 0.5F), false);
    (void)rig.renderer.render(1280);
    for (int n = 0; n < 200; ++n) { // none of them is heard, and none gets lost
        rig.engine.sound_preview().play(steady(10, 1.0F), false);
    }
    rig.engine.sound_preview().stop();
    const auto heard = rig.renderer.render(4800);
    float last = 0.5F;
    for (const float value : heard[0]) {
        CHECK(std::abs(value - last) < 0.02F);
        last = value;
    }
    CHECK(last == 0.0F);
    CHECK_FALSE(rig.engine.sound_preview().busy());

    rig.engine.sound_preview().play(steady(48'000, 0.5F), false);
    (void)rig.renderer.render(128);
    rig.engine.stop_all_sound();
    (void)rig.renderer.render(128);
    CHECK(first_heard(rig.renderer.render(1280)[0]) == 1280);
}

TEST_CASE("In time, a preview is as long as the clip would be", "[engine][BRW-8]")
{
    const TempFolder folder;
    const auto file = folder.path() / "Loop.wav";
    // Two bars at 100 BPM, with a hit on each beat.
    const auto beat = static_cast<std::size_t>(rate * 60 / 100);
    std::vector<float> wave(8 * beat);
    for (std::size_t n = 0; n < wave.size(); ++n) {
        const auto into = static_cast<float>(n % beat);
        wave[n] = std::exp(-into / 1500.0F) * std::sin(into * 0.05F);
    }
    write_audio_file(file, AudioData(rate, {wave}));

    const auto as_it_is = sound_for_preview(file, rate, 60.0, std::nullopt);
    CHECK(as_it_is->frames() == wave.size());
    CHECK(sound_for_preview(file, 24'000, 60.0, std::nullopt)->frames() == wave.size() / 2);
    CHECK(sound_for_preview(file, rate, 1.0, std::nullopt)->frames() == rate);
    const auto stretched = sound_for_preview(
        file, rate, 60.0, PreviewTime{Tempo::from_bpm(120.0), TimeSignature{}});
    CHECK(static_cast<double>(stretched->frames())
          == Approx(static_cast<double>(wave.size()) * 100.0 / 120.0).margin(4));
    const auto sound = stretched->channel(0);
    CHECK(std::ranges::any_of(sound, [](float value) { return std::abs(value) > 0.2F; }));
    CHECK_THROWS_AS(sound_for_preview(folder.path() / "No.wav", rate, 60.0, std::nullopt),
                    AudioFileError);
}
