// SPDX-License-Identifier: AGPL-3.0-or-later

// Fades and crossfades of audio clips on the Timeline, against gains worked out by hand.

#include "../support/arrange.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numbers>
#include <span>
#include <stdexcept>
#include <vector>

using evenflow::test::copy_to_timeline;
using evenflow::test::set_timeline_length;
using namespace evenflow::test::timeline;

namespace {

enum class Kind { by_frames, repitch, high_quality };

// The Sound's clip on the Timeline: a part of its noise, at its own speed.
ClipId put(Sound& sound, Kind kind, Tick at, Tick from, Tick to)
{
    Project& project = sound.project;
    const ClipId clip = copy_to_timeline(project, sound.source, sound.track, at);
    if (kind == Kind::by_frames) {
        project.set_clip_stretch(clip, false);
        project.set_clip_region(clip, static_cast<std::size_t>(frame_of(from, 0, Tempo{})),
                                static_cast<std::size_t>(frame_of(to, 0, Tempo{})));
    } else {
        project.set_clip_stretch_mode(clip, kind == Kind::repitch ? StretchMode::repitch
                                                                  : StretchMode::high_quality);
        project.set_clip_tick_region(clip, from, to);
    }
    project.set_clip_declick(clip, true);
    return clip;
}

// What is heard from tick `from` against `expected` for each frame of the Timeline.
void check_heard(const Sound& sound, std::uint32_t block, Tick from,
                 const std::function<double(std::int64_t)>& expected,
                 std::int64_t up_to = 5 * rate)
{
    const std::vector<float> heard = sound.render(static_cast<std::size_t>(5 * rate), block, from);
    const std::int64_t first = frame_of(from, 0, Tempo{});
    // Where it starts in the middle of a clip that fades in.
    for (std::size_t n = from == 0 ? 0 : fade;
         n < heard.size() && first + static_cast<std::int64_t>(n) < up_to; ++n) {
        const double wanted = expected(first + static_cast<std::int64_t>(n));
        if (std::abs(static_cast<double>(heard[n]) - wanted) > 2.0e-5) {
            FAIL("from " << from << ", frame " << n << ": " << heard[n] << ", not " << wanted);
        }
    }
}

const TimelineClip& clip_of(const Sound& sound, std::size_t n)
{
    return sound.project.track(sound.track).timeline.at(n);
}

} // namespace

