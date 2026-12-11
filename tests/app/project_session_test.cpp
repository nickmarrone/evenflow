// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <vector>

using evenflow::app::ProjectSession;
using evenflow::engine::AudioFormat;
using evenflow::engine::DecodeCache;
using evenflow::engine::Engine;
using evenflow::engine::MediaServices;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::ProjectFileError;
using evenflow::engine::Tempo;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace fs = std::filesystem;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

struct App {
    TempFolder scratch;
    TempFolder cache;
    TempFolder sources;
    TempFolder elsewhere;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled",
                           MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                         .worker = nullptr}};
};

} // namespace

TEST_CASE("A new session holds an untitled Project with one Audio Track", "[app][PRJ-1]")
{
    App app;
    CHECK(app.session.untitled());
    CHECK(app.session.title() == "Untitled");
    CHECK(app.session.project().tracks().size() == 1);
    CHECK(app.session.project().tracks()[0].name == "Audio 1");
    CHECK(app.session.grid().track_count() == 1);
    CHECK(app.session.mixer().track_count() == 1);
    // An untitled Project has nowhere to save until given a folder.
    CHECK_THROWS_AS(app.session.save(), std::logic_error);
}

TEST_CASE("Save As gives an untitled Project its folder, then Save writes there",
          "[app][PRJ-1][PRJ-11]")
{
    App app;
    const auto kick = app.sources.write("kick.wav", float_wav_file(48000, {std::vector<float>(10, 0.5f)}));
    REQUIRE(app.session.grid().import_file(0, 0, kick).empty());

    const fs::path folder = app.elsewhere.path() / "Song";
    app.session.save_as(folder);
    CHECK_FALSE(app.session.untitled());
    CHECK(app.session.title() == "Song");
    CHECK(app.session.project().folder() == folder);
    CHECK(fs::is_regular_file(folder / "project.json"));
    CHECK(fs::is_regular_file(folder / app.session.project().tracks()[0].slots[0].clip->file));

    app.session.project().set_tempo(Tempo::from_bpm(97.5));
    app.session.save();
    const auto reopened = evenflow::engine::open_project(folder, {});
    CHECK(reopened.tempo() == Tempo::from_bpm(97.5));
}

TEST_CASE("Opening replaces the Project, its models and the Transport's tempo",
          "[app][PRJ-1][TR-4]")
{
    App app;
    const fs::path folder = app.elsewhere.path() / "Song";
    {
        evenflow::engine::Project saved(folder, 3);
        (void)saved.add_audio_track("Drums");
        (void)saved.add_audio_track("Bass");
        saved.set_tempo(Tempo::from_bpm(132.25));
        evenflow::engine::save_project(saved);
    }

    app.session.open(folder);
    CHECK_FALSE(app.session.untitled());
    CHECK(app.session.title() == "Song");
    CHECK(app.session.project().folder() == folder);
    CHECK(app.session.grid().track_count() == 2);
    CHECK(app.session.grid().scene_count() == 3);
    CHECK(app.session.grid().track_name(1) == "Bass");
    CHECK(app.session.mixer().track_count() == 2);

    // The Transport plays the opened Project's tempo from the next block.
    OfflineRenderer renderer(app.engine, stereo);
    (void)renderer.render(64);
    CHECK(app.engine.transport().state().tempo == Tempo::from_bpm(132.25));
}

TEST_CASE("A Project that cannot be opened leaves the open one as it was", "[app][PRJ-2]")
{
    App app;
    app.session.project().set_tempo(Tempo::from_bpm(90.0));
    const fs::path empty = app.elsewhere.path();

    CHECK_THROWS_AS(app.session.open(empty), ProjectFileError);
    CHECK(app.session.untitled());
    CHECK(app.session.project().tempo() == Tempo::from_bpm(90.0));
    CHECK(app.session.grid().track_count() == 1);
}
