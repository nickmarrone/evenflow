// SPDX-License-Identifier: AGPL-3.0-or-later

// Launching a Scene: every clip in its row starts on the same sample, and an
// empty Slot stops its track at that boundary (GRID-10, GRID-11), and the same
// for the tracks of one Group (GRP-6), rendered offline through the engine.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::RenderedChannels;
using evenflow::engine::SceneId;
using evenflow::engine::Tempo;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr std::int64_t sample_rate = 48000;
const AudioFormat stereo{.sample_rate = static_cast<double>(sample_rate),
                         .max_block_frames = 64,
                         .output_channels = 2};
// At 120 BPM in 4/4 a bar is exactly 96 000 samples.
constexpr std::uint64_t bar_frames = 96'000;
constexpr std::size_t settled = 480; // every fade is over

// A Group of these tracks that leaves their level as it is.
TrackId unity_group(Project& project, const std::vector<TrackId>& tracks, const std::string& name)
{
    const TrackId group = project.group_tracks(tracks, name);
    project.set_track_volume(group, evenflow::test::centre_compensation_db);
    return group;
}

std::size_t first_sound(const std::vector<float>& samples)
{
    return static_cast<std::size_t>(
        std::find_if(samples.begin(), samples.end(), [](float s) { return s != 0.0f; })
        - samples.begin());
}

// Four Audio Tracks, one clip each in Scene 1 (the second), of different
// lengths and levels, and an engine playing the Project from tick 0.
struct SceneGrid {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    std::array<TrackId, 4> tracks{};
    std::array<ClipId, 4> clips{};
    Engine engine;
    std::optional<OfflineRenderer> renderer;
    std::uint64_t played = 0;

    SceneGrid()
    {
        static constexpr std::array<std::size_t, 4> lengths{3'000, 7'000, 20'000, 400'000};
        for (std::size_t t = 0; t < 4; ++t) {
            tracks[t] = evenflow::test::add_unity_track(project, "Audio " + std::to_string(t + 1));
            clips[t] = import(t, 1, "s1_" + std::to_string(t), lengths[t],
                              0.1f * static_cast<float>(t + 1));
        }
    }

    ClipId import(std::size_t track_index, std::size_t scene, const std::string& name,
                  std::size_t frames, float level)
    {
        const auto file = sources.write(
            name + ".wav", float_wav_file(48000, {std::vector<float>(frames, level)}));
        return project.import_audio_clip(tracks[track_index], scene, file).id;
    }

    void start()
    {
        engine.update(project);
        renderer.emplace(engine, stereo);
        REQUIRE(engine.transport().play());
    }

    // Left channel of Main up to (not including) `frame` since the start.
    std::vector<float> render_until(std::uint64_t frame)
    {
        REQUIRE(frame >= played);
        const RenderedChannels out = renderer->render(frame - played);
        played = frame;
        return out[0];
    }
};

} // namespace

