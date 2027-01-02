// SPDX-License-Identifier: AGPL-3.0-or-later

// Freezing a track (FRZ-1 to FRZ-5): it sounds as it did, without its Devices.

#include "timeline_rig.hpp"
#include "finished_export.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/disk_sound.hpp>
#include <evenflow/engine/freeze.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/unused_media.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using evenflow::test::TempFolder;
using evenflow::test::wait_for;

namespace {

constexpr float below_90_db = 3.1622776e-5F;

// Noise in a Slot, looped, and on the Timeline, through a filter and a delay.
struct Frozen : Sound {
    Frozen()
    {
        project.remove_clip(source);
        in_slot = project.put_in_slot(track, 0, clip);
        project.set_clip_loop(in_slot, true);
        first = project.place_clip(track, clip, 0);
        second = project.place_clip(track, clip, 3 * bar);
        project.add_device(track, EffectDevice::of(EffectKind::delay));
        project.set_automation(TrackVolumeDestination{track},
                               {{.tick = 0, .value = 0.0}, {.tick = 4 * bar, .value = -20.0}});
    }
    void freeze()
    {
        const FreezePlan plan = freeze_plan(project, track, {.sample_rate = 48'000});
        std::vector<RenderedPart> parts;
        for (const FreezeJob& job : plan.jobs) {
            std::filesystem::create_directories(job.part.file.parent_path());
            TimelineExport render(job.project, job.settings);
            wait_for(render);
            REQUIRE(render.state() == TimelineExport::State::done);
            parts.push_back(job.part);
        }
        project.freeze(track, parts);
    }
    [[nodiscard]] RenderedChannels played(Tick from, std::size_t frames, bool launched) const
    {
        Engine engine;
        engine.transport().set_tempo(project.tempo());
        engine.update(project);
        OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                          .max_block_frames = 256,
                                          .output_channels = 2});
        if (launched) {
            REQUIRE(engine.launch_clip(track, in_slot));
        } else {
            REQUIRE(engine.transport().locate(from));
            REQUIRE(engine.transport().play());
        }
        return renderer.render(frames);
    }

    TimelineClip clip = project.as_on_timeline(source);
    ClipId in_slot{};
    ClipId first{};
    ClipId second{};
};

float difference(const RenderedChannels& a, const RenderedChannels& b, std::size_t from = 0)
{
    float most = 0.0F;
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t n = from; n < a[side].size(); ++n) {
            most = std::max(most, std::abs(a[side][n] - b[side][n]));
        }
    }
    return most;
}

float loudest(const RenderedChannels& sound)
{
    return difference(sound, RenderedChannels(2, std::vector<float>(sound[0].size())));
}

} // namespace

TEST_CASE("A frozen track sounds as it did", "[engine][FRZ-1][FRZ-2][FRZ-3][acceptance]")
{
    Frozen song;
    const std::size_t frames = 5 * 96'000;
    const RenderedChannels timeline = song.played(0, frames, false);
    const RenderedChannels launched = song.played(0, frames, true);
    REQUIRE(loudest(timeline) > 0.1F);
    REQUIRE(loudest(launched) > 0.1F);
    song.freeze();
    REQUIRE(song.project.track(song.track).frozen);
    CHECK(difference(timeline, song.played(0, frames, false)) < below_90_db);
    CHECK(difference(launched, song.played(0, frames, true)) < below_90_db);
}

