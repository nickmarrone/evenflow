// SPDX-License-Identifier: AGPL-3.0-or-later

// Record without a window (REC-1, REC-6, REC-9, UI-130).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/app/unsaved_changes_guard.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
using State = RecordModel::State;

namespace {

struct Rig {
    TempFolder folder;
    Engine engine;
    Autosaver::Time now = std::chrono::steady_clock::now();
    ProjectSession session{engine, folder.path() / "scratch", {}, [this] { return now; },
                           LaunchQuantization::none()};
    OfflineRenderer renderer{
        engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};
    TrackId track{};
    ClipId clip{};

    Rig()
    {
        (void)session.editor().edit("Set up", [this] {
            track = project().add_midi_track("Keys");
            clip = project().create_midi_clip(track, 0).id;
        });
        run();
    }
    Project& project() { return session.project(); }
    RecordModel& record() { return session.recorder(); }
    void run(std::size_t frames = 960)
    {
        session.editor().poll();
        (void)renderer.render(frames);
        record().poll();
    }
    [[nodiscard]] std::size_t clips() { return project().track(track).timeline.size(); }
};

} // namespace

TEST_CASE("Record waits for the transport, records, and makes one step at the end",
          "[app][REC-1][REC-6][UI-130]")
{
    Rig rig;
    CHECK(rig.record().state() == State::off);
    rig.record().toggle();
    CHECK(rig.record().state() == State::waits);
    rig.run();
    CHECK(rig.record().state() == State::waits);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip)); // which starts the transport
    rig.run(48'000);
    CHECK(rig.record().state() == State::records);
    const std::size_t steps = rig.session.history().position();
    CHECK(rig.clips() == 0);
    rig.record().toggle();
    CHECK(rig.record().state() == State::off);
    rig.run();
    CHECK(rig.clips() == 1);
    CHECK(rig.session.history().position() == steps + 1);
    const auto result = rig.record().take_result();
    REQUIRE(result);
    CHECK(result->written);
    CHECK(result->message == "Recorded into the Timeline: Keys, 0:01.");
    CHECK_FALSE(rig.record().take_result());
    CHECK(rig.session.undo());
    CHECK(rig.clips() == 0);

    // Stop ends one too, and one that waited leaves nothing.
    rig.record().toggle();
    rig.run();
    CHECK(rig.record().state() == State::records);
    REQUIRE(rig.engine.transport().stop());
    rig.run();
    CHECK(rig.record().state() == State::off);
    CHECK(rig.clips() == 1);
    (void)rig.record().take_result();
    rig.record().toggle();
    rig.run();
    rig.record().toggle();
    for (int n = 0; n < 20; ++n) {
        rig.run();
    }
    CHECK(rig.record().state() == State::off);
    CHECK_FALSE(rig.record().take_result());
    rig.record().toggle();
    CHECK(rig.record().state() == State::waits);
}

TEST_CASE("Under Lock no recording is begun, and one that runs is kept", "[app][REC-1][UI-110]")
{
    Rig rig;
    rig.session.edit_lock().set(true);
    rig.record().toggle();
    CHECK(rig.record().state() == State::off);
    rig.session.edit_lock().set(false);
    rig.record().toggle();
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    rig.run(4'800);
    rig.session.edit_lock().set(true);
    rig.record().toggle();
    rig.run();
    CHECK(rig.clips() == 1);
}

TEST_CASE("The recovery copy has what was recorded so far", "[app][REC-6][PRJ-20]")
{
    Rig rig;
    rig.session.save_as(rig.folder.path() / "Song");
    rig.record().toggle();
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    rig.run(96'000);
    rig.now += autosave_interval;
    rig.session.poll_autosave();
    rig.session.finish_autosave();
    CHECK(rig.clips() == 0);
    const Project saved = read_recovery(rig.folder.path() / "Song");
    REQUIRE(saved.track(rig.track).timeline.size() == 1);
    CHECK(saved.track(rig.track).timeline.front().plays_for() > 0);
}

TEST_CASE("Closing the Project while it records asks to save what was played", "[app][REC-6]")
{
    Rig rig;
    rig.session.save_as(rig.folder.path() / "Song");
    rig.record().toggle();
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    rig.run(48'000);
    bool asked = false;
    UnsavedChangesGuard guard(rig.session,
                              {.ask = [&](const std::string&, auto reply) {
                                   asked = true;
                                   reply(UnsavedChangesGuard::Answer::save);
                               },
                               .choose_folder = {},
                               .report_error = {},
                               .confirm_overwrite = {}});
    bool closed = false;
    CHECK(guard.request([&] { closed = true; }));
    CHECK(asked);
    CHECK(closed);
    CHECK(open_project(rig.folder.path() / "Song").track(rig.track).timeline.size() == 1);
}

TEST_CASE("A recording that is not kept up with ends and says so", "[app][REC-9]")
{
    Rig rig;
    (void)rig.session.editor().edit("More", [&] {
        for (int n = 0; n < 40; ++n) {
            (void)rig.project().create_midi_clip(rig.project().add_midi_track("More"), 0);
        }
    });
    const SceneId scene = rig.project().scenes().front().id;
    rig.record().toggle();
    REQUIRE(rig.engine.launch_scene(scene));
    rig.run();
    for (int n = 0; n < 400 && !rig.engine.recorder().state().overran; ++n) {
        REQUIRE(rig.engine.launch_scene(scene));
        (void)rig.renderer.render(480); // without a poll
    }
    rig.run();
    CHECK(rig.record().state() == State::off);
    CHECK(rig.clips() > 0);
    const auto result = rig.record().take_result();
    REQUIRE(result);
    CHECK(result->message.starts_with("Recording ended: too much happened at once."));
}

TEST_CASE("A control moved while it records is taken over, and is no edit", "[app][REC-4]")
{
    Rig rig;
    const TrackVolumeDestination volume{rig.track};
    MixerModel& mixer = rig.session.mixer();
    const auto& tracks = rig.project().tracks();
    const auto column = static_cast<std::size_t>(
        std::ranges::find(tracks, rig.track, &Track::id) - tracks.begin());
    const double own = rig.project().track(rig.track).mixer.volume_db;
    rig.record().toggle();
    REQUIRE(rig.engine.transport().play());
    rig.run();
    REQUIRE(rig.engine.recorder().state().now);
    const std::size_t steps = rig.session.history().position();
    (void)mixer.set_volume_db(column, -20.0);
    CHECK(rig.session.history().position() == steps);
    CHECK(rig.engine.controllers().held(volume) != nullptr);
    rig.run(48'000);
    rig.record().toggle();
    rig.run();
    CHECK(rig.project().track(rig.track).mixer.volume_db == own);
    REQUIRE(rig.project().lane(volume) != nullptr);
    const auto result = rig.record().take_result();
    REQUIRE(result);
    CHECK(result->message == "Recorded into the Timeline: Keys, 0:01.");
    // Without a recording, moving one that nothing drives is an edit.
    CHECK(rig.session.undo());
    rig.engine.controllers().release(volume);
    (void)mixer.set_volume_db(column, -15.0);
    CHECK(rig.project().track(rig.track).mixer.volume_db == -15.0);
}