TEST_CASE("A Scene's clips of different lengths start on the same sample",
          "[engine][GRID-10][GRID-11][acceptance][scenario-2]")
{
    SceneGrid grid;
    // Per-clip quantization must not split the Scene across boundaries.
    grid.project.set_clip_launch_quantization(grid.project.clip_at(grid.tracks[1], 1),
        LaunchQuantization::none());
    grid.start();
    (void)grid.render_until(30'000);

    REQUIRE(grid.engine.launch_scene(grid.project.scenes()[1].id));
    const auto waiting = grid.render_until(bar_frames);
    CHECK(first_sound(waiting) == waiting.size());
    for (const TrackId track : grid.tracks) {
        CHECK(grid.engine.playback(track).pending.has_value());
    }

    // 0.1 + 0.2 + 0.3 + 0.4 together on the bar line, then each clip ends in
    // turn, so the first sample is the sum of all four.
    const auto played = grid.render_until(bar_frames + 1000);
    CHECK(first_sound(played) == 0);
    CHECK(played[0] == Catch::Approx(1.0).margin(1e-6));
    // The shortest clip, 3 000 frames long, is still playing at 1 000.
    CHECK(played[999] == Catch::Approx(1.0).margin(1e-6));
    for (const TrackId track : grid.tracks) {
        CHECK(grid.engine.playback(track).clip.has_value());
    }
}

TEST_CASE("An empty Slot in a launched Scene stops its track at the boundary",
          "[engine][GRID-10]")
{
    SceneGrid grid;
    // Scene 0 holds a long clip on track 0 only; Scene 1 (above) has a clip
    // on every track, so use Scene 2, empty on track 0 but filled on track 1.
    const ClipId long_clip = grid.import(0, 0, "long", 400'000, 0.25f);
    (void)grid.project.add_scene();
    const SceneId scene = grid.project.scenes().back().id;
    (void)grid.import(1, grid.project.scene_count() - 1, "other", 400'000, 0.5f);
    grid.start();
    REQUIRE(grid.engine.launch_clip(grid.tracks[0], long_clip));
    (void)grid.render_until(bar_frames + 500); // the clip starts on the bar line

    REQUIRE(grid.engine.launch_scene(scene));
    // Until the next bar line the track keeps playing.
    const auto before = grid.render_until(2 * bar_frames - 200);
    CHECK(before.back() == 0.25f);
    const auto after = grid.render_until(2 * bar_frames + 2000);
    // Track 1 joins at the line; track 0 is gone shortly after (a fade of a
    // few milliseconds, RT-2).
    CHECK(after[1999] == 0.5f);
    CHECK_FALSE(grid.engine.playback(grid.tracks[0]).clip.has_value());
    CHECK(grid.engine.playback(grid.tracks[1]).clip.has_value());
    CHECK(settled < 2000);
}

TEST_CASE("A Scene launch skips MIDI Tracks and leaves a track with an inactive clip alone",
          "[engine][GRID-10][AUD-46]")
{
    SceneGrid grid;
    (void)grid.project.add_midi_track("MIDI");
    grid.project.set_clip_active(grid.project.clip_at(grid.tracks[2], 1), false);
    grid.start();
    REQUIRE(grid.engine.launch_scene(grid.project.scenes()[1].id));
    const auto played = grid.render_until(bar_frames + 1000);
    CHECK(played[0] == Catch::Approx(0.7).margin(1e-6));
    CHECK_FALSE(grid.engine.playback(grid.tracks[2]).clip.has_value());
}

TEST_CASE("A Scene is found by its id after it moves; an unknown id is ignored",
          "[engine][GRID-10][GRID-12]")
{
    SceneGrid grid;
    const SceneId id = grid.project.scenes()[1].id;
    grid.project.move_scene(1, 5);
    grid.start();
    REQUIRE(grid.engine.launch_scene(id));
    REQUIRE(grid.engine.launch_scene(SceneId{9999}));
    const auto played = grid.render_until(bar_frames + 1000);
    CHECK(played[0] == Catch::Approx(1.0).margin(1e-6));
}

TEST_CASE("A Group's Slot launches the Slots of its tracks on the same sample, and no others",
          "[engine][GRP-6]")
{
    SceneGrid grid;
    // Outer {Audio 1, Inner {Audio 2, Audio 3}}, Audio 4
    const TrackId inner = unity_group(grid.project, {grid.tracks[1], grid.tracks[2]}, "Inner");
    const TrackId outer = unity_group(grid.project, {grid.tracks[0], inner}, "Outer");
    // Audio 3 has nothing in the Scene launched, and Audio 4 plays on.
    const ClipId third = grid.import(2, 0, "third", 400'000, 0.25f);
    const ClipId fourth = grid.import(3, 0, "fourth", 900'000, 0.5f);
    grid.project.remove_clip(grid.tracks[2], 1);
    grid.project.set_clip_launch_quantization(grid.project.clip_at(grid.tracks[1], 1),
        LaunchQuantization::none());
    grid.start();
    const SceneId scene = grid.project.scenes()[1].id;

    SECTION("a Group in it is launched with it")
    {
        REQUIRE(grid.engine.launch_clip(grid.tracks[2], third));
        REQUIRE(grid.engine.launch_clip(grid.tracks[3], fourth));
        (void)grid.render_until(bar_frames + 500);
        REQUIRE(grid.engine.launch_group(outer, scene));
        const auto before = grid.render_until(2 * bar_frames);
        CHECK(before.back() == Catch::Approx(0.75).margin(1e-6));
        CHECK(grid.engine.playback(grid.tracks[0]).pending == grid.clips[0]);
        CHECK(grid.engine.playback(grid.tracks[1]).pending == grid.clips[1]);
        CHECK_FALSE(grid.engine.playback(grid.tracks[3]).pending);
        const auto after = grid.render_until(2 * bar_frames + 2000);
        // Audio 3 fades out, and the others start on the line.
        CHECK(after[0] > 0.99f);
        CHECK(after[settled] == Catch::Approx(0.8).margin(1e-6));
        CHECK_FALSE(grid.engine.playback(grid.tracks[2]).clip);
        CHECK(grid.engine.playback(grid.tracks[3]).clip == fourth);
    }
    SECTION("the one around it is not")
    {
        (void)grid.render_until(1000);
        REQUIRE(grid.engine.launch_group(inner, scene));
        const auto out = grid.render_until(bar_frames + 1000);
        CHECK(first_sound(out) == bar_frames - 1000);
        CHECK(out[bar_frames - 1000] == Catch::Approx(0.2).margin(1e-6));
        CHECK_FALSE(grid.engine.playback(grid.tracks[0]).clip);
    }
    SECTION("what is not there is ignored")
    {
        REQUIRE(grid.engine.launch_group(TrackId{9999}, scene));
        REQUIRE(grid.engine.launch_group(outer, SceneId{9999}));
        const auto out = grid.render_until(bar_frames + 1000);
        CHECK(first_sound(out) == out.size());
    }
}

TEST_CASE("A Group's stop control stops all of its tracks at the boundary", "[engine][GRP-6]")
{
    SceneGrid grid;
    const TrackId inner = unity_group(grid.project, {grid.tracks[1]}, "Inner");
    const TrackId outer = unity_group(grid.project, {grid.tracks[0], inner}, "Outer");
    for (std::size_t t = 0; t < 4; ++t) {
        grid.clips[t] = grid.import(t, 1, "long" + std::to_string(t), 900'000, 0.125f);
    }
    grid.start();
    REQUIRE(grid.engine.launch_scene(grid.project.scenes()[1].id));
    (void)grid.render_until(bar_frames + 500);
    REQUIRE(grid.engine.stop_track(outer));
    CHECK(grid.render_until(2 * bar_frames).back() == Catch::Approx(0.5).margin(1e-6));
    CHECK(grid.render_until(2 * bar_frames + 2000).back() == Catch::Approx(0.25).margin(1e-6));
    CHECK_FALSE(grid.engine.playback(grid.tracks[0]).clip);
    CHECK_FALSE(grid.engine.playback(grid.tracks[1]).clip);
    CHECK(grid.engine.playback(grid.tracks[2]).clip == grid.clips[2]);
    CHECK(grid.engine.playback(grid.tracks[3]).clip == grid.clips[3]);
}
