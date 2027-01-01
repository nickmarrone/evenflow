// SPDX-License-Identifier: AGPL-3.0-or-later

// Main as the input of a track (TRK-33): a whole performance in one clip.

#include "recording_bench.hpp"

#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <span>
#include <vector>

using namespace evenflow::test;

namespace {

TrackId takes_main(Bench& bench)
{
    TrackId track{};
    (void)bench.session->editor().edit("Take Main", [&] {
        track = bench.project().add_audio_track("Whole");
        bench.project().set_main_input(track);
    });
    bench.run(256);
    bench.engine.recorder().arm(track, true);
    return track;
}

} // namespace

TEST_CASE("Main is recorded as it goes out, on its place, and not heard through the track",
          "[app][TRK-33]")
{
    const std::uint32_t buffer = GENERATE(64U, 512U);
    CAPTURE(buffer);
    Bench bench(buffer, {.input = buffer, .output = buffer, .hidden = 0});
    const std::vector<float> song = bench.noise(0, 4 * second);
    (void)bench.session->editor().edit("Main", [&] { bench.project().set_main_volume(-6.0); });
    const TrackId whole = takes_main(bench);
    CHECK(bench.engine.recorder().taken_channels(whole) == 2);
    bench.start();
    bench.run(3 * second);
    (void)bench.stop();
    REQUIRE(bench.clips(whole).size() == 1);
    const TimelineClip& clip = bench.clips(whole).front();
    CHECK(clip.position == 0);
    const auto sound = audio(clip).audio->channel(0);
    const auto from = static_cast<std::size_t>(std::llround(frame_at(clip, beat)));
    REQUIRE(sound.size() >= from + 2 * second);

    // The very samples, and as loud as Main lets them out.
    const auto part = sound.subspan(from, second);
    CHECK_FALSE(std::ranges::search(bench.sent, part).empty());
    const double gain = std::pow(10.0, -6.0 / 20.0);
    double furthest = 0.0;
    for (std::size_t n = 0; n < second; ++n) {
        furthest = std::max(furthest, std::abs(static_cast<double>(part[n])
                                              - gain * static_cast<double>(song[second / 2 + n])));
    }
    CHECK(furthest < 1e-5);
}

TEST_CASE("The metronome is not in what is recorded of Main", "[app][TRK-33]")
{
    Bench bench;
    bench.engine.metronome().set_enabled(true);
    const TrackId whole = takes_main(bench);
    bench.start();
    bench.run(3 * second);
    (void)bench.stop();
    const auto loudest = [](std::span<const float> sound) {
        return std::abs(*std::ranges::max_element(
            sound, {}, [](float sample) { return std::abs(sample); }));
    };
    CHECK(loudest(bench.sent) > 0.05F);
    REQUIRE(bench.clips(whole).size() == 1);
    CHECK(loudest(audio(bench.clips(whole).front()).audio->channel(0)) == 0.0F);
}

TEST_CASE("The browser's preview is not in what is recorded of Main", "[app][TRK-33][BRW-8]")
{
    Bench bench;
    const TrackId whole = takes_main(bench);
    bench.start();
    bench.run(second);
    const auto rate = static_cast<std::uint32_t>(second);
    bench.engine.sound_preview().play(
        std::make_shared<const evenflow::engine::AudioData>(
            rate, std::vector<std::vector<float>>{std::vector<float>(second, 0.5F)}),
        false);
    bench.run(2 * second);
    (void)bench.stop();
    const auto loudest = [](std::span<const float> sound) {
        return std::abs(*std::ranges::max_element(
            sound, {}, [](float sample) { return std::abs(sample); }));
    };
    CHECK(loudest(bench.sent) > 0.2F);
    REQUIRE(bench.clips(whole).size() == 1);
    CHECK(loudest(audio(bench.clips(whole).front()).audio->channel(0)) == 0.0F);
}

TEST_CASE("Main counts as recorded while it is, and not for being remembered", "[app][TRK-33]")
{
    Bench bench;
    const TrackId whole = takes_main(bench);
    bench.run(256);
    CHECK_FALSE(bench.engine.recorder().records_main());
    bench.start();
    CHECK(bench.engine.recorder().records_main());
    (void)bench.stop();
    bench.run_until([&] { return !bench.engine.recorder().records_main(); });

    // Kept in memory alone, it is no reason to.
    CHECK(bench.engine.recorder().is_armed(whole));
    CHECK(bench.session->kept().remembers());
}

TEST_CASE("Main as an input is kept in the Project, in place of any other", "[app][TRK-33][PRJ-1]")
{
    Bench bench;
    const TrackId whole = takes_main(bench);
    Project& project = bench.project();
    const auto input = [&]() -> const AudioInput& { return project.track(whole).audio_input; };
    CHECK(input().main);
    save_project(project);
    CHECK(open_project(project.folder()).track(whole).audio_input == input());
    project.set_hardware_input(whole, "Mic");
    CHECK_FALSE(input().main);
    project.set_main_input(whole);
    CHECK(input().hardware.empty());
    project.set_track_input(whole, bench.song);
    CHECK_FALSE(input().main);
    project.set_main_input(whole);
    CHECK_FALSE(input().track);
    CHECK(project.track(whole).can_record());
}
