// SPDX-License-Identifier: AGPL-3.0-or-later

#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <vector>

using evenflow::engine::AudioFileError;
using evenflow::engine::ClipId;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::Project;
using evenflow::engine::QuantizationGrid;
using evenflow::engine::TrackId;
using evenflow::test::Bytes;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;

TEST_CASE("A new Project has Scenes and no tracks; each Audio Track has a Slot per Scene",
          "[engine][GRID-1]")
{
    TempFolder folder;
    Project project(folder.path());
    CHECK(project.folder() == folder.path());
    CHECK(project.scene_count() == Project::default_scene_count);
    CHECK(project.tracks().empty());

    const TrackId first = project.add_audio_track("Audio 1");
    const TrackId second = project.add_audio_track("Audio 2");

    CHECK(first != second);
    REQUIRE(project.tracks().size() == 2);
    CHECK(project.tracks()[0].id == first);
    CHECK(project.track(second).name == "Audio 2");
    CHECK(project.track(first).slots.size() == Project::default_scene_count);
    for (const auto& slot : project.track(first).slots) {
        CHECK_FALSE(slot.clip.is_audio());
    }

    Project small(folder.path(), 3);
    CHECK(small.track(small.add_audio_track("A")).slots.size() == 3);
}

TEST_CASE("Importing a WAV file into a Slot puts a clip there, loaded into memory",
          "[engine][GRID-1][GRID-20][AUD-2]")
{
    TempFolder sources;
    TempFolder folder;
    const auto file = sources.write("kick.wav", float_wav_file(44100, {{0.5f, -0.25f, 0.125f}}));
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Audio 1");

    const auto& clip = project.import_audio_clip(track, 2, file);

    CHECK(clip.name == "kick");
    CHECK(clip.file == fs::path("media") / "kick.wav");
    CHECK(fs::exists(folder.path() / clip.file));
    REQUIRE(clip.audio != nullptr);
    CHECK(clip.audio->sample_rate() == 44100);
    REQUIRE(clip.audio->frames() == 3);
    CHECK(clip.audio->channel(0)[1] == -0.25f);

    const auto& slots = project.track(track).slots;
    REQUIRE(slots[2].clip.is_audio());
    CHECK(slots[2].clip->id == clip.id);
    CHECK_FALSE(slots[1].clip.is_audio());
    CHECK_FALSE(slots[3].clip.is_audio());
}

TEST_CASE("A Slot holds at most one clip: importing into a filled Slot replaces it",
          "[engine][GRID-1]")
{
    TempFolder sources;
    TempFolder folder;
    const auto kick = sources.write("kick.wav", float_wav_file(48000, {{0.5f}}));
    const auto snare = sources.write("snare.wav", float_wav_file(48000, {{0.25f}, {0.25f}}));
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Audio 1");

    const ClipId first = project.import_audio_clip(track, 0, kick).id;
    const ClipId second = project.import_audio_clip(track, 0, snare).id;

    CHECK(first != second);
    const auto& slot = project.track(track).slots[0];
    REQUIRE(slot.clip.is_audio());
    CHECK(slot.clip->id == second);
    CHECK(slot.clip->name == "snare");
    CHECK(slot.clip.audio()->audio->channel_count() == 2);
}

TEST_CASE("A file that cannot be imported leaves the Project unchanged", "[engine][AUD-1][AUD-2]")
{
    TempFolder sources;
    TempFolder folder;
    const auto kick = sources.write("kick.wav", float_wav_file(48000, {{0.5f}}));
    const auto text = sources.write("notes.wav", Bytes{'n', 'o', 't', 'e', 's'});
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Audio 1");
    const ClipId kept = project.import_audio_clip(track, 0, kick).id;

    CHECK_THROWS_AS(project.import_audio_clip(track, 0, text), AudioFileError);
    CHECK_THROWS_AS(project.import_audio_clip(track, 1, text), AudioFileError);

    const auto& slots = project.track(track).slots;
    REQUIRE(slots[0].clip.is_audio());
    CHECK(slots[0].clip->id == kept);
    CHECK_FALSE(slots[1].clip.is_audio());
    CHECK_FALSE(fs::exists(folder.path() / "media" / "notes.wav"));
}

