// SPDX-License-Identifier: AGPL-3.0-or-later

// The metronome (TR-7) and the time signature it follows (TR-5), rendered
// offline through the engine.

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/metronome.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using Catch::Approx;
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::Metronome;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::Tempo;
using evenflow::engine::Tick;
using evenflow::engine::TickPosition;
using evenflow::engine::TickRate;
using evenflow::engine::TimeSignature;
using evenflow::test::TempFolder;
using evenflow::test::set_outputs;

namespace {

constexpr double sample_rate = 48000.0;

AudioFormat format(std::uint32_t block_frames = 64, std::uint32_t outputs = 2)
{
    return {.sample_rate = sample_rate, .max_block_frames = block_frames, .output_channels = outputs};
}

// One click found in a rendering: the sample it starts on, and its level at
// that sample (the start of a click is its peak).
struct Click {
    std::size_t sample = 0;
    float level = 0.0f;
};

// Every click in `samples`: a click starts at each sample that is not silent
// after a silent one (or at the start). Tests keep clicks further apart than
// a click is long.
std::vector<Click> clicks_in(const std::vector<float>& samples)
{
    std::vector<Click> clicks;
    for (std::size_t n = 0; n < samples.size(); ++n) {
        if (samples[n] != 0.0f && (n == 0 || samples[n - 1] == 0.0f)) {
            clicks.push_back({n, std::abs(samples[n])});
        }
    }
    return clicks;
}

// The sample on which beat `beat` (counted from 0) sounds from tick 0 at
// `tempo` (TR-6).
std::size_t beat_sample(std::int64_t beat, const TimeSignature& signature, Tempo tempo)
{
    const TickRate rate(static_cast<std::uint32_t>(sample_rate), tempo);
    return static_cast<std::size_t>(
        rate.samples_until(TickPosition{}, beat * signature.ticks_per_beat()));
}

// An engine over an empty Project with the metronome on, at full volume.
struct Rig {
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;

    Rig(const TimeSignature& signature, Tempo tempo)
    {
        project.set_time_signature(signature);
        engine.update(project);
        engine.transport().set_tempo(tempo);
        engine.metronome().set_enabled(true);
        engine.metronome().set_volume(1.0);
    }
};

} // namespace

TEST_CASE("The metronome is off until it is turned on, and silent while stopped",
          "[engine][TR-7]")
{
    Rig rig({4, 4}, Tempo{});
    rig.engine.metronome().set_enabled(false);
    OfflineRenderer renderer(rig.engine, format());
    REQUIRE(rig.engine.transport().play());
    const auto off = renderer.render(48000);
    CHECK(std::all_of(off[0].begin(), off[0].end(), [](float s) { return s == 0.0f; }));

    rig.engine.metronome().set_enabled(true);
    CHECK(clicks_in(renderer.render(48000)[0]).size() == 2);

    REQUIRE(rig.engine.transport().stop());
    (void)renderer.render(2000); // lets a click already sounding die away
    const auto stopped = renderer.render(48000);
    CHECK(std::all_of(stopped[0].begin(), stopped[0].end(), [](float s) { return s == 0.0f; }));

    CHECK_FALSE(Metronome{}.enabled());
}

