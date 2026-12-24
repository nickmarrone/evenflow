// SPDX-License-Identifier: AGPL-3.0-or-later

// Anchors, the bar guess made on import, and the settings of a stretched clip
// (AUD-10..12, AUD-20, AUD-21, AUD-41).

#include "wav_writer.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/stretch.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

using evenflow::engine::Anchor;
using evenflow::engine::AnchorMap;
using evenflow::engine::fit_anchors;
using evenflow::engine::Project;
using evenflow::engine::Tempo;
using evenflow::engine::TimeSignature;
using evenflow::engine::valid_anchors;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr evenflow::engine::Tick bar = 4 * evenflow::engine::ticks_per_quarter_note;

// A file of `seconds` at 44.1 kHz.
std::size_t frames_of(double seconds)
{
    return static_cast<std::size_t>(seconds * 44100.0);
}

} // namespace

TEST_CASE("A loop is fitted to the bar count whose tempo is closest to the Project's",
          "[engine][AUD-20]")
{
    const TimeSignature four_four;
    SECTION("a 4-bar loop at 95 BPM")
    {
        // 4 bars at 95 BPM last 10.105 s; 8 bars would be 190 BPM and 2 bars
        // 47.5, so 4 bars it is.
        const std::size_t frames = frames_of(4.0 * 4.0 * 60.0 / 95.0);
        const auto fitted = fit_anchors(frames, 44100, Tempo{}, four_four);
        REQUIRE(fitted.anchors.size() == 2);
        CHECK(fitted.anchors[0] == Anchor{.sample = 0, .tick = 0});
        CHECK(fitted.anchors[1] == Anchor{.sample = frames, .tick = 4 * bar});
        CHECK(fitted.source_tempo.bpm() == Catch::Approx(95.0).margin(0.01));
    }
    SECTION("1, 2, 4, 8 and 16 bars at 120 BPM")
    {
        for (const int bars : {1, 2, 4, 8, 16}) {
            const auto fitted =
                fit_anchors(frames_of(2.0 * bars), 44100, Tempo{}, four_four);
            REQUIRE(fitted.anchors.size() == 2);
            CHECK(fitted.anchors[1].tick == bars * bar);
        }
    }
    SECTION("a different Project tempo picks a different count")
    {
        // 10.105 s: 4 bars read at 95 BPM, 8 bars at 190.
        const std::size_t frames = frames_of(4.0 * 4.0 * 60.0 / 95.0);
        const auto fitted = fit_anchors(frames, 44100, Tempo::from_bpm(170.0), four_four);
        CHECK(fitted.anchors[1].tick == 8 * bar);
    }
    SECTION("a bar is the Project's time signature's")
    {
        // Two bars of 3/4 at 120 BPM last 3 s.
        const auto fitted = fit_anchors(frames_of(3.0), 44100, Tempo{},
                                        TimeSignature{.numerator = 3, .denominator = 4});
        REQUIRE(fitted.anchors.size() == 2);
        CHECK(fitted.anchors[1].tick == 2 * 3 * evenflow::engine::ticks_per_quarter_note);
    }
    SECTION("an exact tie takes the smaller count")
    {
        // 1 bar is 240 BPM when the file lasts 1 s; 2 bars 480; the Project
        // at 360 is as far from one as from the other.
        const auto fitted = fit_anchors(44100, 44100, Tempo::from_bpm(360.0), four_four);
        CHECK(fitted.anchors[1].tick == bar);
    }
}

TEST_CASE("A file longer than 16 bars gets one Anchor at the Project tempo", "[engine][AUD-20]")
{
    // 16 bars at 120 BPM are 32 s.
    const auto fitted = fit_anchors(frames_of(40.0), 44100, Tempo{}, TimeSignature{});
    CHECK(fitted.anchors == std::vector<Anchor>{{.sample = 0, .tick = 0}});
    CHECK(fitted.source_tempo == Tempo{});
    // Exactly 16 bars is still a loop.
    CHECK(fit_anchors(frames_of(32.0), 44100, Tempo{}, TimeSignature{}).anchors.size() == 2);
}

TEST_CASE("Anchors must increase in the file and in the clip, inside the file",
          "[engine][AUD-21]")
{
    CHECK(valid_anchors(std::vector<Anchor>{{0, 0}, {100, bar}}, 100));
    CHECK(valid_anchors(std::vector<Anchor>{{5, 7}}, 100));
    CHECK_FALSE(valid_anchors(std::vector<Anchor>{}, 100));
    CHECK_FALSE(valid_anchors(std::vector<Anchor>{{0, 0}, {101, bar}}, 100));
    CHECK_FALSE(valid_anchors(std::vector<Anchor>{{0, 0}, {50, bar}, {50, 2 * bar}}, 100));
    CHECK_FALSE(valid_anchors(std::vector<Anchor>{{0, 0}, {50, bar}, {60, bar}}, 100));
    CHECK_FALSE(valid_anchors(std::vector<Anchor>{{0, 0}, {60, bar}, {50, 2 * bar}}, 100));
}

