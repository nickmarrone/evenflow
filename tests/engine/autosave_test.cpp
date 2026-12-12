// SPDX-License-Identifier: AGPL-3.0-or-later

// Autosave and recovery (PRJ-20..22). The clock is passed in, so a "minute" is
// a number in the test; the writes run on a real background worker.

#include "wav_writer.hpp"

#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <optional>
#include <string>

using evenflow::engine::Autosaver;
using evenflow::engine::autosave_document_path;
using evenflow::engine::BackgroundWorker;
using evenflow::engine::discard_recovery;
using evenflow::engine::autosave_state_folder;
using evenflow::engine::Project;
using evenflow::engine::project_document;
using evenflow::engine::read_recovery;
using evenflow::engine::recovery_available;
using evenflow::engine::save_project;
using evenflow::test::Bytes;
using evenflow::test::read_file;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

// Compared to a bool, as Catch2 cannot print every clock's count (libc++ keeps
// file times in a 128-bit integer).
bool same_time(fs::file_time_type a, fs::file_time_type b)
{
    return a == b;
}

const Autosaver::Time start{};

std::string text_of(const fs::path& file)
{
    const Bytes bytes = read_file(file);
    return {bytes.begin(), bytes.end()};
}

// A saved Project in a folder, watched by an Autosaver.
struct Saved {
    TempFolder folder;
    BackgroundWorker worker;
    Project project{folder.path()};
    Autosaver autosaver{worker, start};

    Saved()
    {
        (void)project.add_audio_track("Audio 1");
        save_project(project);
        // Saved a while ago: file times are coarse, and autosave is a minute later.
        fs::last_write_time(folder.path() / "project.json", fs::file_time_type::clock::now() - 30s);
        autosaver.watch(folder.path(), project_document(project), start);
    }
    [[nodiscard]] std::string saved_bytes() const
    {
        return text_of(folder.path() / "project.json");
    }
};

} // namespace

TEST_CASE("A Project with unsaved changes is autosaved once a minute", "[engine][PRJ-20]")
{
    Saved s;
    (void)s.project.add_audio_track("Audio 2");

    CHECK_FALSE(s.autosaver.poll(s.project, start + 59s));
    CHECK_FALSE(fs::exists(autosave_document_path(s.folder.path())));

    CHECK(s.autosaver.poll(s.project, start + 60s));
    s.autosaver.wait_idle();
    CHECK(text_of(autosave_document_path(s.folder.path())) == project_document(s.project));
    CHECK_FALSE(s.autosaver.last_error());

    // The next one is a minute later, and only if something changed again.
    CHECK_FALSE(s.autosaver.poll(s.project, start + 120s));
    (void)s.project.add_audio_track("Audio 3");
    CHECK_FALSE(s.autosaver.poll(s.project, start + 150s));
    CHECK(s.autosaver.poll(s.project, start + 180s));
    s.autosaver.wait_idle();
    CHECK(text_of(autosave_document_path(s.folder.path())) == project_document(s.project));
}

TEST_CASE("A Project without unsaved changes writes no recovery copy", "[engine][PRJ-20]")
{
    Saved s;
    CHECK_FALSE(s.autosaver.poll(s.project, start + 60s));
    s.autosaver.wait_idle();
    CHECK_FALSE(fs::exists(autosave_document_path(s.folder.path())));
}

TEST_CASE("Autosave leaves the saved document's bytes unchanged", "[engine][PRJ-22]")
{
    Saved s;
    const std::string before = s.saved_bytes();
    (void)s.project.add_audio_track("Audio 2");
    REQUIRE(s.autosaver.poll(s.project, start + 60s));
    s.autosaver.wait_idle();

    CHECK(s.saved_bytes() == before);
    CHECK(text_of(autosave_document_path(s.folder.path())) != before);
}

TEST_CASE("The recovery copy is written without waiting for the disk", "[engine][PRJ-20][RT-1]")
{
    // poll() only snapshots and queues: with the worker held up, it returns.
    Saved s;
    std::promise<void> release;
    s.worker.post([f = release.get_future().share()] { f.wait(); });
    (void)s.project.add_audio_track("Audio 2");
    CHECK(s.autosaver.poll(s.project, start + 60s));
    CHECK_FALSE(fs::exists(autosave_document_path(s.folder.path())));
    release.set_value();
    s.autosaver.wait_idle();
    CHECK(fs::exists(autosave_document_path(s.folder.path())));
}

