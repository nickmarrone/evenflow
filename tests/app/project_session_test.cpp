// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/finish_tasks.hpp"
#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/unsaved_changes_guard.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/disk_sound.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using evenflow::app::ProjectSession;
using evenflow::app::UnsavedChangesGuard;
using evenflow::engine::AudioFormat;
using evenflow::engine::BackgroundWorker;
using evenflow::engine::DecodeCache;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::MediaServices;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::ProjectFileError;
using evenflow::engine::QuantizationGrid;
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
    std::shared_ptr<BackgroundWorker> worker = std::make_shared<BackgroundWorker>();
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled",
                           MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                         .worker = worker}};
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
    CHECK(fs::is_regular_file(folder / app.session.project().tracks()[0].slots[0].clip.audio()->file));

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

TEST_CASE("A session autosaves a titled Project each minute and offers it after a crash",
          "[app][PRJ-20][PRJ-21][PRJ-22][acceptance][scenario-9]")
{
    using namespace std::chrono_literals;
    const auto text_of = [](const fs::path& file) {
        const auto bytes = evenflow::test::read_file(file);
        return std::string(bytes.begin(), bytes.end());
    };
    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    evenflow::engine::Autosaver::Time now{};
    const auto clock = [&now] { return now; };
    const fs::path folder = elsewhere.path() / "Song";
    std::string saved_bytes;
    {
        ProjectSession session(engine, scratch.path() / "Untitled", {}, clock);
        // Untitled: nowhere to write a recovery copy yet.
        session.project().set_tempo(Tempo::from_bpm(100.0));
        now += 120s;
        session.poll_autosave();
        session.finish_autosave();
        CHECK_FALSE(fs::exists(scratch.path() / "Untitled" / "autosave" / "project.json"));

        session.save_as(folder);
        saved_bytes = text_of(folder / "project.json");
        fs::last_write_time(folder / "project.json", fs::file_time_type::clock::now() - 30s);
        session.project().set_tempo(Tempo::from_bpm(111.0));
        now += 59s;
        session.poll_autosave();
        session.finish_autosave();
        CHECK_FALSE(ProjectSession::has_recovery(folder));
        now += 1s;
        session.poll_autosave();
        session.finish_autosave();
        CHECK(ProjectSession::has_recovery(folder));
        // The app is killed here: nothing more is written.
    }
    CHECK(text_of(folder / "project.json") == saved_bytes);

    ProjectSession next(engine, scratch.path() / "Untitled2", {}, clock);
    REQUIRE(ProjectSession::has_recovery(folder));
    next.open(folder);
    CHECK(next.project().tempo() == Tempo::from_bpm(100.0));
    next.open_recovered(folder);
    CHECK(next.project().tempo() == Tempo::from_bpm(111.0));
    CHECK(text_of(folder / "project.json") == saved_bytes);

    // Saving the restored Project makes it the saved one and clears the copy.
    next.save();
    next.finish_autosave();
    CHECK_FALSE(ProjectSession::has_recovery(folder));
    CHECK(evenflow::engine::open_project(folder, {}).tempo() == Tempo::from_bpm(111.0));
}

TEST_CASE("The autosave interval can be changed, also while a Project is open",
          "[app][PRJ-20][UI-10]")
{
    using namespace std::chrono_literals;
    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    evenflow::engine::Autosaver::Time now{};
    ProjectSession session(engine, scratch.path() / "Untitled", {}, [&now] { return now; });
    const fs::path folder = elsewhere.path() / "Song";
    const auto autosaved = [&] {
        session.poll_autosave();
        session.finish_autosave();
        return fs::exists(folder / "autosave" / "project.json");
    };
    session.set_autosave_interval(5min);
    session.save_as(folder);
    session.project().set_tempo(Tempo::from_bpm(111.0));
    now += 4min;
    CHECK_FALSE(autosaved());
    // Shorter: counted from the last copy or save, so this one is due.
    session.set_autosave_interval(2min);
    CHECK(autosaved());

    // Longer: the next one waits for the whole of it.
    session.save();
    session.set_autosave_interval(10min);
    session.project().set_tempo(Tempo::from_bpm(112.0));
    now += 9min;
    CHECK_FALSE(autosaved());
    now += 1min;
    CHECK(autosaved());
}