TEST_CASE("Between two Anchors audio is stretched evenly, and past them it carries on",
          "[engine][AUD-21]")
{
    const std::vector<Anchor> anchors{{.sample = 100, .tick = 1000},
                                      {.sample = 200, .tick = 2000},
                                      {.sample = 400, .tick = 3000}};
    const AnchorMap map(anchors, 1.0, 0.5);
    std::size_t hint = 0;
    CHECK(map.frame_at(1000.0, hint) == 100.0);
    CHECK(map.frame_at(1500.0, hint) == Catch::Approx(150.0));
    CHECK(map.frame_at(2000.0, hint) == 200.0);
    CHECK(map.frame_at(2500.0, hint) == Catch::Approx(300.0));
    CHECK(map.frame_at(3000.0, hint) == Catch::Approx(400.0));
    // Past the ends, at the speed of the segment next to them.
    CHECK(map.frame_at(4000.0, hint) == Catch::Approx(600.0));
    CHECK(map.frame_at(500.0, hint) == Catch::Approx(50.0));
    // Backwards and forwards through the hint.
    CHECK(map.frame_at(1200.0, hint) == Catch::Approx(120.0));
    CHECK(map.tick_at(300.0) == Catch::Approx(2500.0));
    CHECK(map.tick_at(600.0) == Catch::Approx(4000.0));
}