TEST_CASE("A recovery copy newer than the saved document is offered on opening",
          "[engine][PRJ-21]")
{
    Saved s;
    CHECK_FALSE(recovery_available(s.folder.path()));

    (void)s.project.add_audio_track("Audio 2");
    REQUIRE(s.autosaver.poll(s.project, start + 60s));
    s.autosaver.wait_idle();
    CHECK(recovery_available(s.folder.path()));

    // The app was killed: the next run opens the saved version or the copy.
    const Project saved = evenflow::engine::open_project(s.folder.path());
    const Project recovered = read_recovery(s.folder.path());
    CHECK(project_document(saved) != project_document(recovered));
    CHECK(project_document(recovered) == project_document(s.project));

    discard_recovery(s.folder.path());
    CHECK_FALSE(recovery_available(s.folder.path()));
}

TEST_CASE("A recovery copy older than the saved document is not offered", "[engine][PRJ-21]")
{
    Saved s;
    (void)s.project.add_audio_track("Audio 2");
    REQUIRE(s.autosaver.poll(s.project, start + 60s));
    s.autosaver.wait_idle();
    const auto copy = autosave_document_path(s.folder.path());
    fs::last_write_time(copy, fs::last_write_time(s.folder.path() / "project.json") - 10s);
    CHECK_FALSE(recovery_available(s.folder.path()));
}

TEST_CASE("Saving removes the stale recovery copy", "[engine][PRJ-21]")
{
    Saved s;
    (void)s.project.add_audio_track("Audio 2");
    REQUIRE(s.autosaver.poll(s.project, start + 60s));
    save_project(s.project);
    s.autosaver.saved(project_document(s.project), start + 61s);
    s.autosaver.wait_idle();
    CHECK_FALSE(fs::exists(autosave_document_path(s.folder.path())));
    CHECK_FALSE(recovery_available(s.folder.path()));
}

TEST_CASE("A failed write is reported and tried again", "[engine][PRJ-20]")
{
    Saved s;
    fs::remove_all(s.folder.path() / "autosave");
    // A file where the folder should be makes the write fail.
    evenflow::test::write_file(s.folder.path() / "autosave", Bytes{'x'});
    (void)s.project.add_audio_track("Audio 2");
    REQUIRE(s.autosaver.poll(s.project, start + 60s));
    s.autosaver.wait_idle();
    CHECK(s.autosaver.last_error());

    // Saving the Project leaves nothing to recover, so nothing to report.
    const std::string changed = project_document(s.project);
    s.autosaver.saved(changed, start + 61s);
    s.autosaver.wait_idle();
    CHECK_FALSE(s.autosaver.last_error());
    (void)s.project.add_audio_track("Audio 3");
    REQUIRE(s.autosaver.poll(s.project, start + 121s));
    s.autosaver.wait_idle();
    CHECK(s.autosaver.last_error());

    fs::remove(s.folder.path() / "autosave");
    CHECK(s.autosaver.poll(s.project, start + 181s));
    s.autosaver.wait_idle();
    CHECK_FALSE(s.autosaver.last_error());
    CHECK(fs::exists(autosave_document_path(s.folder.path())));
}

// ---- Plugin state (PRJ-13, PRJ-22) ------------------------------------------------

namespace {

evenflow::engine::PluginInfo effect_plugin(std::string id)
{
    evenflow::engine::PluginInfo info;
    info.file = "/plugins/" + id + ".clap";
    info.name = id;
    info.id = std::move(id);
    info.features = {"audio-effect"};
    return info;
}

std::string write_text(const fs::path& file, const std::string& bytes)
{
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << bytes;
    return bytes;
}

fs::path state_file(const fs::path& folder, evenflow::engine::DeviceId device)
{
    return folder / (std::to_string(static_cast<std::uint64_t>(device)) + ".bin");
}

// A saved Project with two plugins: `loaded` gives state, `missing` does not.
struct WithPlugins : Saved {
    evenflow::engine::TrackId track = project.add_audio_track("FX");
    evenflow::engine::DeviceId loaded = project.add_plugin_effect(track, effect_plugin("org.example.a"));
    evenflow::engine::DeviceId missing = project.add_plugin_effect(track, effect_plugin("org.example.b"));
    int asked = 0;

