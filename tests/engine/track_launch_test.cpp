// SPDX-License-Identifier: AGPL-3.0-or-later

// When a Track's clip starts, waits, is replaced and stops, the same for an
// Audio and a MIDI Track: every test here runs on both. What each kind then
// sounds like is in the tests of clip and MIDI playback.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::QuantizationGrid;
using evenflow::engine::StretchMode;
using evenflow::engine::Tick;
using evenflow::engine::TrackId;
using evenflow::engine::TrackKind;
using evenflow::engine::TrackPlayback;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
constexpr std::size_t bar = 96'000; // frames of a 4/4 bar at 120 BPM
constexpr std::size_t quarter = bar / 4;

// A Project with one Track of a kind, clips a bar long in its first Scenes, and
// an engine playing it. The global launch quantization is 1 bar.
struct Rig {
    explicit Rig(TrackKind of) : kind(of)
    {
        track = kind == TrackKind::midi ? project.add_midi_track("Track")
                                        : evenflow::test::add_unity_track(project, "Track");
        first = clip(0);
        second = clip(1);
        engine.update(project);
        REQUIRE(engine.transport().play());
    }

    ClipId clip(std::size_t scene)
    {
        if (kind == TrackKind::midi) {
            return project.create_midi_clip(track, scene).id;
        }
        const auto file = sources.write("clip" + std::to_string(scene) + ".wav",
                                        float_wav_file(48000, {std::vector<float>(bar, 0.5f)}));
        return project.import_audio_clip(track, scene, file).id;
    }
    void set_active(std::size_t scene, bool active)
    {
        if (kind == TrackKind::midi) {
            project.set_midi_clip_active(track, scene, active);
        } else {
            project.set_clip_active(track, scene, active);
        }
        engine.update(project);
    }
    void set_quantization(std::size_t scene, QuantizationGrid grid)
    {
        if (kind == TrackKind::midi) {
            project.set_midi_clip_launch_quantization(track, scene,
                                                      LaunchQuantization{.grid = grid});
        } else {
            project.set_clip_launch_quantization(track, scene, LaunchQuantization{.grid = grid});
        }
        engine.update(project);
    }
    void run_to(std::size_t frame)
    {
        REQUIRE(frame > played);
        (void)renderer.render(frame - played);
        played = frame;
    }
    void run() { run_to(played + 64); }
    [[nodiscard]] TrackPlayback now() const { return engine.playback(track); }

    TrackKind kind;
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track{};
    ClipId first{};
    ClipId second{};
    Engine engine;
    OfflineRenderer renderer{engine, stereo};
    std::size_t played = 0;
};

TrackKind either_kind()
{
    return GENERATE(TrackKind::audio, TrackKind::midi);
}

} // namespace

TEST_CASE("A launch waits for its boundary, on either kind of Track",
          "[engine][TR-12][GRID-3][GRID-5]")
{
    Rig rig(either_kind());
    rig.run_to(1000);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.first));
    rig.run_to(bar);
    CHECK(rig.now().pending == rig.first);
    CHECK_FALSE(rig.now().clip.has_value());
    rig.run();
    CHECK(rig.now().clip == rig.first);
    CHECK_FALSE(rig.now().pending.has_value());

    // The next one replaces it on the next bar line (GRID-2).
    REQUIRE(rig.engine.launch_clip(rig.track, rig.second));
    rig.run_to(2 * bar);
    CHECK(rig.now().pending == rig.second);
    rig.run();
    CHECK(rig.now().clip == rig.second);
}

TEST_CASE("A clip's own quantization sets its launch, the Project's a stop, on either kind",
          "[engine][TR-11][GRID-3]")
{
    Rig rig(either_kind());
    rig.set_quantization(0, QuantizationGrid::quarter_note);
    rig.run_to(1000);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.first));
    rig.run_to(quarter);
    CHECK_FALSE(rig.now().clip.has_value());
    rig.run();
    CHECK(rig.now().clip == rig.first);

    REQUIRE(rig.engine.stop_track(rig.track));
    rig.run_to(bar);
    CHECK(rig.now().clip == rig.first);
    rig.run();
    CHECK_FALSE(rig.now().clip.has_value());
}