TEST_CASE("A clip fades in and out along its curves, sample by sample, without a declick",
          "[engine][TED-11][TED-12][TEST-13]")
{
    const Kind kind = GENERATE(Kind::by_frames, Kind::repitch, Kind::high_quality);
    const std::uint32_t block = GENERATE(128U, 441U);
    CAPTURE(static_cast<int>(kind), block);
    Sound sound;
    const ClipId clip = put(sound, kind, bar, quarter, quarter + bar);
    sound.project.set_clip_gain_db(clip, -6.0);
    // Two fifths of it, and the last quarter.
    const std::int64_t in = kind == Kind::by_frames ? 38'400 : 2 * bar / 5;
    const std::int64_t out = kind == Kind::by_frames ? 24'000 : quarter;
    sound.project.set_clip_fade_in(clip, {.length = in, .curve = 0.5});
    sound.project.set_clip_fade_out(clip, {.length = out, .curve = -0.7});
    const double gain = std::pow(10.0, -6.0 / 20.0);
    const auto expected = [&](std::int64_t frame) {
        const std::int64_t n = frame - 2 * rate;
        if (n < 0 || n >= 2 * rate) {
            return 0.0;
        }
        const double up = std::min(static_cast<double>(n) / 38'400.0, 1.0);
        const double down = std::min(static_cast<double>(2 * rate - n) / 24'000.0, 1.0);
        return gain * bent(up, 0.5) * bent(down, -0.7)
               * static_cast<double>(sound.noise[static_cast<std::size_t>(rate / 2 + n)]);
    };
    check_heard(sound, block, 0, expected);
    check_heard(sound, block, bar + 1'008, expected);
    check_heard(sound, block, 2 * bar - quarter / 2, expected);
}

TEST_CASE("A fade goes on round a loop", "[engine][TED-11]")
{
    const Kind kind = GENERATE(Kind::repitch, Kind::high_quality);
    CAPTURE(static_cast<int>(kind));
    Sound sound;
    const ClipId clip = put(sound, kind, 0, 0, bar);
    sound.project.set_clip_loop(clip, true, 0, quarter);
    set_timeline_length(sound.project, clip, 2 * bar);
    const std::vector<float> plain = sound.render(static_cast<std::size_t>(4 * rate), 128);
    sound.project.set_clip_fade_in(clip, {.length = 2 * bar});
    const std::vector<float> faded = sound.render(static_cast<std::size_t>(4 * rate), 128);
    for (std::size_t n = 0; n < faded.size(); ++n) {
        const double wanted = static_cast<double>(plain[n]) * static_cast<double>(n)
                              / static_cast<double>(4 * rate);
        if (std::abs(static_cast<double>(faded[n]) - wanted) > 2.0e-5) {
            FAIL("frame " << n << ": " << faded[n] << ", not " << wanted);
        }
    }
}

TEST_CASE("Over a crossfade both clips play on past the cut", "[engine][TED-13][TEST-13]")
{
    const Kind first = GENERATE(Kind::by_frames, Kind::repitch, Kind::high_quality);
    const Kind second = GENERATE(Kind::by_frames, Kind::repitch, Kind::high_quality);
    const auto shape = GENERATE(Crossfade::Shape::equal_power, Crossfade::Shape::equal_gain);
    const std::uint32_t block = first == second ? 441U : 128U;
    CAPTURE(static_cast<int>(first), static_cast<int>(second), static_cast<int>(shape));
    Sound sound;
    const ClipId a = put(sound, first, 0, 0, bar);
    (void)put(sound, second, bar, 2 * quarter, 6 * quarter);
    sound.project.set_clip_gain_db(a, -3.0);
    sound.project.set_crossfade(a, Crossfade{.length = quarter, .shape = shape});
    const double gain = std::pow(10.0, -3.0 / 20.0);
    const auto noise = [&](std::int64_t n) {
        return static_cast<double>(sound.noise[static_cast<std::size_t>(n)]);
    };
    constexpr std::int64_t cut = 2 * rate;
    constexpr std::int64_t half = rate / 4;
    const auto expected = [&](std::int64_t frame) {
        const double left = std::clamp(
            static_cast<double>(cut + half - 1 - frame) / static_cast<double>(2 * half), 0.0, 1.0);
        double out = frame < cut - half ? 1.0 : left;
        double in = 1.0 - out;
        if (shape == Crossfade::Shape::equal_power) {
            out = std::sin(0.5 * std::numbers::pi * out);
            in = std::sin(0.5 * std::numbers::pi * in);
        }
        double sum = 0.0;
        if (out > 0.0) {
            sum += out * gain * noise(frame);
        }
        if (in > 0.0) {
            sum += in * noise(rate + frame - cut);
        }
        return sum;
    };
    // Up to where the second ends, with the declick.
    constexpr std::int64_t up_to = 4 * rate - static_cast<std::int64_t>(fade);
    check_heard(sound, block, 0, expected, up_to);
    // Also from the middle of it, before the cut and after.
    check_heard(sound, block, bar - quarter / 4, expected, up_to);
    check_heard(sound, block, bar + quarter / 8, expected, up_to);
}

TEST_CASE("The sum of an equal gain crossfade within one clip is the clip", "[engine][TED-14]")
{
    const Kind kind = GENERATE(Kind::by_frames, Kind::repitch, Kind::high_quality);
    CAPTURE(static_cast<int>(kind));
    Sound sound;
    sound.project.set_tempo(Tempo::from_bpm(131.0));
    const ClipId whole = put(sound, kind, quarter + 77, 0, bar + quarter);
    const std::vector<float> before = sound.render(static_cast<std::size_t>(4 * rate), 128);
    const auto cut = sound.project.split_clip(whole, bar + 1'003);
    REQUIRE(cut);
    sound.project.set_crossfade(
        whole, Crossfade{.length = quarter, .shape = Crossfade::Shape::equal_gain});
    const std::vector<float> after = sound.render(static_cast<std::size_t>(4 * rate), 128);
    CHECK(first_difference(before, after) == before.size());
    if (kind == Kind::by_frames) {
        // So it is too where the two are not made one again, as their gains differ by next to
        // nothing: within -90 dBFS. One that is stretched begins up to a sample late.
        sound.project.set_clip_gain_db(*cut, 1.0e-6);
        const std::vector<float> two = sound.render(static_cast<std::size_t>(4 * rate), 128);
        double most = 0.0;
        for (std::size_t n = 0; n < two.size(); ++n) {
            most = std::max(most, std::abs(static_cast<double>(two[n]) - static_cast<double>(before[n])));
        }
        CHECK(most < 3.1e-5);
    }
}

TEST_CASE("A crossfade is shorter where a file has no more audio, or a clip is reached",
          "[engine][TED-13]")
{
    Sound sound;
    Project& project = sound.project;
    const auto reach = [&](std::size_t n) {
        return crossfade_reach(project.track(sound.track).timeline, n, project.tempo());
    };
    // 1/16 is left at the end of the file, and more before the second.
    const ClipId a = put(sound, Kind::by_frames, 0, bar, 2 * bar - quarter / 4);
    const Tick cut = bar - quarter / 4;
    const ClipId b = put(sound, Kind::repitch, cut, quarter / 8, bar);
    CHECK(reach(0) == 0);
    project.set_crossfade(a, Crossfade{.length = quarter / 8});
    CHECK(reach(0) == quarter / 16);
    project.set_crossfade(a, Crossfade{.length = 3 * quarter});
    CHECK(reach(0) == quarter / 8); // all there is before the second
    project.set_clip_tick_region(b, quarter, bar);
    CHECK(reach(0) == quarter / 4); // and after the first
    // Two that follow each other share the clip between them.
    const ClipId c = put(sound, Kind::repitch, cut + 3 * quarter, bar, bar + quarter);
    project.set_clip_tick_region(b, quarter, quarter + quarter / 4);
    project.move_clips({{.clip = c, .track = sound.track, .position = cut + quarter / 4}}, false);
    project.set_crossfade(b, Crossfade{.length = 3 * quarter});
    CHECK(reach(0) == quarter / 8);
    CHECK(reach(1) == quarter / 8);
    // And there is sound all through: the three are never all silent.
    const std::vector<float> heard = sound.render(
        static_cast<std::size_t>(frame_of(cut + quarter, 0, Tempo{})), 128);
    CHECK(std::none_of(heard.begin() + fade, heard.end() - fade,
                       [](float sample) { return sample == 0.0F; }));
}

TEST_CASE("Fades are at most as long as the clip, and take a crossfade's place",
          "[engine][TED-11][TED-13]")
{
    Sound sound;
    Project& project = sound.project;
    const ClipId a = put(sound, Kind::repitch, 0, 0, bar);
    const ClipId b = put(sound, Kind::by_frames, bar, 0, bar);
    project.set_clip_fade_in(a, {.length = 3 * quarter});
    project.set_clip_fade_out(a, {.length = 2 * quarter, .curve = 0.25});
    CHECK(clip_of(sound, 0).fade_out == Fade{.length = quarter, .curve = 0.25});
    // In time once it is not stretched, as much of the clip as before.
    project.set_clip_stretch(a, false);
    CHECK(clip_of(sound, 0).fade_out.length * 4 == clip_of(sound, 0).plays_for());
    project.set_clip_stretch(a, true);
    CHECK(std::abs(clip_of(sound, 0).fade_out.length - quarter) <= 1);

    project.set_crossfade(a, Crossfade{.length = quarter});
    CHECK(clip_of(sound, 0).fade_out == Fade{});
    project.set_clip_fade_in(b, {.length = 100});
    CHECK_FALSE(clip_of(sound, 0).crossfade);
    project.set_crossfade(a, Crossfade{.length = quarter});
    CHECK(clip_of(sound, 1).fade_in == Fade{});
    project.set_clip_fade_out(a, {.length = 100});
    CHECK_FALSE(clip_of(sound, 0).crossfade);

    CHECK_THROWS_AS(project.set_crossfade(b, Crossfade{.length = quarter}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_crossfade(a, Crossfade{}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_clip_fade_in(a, {.length = -1}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_clip_fade_in(a, {.length = 1, .curve = 1.5}),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_clip_fade_in(sound.source, {.length = 1}), std::out_of_range);

    // A piece that is cut off has no fade at the cut.
    project.set_clip_fade_in(a, {.length = quarter});
    REQUIRE(project.split_clip(a, 2 * quarter));
    CHECK(clip_of(sound, 0).fade_in.length == quarter);
    CHECK(clip_of(sound, 0).fade_out.length == 0);
    CHECK(clip_of(sound, 1).fade_in.length == 0);
    CHECK(clip_of(sound, 1).fade_out.length == 100);
}

TEST_CASE("A crossfade goes when its clips no longer touch, and stays when they move together",
          "[engine][TED-14]")
{
    Sound sound;
    Project& project = sound.project;
    const ClipId a = put(sound, Kind::by_frames, 0, 0, bar);
    const ClipId b = put(sound, Kind::repitch, bar, 0, bar);
    const Crossfade faded{.length = quarter};
    const auto move = [&](ClipId clip, Tick to) {
        return Project::ClipMove{.clip = clip, .track = sound.track, .position = to};
    };
    const auto crossfades = [&] {
        return std::ranges::count_if(project.track(sound.track).timeline,
                                     [](const TimelineClip& clip) { return clip.crossfade.has_value(); });
    };
    project.set_crossfade(a, faded);
    (void)project.move_clips({move(a, bar), move(b, 2 * bar)}, false);
    CHECK(crossfades() == 1);
    (void)project.move_clips({move(b, 5 * bar), move(a, 4 * bar)}, true);
    CHECK(crossfades() == 2);
    project.insert_time(0, bar);
    CHECK(crossfades() == 2);
    project.remove_time(0, bar);
    CHECK(crossfades() == 2);
    project.remove_time(3 * bar - quarter, 3 * bar); // the end of the second
    CHECK(crossfades() == 2);
    project.clear_timeline(sound.track, 3 * bar, 20 * bar);
    CHECK(crossfades() == 1);
    // Alone it leaves it behind, wherever it goes, and so does the other.
    (void)project.move_clips({move(a, 6 * bar)}, true);
    CHECK(crossfades() == 1);
    (void)project.move_clips({move(b, 3 * bar)}, false);
    CHECK(crossfades() == 0);
    (void)project.move_clips({move(b, 2 * bar)}, false);
    CHECK(crossfades() == 0);
    project.set_crossfade(a, faded);
    project.trim_clip(b, 2 * bar + quarter, 3 * bar);
    CHECK(crossfades() == 0);
}

TEST_CASE("A crossfade goes when a clip that is no longer stretched ends sooner",
          "[engine][TED-14]")
{
    Sound sound;
    Project& project = sound.project;
    const ClipId a = put(sound, Kind::repitch, 0, 0, bar);
    (void)put(sound, Kind::repitch, bar, 0, bar);
    project.set_crossfade(a, Crossfade{.length = quarter});
    project.set_tempo(Tempo::from_bpm(30.0));
    REQUIRE(clip_of(sound, 0).crossfade);
    project.set_clip_stretch(a, false); // all of the file, two bars at 120 BPM
    REQUIRE(clip_of(sound, 0).end(project.tempo()) < bar);
    CHECK_FALSE(clip_of(sound, 0).crossfade);
}

TEST_CASE("A crossfade stays where time put in before it moves the tempo changes too",
          "[engine][TED-14][TED-16]")
{
    Sound sound;
    Project& project = sound.project;
    const ClipId a = put(sound, Kind::by_frames, bar, 0, bar);
    (void)put(sound, Kind::by_frames, 2 * bar, 0, bar);
    project.set_crossfade(a, Crossfade{.length = quarter});
    project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                               {.tick = 2 * bar, .tempo = Tempo::from_bpm(60.0)}});
    project.insert_time(0, bar);
    REQUIRE(clip_of(sound, 0).position == 2 * bar);
    CHECK(clip_of(sound, 0).crossfade);
    project.remove_time(0, bar);
    REQUIRE(clip_of(sound, 0).position == bar);
    CHECK(clip_of(sound, 0).crossfade);
}

TEST_CASE("Fades are saved with the clip", "[engine][TED-11][TED-13][PRJ-45]")
{
    Sound sound;
    Project& project = sound.project;
    const ClipId a = put(sound, Kind::repitch, 0, 0, bar);
    const ClipId b = put(sound, Kind::by_frames, bar, 0, bar);
    project.set_clip_fade_in(a, {.length = 777, .curve = -0.25});
    project.set_clip_fade_out(b, {.length = 12'345, .curve = 1.0});
    project.set_crossfade(a, Crossfade{.length = 3'000, .shape = Crossfade::Shape::equal_gain});
    save_project(project);
    const Project opened = open_project(sound.folder.path());
    const auto& was = project.track(sound.track).timeline;
    const auto& now = opened.track(sound.track).timeline;
    REQUIRE(now.size() == 2);
    for (std::size_t n = 0; n < 2; ++n) {
        CHECK(now[n].fade_in == was[n].fade_in);
        CHECK(now[n].fade_out == was[n].fade_out);
        CHECK(now[n].crossfade == was[n].crossfade);
    }
}

TEST_CASE("Fades are changed while the clip plays, without a step", "[engine][TED-11][AUD-48]")
{
    const Kind kind = GENERATE(Kind::by_frames, Kind::repitch);
    CAPTURE(static_cast<int>(kind));
    Sound sound;
    // Of a constant, any step is one of the gain.
    const auto file = sound.sources.write(
        "flat.wav", evenflow::test::float_wav_file(static_cast<std::uint32_t>(rate),
                                                   {std::vector<float>(4 * rate, 0.5F)}));
    const ClipId flat = sound.project.import_audio_clip(sound.track, 1, file, true).id;
    const ClipId clip = copy_to_timeline(sound.project, flat, sound.track, 0);
    sound.project.set_clip_loop(clip, false);
    sound.project.set_clip_stretch(clip, kind != Kind::by_frames);
    const std::int64_t whole = clip_of(sound, 0).plays_for();
    sound.project.set_clip_fade_in(clip, {.length = whole / 2});

    Engine engine;
    engine.transport().set_tempo(sound.project.tempo());
    engine.update(sound.project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = 128,
                                      .output_channels = 2});
    REQUIRE(engine.transport().play());
    std::vector<float> heard;
    const auto more = [&] {
        const std::vector<float> next = renderer.render(static_cast<std::size_t>(rate / 4))[0];
        heard.insert(heard.end(), next.begin(), next.end());
    };
    more();
    for (const Fade& fade_in : {Fade{.length = whole / 4}, Fade{.length = whole, .curve = -0.8},
                                Fade{}, Fade{.length = whole}}) {
        sound.project.set_clip_fade_in(clip, fade_in);
        engine.update(sound.project);
        more();
    }
    double most = 0.0;
    for (std::size_t n = 1; n < heard.size(); ++n) {
        most = std::max(most, static_cast<double>(std::abs(heard[n] - heard[n - 1])));
    }
    CHECK(most < 0.005);
    CHECK(heard.back() > 0.05F);
}