    [[nodiscard]] evenflow::engine::PluginStateSource source(std::string bytes = "live")
    {
        return {.current = [this, bytes = std::move(bytes)](evenflow::engine::DeviceId device)
                    -> std::optional<std::string> {
            ++asked;
            if (device == loaded) {
                return bytes;
            }
            return std::nullopt;
        }, .folders = {}};
    }
};

} // namespace

TEST_CASE("Autosave writes plugin state into autosave/state, never over state/",
          "[engine][PRJ-13][PRJ-20][PRJ-22]")
{
    WithPlugins s;
    // What the user saved, for both plugins.
    save_project(s.project, {},
                 {.current = [&](evenflow::engine::DeviceId) { return std::optional<std::string>{"saved"}; },
                  .folders = {}});
    fs::last_write_time(s.folder.path() / "project.json", fs::file_time_type::clock::now() - 30s);
    const fs::path saved_missing = state_file(s.folder.path() / "state", s.missing);
    fs::last_write_time(saved_missing, fs::file_time_type::clock::now() - 24h);
    const auto saved_time = fs::last_write_time(saved_missing);
    s.autosaver.saved(project_document(s.project), start);
    s.autosaver.wait_idle();

    (void)s.project.add_audio_track("Changed");
    REQUIRE(s.autosaver.poll(s.project, start + 60s, s.source("live")));
    s.autosaver.wait_idle();

    const fs::path recovery = autosave_state_folder(s.folder.path());
    CHECK(text_of(state_file(recovery, s.loaded)) == "live");
    // The one with none to give has no recovery file, and what was saved for
    // both is as it was, to the byte and the time.
    CHECK_FALSE(fs::exists(state_file(recovery, s.missing)));
    CHECK(text_of(state_file(s.folder.path() / "state", s.loaded)) == "saved");
    CHECK(text_of(saved_missing) == "saved");
    CHECK(same_time(fs::last_write_time(saved_missing), saved_time));
    CHECK(recovery_available(s.folder.path()));
}

TEST_CASE("Autosave asks the plugins for state only when it writes a copy",
          "[engine][PRJ-13][PRJ-20][RT-1]")
{
    WithPlugins s;
    s.autosaver.watch(s.folder.path(), project_document(s.project), start);
    // Nothing changed: no copy, and no round trip to the plugins.
    CHECK_FALSE(s.autosaver.poll(s.project, start + 60s, s.source()));
    CHECK(s.asked == 0);
    (void)s.project.add_audio_track("Changed");
    CHECK_FALSE(s.autosaver.poll(s.project, start + 90s, s.source()));
    CHECK(s.asked == 0);
    CHECK(s.autosaver.poll(s.project, start + 120s, s.source()));
    CHECK(s.asked == 2); // each plugin once
    s.autosaver.wait_idle();
}

TEST_CASE("Autosave removes recovery state of devices that are gone, and Save removes it all",
          "[engine][PRJ-13][PRJ-21]")
{
    WithPlugins s;
    s.autosaver.watch(s.folder.path(), project_document(s.project), start);
    const fs::path recovery = autosave_state_folder(s.folder.path());
    (void)write_text(state_file(recovery, evenflow::engine::DeviceId{9999}), "of a removed device");

    (void)s.project.add_audio_track("Changed");
    REQUIRE(s.autosaver.poll(s.project, start + 60s, s.source()));
    s.autosaver.wait_idle();
    CHECK(fs::exists(state_file(recovery, s.loaded)));
    CHECK_FALSE(fs::exists(state_file(recovery, evenflow::engine::DeviceId{9999})));

    s.autosaver.saved(project_document(s.project), start + 61s);
    s.autosaver.wait_idle();
    CHECK_FALSE(fs::exists(autosave_document_path(s.folder.path())));
    CHECK_FALSE(fs::exists(recovery));
    discard_recovery(s.folder.path()); // and once more is harmless
}