TEST_CASE("The last launch or stop asked for is the one that happens, on either kind of Track",
          "[engine][GRID-5]")
{
    Rig rig(either_kind());
    rig.run_to(1000);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.first));
    rig.run();
    SECTION("a launch after a launch")
    {
        REQUIRE(rig.engine.launch_clip(rig.track, rig.second));
        rig.run();
        CHECK(rig.now().pending == rig.second);
        rig.run_to(bar + 64);
        CHECK(rig.now().clip == rig.second);
    }
    SECTION("a stop after a launch")
    {
        REQUIRE(rig.engine.stop_track(rig.track));
        rig.run();
        CHECK_FALSE(rig.now().pending.has_value());
        rig.run_to(bar + 64);
        CHECK_FALSE(rig.now().clip.has_value());
    }
    SECTION("a Transport Stop after a launch")
    {
        REQUIRE(rig.engine.transport().stop());
        rig.run();
        CHECK_FALSE(rig.now().pending.has_value());
        REQUIRE(rig.engine.transport().play());
        rig.run_to(2 * bar);
        CHECK_FALSE(rig.now().clip.has_value());
    }
}

TEST_CASE("Without quantization a launch and a stop happen at once, on either kind of Track",
          "[engine][TR-12][GRID-3]")
{
    Rig rig(either_kind());
    rig.project.set_launch_quantization(LaunchQuantization::none());
    rig.set_quantization(1, QuantizationGrid::one_bar);
    rig.run_to(1000);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.first));
    rig.run();
    CHECK(rig.now().clip == rig.first);

    SECTION("the stop")
    {
        REQUIRE(rig.engine.stop_track(rig.track));
        rig.run();
        CHECK_FALSE(rig.now().clip.has_value());
    }
    SECTION("the stop, and a launch that waits asked for right after it")
    {
        REQUIRE(rig.engine.stop_track(rig.track));
        REQUIRE(rig.engine.launch_clip(rig.track, rig.second));
        rig.run();
        CHECK_FALSE(rig.now().clip.has_value());
        CHECK(rig.now().pending == rig.second);
        rig.run_to(bar + 64);
        CHECK(rig.now().clip == rig.second);
    }
}

TEST_CASE("An inactive clip is not launched and stops nothing, on either kind of Track",
          "[engine][AUD-46]")
{
    Rig rig(either_kind());
    REQUIRE(rig.engine.launch_clip(rig.track, rig.first));
    rig.run_to(1000);
    REQUIRE(rig.now().clip == rig.first);

    SECTION("inactive when it is launched")
    {
        rig.set_active(1, false);
        REQUIRE(rig.engine.launch_clip(rig.track, rig.second));
        rig.run();
        CHECK_FALSE(rig.now().pending.has_value());
    }
    SECTION("made inactive while it waits")
    {
        REQUIRE(rig.engine.launch_clip(rig.track, rig.second));
        rig.run();
        REQUIRE(rig.now().pending == rig.second);
        rig.set_active(1, false);
        rig.run();
        CHECK_FALSE(rig.now().pending.has_value());
        // Nothing replaces the clip playing, which goes on to its own end.
        rig.run_to(bar - 64);
        CHECK(rig.now().clip == rig.first);
    }
    SECTION("removed while it waits")
    {
        REQUIRE(rig.engine.launch_clip(rig.track, rig.second));
        rig.run();
        rig.project.remove_clip(rig.track, 1);
        rig.engine.update(rig.project);
        rig.run();
        CHECK_FALSE(rig.now().pending.has_value());
        CHECK(rig.now().clip == rig.first);
    }
    SECTION("made inactive while it plays")
    {
        rig.set_active(0, false);
        rig.run();
        CHECK_FALSE(rig.now().clip.has_value());
    }
}