TEST_CASE("Removing a clip empties its Slot", "[engine][GRID-1]")
{
    TempFolder sources;
    TempFolder folder;
    const auto kick = sources.write("kick.wav", float_wav_file(48000, {{0.5f}}));
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Audio 1");
    (void)project.import_audio_clip(track, 4, kick);

    project.remove_clip(track, 4);
    CHECK_FALSE(project.track(track).slots[4].clip.is_audio());
    // Removing from an empty Slot does nothing.
    project.remove_clip(track, 4);
    CHECK_FALSE(project.track(track).slots[4].clip.is_audio());
}

TEST_CASE("One file imported into two Slots is stored and held in memory once",
          "[engine][AUD-2][GRID-20]")
{
    TempFolder sources;
    TempFolder folder;
    const auto loop = sources.write("loop.wav", float_wav_file(48000, {{0.5f, 0.5f}}));
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Audio 1");

    const auto& first = project.import_audio_clip(track, 0, loop);
    const ClipId first_id = first.id;
    const auto& second = project.import_audio_clip(track, 1, loop);

    CHECK(second.id != first_id);
    const auto& slots = project.track(track).slots;
    CHECK(slots[0].clip.audio()->audio == slots[1].clip.audio()->audio);
    CHECK(slots[0].clip.audio()->file == slots[1].clip.audio()->file);
}

TEST_CASE("Edits name an existing track and Scene", "[engine][GRID-1]")
{
    TempFolder sources;
    TempFolder folder;
    const auto kick = sources.write("kick.wav", float_wav_file(48000, {{0.5f}}));
    Project project(folder.path(), 2);
    const TrackId track = project.add_audio_track("Audio 1");
    const TrackId missing{999};

    CHECK_THROWS_AS(project.track(missing), std::out_of_range);
    CHECK_THROWS_AS(project.import_audio_clip(missing, 0, kick), std::out_of_range);
    CHECK_THROWS_AS(project.import_audio_clip(track, 2, kick), std::out_of_range);
    CHECK_THROWS_AS(project.remove_clip(track, 2), std::out_of_range);
    CHECK_THROWS_AS(project.remove_clip(missing, 0), std::out_of_range);
    // Nothing was copied for the refused imports.
    CHECK_FALSE(fs::exists(folder.path() / "media" / "kick.wav"));
}

TEST_CASE("A Project has one time signature, 4/4 until set, and refuses invalid ones",
          "[engine][TR-5]")
{
    using evenflow::engine::TimeSignature;
    TempFolder folder;
    Project project(folder.path());

    CHECK(project.time_signature() == TimeSignature{4, 4});
    project.set_time_signature({7, 8});
    CHECK(project.time_signature() == TimeSignature{7, 8});

    CHECK_THROWS_AS(project.set_time_signature({0, 4}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_time_signature({100, 4}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_time_signature({4, 3}), std::invalid_argument);
    CHECK(project.time_signature() == TimeSignature{7, 8});
}

TEST_CASE("A Project has a global launch quantization, one bar by default", "[engine][TR-10]")
{
    TempFolder folder;
    Project project(folder.path());
    CHECK(project.launch_quantization() == LaunchQuantization{});

    const LaunchQuantization eighth_triplet{.grid = QuantizationGrid::eighth_note, .triplet = true};
    project.set_launch_quantization(eighth_triplet);
    CHECK(project.launch_quantization() == eighth_triplet);
}

TEST_CASE("A clip follows the global launch quantization until given its own",
          "[engine][TR-11]")
{
    TempFolder sources;
    TempFolder folder;
    const auto file = sources.write("kick.wav", float_wav_file(44100, {{0.5f}}));
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Audio 1");
    (void)project.import_audio_clip(track, 1, file);
    const auto& clip = project.track(track).slots[1].clip;
    REQUIRE(clip.is_audio());
    CHECK_FALSE(clip->launch_quantization.has_value()); // Global

    project.set_clip_launch_quantization(project.clip_at(track, 1), LaunchQuantization::none());
    CHECK(clip->launch_quantization == LaunchQuantization::none());
    project.set_clip_launch_quantization(project.clip_at(track, 1), std::nullopt);
    CHECK_FALSE(clip->launch_quantization.has_value());

    CHECK_THROWS_AS(project.set_clip_launch_quantization(project.clip_at(track, 0),
        LaunchQuantization{}),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_clip_launch_quantization(project.clip_at(track, 99),
        LaunchQuantization{}),
                    std::out_of_range);
    CHECK_THROWS_AS(project.set_clip_launch_quantization(project.clip_at(TrackId{999}, 1),
        LaunchQuantization{}),
                    std::out_of_range);
}
