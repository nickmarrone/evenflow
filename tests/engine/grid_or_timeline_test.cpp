// SPDX-License-Identifier: AGPL-3.0-or-later

// Which a track plays, the Grid or its Timeline, and how it changes over (GRID-60 to
// GRID-71), without a window: scenarios 30 and 31.

#include "../support/arrange.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/next_action.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;

namespace {

// At 120 BPM.
constexpr std::int64_t bar_frames = 2 * rate;

// A song of a held note in each bar, 40 and up, and in the first Slot a clip that holds 90.
struct Song : Notes {
    ClipId grid{};
    explicit Song(std::uint32_t block = 441, int bars = 12) : Notes(block)
    {
        project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::one_bar});
        for (int n = 0; n < bars; ++n) {
            const ClipId source = clip({{.pitch = static_cast<std::uint8_t>(40 + n),
                                         .start = 0,
                                         .length = bar,
                                         .velocity = 80}});
            project.set_midi_clip_loop(copy_to_timeline(project, source, track, n * bar), false);
        }
        grid = clip({{.pitch = 90, .start = 0, .length = bar, .velocity = 100}});
    }
    void run(std::int64_t frames) { device.step(static_cast<std::size_t>(frames)); }
    [[nodiscard]] bool with_grid() const { return engine.playback(track).with_grid; }
    // The pitches that start, and on which frame.
    [[nodiscard]] std::vector<std::pair<std::int64_t, int>> starts() const
    {
        std::vector<std::pair<std::int64_t, int>> found;
        for (const Event& event : heard()) {
            if (event.on) {
                found.emplace_back(event.frame, event.pitch);
            }
        }
        return found;
    }
    // No note is left sounding, but for `held`.
    [[nodiscard]] bool all_end(std::size_t held = 0) const
    {
        const auto events = heard();
        const auto on = static_cast<std::size_t>(std::ranges::count(events, true, &Event::on));
        return events.size() - on + held == on;
    }
};
using Starts = std::vector<std::pair<std::int64_t, int>>;
using evenflow::test::copy_to_timeline;

} // namespace

TEST_CASE("A track goes to the Grid with a launch and back on the bar",
          "[engine][GRID-60][GRID-61][GRID-63][GRID-64][scenario-30]")
{
    const std::uint32_t block = GENERATE(64U, 441U, 4096U);
    CAPTURE(block);
    Song song(block);
    // Another track, which is the same all through.
    const TrackId other = song.project.add_midi_track("Other");
    song.project.set_track_midi_output(other, MidiOutputTarget{.port = "Synth", .channel = 2});
    song.play(0);
    CHECK_FALSE(song.with_grid());
    song.run(5'000);
    REQUIRE(song.engine.launch_clip(song.track, song.grid));
    song.run(bar_frames);
    CHECK(song.with_grid());
    CHECK_FALSE(song.engine.playback(other).with_grid);
    song.run(2 * bar_frames);
    REQUIRE(song.engine.back_to_timeline(song.track));
    song.run(5'000);
    CHECK(song.with_grid()); // it waits, and says how long
    CHECK(song.engine.playback(song.track).back_left.value_or(0) > 0);
    song.run(2 * bar_frames);
    CHECK_FALSE(song.with_grid());
    CHECK_FALSE(song.engine.playback(song.track).back_left);
    CHECK(song.starts()
          == Starts{{0, 40},
                    {bar_frames, 90},
                    {2 * bar_frames, 90},
                    {3 * bar_frames, 90},
                    {4 * bar_frames, 44},
                    {5 * bar_frames, 45}});
    CHECK(song.all_end(1));
}

TEST_CASE("Audio goes back to where the Timeline is", "[engine][GRID-63][GRID-64][scenario-30]")
{
    const int kind = GENERATE(0, 1, 2);
    CAPTURE(kind);
    Sound sound;
    sound.project.set_tempo(Tempo::from_bpm(101.0));
    const ClipId clip = copy_to_timeline(sound.project, sound.source, sound.track, quarter + 77);
    if (kind == 0) {
        sound.project.set_clip_stretch(clip, false);
    } else {
        sound.project.set_clip_stretch_mode(clip, kind == 1 ? StretchMode::repitch
                                                            : StretchMode::high_quality);
    }
    sound.project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::one_bar});
    Engine engine;
    engine.transport().set_tempo(sound.project.tempo());
    engine.update(sound.project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = 441,
                                      .output_channels = 2});
    REQUIRE(engine.transport().play());
    std::vector<float> heard = renderer.render(10'000)[0];
    const auto on = [&](std::size_t frames) {
        const std::vector<float> more = renderer.render(frames)[0];
        heard.insert(heard.end(), more.begin(), more.end());
    };
    // Silent in the Grid before the clip's end.
    sound.project.set_launch_quantization(LaunchQuantization::none());
    engine.update(sound.project);
    REQUIRE(engine.stop_track(sound.track));
    on(40'000);
    CHECK(std::ranges::all_of(heard.begin() + 12'000, heard.end(),
                              [](float one) { return one == 0.0F; }));
    sound.project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::one_bar});
    engine.update(sound.project);
    REQUIRE(engine.back_to_timeline());
    on(100'000);
    const std::vector<float> there = sound.render(heard.size(), 441);
    const auto back = static_cast<std::size_t>(frame_of(bar, 0, sound.project.tempo()));
    double apart = 0.0;
    double whole = 0.0;
    for (std::size_t n = back + fade; n < heard.size(); ++n) {
        const double difference = static_cast<double>(heard[n]) - static_cast<double>(there[n]);
        apart += difference * difference;
        whole += static_cast<double>(there[n]) * static_cast<double>(there[n]);
    }
    CHECK(whole > 0.0);
    CHECK(std::ranges::all_of(heard.begin() + 12'000,
                              heard.begin() + static_cast<std::ptrdiff_t>(back),
                              [](float one) { return one == 0.0F; }));
    if (kind != 2) {
        CHECK(apart / whole < 1.0e-8);
    }
}

