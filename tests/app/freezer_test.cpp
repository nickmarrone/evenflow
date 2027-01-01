// SPDX-License-Identifier: AGPL-3.0-or-later

// Freeze and Bounce as the user has them (FRZ-7, BNC-1): in the background, and one step.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/bouncer.hpp>
#include <evenflow/app/freezer.hpp>
#include <evenflow/app/render_queue.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/freeze.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr Tick bar = 4 * ticks_per_quarter_note;

struct Rig {
    TempFolder folder;
    TempFolder sources;
    Project project{folder.path(), 4};
    Engine engine;
    TrackId one = project.add_audio_track("One");
    TrackId two = project.add_audio_track("Two");
    TrackId keys = project.add_midi_track("Keys");
    TrackId group = project.group_tracks({one, two, keys}, "All");
    EditLock lock;
    ProjectEditor editor{project, engine, {}, &lock};
    Freezer made{editor, engine};
    OfflineRenderer renderer{engine,
                             {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};

    Rig()
    {
        const auto file = sources.write(
            "Tone.wav", float_wav_file(48'000, {std::vector<float>(96'000, 0.5F)}));
        (void)editor.edit("Set up", [&] {
            const TimelineClip tone = project.read_audio_clip(file, false, MediaStorage::copy);
            project.place_clip(one, tone, 0);
            project.place_clip(two, tone, 2 * bar);
            (void)project.put_in_slot(two, 0, tone);
            project.add_device(one, EffectDevice::of(EffectKind::delay));
        });
        run();
    }
    void run()
    {
        editor.poll();
        (void)renderer.render(480);
    }
    std::string finish()
    {
        std::string said;
        double before = 0.0;
        while (made.running()) {
            run();
            const double now = made.progress();
            CHECK(now >= before);
            CHECK(now <= 1.0);
            before = now;
            said = made.poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return said;
    }
    [[nodiscard]] bool frozen(TrackId track) const { return project.track(track).frozen; }
    [[nodiscard]] std::size_t files() const
    {
        std::error_code none;
        std::size_t count = 0;
        for (const auto& entry :
             std::filesystem::directory_iterator(folder.path() / "media" / "frozen", none)) {
            count += entry.is_regular_file() ? 1U : 0U;
        }
        return count;
    }
};

} // namespace

TEST_CASE("A Group is frozen in the background with all that is in it, in one step",
          "[app][FRZ-7][FRZ-9]")
{
    Rig rig;
    REQUIRE(rig.made.begin({rig.group}).empty());
    CHECK(rig.made.running());
    CHECK_FALSE(rig.frozen(rig.one)); // it plays as before
    CHECK(rig.finish().empty());
    CHECK(rig.frozen(rig.one));
    CHECK(rig.frozen(rig.two));
    CHECK_FALSE(rig.frozen(rig.keys)); // which makes no sound
    CHECK(rig.files() == 3);

    CHECK(rig.made.unfreeze({rig.two}).empty());
    CHECK(rig.frozen(rig.one));
    CHECK_FALSE(rig.frozen(rig.two));
    CHECK(rig.editor.undo());
    CHECK(rig.frozen(rig.two));
    CHECK(rig.editor.undo());
    CHECK_FALSE(rig.frozen(rig.one));
}

TEST_CASE("Tracks of one name that are frozen together each play their own sound", "[app][FRZ-9]")
{
    Rig rig;
    (void)rig.editor.edit("Rename", [&] { rig.project.rename_track(rig.two, "One"); });
    REQUIRE(rig.made.begin({rig.one, rig.two}).empty());
    CHECK(rig.finish().empty());
    CHECK(rig.files() == 3);
    const auto file_of = [&](TrackId track) {
        return rig.project.track(track).timeline.front().clip->frozen.value().file;
    };
    CHECK(file_of(rig.one) != file_of(rig.two));
}

TEST_CASE("Freezing is cancelled, by the user or an edit, and leaves nothing", "[app][FRZ-7]")
{
    Rig rig;
    REQUIRE(rig.made.begin({rig.one}).empty());
    SECTION("by the user") { rig.made.cancel(); }
    SECTION("by an edit of the track")
    {
        (void)rig.editor.edit("Move",
                              [&] { rig.project.clear_timeline(rig.one, 0, bar / 2); });
        CHECK(rig.made.poll() == "The track was edited meanwhile, and is not frozen.");
    }
    SECTION("but not by one of its strip")
    {
        (void)rig.editor.edit("Volume", [&] { rig.project.set_track_volume(rig.one, -6.0); });
        CHECK(rig.finish().empty());
        CHECK(rig.frozen(rig.one));
        return;
    }
    CHECK_FALSE(rig.made.running());
    CHECK_FALSE(rig.frozen(rig.one));
    CHECK(rig.files() == 0);
}

