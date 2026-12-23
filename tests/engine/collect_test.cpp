// SPDX-License-Identifier: AGPL-3.0-or-later

// Referencing media in place, and Collect (AUD-2, PRJ-4, PRJ-12).

#include "finish_tasks.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/media.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using evenflow::engine::BackgroundWorker;
using evenflow::engine::DecodeCache;
using evenflow::engine::MediaServices;
using evenflow::engine::MediaStorage;
using evenflow::engine::open_project;
using evenflow::engine::Project;
using evenflow::engine::project_document;
using evenflow::engine::save_project;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;

namespace {

MediaServices services_in(const TempFolder& cache,
                          std::shared_ptr<BackgroundWorker> worker = nullptr)
{
    return MediaServices{.cache = std::make_shared<DecodeCache>(cache.path() / "cache"),
                         .worker = std::move(worker)};
}

std::size_t media_count(const TempFolder& folder)
{
    std::size_t count = 0;
    if (fs::exists(folder.path() / "media")) {
        for (const auto& entry : fs::directory_iterator(folder.path() / "media")) {
            (void)entry;
            ++count;
        }
    }
    return count;
}

} // namespace

TEST_CASE("Importing the same file twice stores it once", "[engine][AUD-2]")
{
    TempFolder sources;
    TempFolder folder;
    TempFolder cache;
    const auto kick = sources.write("kick.wav", float_wav_file(44100, {{0.5f, -0.25f}}));
    const auto same = sources.write("other name.wav", float_wav_file(44100, {{0.5f, -0.25f}}));
    Project project(folder.path(), 3, services_in(cache));
    const TrackId track = project.add_audio_track("Audio 1");

    (void)project.import_audio_clip(track, 0, kick);
    (void)project.import_audio_clip(track, 1, kick);
    (void)project.import_audio_clip(track, 2, same);

    CHECK(media_count(folder) == 1);
    CHECK(project.tracks()[0].slots[2].clip.audio()->file == fs::path("media") / "kick.wav");
}

TEST_CASE("A file referenced in place is not copied", "[engine][AUD-2][PRJ-4]")
{
    TempFolder sources;
    TempFolder folder;
    TempFolder cache;
    const auto kick = sources.write("kick.wav", float_wav_file(44100, {{0.5f, -0.25f}}));
    Project project(folder.path(), 1, services_in(cache));
    const TrackId track = project.add_audio_track("Audio 1");

    const auto& clip = project.import_audio_clip(track, 0, kick, false, MediaStorage::reference);

    CHECK(clip.file.is_absolute());
    CHECK(fs::equivalent(clip.file, kick));
    REQUIRE(clip.audio != nullptr);
    CHECK(media_count(folder) == 0);
}

TEST_CASE("Collect copies referenced files in, and the Project opens without the originals",
          "[engine][PRJ-12][PRJ-4]")
{
    TempFolder sources;
    TempFolder folder;
    TempFolder cache;
    const auto kick = sources.write("kick.wav", float_wav_file(44100, {{0.5f, -0.25f}}));
    const auto pad = sources.write("pad.wav", float_wav_file(44100, {{0.1f, 0.2f, 0.3f}}));
    const auto worker = std::make_shared<BackgroundWorker>();
    Project project(folder.path(), 3, services_in(cache, worker));
    const TrackId track = project.add_audio_track("Audio 1");
    (void)project.import_audio_clip(track, 0, kick, false, MediaStorage::reference);
    (void)project.import_audio_clip(track, 1, kick, false, MediaStorage::reference);
    (void)project.import_audio_clip(track, 2, pad, false, MediaStorage::reference);

    CHECK(project.collect_media() == 3);

    for (std::size_t scene = 0; scene < 3; ++scene) {
        CHECK(project.tracks()[0].slots[scene].clip.audio()->file.is_relative());
    }
    CHECK(media_count(folder) == 2);
    CHECK(project.tracks()[0].slots[0].clip.audio()->audio == project.tracks()[0].slots[1].clip.audio()->audio);
    // Nothing is left to collect.
    CHECK(project.collect_media() == 0);

    save_project(project);
    evenflow::test::finish_tasks(*worker);
    fs::remove(kick);
    fs::remove(pad);
    const Project opened = open_project(folder.path(), services_in(cache));
    CHECK(project_document(opened) == project_document(project));
    CHECK(opened.tracks()[0].slots[2].clip.audio()->audio->frames() == 3);
}

TEST_CASE("Collect that cannot copy a file leaves the Project unchanged", "[engine][PRJ-12]")
{
    TempFolder sources;
    TempFolder folder;
    TempFolder cache;
    const auto kick = sources.write("kick.wav", float_wav_file(44100, {{0.5f}}));
    const auto pad = sources.write("pad.wav", float_wav_file(44100, {{0.25f}}));
    const auto worker = std::make_shared<BackgroundWorker>();
    Project project(folder.path(), 2, services_in(cache, worker));
    const TrackId track = project.add_audio_track("Audio 1");
    (void)project.import_audio_clip(track, 0, kick, false, MediaStorage::reference);
    (void)project.import_audio_clip(track, 1, pad, false, MediaStorage::reference);
    const std::string before = project_document(project);

    evenflow::test::finish_tasks(*worker);
    fs::remove(pad);

    CHECK_THROWS_AS(project.collect_media(), fs::filesystem_error);
    CHECK(project_document(project) == before);
}
