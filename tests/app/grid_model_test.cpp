// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <vector>

using evenflow::app::GridModel;
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::test::Bytes;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

struct App {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 4};
    Engine engine;
    App()
    {
        (void)project.add_audio_track("Audio 1");
        // At once, so the tests need not wait for a bar line.
        project.set_launch_quantization(evenflow::engine::LaunchQuantization::none());
    }
};

} // namespace

TEST_CASE("The Grid shows each Slot empty until a file is imported into it", "[app][GRID-1][UI-3]")
{
    App app;
    GridModel grid(app.project, app.engine);
    CHECK(grid.track_count() == 1);
    CHECK(grid.scene_count() == 4);
    CHECK(grid.track_name(0) == "Audio 1");
    CHECK_FALSE(grid.slot(0, 2).filled);

    const auto file = app.sources.write("kick.wav", float_wav_file(48000, {std::vector<float>(10, 0.5f)}));
    CHECK(grid.import_file(0, 2, file).empty());

    const auto slot = grid.slot(0, 2);
    CHECK(slot.filled);
    CHECK(slot.name == "kick");
    CHECK_FALSE(slot.playing);
}

TEST_CASE("A file that cannot be imported gives a message, not a dialog", "[app][AUD-1][UI-22]")
{
    App app;
    GridModel grid(app.project, app.engine);
    const auto file = app.sources.write("notes.wav", Bytes{'h', 'i'});

    const std::string message = grid.import_file(0, 0, file);

    CHECK_THAT(message, ContainsSubstring("notes.wav"));
    CHECK_FALSE(grid.slot(0, 0).filled);
}

TEST_CASE("A Slot's launch control plays its clip and the track's stop control stops it",
          "[app][GRID-3][UI-3]")
{
    App app;
    GridModel grid(app.project, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(4800, 0.5f)}));
    REQUIRE(grid.import_file(0, 1, file).empty());
    OfflineRenderer renderer(app.engine, stereo);

    grid.launch(0, 0); // empty: nothing happens
    grid.launch(0, 1);
    const auto played = renderer.render(1200);
    CHECK(played[0][0] == 0.5f);
    CHECK(grid.slot(0, 1).playing);
    CHECK(grid.slot(0, 1).progress == Catch::Approx(0.25));

    grid.stop(0);
    (void)renderer.render(1200);
    grid.refresh();
    CHECK_FALSE(grid.slot(0, 1).playing);
}

TEST_CASE("Removing a playing clip empties its Slot and silences it", "[app][GRID-1][RT-2]")
{
    App app;
    GridModel grid(app.project, app.engine);
    const auto file =
        app.sources.write("level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    REQUIRE(grid.import_file(0, 0, file).empty());
    OfflineRenderer renderer(app.engine, stereo);
    grid.launch(0, 0);
    (void)renderer.render(640);

    grid.remove_clip(0, 0);
    const auto after = renderer.render(1000);

    CHECK_FALSE(grid.slot(0, 0).filled);
    CHECK_FALSE(grid.slot(0, 0).playing);
    CHECK(after[0][999] == 0.0f);
}