TEST_CASE("A new Project starts with the default launch quantization, an opened one keeps its own",
          "[app][UI-10][TR-10]")
{
    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    const fs::path folder = elsewhere.path() / "Song";
    const auto quarter = LaunchQuantization{.grid = QuantizationGrid::quarter_note};
    {
        ProjectSession session(engine, scratch.path() / "Untitled");
        CHECK(session.grid().launch_quantization() == LaunchQuantization{});
        session.save_as(folder);
    }
    ProjectSession session(engine, scratch.path() / "Untitled2", {}, {}, quarter);
    CHECK(session.grid().launch_quantization() == quarter);
    // It is how the Project starts, not a change to it.
    CHECK_FALSE(session.has_unsaved_changes());
    CHECK_FALSE(session.undo());
    session.open(folder);
    CHECK(session.grid().launch_quantization() == LaunchQuantization{});
}

TEST_CASE("A new Project replaces the open one", "[app][PRJ-1][PRJ-20][TR-10][UI-20]")
{
    App app;
    app.session.save_as(app.elsewhere.path() / "Song");
    app.session.set_tempo(Tempo::from_bpm(97.5));
    (void)app.session.grid().add_audio_track();
    app.session.save();
    const auto generation = app.session.generation();

    const auto quarter = LaunchQuantization{.grid = QuantizationGrid::quarter_note};
    app.session.start_new(app.scratch.path() / "Untitled 2", quarter);
    CHECK(app.session.untitled());
    CHECK(app.session.title() == "Untitled");
    CHECK(app.session.generation() != generation);
    CHECK(app.session.project().folder() == app.scratch.path() / "Untitled 2");
    CHECK(app.session.project().tracks().size() == 1);
    CHECK(app.session.grid().launch_quantization() == quarter);
    CHECK(app.session.project().tempo() == Tempo::from_bpm(120.0));
    CHECK_FALSE(app.session.has_unsaved_changes());
    CHECK_FALSE(app.session.undo());
    CHECK_THROWS_AS(app.session.save(), std::logic_error);

    // The one before is as it was saved.
    app.session.open(app.elsewhere.path() / "Song");
    CHECK(app.session.project().tempo() == Tempo::from_bpm(97.5));
    CHECK(app.session.project().tracks().size() == 2);
}

TEST_CASE("A new Project starts as a copy of the template", "[app][PRJ-58]")
{
    App app;
    const fs::path like = app.elsewhere.path() / "Template";
    const auto tone =
        app.sources.write("tone.wav", float_wav_file(48000, {std::vector<float>(4800, 0.25f)}));
    app.session.set_tempo(Tempo::from_bpm(97.5));
    REQUIRE(app.session.grid().import_file(0, 0, tone).empty());
    (void)app.session.grid().add_midi_track();
    const fs::path first = app.session.project().folder();
    app.session.save_template(like);
    // The Project itself is where it was, and as unsaved.
    CHECK(app.session.untitled());
    CHECK(app.session.has_unsaved_changes());
    CHECK(app.session.project().folder() == first);

    const auto start = [&](const std::string& name) {
        const fs::path folder = app.scratch.path() / name;
        fs::create_directories(folder);
        app.session.start_from(like, folder);
        return folder;
    };
    const fs::path second = start("Second");
    CHECK(app.session.untitled());
    CHECK(app.session.title() == "Untitled");
    CHECK(app.session.project().folder() == second);
    CHECK(app.session.project().tempo() == Tempo::from_bpm(97.5));
    CHECK(app.session.project().tracks().size() == 2);
    CHECK(fs::exists(second / "media" / "tone.wav"));
    CHECK_FALSE(fs::exists(second / "project.json"));
    CHECK_FALSE(app.session.has_unsaved_changes());
    CHECK_FALSE(app.session.undo());
    CHECK_THROWS_AS(app.session.save(), std::logic_error);

    // What is done to it is not done to the template, and another one replaces that whole.
    app.session.set_tempo(Tempo::from_bpm(140.0));
    app.session.save_as(app.elsewhere.path() / "Song");
    (void)start("Third");
    CHECK(app.session.project().tempo() == Tempo::from_bpm(97.5));
    app.session.start_new(app.scratch.path() / "Empty");
    app.session.save_template(like);
    CHECK_FALSE(fs::exists(like / "media" / "tone.wav"));
    (void)start("Fourth");
    CHECK(app.session.project().tracks().size() == 1);

    // One that cannot be read changes nothing.
    std::ofstream(like / "project.json") << "{}";
    const auto generation = app.session.generation();
    const fs::path fifth = app.scratch.path() / "Fifth";
    fs::create_directories(fifth);
    CHECK_THROWS_AS(app.session.start_from(like, fifth), evenflow::engine::ProjectFileError);
    CHECK(app.session.generation() == generation);
    CHECK(fs::is_empty(fifth));
}