TEST_CASE("A track is rendered with the tracks that it hears, and no others", "[engine][FRZ-6][PERF-24]")
{
    Frozen song;
    Project& project = song.project;
    const TrackId other = project.add_audio_track("Other");
    const TrackId between = project.add_audio_track("Between");
    for (const TrackId each : {other, between}) {
        project.place_clip(each, song.clip, 0);
    }
    const auto hears = [&](TrackId track) {
        const FreezePlan plan = freeze_plan(project, song.track, {});
        REQUIRE(plan.jobs.size() == 2);
        const auto is_in = [track](const FreezeJob& job) {
            return std::ranges::count(job.project.tracks(), track, &Track::id) != 0;
        };
        const Project& rendered = plan.jobs.front().project;
        REQUIRE(rendered.track(song.track).timeline.size() == 2);
        REQUIRE(rendered.track(song.track).devices == project.track(song.track).devices);
        // The one in a Slot, too.
        REQUIRE(is_in(plan.jobs.front()) == is_in(plan.jobs.back()));
        REQUIRE((!is_in(plan.jobs.front())
                 || rendered.track(track).timeline == project.track(track).timeline));
        return is_in(plan.jobs.front());
    };
    CHECK_FALSE(hears(other));
    CHECK_FALSE(hears(between));

    SECTION("by a sidechain, through another track")
    {
        const DeviceId compressor =
            project.add_device(song.track, EffectDevice::of(EffectKind::compressor));
        project.set_device(song.track, compressor, &EffectDevice::sidechain,
                           Sidechain{.source = between});
        CHECK_FALSE(hears(other));
        project.set_track_input(between, other);
        CHECK(hears(other));
        CHECK(hears(between));
    }
    SECTION("by a sidechain from a Group")
    {
        const TrackId group = project.group_tracks({other}, "Group");
        const DeviceId compressor =
            project.add_device(song.track, EffectDevice::of(EffectKind::compressor));
        project.set_device(song.track, compressor, &EffectDevice::sidechain,
                           Sidechain{.source = group});
        CHECK(hears(other));
        CHECK_FALSE(hears(between));
    }
    SECTION("by modulation")
    {
        (void)project.add_offset(LaunchSource{other}, TrackPanDestination{song.track}, 0.5);
        CHECK(hears(other));
        CHECK_FALSE(hears(between));
    }
    SECTION("by a follower")
    {
        const ModulatorId follower = project.add_follower(song.track);
        CHECK_FALSE(hears(other));
        Modulator listens = project.modulator(follower);
        listens.follower()->source = other;
        project.set_modulator(listens);
        CHECK(hears(other));
        CHECK_FALSE(hears(between));
    }
    SECTION("by its input, and the output of another to that")
    {
        project.set_track_input(song.track, between);
        CHECK(hears(between));
        CHECK_FALSE(hears(other));
        project.set_track_output(other, AudioOutput::to_track(between));
        CHECK(hears(other));
    }
    SECTION("by a Send to a Return that a sidechain listens to")
    {
        const TrackId back = project.add_return("Return");
        const DeviceId compressor =
            project.add_device(song.track, EffectDevice::of(EffectKind::compressor));
        project.set_device(song.track, compressor, &EffectDevice::sidechain,
                           Sidechain{.source = back});
        project.set_send_level(other, back, -6.0);
        CHECK(hears(back));
        CHECK(hears(other));
    }
    SECTION("by notes, whichever of the two says so")
    {
        const TrackId keys = project.add_midi_track("Keys");
        const TrackId taker = project.add_midi_track("Taker");
        const TrackId sender = project.add_midi_track("Sender");
        const TrackId apart = project.add_midi_track("Apart");
        project.set_track_midi_input(taker, {.track = keys});
        project.set_track_midi_output(sender, MidiOutputTarget::to_track(taker, 1));
        (void)project.add_offset(NoteValueSource{taker}, TrackPanDestination{song.track}, 0.5);
        CHECK(hears(taker));
        CHECK(hears(keys));
        CHECK(hears(sender));
        CHECK_FALSE(hears(apart));
    }
    SECTION("by a cable that brings notes, but not for one that stays on its track")
    {
        const TrackId keys = project.add_midi_track("Keys");
        const ModulatorId own = project.add_notes_to_cv(keys);
        REQUIRE(project.notes_cables().size() == 1); // of the track's notes
        CHECK_FALSE(hears(keys));
        CHECK_FALSE(hears(other));
        const ModulatorId module = project.add_notes_to_cv(song.track);
        (void)project.add_notes_cable(keys, module);
        CHECK(hears(keys));
        CHECK_FALSE(hears(other));
        project.move_modulator(own, std::nullopt); // where what it does may reach any
        CHECK(hears(other));
    }
    SECTION("all of them, once a follower is the Project's")
    {
        (void)project.add_follower(std::nullopt);
        CHECK(hears(other));
        CHECK(hears(between));
    }
    SECTION("and not what it goes to")
    {
        const TrackId group = project.group_tracks({song.track, other}, "Group");
        const TrackId back = project.add_return("Return");
        for (const TrackId each : {group, back, main_track}) {
            (void)project.add_device(each, EffectDevice::of(EffectKind::reverb));
        }
        CHECK_FALSE(hears(group));
        CHECK_FALSE(hears(back));
        CHECK_FALSE(hears(other));
        const FreezePlan plan = freeze_plan(project, song.track, {});
        CHECK(plan.jobs.front().project.main().devices.empty());
        CHECK(project.main().devices.size() == 1);
    }
    SECTION("all of them, once one moves what is the Project's")
    {
        (void)project.add_offset(LaunchSource{other}, CrossfaderDestination{}, 0.5);
        CHECK(hears(other));
        CHECK(hears(between));
    }
}

