// SPDX-License-Identifier: AGPL-3.0-or-later

// Autosave and recovery (PRJ-20..22). The clock is passed in, so a "minute" is
// a number in the test; the writes run on a real background worker.

#include "wav_writer.hpp"

#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <future>
#include <string>

using evenflow::engine::Autosaver;
using evenflow::engine::autosave_document_path;
using evenflow::engine::BackgroundWorker;
using evenflow::engine::discard_recovery;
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