TEST_CASE("Clicks land on the samples of the beat ticks, at any tempo and signature",
          "[engine][TR-7][TR-6]")
{
    const auto signature = GENERATE(TimeSignature{4, 4}, TimeSignature{3, 4}, TimeSignature{6, 8},
                                    TimeSignature{7, 2}, TimeSignature{5, 16}, TimeSignature{1, 1});
    // 33.33 BPM has beats on fractions of a sample; 133.33 too.
    const auto tempo = Tempo::from_hundredths_of_bpm(GENERATE(2'000, 3'333, 12'000, 13'333, 24'000));
    CAPTURE(signature.numerator, signature.denominator, tempo.bpm());

    Rig rig(signature, tempo);
    // At most about 20 beats, however fast the beats are.
    const auto frames = std::min<std::size_t>(
        beat_sample(20, signature, tempo), 20 * 48000);
    OfflineRenderer renderer(rig.engine, format());
    REQUIRE(rig.engine.transport().play());
    const auto output = renderer.render(frames);

    const auto clicks = clicks_in(output[0]);
    REQUIRE(clicks.size() >= 2);
    for (std::size_t beat = 0; beat < clicks.size(); ++beat) {
        CAPTURE(beat);
        CHECK(clicks[beat].sample == beat_sample(static_cast<std::int64_t>(beat), signature, tempo));
    }
    // And every beat in the rendering has its click.
    std::size_t expected = 0;
    while (beat_sample(static_cast<std::int64_t>(expected), signature, tempo) < frames) {
        ++expected;
    }
    CHECK(clicks.size() == expected);
    // On both sides of Main (TRK-13).
    CHECK(output[0] == output[1]);
}

TEST_CASE("Clicks fall on the same samples whatever the block size", "[engine][TR-7][TR-6]")
{
    const TimeSignature signature{3, 4};
    const auto tempo = Tempo::from_hundredths_of_bpm(17'777);
    const auto block = GENERATE(1u, 7u, 64u, 480u, 4096u);
    CAPTURE(block);

    Rig rig(signature, tempo);
    OfflineRenderer renderer(rig.engine, format(block));
    REQUIRE(rig.engine.transport().play());
    const auto output = renderer.render(60000);
    const auto clicks = clicks_in(output[0]);
    REQUIRE(clicks.size() >= 4);
    for (std::size_t beat = 0; beat < clicks.size(); ++beat) {
        CHECK(clicks[beat].sample == beat_sample(static_cast<std::int64_t>(beat), signature, tempo));
    }
}

TEST_CASE("The downbeat is accented", "[engine][TR-7]")
{
    const auto signature = GENERATE(TimeSignature{4, 4}, TimeSignature{3, 4}, TimeSignature{1, 4},
                                    TimeSignature{7, 8});
    CAPTURE(signature.numerator, signature.denominator);
    Rig rig(signature, Tempo::from_hundredths_of_bpm(16'000));
    OfflineRenderer renderer(rig.engine, format());
    REQUIRE(rig.engine.transport().play());
    const auto clicks = clicks_in(renderer.render(5 * 48000)[0]);
    REQUIRE(clicks.size() >= 8);

    for (std::size_t beat = 0; beat < clicks.size(); ++beat) {
        const bool downbeat = beat % static_cast<std::size_t>(signature.numerator) == 0;
        CAPTURE(beat);
        CHECK(clicks[beat].level
              == Approx(downbeat ? Metronome::accent_level : Metronome::beat_level));
    }
    CHECK(Metronome::accent_level > Metronome::beat_level);
}

TEST_CASE("Changing the signature changes where the accents fall", "[engine][TR-5][TR-7]")
{
    Rig rig({4, 4}, Tempo::from_hundredths_of_bpm(24'000)); // a beat every 12 000 samples
    OfflineRenderer renderer(rig.engine, format());
    REQUIRE(rig.engine.transport().play());

    // Beats 0 to 8 sound under 4/4; beat 9 is next, 100 samples on.
    auto output = renderer.render(9 * 12'000 - 100);
    rig.project.set_time_signature({3, 4});
    rig.engine.update(rig.project);
    const auto after = renderer.render(10 * 12'000);
    output[0].insert(output[0].end(), after[0].begin(), after[0].end());

    const auto clicks = clicks_in(output[0]);
    REQUIRE(clicks.size() >= 18);
    for (std::size_t beat = 0; beat < clicks.size(); ++beat) {
        // Bars count from tick 0 (TR-12), so beat n is a downbeat of 4/4 until
        // the change and of 3/4 after it.
        const std::size_t numerator = beat < 9 ? 4 : 3;
        const bool downbeat = beat % numerator == 0;
        CAPTURE(beat, numerator);
        CHECK(clicks[beat].level
              == Approx(downbeat ? Metronome::accent_level : Metronome::beat_level));
    }
    // Beat 9 would be plain in 4/4 (its second beat) but is a downbeat in 3/4.
    CHECK(clicks[8].level == Approx(Metronome::accent_level));
    CHECK(clicks[9].level == Approx(Metronome::accent_level));
    CHECK(clicks[10].level == Approx(Metronome::beat_level));
    CHECK(clicks[11].level == Approx(Metronome::beat_level));
    CHECK(clicks[12].level == Approx(Metronome::accent_level));
}

TEST_CASE("Changing the beat unit changes the clicks' spacing", "[engine][TR-5][TR-7][TR-13]")
{
    Rig rig({4, 4}, Tempo::from_hundredths_of_bpm(12'000)); // a quarter note every 24 000 samples
    OfflineRenderer renderer(rig.engine, format());
    REQUIRE(rig.engine.transport().play());
    auto output = renderer.render(48'000 - 100);
    rig.project.set_time_signature({6, 8});
    rig.engine.update(rig.project);
    const auto after = renderer.render(48'000 + 100);
    output[0].insert(output[0].end(), after[0].begin(), after[0].end());

    const auto clicks = clicks_in(output[0]);
    // Quarter notes at 0 and 24 000, then eighths from where the bar of 6/8 starts (TR-13):
    // 47 900, 59 900 and so on to 95 900.
    REQUIRE(clicks.size() == 7);
    CHECK(clicks[1].sample == 24'000);
    CHECK(clicks[2].sample == 47'900);
    CHECK(clicks[2].level == Approx(Metronome::accent_level));
    CHECK(clicks[3].sample == 59'900);
    CHECK(clicks[6].sample == 95'900);
}

TEST_CASE("The metronome has its own volume", "[engine][TR-7]")
{
    Rig rig({4, 4}, Tempo{});
    OfflineRenderer renderer(rig.engine, format());
    rig.engine.metronome().set_volume(0.25);
    REQUIRE(rig.engine.transport().play());
    auto clicks = clicks_in(renderer.render(30'000)[0]);
    REQUIRE(clicks.size() == 2);
    CHECK(clicks[0].level == Approx(0.25 * Metronome::accent_level));
    CHECK(clicks[1].level == Approx(0.25 * Metronome::beat_level));

    // Out of range values are clamped.
    rig.engine.metronome().set_volume(7.0);
    CHECK(rig.engine.metronome().volume() == 1.0);
    rig.engine.metronome().set_volume(-1.0);
    CHECK(rig.engine.metronome().volume() == 0.0);
    rig.engine.metronome().set_volume(0.0);
    (void)renderer.render(2'000);
    const auto still = renderer.render(30'000)[0];
    CHECK(std::all_of(still.begin(), still.end(), [](float s) { return s == 0.0f; }));
}

TEST_CASE("The metronome goes to Main or to a channel of its own", "[engine][TR-7]")
{
    Rig rig({4, 4}, Tempo{});
    OfflineRenderer renderer(rig.engine, format(64, 4));
    REQUIRE(rig.engine.transport().play());

    CHECK(rig.engine.metronome().output() == Metronome::main_output);
    const auto main = renderer.render(24'000);
    CHECK(clicks_in(main[0]).size() == 1);
    CHECK(clicks_in(main[1]).size() == 1);
    CHECK(clicks_in(main[2]).empty());
    CHECK(clicks_in(main[3]).empty());

    rig.engine.metronome().set_output(3);
    const auto own = renderer.render(24'000);
    CHECK(clicks_in(own[0]).empty());
    CHECK(clicks_in(own[1]).empty());
    CHECK(clicks_in(own[2]).empty());
    const auto clicks = clicks_in(own[3]);
    REQUIRE(clicks.size() == 1);
    CHECK(clicks[0].sample == 0); // the beat at 24 000 samples from the start

    // Main takes the click with it to the outputs chosen for it (TRK-13).
    rig.engine.metronome().set_output(Metronome::main_output);
    set_outputs(rig.engine, {2, 3}, {});
    const auto moved = renderer.render(24'000);
    CHECK(clicks_in(moved[0]).empty());
    CHECK(clicks_in(moved[1]).empty());
    CHECK(clicks_in(moved[2]).size() == 1);
    CHECK(clicks_in(moved[3]).size() == 1);

    // A channel the device does not have is silent, not an error.
    rig.engine.metronome().set_output(9);
    const auto missing = renderer.render(24'000);
    for (const auto& channel : missing) {
        CHECK(std::all_of(channel.begin(), channel.end(), [](float s) { return s == 0.0f; }));
    }
}