TEST_CASE("A Project has unsaved changes once it differs from what was last saved or opened",
          "[app][PRJ-20][UI-20]")
{
    App app;
    // Never saved, and nothing in it: nothing to lose.
    CHECK_FALSE(app.session.has_unsaved_changes());

    app.session.project().set_tempo(Tempo::from_bpm(97.5));
    CHECK(app.session.has_unsaved_changes());
    app.session.project().set_tempo(Tempo::from_bpm(120.0));
    CHECK_FALSE(app.session.has_unsaved_changes());

    app.session.grid().add_midi_track();
    CHECK(app.session.has_unsaved_changes());

    const fs::path folder = app.elsewhere.path() / "Song";
    app.session.save_as(folder);
    CHECK_FALSE(app.session.has_unsaved_changes());
    app.session.grid().rename_scene(0, "Intro");
    CHECK(app.session.has_unsaved_changes());
    app.session.save();
    CHECK_FALSE(app.session.has_unsaved_changes());

    // Opened as saved: clean, and clean again after a change is undone by hand.
    app.session.open(folder);
    CHECK_FALSE(app.session.has_unsaved_changes());
    app.session.grid().rename_scene(0, "Verse");
    CHECK(app.session.has_unsaved_changes());
}

TEST_CASE("A restored recovery copy has unsaved changes until it is saved", "[app][PRJ-21][PRJ-22]")
{
    using namespace std::chrono_literals;
    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    evenflow::engine::Autosaver::Time now{};
    const auto clock = [&now] { return now; };
    const fs::path folder = elsewhere.path() / "Song";
    {
        ProjectSession session(engine, scratch.path() / "Untitled", {}, clock);
        session.save_as(folder);
        session.project().set_tempo(Tempo::from_bpm(111.0));
        now += 61s;
        session.poll_autosave();
        session.finish_autosave();
    }
    ProjectSession next(engine, scratch.path() / "Untitled2", {}, clock);
    next.open_recovered(folder);
    CHECK(next.project().tempo() == Tempo::from_bpm(111.0));
    CHECK(next.has_unsaved_changes());
    next.save();
    CHECK_FALSE(next.has_unsaved_changes());
}

TEST_CASE("Save As from a never-saved Project brings its imported media along",
          "[app][PRJ-11][AUD-2]")
{
    App app;
    const auto kick = app.sources.write("kick.wav", float_wav_file(48000, {std::vector<float>(10, 0.5f)}));
    REQUIRE(app.session.grid().import_file(0, 0, kick).empty());
    CHECK(app.session.has_unsaved_changes());

    const fs::path folder = app.elsewhere.path() / "Song";
    app.session.save_as(folder);
    // What the app does when it quits: the overviews are finished or dropped,
    // then the scratch folder goes.
    evenflow::test::finish_tasks(*app.worker);
    fs::remove_all(app.scratch.path());

    CHECK_FALSE(app.session.has_unsaved_changes());
    const auto reopened = evenflow::engine::open_project(folder, {});
    REQUIRE(reopened.tracks()[0].slots[0].clip.is_audio());
    CHECK(reopened.tracks()[0].slots[0].clip.audio()->audio->frames() == 10);
}

TEST_CASE("The default Stretch mode lasts across new and opened Projects", "[app][AUD-31]")
{
    using evenflow::engine::StretchMode;
    App app;
    CHECK(app.session.default_stretch_mode() == StretchMode::high_quality);
    CHECK(app.session.grid().default_stretch_mode() == StretchMode::high_quality);
    app.session.set_default_stretch_mode(StretchMode::repitch);
    CHECK(app.session.grid().default_stretch_mode() == StretchMode::repitch);

    app.session.save_as(app.elsewhere.path() / "Saved");
    app.session.open(app.elsewhere.path() / "Saved");
    CHECK(app.session.grid().default_stretch_mode() == StretchMode::repitch);
}

