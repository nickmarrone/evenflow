// SPDX-License-Identifier: AGPL-3.0-or-later

// Remove unused files (PRJ-51).

#include "recording_bench.hpp"

#include <evenflow/app/project_models.hpp>
#include <evenflow/app/unused_files_model.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace evenflow::test;

namespace {

struct Rig {
    Bench bench;
    PluginCatalog catalog;
    ProjectModels models{*bench.session, bench.engine, catalog, bench.folder.path() / "settings"};
    std::vector<std::filesystem::path> trashed{};
    bool has_trash = true;
    UnusedFilesModel unused{models, [this](const std::filesystem::path& file) {
                                if (has_trash) {
                                    trashed.push_back(file);
                                    std::filesystem::remove(file);
                                }
                                return has_trash;
                            }};

    Rig()
    {
        bench.session->save_as(bench.folder.path() / "kept");
        std::filesystem::create_directories(folder() / "media");
        (void)models.open();
    }
    [[nodiscard]] std::filesystem::path folder() { return bench.project().folder(); }
    // A clip of a file with that name.
    ClipId clip(const std::string& name, Tick at)
    {
        const std::filesystem::path file = bench.folder.path() / name;
        // Each has its own sound: of two that are the same only one is kept.
        write_file(file, float_wav_file(48'000, {std::vector<float>(
                                                    1'000, 0.01F * static_cast<float>(name.front()
                                                                                      - 'a'))}));
        ClipId id{};
        (void)bench.session->editor().edit("Clip", [&] {
            id = bench.project()
                     .place_clip(bench.song,
                                 bench.project().read_audio_clip(file, false, MediaStorage::copy),
                                 at);
        });
        return id;
    }
    void remove(ClipId id)
    {
        (void)bench.session->editor().edit("Delete", [&] {
            bench.project().remove_clip(id);
        });
    }
    // The steps so far are gone, as when it is opened.
    void open_again()
    {
        bench.session->save();
        const std::filesystem::path at = folder();
        models.close();
        bench.session->open(at);
        (void)models.open();
    }
    std::vector<std::string> offered()
    {
        unused.look();
        std::vector<std::string> names;
        for (const UnusedFilesModel::File& file : unused.files()) {
            names.push_back(file.stored.generic_string());
        }
        return names;
    }
};

using Names = std::vector<std::string>;

} // namespace

TEST_CASE("A file is offered once nothing uses it, neither Undo nor a take nor what was copied",
          "[app][PRJ-51]")
{
    Rig rig;
    const ClipId kick = rig.clip("kick.wav", 0);
    (void)rig.clip("snare.wav", 4 * beat);
    CHECK(rig.offered().empty());
    CHECK(rig.unused.message() == "Everything in the Project's media folder is used.");
    rig.remove(kick);
    CHECK(rig.offered().empty()); // Undo needs it
    rig.open_again();
    const Names found = rig.offered();
    INFO(rig.unused.message());
    REQUIRE(found == Names{"media/kick.wav"});
    CHECK(rig.unused.files().front().bytes > 4'000);

    // A take needs it, and the saved document.
    (void)rig.bench.session->editor().edit("Take", [&] {
        (void)rig.bench.project().add_takes(
            rig.bench.song, {rig.bench.project().read_audio_clip(rig.folder() / "media/kick.wav",
                                                                 false, MediaStorage::copy)});
    });
    CHECK(rig.offered().empty());
}

TEST_CASE("What is copied from a frozen track keeps the file that was rendered of it", "[app][PRJ-51][FRZ-9]")
{
    Rig rig;
    Project& project = rig.bench.project();
    const ClipId placed = rig.clip("kick.wav", 0);
    const std::filesystem::path file = rig.folder() / "media" / "frozen" / "kick 1.wav";
    std::filesystem::create_directories(file.parent_path());
    write_file(file, float_wav_file(48'000, {std::vector<float>(1'000, 0.25F)}));
    ClipId in_slot{};
    REQUIRE(rig.bench.session->editor().edit("Freeze", [&] {
        in_slot = project.put_in_slot(rig.bench.song, 0, project.as_on_timeline(placed));
        project.freeze(rig.bench.song, {{.file = file, .in_slot = in_slot, .length = beat}});
    }).empty());
    const auto track = static_cast<std::size_t>(
        std::ranges::find(project.tracks(), rig.bench.song, &Track::id) - project.tracks().begin());
    Clipboard& clipboard = rig.models.opened()->clipboard;
    clipboard.copy_clips(rig.bench.session->grid().copied(track, 0));
    std::vector<std::filesystem::path> kept;
    clipboard.for_each_media_file(
        [&kept](const std::filesystem::path& each) { kept.push_back(each); });
    CHECK(std::ranges::count(kept, std::filesystem::path("media/frozen/kick 1.wav")) > 0);
    CHECK(std::ranges::count(kept, std::filesystem::path("media/kick.wav")) > 0);
}