TEST_CASE("A track stays with the Grid when its clip ends and through a stop of the transport",
          "[engine][GRID-62][GRID-68][GRID-71]")
{
    Song song;
    song.project.set_midi_clip_loop(song.grid, false);
    song.play(0);
    song.run(1'000);
    REQUIRE(song.engine.launch_clip(song.track, song.grid));
    song.run(4 * bar_frames);
    CHECK(song.starts() == Starts{{0, 40}, {bar_frames, 90}});
    REQUIRE(song.engine.transport().stop());
    song.run(1'000);
    CHECK(song.with_grid());
    song.project.rename_track(song.track, "Renamed"); // nor does an edit change it
    song.engine.update(song.project);
    REQUIRE(song.engine.transport().play());
    song.run(2 * bar_frames);
    CHECK(song.starts().size() == 2);
}

TEST_CASE("While the transport is stopped a track changes at once",
          "[engine][GRID-63][GRID-65][GRID-68]")
{
    Song song;
    song.play(0);
    REQUIRE(song.engine.transport().stop());
    song.run(1'000);
    song.device.clear_midi_events();
    REQUIRE(song.engine.stop_track(song.track));
    song.run(1'000);
    CHECK(song.with_grid());
    REQUIRE(song.engine.back_to_timeline());
    song.run(1'000);
    CHECK_FALSE(song.with_grid());
    const auto frame = static_cast<std::int64_t>(song.device.frames_run());
    song.play(2 * bar);
    song.run(1'000);
    CHECK(song.starts() == Starts{{frame, 42}});
}

TEST_CASE("Stopping a track takes it off the Timeline, silent, also where nothing plays",
          "[engine][GRID-65]")
{
    Song song(441, 1); // only the first bar has a clip
    const ClipId late = copy_to_timeline(song.project, song.grid, song.track, 4 * bar);
    song.project.set_midi_clip_loop(late, false);
    const bool all = GENERATE(false, true);
    const bool at_once = GENERATE(false, true);
    if (at_once) {
        song.project.set_launch_quantization(LaunchQuantization::none());
    }
    song.play(0);
    song.run(2 * bar_frames + 1'000);
    REQUIRE((all ? song.engine.stop_all() : song.engine.stop_track(song.track)));
    song.run(4 * bar_frames);
    CHECK(song.with_grid());
    CHECK(song.starts() == Starts{{0, 40}});
    CHECK(song.all_end());
}

TEST_CASE("A return that waits gives way to a launch or a stop, and can be cancelled",
          "[engine][GRID-63][GRID-41]")
{
    Song song;
    song.play(0);
    song.run(1'000);
    REQUIRE(song.engine.launch_clip(song.track, song.grid));
    song.run(bar_frames);
    REQUIRE(song.engine.back_to_timeline(song.track));
    song.run(1'000);
    SECTION("a launch")
    {
        REQUIRE(song.engine.launch_clip(song.track, song.grid));
        song.run(bar_frames);
        CHECK(song.engine.playback(song.track).clip == song.grid);
    }
    SECTION("a stop")
    {
        REQUIRE(song.engine.stop_track(song.track));
        song.run(bar_frames);
        CHECK_FALSE(song.engine.playback(song.track).clip);
    }
    SECTION("cancelled")
    {
        REQUIRE(song.engine.cancel_launches());
        song.run(bar_frames);
        CHECK(song.engine.playback(song.track).clip == song.grid);
    }
    CHECK(song.with_grid());
}

TEST_CASE("A return replaces a launch that waits, and of a track with the Timeline drops it",
          "[engine][GRID-63]")
{
    Song song;
    song.play(0);
    song.run(1'000);
    REQUIRE(song.engine.launch_clip(song.track, song.grid));
    song.run(1'000);
    REQUIRE(song.engine.back_to_timeline(song.track));
    song.run(2 * bar_frames);
    CHECK_FALSE(song.with_grid());
    CHECK(song.starts() == Starts{{0, 40}, {bar_frames, 41}, {2 * bar_frames, 42}});
}

TEST_CASE("A Scene in the middle of a song, and all back on one downbeat",
          "[engine][GRID-63][GRID-65][GRID-66][scenario-31]")
{
    Song song;
    // Four tracks with the same song: two play the Scene's clips, the third is stopped, the
    // fourth plays on.
    const std::vector<TrackId> tracks{song.track, song.project.duplicate_track(song.track),
                                      song.project.duplicate_track(song.track),
                                      song.project.duplicate_track(song.track)};
    for (std::size_t n = 0; n < tracks.size(); ++n) {
        song.project.set_track_midi_output(
            tracks[n], MidiOutputTarget{.port = "Synth", .channel = static_cast<std::uint8_t>(n + 1)});
        if (n >= 2) {
            song.project.remove_clip(song.project.clip_at(tracks[n], 0));
            song.project.set_stop_mark(tracks[n], 0, n == 2);
        }
    }
    const auto starts = [&](std::size_t track) {
        std::vector<std::pair<std::int64_t, int>> found;
        for (const auto& event : song.device.midi_events(0)) {
            if (event.message.is_note_on()
                && static_cast<std::size_t>(event.message.status & 0x0F) == track) {
                found.emplace_back(static_cast<std::int64_t>(event.frame), event.message.data1);
            }
        }
        return found;
    };
    song.play(0);
    song.run(1'000);
    REQUIRE(song.engine.launch_scene(song.project.scenes()[0].id));
    song.run(2 * bar_frames);
    CHECK(song.engine.playback(tracks[0]).with_grid);
    CHECK(song.engine.playback(tracks[1]).with_grid);
    CHECK(song.engine.playback(tracks[2]).with_grid);
    CHECK_FALSE(song.engine.playback(tracks[3]).with_grid);
    REQUIRE(song.engine.back_to_timeline());
    song.run(2 * bar_frames);
    const Starts launched{{0, 40},
                          {bar_frames, 90},
                          {2 * bar_frames, 90},
                          {3 * bar_frames, 43},
                          {4 * bar_frames, 44}};
    CHECK(starts(0) == launched);
    CHECK(starts(1) == launched);
    CHECK(starts(2) == Starts{{0, 40}, {3 * bar_frames, 43}, {4 * bar_frames, 44}});
    CHECK(starts(3)
          == Starts{{0, 40},
                    {bar_frames, 41},
                    {2 * bar_frames, 42},
                    {3 * bar_frames, 43},
                    {4 * bar_frames, 44}});
}

TEST_CASE("A Group's tracks go back together", "[engine][GRID-63]")
{
    Song song;
    const TrackId second = song.project.duplicate_track(song.track);
    const TrackId outside = song.project.duplicate_track(song.track);
    const std::vector<TrackId> both{song.track, second};
    const TrackId group = song.project.group_tracks(both, "Group");
    song.play(0);
    song.run(1'000);
    REQUIRE(song.engine.stop_all());
    song.run(bar_frames);
    REQUIRE(song.engine.back_to_timeline(group));
    song.run(bar_frames);
    CHECK_FALSE(song.with_grid());
    CHECK_FALSE(song.engine.playback(second).with_grid);
    CHECK(song.engine.playback(outside).with_grid);
}

TEST_CASE("A Next Action that stops leaves its track with the Grid", "[engine][GRID-67]")
{
    Song song;
    NextAction stop;
    stop.on = true;
    stop.a.what = NextChoice::stop;
    song.project.set_clip_next_action(song.grid, stop);
    song.play(0);
    song.run(1'000);
    REQUIRE(song.engine.launch_clip(song.track, song.grid));
    song.run(5 * bar_frames);
    CHECK(song.with_grid());
    CHECK(song.starts() == Starts{{0, 40}, {bar_frames, 90}});
}

TEST_CASE("Legato starts from the start on the Timeline, and a nudge does nothing there",
          "[engine][GRID-69]")
{
    Song song;
    song.project.set_clip_legato(song.grid, true);
    song.play(0);
    song.run(bar_frames / 2);
    REQUIRE(song.engine.nudge(song.track, 1));
    song.run(1'000);
    song.project.set_launch_quantization(
        LaunchQuantization{.grid = QuantizationGrid::quarter_note});
    song.engine.update(song.project);
    REQUIRE(song.engine.launch_clip(song.track, song.grid));
    song.run(2 * bar_frames);
    CHECK(song.starts()
          == Starts{{0, 40}, {3 * bar_frames / 4, 90}, {7 * bar_frames / 4, 90}});
}