TEST_CASE("A session tells how long ago its Project was saved", "[app][UI-57]")
{
    using namespace std::chrono_literals;
    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    evenflow::engine::Autosaver::Time now{};
    const auto clock = [&now] { return now; };
    ProjectSession session(engine, scratch.path() / "Untitled", {}, clock);
    CHECK_FALSE(session.saved_ago());

    const fs::path folder = elsewhere.path() / "Song";
    session.save_as(folder);
    now += 90s;
    CHECK(session.saved_ago() == 90s);
    session.save();
    CHECK(session.saved_ago() == 0s);

    // Opened, it goes by the age of the file.
    fs::last_write_time(folder / "project.json", fs::file_time_type::clock::now() - 2h);
    session.open(folder);
    REQUIRE(session.saved_ago());
    CHECK(*session.saved_ago() >= 2h);
    CHECK(*session.saved_ago() < 2h + 1min);

    session.start_new(scratch.path() / "Another", {});
    CHECK_FALSE(session.saved_ago());
}

TEST_CASE("Changes given up are not offered again", "[app][PRJ-20][PRJ-21]")
{
    using namespace std::chrono_literals;
    TempFolder scratch;
    TempFolder elsewhere;
    Engine engine;
    evenflow::engine::Autosaver::Time now{};
    const fs::path folder = elsewhere.path() / "Song";
    ProjectSession session(engine, scratch.path() / "Untitled", {}, [&now] { return now; });
    session.save_as(folder);
    fs::last_write_time(folder / "project.json", fs::file_time_type::clock::now() - 30s);
    session.project().set_tempo(Tempo::from_bpm(111.0));
    const auto minute = [&] {
        now += 60s;
        session.poll_autosave();
        session.finish_autosave();
    };
    minute();
    REQUIRE(ProjectSession::has_recovery(folder));

    // Asked when the Project is closed, and answered "Don't save".
    UnsavedChangesGuard::Prompts prompts;
    prompts.ask = [](const std::string&, const auto& reply) {
        reply(UnsavedChangesGuard::Answer::discard);
    };
    UnsavedChangesGuard guard(session, prompts);
    bool gone_on = false;
    CHECK(guard.request([&] {
        // Before anything else is opened, so that this very Project can be opened again.
        gone_on = !ProjectSession::has_recovery(folder);
    }));
    CHECK(gone_on);
    CHECK_FALSE(fs::exists(folder / "autosave" / "project.json"));

    // If it stays open, as when another could not be opened, it is looked after again.
    minute();
    CHECK(ProjectSession::has_recovery(folder));
}

TEST_CASE("Long files are played from the disk, as the user has it, until they cannot be read",
          "[app][DSK-1][DSK-7]")
{
    using namespace evenflow::engine;
    TempFolder scratch;
    TempFolder cache;
    TempFolder sources;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled",
                           MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                         .from_disk = {.reader = std::make_shared<DiskReader>()}}};
    const TrackId track = session.project().tracks()[0].id;
    const auto import = [&](const char* name, float level) {
        const auto file = sources.write(
            name, float_wav_file(8'000, {std::vector<float>(11 * 8'000, level)}));
        std::shared_ptr<const AudioData> audio;
        (void)session.editor().edit("Import", [&] {
            audio = session.editor().project().import_audio_clip(track, 0, file).audio;
        });
        return audio;
    };
    CHECK(import("a.wav", 0.1F)->disk() == nullptr); // up to a minute it is in memory
    session.set_from_disk_if_longer_than(10);
    const auto long_one = import("b.wav", 0.2F);
    REQUIRE(long_one->disk() != nullptr);

    // It is read from the Project's own copy, also after Save As: the file it came from can go.
    std::filesystem::remove(sources.path() / "b.wav");
    session.save_as(scratch.path() / "Kept");
    session.let_go_of_unreadable();
    CHECK(session.project().offline_media().empty());
    // Another program cuts it short.
    std::filesystem::resize_file(
        session.project().folder() / session.project().tracks()[0].slots[0].clip.audio()->file, 100);
    CHECK_THROWS_AS(long_one->disk()->hold_now(40'000, 40'001), AudioFileError);
    session.let_go_of_unreadable();
    REQUIRE(session.project().offline_media().size() == 1);
    CHECK(session.project().offline_media()[0].fault.kind == MediaFault::Kind::unreadable);

    session.set_from_disk_if_longer_than(0);
    CHECK(import("c.wav", 0.3F)->disk() == nullptr);
}