TEST_CASE("Anchors on whole frames have the tempo they were made at, not one a hair beside it",
          "[engine][AUD-32][REC-14]")
{
    // A minute and a bit at 97.31 BPM, and then at 121: no beat is on a whole frame.
    const evenflow::engine::Tempo first = evenflow::engine::Tempo::from_bpm(97.31);
    const evenflow::engine::Tempo second = evenflow::engine::Tempo::from_bpm(121.0);
    const double slow = evenflow::engine::frames_per_tick(48'000, first);
    const double fast = evenflow::engine::frames_per_tick(48'000, second);
    const evenflow::engine::Tick change = 101 * evenflow::engine::ticks_per_quarter_note;
    const evenflow::engine::Tick end = 2 * change;
    const double at_change = static_cast<double>(change) * slow;
    const double at_end = at_change + static_cast<double>(change) * fast;
    const std::vector<Anchor> anchors{
        {.sample = 0, .tick = 0},
        {.sample = static_cast<std::size_t>(std::ceil(at_change)), .tick = change},
        {.sample = static_cast<std::size_t>(std::ceil(at_end)), .tick = end}};
    const AnchorMap map(anchors, 1.0, slow, 48'000);
    std::size_t hint = 0;
    CHECK(map.own_frame_at(static_cast<double>(change) / 3.0, hint)
          == static_cast<double>(change) / 3.0 * slow);
    // Each Anchor is where it is, and what is after it is at the next tempo.
    CHECK(map.own_frame_at(static_cast<double>(change), hint) == std::ceil(at_change));
    CHECK(map.own_frame_at(static_cast<double>(change) * 1.5, hint)
          == std::ceil(at_change) + static_cast<double>(change) / 2.0 * fast);
    CHECK(map.own_frame_at(static_cast<double>(end), hint) == std::ceil(at_end));
    // Stretched, it goes evenly from one to the next.
    CHECK(map.frame_at(static_cast<double>(change) / 2.0, hint)
          == Catch::Approx(std::ceil(at_change) / 2.0).epsilon(1e-14));
    // One that fits no such tempo stays as it is.
    const std::vector<Anchor> own{{.sample = 0, .tick = 0}, {.sample = 9'999'777, .tick = change}};
    CHECK(AnchorMap(own, 1.0, slow, 48'000).own_frame_at(static_cast<double>(change), hint)
          == Catch::Approx(9'999'777.0).margin(1.0));
}

TEST_CASE("A single Anchor plays at the source tempo, and frames scale with the audio's rate",
          "[engine][AUD-20][AUD-21]")
{
    const std::vector<Anchor> anchors{{.sample = 10, .tick = 0}};
    const AnchorMap map(anchors, 2.0, 0.25);
    std::size_t hint = 0;
    CHECK(map.frame_at(0.0, hint) == 20.0);
    CHECK(map.frame_at(100.0, hint) == Catch::Approx(45.0));
}

namespace {

// A project with one audio track and a clip of 2 s at 44.1 kHz in Scene 0.
struct OneClip {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    evenflow::engine::TrackId track = project.add_audio_track("Audio 1");

    explicit OneClip(bool fit, double seconds = 4.0 * 4.0 * 60.0 / 95.0)
    {
        const auto file = sources.write(
            "loop.wav", float_wav_file(44100, {std::vector<float>(frames_of(seconds), 0.25f)}));
        (void)project.import_audio_clip(track, 0, file, fit);
    }
    [[nodiscard]] const evenflow::engine::AudioClip& clip() const
    {
        return *project.track(track).slots[0].clip.audio();
    }
};

} // namespace

TEST_CASE("Importing with a fit turns Stretch on, loops, and fits the clip to the tempo",
          "[engine][AUD-10][AUD-20][AUD-41]")
{
    OneClip fitted(true);
    CHECK(fitted.clip().stretch);
    CHECK(fitted.clip().loop);
    REQUIRE(fitted.clip().anchors.size() == 2);
    CHECK(fitted.clip().anchors[1].tick == 4 * bar);
    CHECK(fitted.clip().region_end_tick() == 4 * bar);
    CHECK(fitted.clip().implied_tempo().bpm() == Catch::Approx(95.0).margin(0.01));
    CHECK(fitted.clip().start_tick == 0);

    // The guess follows the Project's tempo and time signature as they are.
    OneClip other(false);
    other.project.set_tempo(Tempo::from_bpm(180.0));
    other.project.set_clip_stretch(other.project.clip_at(other.track, 0), true);
    CHECK(other.clip().anchors[1].tick == 8 * bar);
}

TEST_CASE("Without a fit a clip plays at its own speed and cannot loop", "[engine][AUD-10][AUD-12]")
{
    OneClip plain(false);
    CHECK_FALSE(plain.clip().stretch);
    CHECK_FALSE(plain.clip().loop);
    CHECK(plain.clip().anchors.empty());
    CHECK_THROWS_AS(plain.project.set_clip_loop(plain.project.clip_at(plain.track, 0),
        true), std::invalid_argument);
    CHECK_FALSE(plain.clip().loop);
    plain.project.set_clip_loop(plain.project.clip_at(plain.track, 0), false);

    // Stretch on, it can; off again, the loop ends.
    plain.project.set_clip_stretch(plain.project.clip_at(plain.track, 0), true);
    plain.project.set_clip_loop(plain.project.clip_at(plain.track, 0), true, 0, bar);
    CHECK(plain.clip().loop);
    plain.project.set_clip_stretch(plain.project.clip_at(plain.track, 0), false);
    CHECK_FALSE(plain.clip().loop);
    CHECK_THROWS_AS(plain.project.set_clip_loop(plain.project.clip_at(plain.track, 0),
        true), std::invalid_argument);
}

TEST_CASE("A stretched clip's Anchors, region and loop are checked and kept", "[engine][AUD-11][AUD-21][AUD-41]")
{
    OneClip one(true);
    const std::size_t frames = one.clip().audio->frames();
    SECTION("Anchors")
    {
        CHECK_THROWS_AS(one.project.set_clip_anchors(one.project.clip_at(one.track, 0),
            {}), std::invalid_argument);
        CHECK_THROWS_AS(
            one.project.set_clip_anchors(one.project.clip_at(one.track, 0),
                {{0, 0}, {frames + 1, bar}}),
            std::invalid_argument);
        CHECK_THROWS_AS(one.project.set_clip_anchors(one.project.clip_at(one.track, 0),
            {{0, 0}, {10, 0}}),
                        std::invalid_argument);
        CHECK(one.clip().anchors.size() == 2);
        one.project.set_clip_anchors(one.project.clip_at(one.track, 0),
            {{0, 0}, {frames / 2, bar}, {frames, 3 * bar}});
        CHECK(one.clip().anchors.size() == 3);
        CHECK(one.clip().region_end_tick() == 3 * bar);
    }
    SECTION("the region, in ticks")
    {
        one.project.set_clip_tick_region(one.project.clip_at(one.track, 0), bar, 2 * bar);
        CHECK(one.clip().start_tick == bar);
        CHECK(one.clip().end_tick == 2 * bar);
        CHECK_THROWS_AS(one.project.set_clip_tick_region(one.project.clip_at(one.track, 0),
            2 * bar, 2 * bar),
                        std::invalid_argument);
        CHECK_THROWS_AS(one.project.set_clip_tick_region(one.project.clip_at(one.track, 0),
            -1, std::nullopt),
                        std::invalid_argument);
        CHECK_THROWS_AS(one.project.set_clip_tick_region(one.project.clip_at(one.track, 0),
            5 * bar, std::nullopt),
                        std::invalid_argument);
        // The end back to the audio's.
        one.project.set_clip_tick_region(one.project.clip_at(one.track, 0), 0, std::nullopt);
        CHECK(one.clip().region_end_tick() == 4 * bar);
    }
    SECTION("the loop")
    {
        one.project.set_clip_loop(one.project.clip_at(one.track, 0), true, bar, 2 * bar);
        CHECK(one.clip().loop_start == bar);
        CHECK(one.clip().loop_length == 2 * bar);
        CHECK_THROWS_AS(one.project.set_clip_loop(one.project.clip_at(one.track, 0),
            true, bar, 0), std::invalid_argument);
        CHECK_THROWS_AS(one.project.set_clip_loop(one.project.clip_at(one.track, 0),
            true, -1, bar), std::invalid_argument);
        CHECK(one.clip().loop_length == 2 * bar);
        one.project.set_clip_loop(one.project.clip_at(one.track, 0), false);
        CHECK_FALSE(one.clip().loop);
    }
}
