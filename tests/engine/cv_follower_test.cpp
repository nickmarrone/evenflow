// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_follower.hpp>
#include <evenflow/engine/follower_player.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <numbers>
#include <span>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::array<std::size_t, 1> blocks{256};

struct Following {
    std::unique_ptr<CvGraph> graph;
    CvFollower* follower = nullptr;
    std::size_t at = 0;

    explicit Following(const Follower& settings)
    {
        Built built;
        follower = &built.add<CvFollower>(CvFollower::settings_of(settings), cv_unipolar);
        graph = built.graph(256);
    }
    std::vector<double> hears(std::span<const float> sound,
                              std::span<const std::size_t> lengths = blocks,
                              const Song& song = {})
    {
        std::vector<double> all(sound.size());
        std::size_t done = 0;
        for (std::size_t n = 0; done < sound.size(); ++n) {
            const std::size_t block = std::min(lengths[n % lengths.size()], sound.size() - done);
            follower->hear(sound.data() + done, sound.data() + done, block);
            graph->run(block, static_cast<std::int64_t>(at), song.at(at));
            graph->read(0, 0, std::span{all}.subspan(done, block));
            done += block;
            at += block;
        }
        return all;
    }
};

// 100 Hz, louder and quieter.
std::vector<float> sound(std::size_t frames)
{
    std::vector<float> all(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        const double t = static_cast<double>(n) / 48000.0;
        all[n] = static_cast<float>((0.5 + 0.4 * std::sin(2.0 * std::numbers::pi * 3.0 * t))
                                    * std::sin(2.0 * std::numbers::pi * 100.0 * t));
    }
    return all;
}

} // namespace

TEST_CASE("A follower's output is how loud the sound is, at most a point late",
          "[engine][cv][FOL-1][FOL-2][FOL-3][FOL-4][FOL-5]")
{
    Follower settings;
    settings.gain_db = 3.0;
    settings.detect = GENERATE(FollowerDetect::peak, FollowerDetect::rms);
    settings.scale = GENERATE(FollowerScale::linear, FollowerScale::decibels);
    settings.low_cut = true;
    const std::vector<float> in = sound(24000);
    const std::vector<double> out = Following(settings).hears(in);
    FollowerPlayer player(settings, 48000.0);
    std::vector<double> right(in.size());
    for (std::size_t n = 0; n < in.size(); ++n) {
        right[n] = 10.0 * player.next(in[n], in[n]);
    }
    // On the points it is what was measured up to the one before.
    for (std::size_t n = 32; n < in.size(); n += 16) {
        INFO("frame " << n);
        REQUIRE_THAT(out[n], WithinAbs(right[n - 17], 1e-3));
    }
}

TEST_CASE("A follower's delay is exact, and may be in step with the song",
          "[engine][cv][FOL-6]")
{
    Follower settings;
    settings.rise_s = 0.0;
    std::vector<float> in(30000, 0.0F);
    std::fill(in.begin() + 4800, in.end(), 0.5F);
    const auto rises = [&](const std::vector<double>& out) {
        return std::ranges::find_if(out, [](double v) { return v > 4.99; }) - out.begin();
    };
    // Heard by the next point, and reached on the one after.
    CHECK(std::abs(rises(Following(settings).hears(in)) - (4800 + 32)) <= 1);
    settings.delay_s = 0.1;
    CHECK(std::abs(rises(Following(settings).hears(in)) - (4800 + 4800)) <= 16);
    settings.delay_synced = true;
    settings.delay_note = {.bars = 0, .note = 8};
    const auto late = static_cast<std::int64_t>(
        static_cast<double>(settings.delay_note.ticks(TimeSignature{}.ticks_per_bar())) / 3.5);
    CHECK(std::abs(rises(Following(settings).hears(in)) - (4800 + late)) <= 16);
}

TEST_CASE("A follower is the same in blocks of any size, and goes on through an edit",
          "[engine][cv][TOOL-39][RT-2]")
{
    Follower settings;
    settings.delay_s = GENERATE(0.0, 0.03);
    const std::vector<float> in = sound(12000);
    const std::vector<double> whole = Following(settings).hears(in);
    constexpr std::array<std::size_t, 4> other{17, 1, 200, 64};
    CHECK(Following(settings).hears(in, other) == whole);

    Following before(settings);
    std::vector<double> out = before.hears(std::span{in}.first(5001));
    Following after(settings);
    after.graph->take_over_from(*before.graph);
    after.at = before.at;
    std::ranges::copy(after.hears(std::span{in}.subspan(5001)), std::back_inserter(out));
    // A line starts at the edit, which knows a little more of the sound; then all is as it was.
    double apart = 0.0;
    for (std::size_t n = 0; n < out.size(); ++n) {
        if (n < 5001 || n >= 5024) {
            REQUIRE_THAT(out[n], WithinAbs(whole[n], 1e-9));
        }
        apart = std::max(apart, std::abs(out[n] - whole[n]));
    }
    CHECK(apart < 0.05);
}