TEST_CASE("The saved document and the recovery copy keep their files", "[app][PRJ-51]")
{
    Rig rig;
    (void)rig.clip("kick.wav", 0);
    rig.bench.session->save();
    const std::string saved = project_document(rig.bench.project());
    rig.remove(rig.bench.clips(rig.bench.song).front().id());
    rig.open_again();
    REQUIRE(rig.offered() == Names{"media/kick.wav"});

    const std::filesystem::path copy = autosave_document_path(rig.folder());
    std::filesystem::create_directories(copy.parent_path());
    std::ofstream(copy) << saved;
    CHECK(rig.offered().empty());
    // One that cannot be read may need anything.
    write_file(rig.folder() / "media/other.wav", float_wav_file(48'000, {{0.1F}}));
    std::ofstream(copy) << "{ broken";
    CHECK(rig.offered().empty());
    CHECK(rig.unused.message().find("cannot be read") != std::string::npos);
    std::filesystem::remove(copy);
    CHECK(rig.offered() == Names{"media/kick.wav", "media/other.wav"});
}

TEST_CASE("What is ticked goes to the trash, or is deleted after asking where there is none",
          "[app][PRJ-51]")
{
    Rig rig;
    for (const char* name : {"a.wav", "b.wav", "c.wav"}) {
        write_file(rig.folder() / "media" / name, float_wav_file(48'000, {{0.1F, 0.2F}}));
    }
    REQUIRE(rig.offered().size() == 3);
    CHECK(rig.unused.ticked() == 0);
    rig.unused.remove(); // of nothing
    CHECK(rig.trashed.empty());
    rig.unused.tick(1, true);
    CHECK(rig.unused.ticked_bytes() == rig.unused.files()[1].bytes);

    rig.bench.session->edit_lock().set(true);
    rig.unused.remove();
    CHECK(rig.trashed.empty());
    rig.bench.session->edit_lock().set(false);
    rig.unused.remove();
    CHECK(rig.trashed == std::vector{rig.folder() / "media/b.wav"});
    CHECK(rig.unused.message() == "1 file, 1 kB, moved to the trash.");
    CHECK(rig.unused.files().size() == 2);

    rig.has_trash = false;
    rig.unused.tick_all(true);
    rig.unused.delete_for_good(); // it did not ask yet
    CHECK(std::filesystem::exists(rig.folder() / "media/a.wav"));
    rig.unused.remove();
    CHECK(rig.unused.asks_to_delete());
    CHECK(rig.unused.ticked() == 2);
    CHECK(std::filesystem::exists(rig.folder() / "media/a.wav"));
    rig.unused.delete_for_good();
    CHECK_FALSE(rig.unused.asks_to_delete());
    CHECK_FALSE(std::filesystem::exists(rig.folder() / "media/a.wav"));
    CHECK(rig.unused.files().empty());
}

TEST_CASE("A file that came into use since stays, though it was ticked", "[app][PRJ-51]")
{
    Rig rig;
    write_file(rig.folder() / "media/a.wav", float_wav_file(48'000, {std::vector<float>(100, 0.1F)}));
    REQUIRE(rig.offered().size() == 1);
    rig.unused.tick_all(true);
    (void)rig.bench.session->editor().edit("Clip", [&] {
        (void)rig.bench.project().place_clip(
            rig.bench.song,
            rig.bench.project().read_audio_clip(rig.folder() / "media/a.wav", false,
                                                MediaStorage::copy),
            0);
    });
    rig.unused.remove();
    CHECK(rig.trashed.empty());
    CHECK(rig.unused.files().empty());
}

TEST_CASE("Nothing is offered while files are recorded", "[app][PRJ-51]")
{
    Rig rig;
    write_file(rig.folder() / "media/a.wav", float_wav_file(48'000, {{0.1F}}));
    (void)rig.bench.armed("Voice", "Mic");
    rig.bench.start();
    CHECK(rig.offered().empty());
    CHECK(rig.unused.message().find("being recorded") != std::string::npos);
    (void)rig.bench.stop();
    CHECK(rig.offered() == Names{"media/a.wav"});
}