TEST_CASE("A Scene launches, stops and leaves alone either kind of Track",
          "[engine][GRID-10][AUD-46]")
{
    Rig rig(either_kind());
    rig.set_active(1, false);
    const auto scene = [&](std::size_t row) { return rig.project.scenes().at(row).id; };

    REQUIRE(rig.engine.launch_scene(scene(0)));
    rig.run_to(1000);
    REQUIRE(rig.now().clip == rig.first);

    // An inactive clip: nothing changes.
    REQUIRE(rig.engine.launch_scene(scene(1)));
    rig.run_to(2000);
    CHECK_FALSE(rig.now().pending.has_value());
    CHECK(rig.now().clip == rig.first);

    // The same Scene again, from the bar line.
    REQUIRE(rig.engine.launch_scene(scene(0)));
    rig.run();
    CHECK(rig.now().pending == rig.first);
    rig.run_to(bar + 1000);
    CHECK(rig.now().clip == rig.first);

    // An empty Slot stops the Track.
    REQUIRE(rig.engine.launch_scene(scene(2)));
    rig.run_to(2 * bar - 64);
    CHECK(rig.now().clip == rig.first);
    rig.run_to(2 * bar + 64);
    CHECK_FALSE(rig.now().clip.has_value());
}

TEST_CASE("Progress runs through the part of a clip that plays, the same for either kind of Track",
          "[engine][AUD-40][AUD-41][MID-10][UI-3]")
{
    Rig rig(either_kind());
    const Tick bar_ticks = rig.project.time_signature().ticks_per_bar();
    const bool midi = rig.kind == TrackKind::midi;
    if (midi) {
        rig.project.set_midi_clip_length(rig.track, 0, bar_ticks);
        rig.project.set_midi_clip_loop(rig.track, 0, false);
    }
    CHECK(rig.now().progress == 0.0);

    SECTION("the whole clip")
    {
        rig.engine.update(rig.project);
        REQUIRE(rig.engine.launch_clip(rig.track, rig.first));
        rig.run_to(quarter);
        CHECK(rig.now().progress == Catch::Approx(0.25).margin(1e-4));
    }
    SECTION("from its start marker")
    {
        if (midi) {
            rig.project.set_midi_clip_region(rig.track, 0, bar_ticks / 2, std::nullopt);
        } else {
            rig.project.set_clip_region(rig.track, 0, bar / 2, std::nullopt);
        }
        rig.engine.update(rig.project);
        REQUIRE(rig.engine.launch_clip(rig.track, rig.first));
        rig.run_to(quarter);
        CHECK(rig.now().progress == Catch::Approx(0.5).margin(1e-4));
    }
    SECTION("to the end of its loop, and round it")
    {
        // Plays the first three quarter notes, then loops the third.
        if (midi) {
            rig.project.set_midi_clip_loop(rig.track, 0, true, bar_ticks / 2, bar_ticks / 4);
        } else {
            rig.project.set_clip_stretch(rig.track, 0, true);
            rig.project.set_clip_stretch_mode(rig.track, 0, StretchMode::repitch);
            rig.project.set_clip_loop(rig.track, 0, true, bar_ticks / 2, bar_ticks / 4);
        }
        rig.engine.update(rig.project);
        REQUIRE(rig.engine.launch_clip(rig.track, rig.first));
        rig.run_to(quarter);
        CHECK(rig.now().progress == Catch::Approx(1.0 / 3).margin(1e-4));
        rig.run_to(bar - quarter / 2);
        CHECK(rig.now().progress == Catch::Approx(2.5 / 3).margin(1e-4));
        rig.run_to(bar - quarter / 4);
        CHECK(rig.now().progress == Catch::Approx(2.75 / 3).margin(1e-4));
    }
}

TEST_CASE("Progress does not depend on the rate of the clip's file", "[engine][AUD-5][UI-3]")
{
    Rig rig(TrackKind::audio);
    const auto file = rig.sources.write(
        "half rate.wav", float_wav_file(24000, {std::vector<float>(24000, 0.5f)}));
    const ClipId clip = rig.project.import_audio_clip(rig.track, 2, file).id;
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run_to(12000); // a quarter of its second
    CHECK(rig.now().progress == Catch::Approx(0.25).margin(1e-4));
}