TEST_CASE("Several tracks are rendered side by side, as many as there is room for",
          "[app][FRZ-7][PERF-24]")
{
    TempFolder folder;
    TempFolder sources;
    Project project{folder.path(), 4};
    Engine engine; // which plays nothing, so that there is room for all
    const auto file =
        sources.write("Tone.wav", float_wav_file(48'000, {std::vector<float>(96'000, 0.5F)}));
    std::vector<RenderQueue::Job> jobs;
    std::vector<TrackId> tracks;
    std::vector<std::filesystem::path> files;
    for (int n = 0; n < 3; ++n) {
        tracks.push_back(project.add_audio_track("Tone"));
        const TimelineClip tone = project.read_audio_clip(file, false, MediaStorage::copy);
        project.place_clip(tracks.back(), tone, 0);
        project.place_clip(tracks.back(), tone, 600 * bar); // it goes on for twenty minutes
    }
    for (const TrackId track : tracks) {
        for (FreezeJob& job : freeze_plan(project, track, {.taken = files}).jobs) {
            files.push_back(job.part.file);
            jobs.push_back({std::move(job.project), std::move(job.settings), track});
        }
    }
    REQUIRE(jobs.size() == 3);

    RenderQueue queue(engine);
    REQUIRE(queue.begin(std::move(jobs)).empty());
    CHECK(queue.at_once() == 1);
    CHECK(queue.rendering() == tracks[0]);
    (void)queue.poll();
    (void)queue.poll();
    CHECK(queue.at_once() == std::min<std::size_t>(3, default_render_threads()));

    SECTION("until all are done")
    {
        double before = 0.0;
        RenderQueue::State state = RenderQueue::State::rendering;
        while (state == RenderQueue::State::rendering) {
            CHECK(queue.progress() >= before);
            before = queue.progress();
            state = queue.poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(state == RenderQueue::State::done);
        for (std::size_t n = 0; n < tracks.size(); ++n) {
            CHECK(queue.progress_of(tracks[n]) == 1.0);
            CHECK(std::filesystem::exists(files[n]));
        }
    }
    SECTION("or until they are cancelled, which leaves none of their files")
    {
        queue.cancel();
        CHECK(queue.at_once() == 0);
        CHECK_FALSE(queue.running());
        for (const auto& each : files) {
            CHECK_FALSE(std::filesystem::exists(each));
        }
    }
}

TEST_CASE("What cannot be frozen says why, and what may sound different too", "[app][FRZ-6]")
{
    Rig rig;
    CHECK(rig.made.begin({rig.keys})
          == "The track has no Instrument, so there is no sound of it to freeze.");
    CHECK(rig.made.unfreeze({rig.one}) == "Nothing there is frozen.");
    CHECK(freeze_doubt(rig.project, rig.one).empty());
    const DeviceId compressor =
        rig.project.add_device(rig.one, EffectDevice::of(EffectKind::compressor));
    rig.project.set_device(rig.one, compressor, &EffectDevice::sidechain,
                           Sidechain{.source = rig.two});
    CHECK(freeze_doubt(rig.project, rig.one)
          == "It may sound different: its Devices also follow \"Two\".");
}

TEST_CASE("Clips are bounced in the background, in one step", "[app][BNC-1]")
{
    Rig rig;
    Bouncer bouncer(rig.editor, rig.engine);
    const std::size_t tracks = rig.project.tracks().size();
    REQUIRE(bouncer.begin(all_clips_of(rig.project, rig.two), {}).empty());
    CHECK(bouncer.running());
    std::string said;
    while (bouncer.running()) {
        rig.run();
        said = bouncer.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(said.empty());
    CHECK(bouncer.made().size() == 2);
    REQUIRE(rig.project.tracks().size() == tracks + 1);
    const Track& made = rig.project.tracks()[3]; // after the Group, One and Two
    CHECK(made.name == "Two bounced");
    CHECK(made.group == rig.group);
    CHECK(rig.editor.undo());
    CHECK(rig.project.tracks().size() == tracks);
}