TEST_CASE("The clips of a frozen track take their sound with them", "[engine][FRZ-4]")
{
    Frozen song;
    song.project.remove_clip(song.first);
    song.project.set_automation(TrackVolumeDestination{song.track}, {});
    song.freeze();
    const RenderedChannels there = song.played(3 * bar, 2 * 96'000, false);
    REQUIRE(loudest(there) > 0.1F);
    SECTION("moved")
    {
        (void)song.project.move_clips({{song.second, song.track, bar}});
        CHECK(difference(there, song.played(bar, 2 * 96'000, false)) < below_90_db);
    }
    SECTION("cut, and the second part moved")
    {
        song.project.clear_timeline(song.track, 0, 4 * bar);
        const RenderedChannels rest = song.played(4 * bar, 96'000, false);
        for (std::size_t n = fade; n < 96'000; ++n) {
            REQUIRE(std::abs(rest[0][n] - there[0][n + 96'000]) < below_90_db);
        }
    }
}

TEST_CASE("A frozen track has no Devices for the engine, and all of them in the document",
          "[engine][FRZ-1][acceptance]")
{
    Frozen song;
    const ProjectSnapshot before = song.project.snapshot();
    song.freeze();
    const Project played = song.project.as_played();
    CHECK(played.track(song.track).devices.empty());
    CHECK(song.project.track(song.track).devices.size() == 1);
    CHECK_FALSE(song.project.snapshot() == before);
    song.project.unfreeze(song.track);
    CHECK(song.project.snapshot() == before);
}

TEST_CASE("A frozen track is there again from the file, and its sound is made again if it is lost",
          "[engine][FRZ-9][PRJ-55]")
{
    Frozen song;
    song.freeze();
    const RenderedChannels before = song.played(0, 96'000, false);
    MediaInUse used(song.project.folder());
    used.add(song.project);
    CHECK(used.unused().empty());

    const std::string document = project_document(song.project);
    song.project = read_project_document(document, song.folder.path());
    CHECK(project_document(song.project) == document);
    CHECK(song.project.tracks_to_freeze_again().empty());
    CHECK(difference(before, song.played(0, 96'000, false)) == 0.0F);

    std::filesystem::remove_all(song.project.folder() / "media" / "frozen");
    song.project = read_project_document(document, song.folder.path());
    CHECK(song.project.tracks_to_freeze_again() == std::vector{song.track});
    CHECK(loudest(song.played(0, 96'000, false)) == 0.0F);
}

// Whether this program has what was rendered of a track open there. The two names of a file that
// is in both folders are told apart. Only Linux says so.
bool frozen_files_open_in(const std::filesystem::path& project)
{
    const std::string there =
        std::filesystem::canonical(project / "media" / "frozen").generic_string() + "/";
    std::error_code none;
    for (const auto& file : std::filesystem::directory_iterator("/proc/self/fd", none)) {
        if (std::filesystem::read_symlink(file, none).generic_string().starts_with(there)) {
            return true;
        }
    }
    return false;
}

TEST_CASE("After Save As a frozen track is read from the new folder, and waits for a new freeze if "
          "that cannot be read",
          "[engine][FRZ-9][PRJ-10][DSK-7]")
{
    Frozen song;
    song.freeze();
    save_project(song.project);
    TempFolder cached;
    song.project = open_project(song.project.folder(),
                                {.cache = std::make_shared<DecodeCache>(cached.path()),
                                 .from_disk = {.reader = std::make_shared<DiskReader>(),
                                               .longer_than = 0.5}});
    const bool can_tell = std::filesystem::exists("/proc/self/fd");
    REQUIRE((!can_tell || frozen_files_open_in(song.project.folder())));
    const std::filesystem::path before = song.project.folder();
    TempFolder elsewhere;
    save_project_as(song.project, elsewhere.path() / "Copy");
    const FrozenSound sound = *song.project.track(song.track).timeline.front().clip->frozen;
    REQUIRE(sound.audio);
    REQUIRE(sound.audio->disk() != nullptr);
    CHECK((!can_tell || frozen_files_open_in(song.project.folder())));
    CHECK_FALSE(frozen_files_open_in(before));

    // Another program cuts it short.
    std::filesystem::resize_file(song.project.folder() / sound.file, 100);
    CHECK_THROWS_AS(sound.audio->disk()->hold_now(20'000, 20'001), AudioFileError);
    CHECK(song.project.tracks_to_freeze_again().empty());
    CHECK(song.project.let_go_of_unreadable());
    CHECK(song.project.tracks_to_freeze_again() == std::vector{song.track});
}

TEST_CASE("What was rendered of a frozen track goes along when the Project is saved elsewhere",
          "[engine][FRZ-9][PRJ-55]")
{
    Frozen song;
    song.freeze();
    const RenderedChannels before = song.played(0, 96'000, false);
    std::vector<std::filesystem::path> files;
    for_each_media_file(song.project.tracks(), [&](const auto& file, const auto&, MediaUse use) {
        if (use == MediaUse::rendered) {
            files.push_back(file);
        }
    });
    REQUIRE_FALSE(files.empty());
    evenflow::test::TempFolder elsewhere;
    save_project_as(song.project, elsewhere.path() / "Copy");
    for (const std::filesystem::path& file : files) {
        CHECK(std::filesystem::is_regular_file(elsewhere.path() / "Copy" / file));
    }
    song.project = open_project(elsewhere.path() / "Copy");
    CHECK(song.project.tracks_to_freeze_again().empty());
    CHECK(difference(before, song.played(0, 96'000, false)) == 0.0F);

    // One that is lost keeps nobody from saving: it is made again.
    std::filesystem::remove_all(song.project.folder() / "media" / "frozen");
    song.project = open_project(elsewhere.path() / "Copy");
    save_project_as(song.project, elsewhere.path() / "Other");
    CHECK(open_project(elsewhere.path() / "Other").tracks_to_freeze_again()
          == std::vector{song.track});
}

TEST_CASE("The Devices of a frozen track cannot be changed", "[engine][FRZ-4]")
{
    Frozen song;
    const DeviceId delay = id_of(song.project.track(song.track).devices.front());
    song.freeze();
    CHECK_THROWS_AS(song.project.set_effect_setting(song.track, delay, 0, 1.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(song.project.remove_device(song.track, delay), std::invalid_argument);
    CHECK_THROWS_AS(song.project.set_clip_gain_db(song.first, -3.0), std::invalid_argument);
    song.project.set_clip_name(song.first, "Noise");
    CHECK(freeze_refusal(song.project, song.track) == "The track is frozen already.");
    song.project.unfreeze(song.track);
    song.project.remove_device(song.track, delay);
}

TEST_CASE("A frozen track knows when the tempo is not what it was", "[engine][FRZ-5]")
{
    Frozen song;
    const Tempo tempo = song.project.tempo();
    song.freeze();
    CHECK_FALSE(stretched_since_freezing(song.project, song.track));
    (void)song.project.move_clips({{song.second, song.track, 2 * bar}});
    CHECK_FALSE(stretched_since_freezing(song.project, song.track));
    song.project.set_tempo(Tempo::from_bpm(tempo.bpm() + 2.0));
    CHECK(stretched_since_freezing(song.project, song.track));
    CHECK(loudest(song.played(0, 96'000, false)) > 0.1F);
    song.project.set_tempo(tempo);
    CHECK_FALSE(stretched_since_freezing(song.project, song.track));
}
