// SPDX-License-Identifier: AGPL-3.0-or-later

// Missing media in the app: the clips look offline, the status area says so,
// and the user links the file or searches folders (AUD-50, UI-22, PRJ-30).

#include "../engine/finish_tasks.hpp"
#include "../engine/wav_writer.hpp"

#include <evenflow/app/clip_model.hpp>
#include <evenflow/app/media_relink_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

std::vector<float> constant(std::size_t frames, float value)
{
    return std::vector<float>(frames, value);
}

bool sounds(const RenderedChannels& rendered)
{
    return std::ranges::any_of(rendered[0], [](float sample) { return sample != 0.0f; });
}

// A session holding a saved Project of two tracks: "loop.wav" in Scenes 0 and
// 1 of the first, "pad.wav" in Scene 0 of the second. Both files are then
// opened from the folder, loop.wav deleted first when asked.
struct Rig {
    TempFolder scratch;
    TempFolder cache;
    TempFolder sources;
    TempFolder where;
    std::shared_ptr<BackgroundWorker> worker = std::make_shared<BackgroundWorker>();
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled",
                           MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                         .worker = worker}};
    ClipModel clips{session};
    MediaRelinkModel relink{session};
    fs::path folder = where.path() / "Song";
    fs::path loop;

    explicit Rig(bool delete_loop = true)
    {
        loop = sources.write("loop.wav", float_wav_file(48000, {constant(4800, 0.25f)}));
        const auto pad = sources.write("pad.wav", float_wav_file(48000, {constant(4800, 0.5f)}));
        session.project().set_launch_quantization(LaunchQuantization::none());
        const std::size_t second = session.grid().add_audio_track("Pads");
        REQUIRE(session.grid().import_file(0, 0, loop).empty());
        REQUIRE(session.grid().import_file(0, 1, loop).empty());
        REQUIRE(session.grid().import_file(second, 0, pad).empty());
        session.save_as(folder);
        session.project().set_launch_quantization(LaunchQuantization::none());
        if (delete_loop) {
            finish_overviews();
            fs::remove(folder / "media" / "loop.wav");
        }
        session.open(folder);
        session.project().set_launch_quantization(LaunchQuantization::none());
        engine.update(session.project());
        finish_overviews();
    }

    // Waits until no overview is being made, so that the files can be deleted.
    void finish_overviews() const { evenflow::test::finish_tasks(*worker); }
    GridModel& grid() { return session.grid(); }
    // Waits for a search to finish and takes it.
    bool settle()
    {
        bool changed = false;
        for (int n = 0; n < 5000; ++n) {
            changed = relink.poll() || changed;
            if (!relink.searching()) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        REQUIRE_FALSE(relink.searching());
        return changed;
    }
    // Plays the first track's Scene `scene` and says whether it is heard.
    bool heard(std::size_t scene)
    {
        OfflineRenderer renderer(engine, stereo);
        grid().launch(0, scene);
        const bool result = sounds(renderer.render(2000));
        grid().stop(0);
        (void)renderer.render(2000);
        return result;
    }
    fs::path found_copy(const std::string& name, const std::string& sub = "") const
    {
        const fs::path file = scratch.path() / "found" / sub / name;
        fs::create_directories(file.parent_path());
        evenflow::test::write_file(file, float_wav_file(48000, {constant(4800, 0.25f)}));
        return file;
    }
};

} // namespace

TEST_CASE("A Project opened with a file missing shows its clips offline", "[app][AUD-50][UI-22]")
{
    Rig rig;

    const auto offline = rig.grid().slot(0, 0);
    CHECK(offline.filled);
    CHECK(offline.offline);
    CHECK_THAT(offline.offline_reason, ContainsSubstring("media/loop.wav"));
    CHECK(rig.grid().slot(0, 1).offline);
    CHECK_FALSE(rig.grid().slot(1, 0).offline);
    CHECK(rig.grid().slot(0, 0).name == "loop");

    // The clip area says so, and keeps what it can show.
    rig.grid().select_slot(0, 0);
    const auto view = rig.clips.view();
    REQUIRE(view.shown);
    CHECK(view.offline);
    CHECK(view.file == "media/loop.wav");
    CHECK_THAT(view.offline_reason, ContainsSubstring("missing"));
    CHECK(view.overview == nullptr);
    CHECK(view.start.empty());
    rig.grid().select_slot(1, 0);
    CHECK_FALSE(rig.clips.view().offline);

    const auto missing = rig.relink.missing();
    REQUIRE(missing.size() == 1);
    CHECK(missing[0].clips.size() == 2);

    // It plays silence, and the other clip still sounds.
    CHECK_FALSE(rig.heard(0));
    OfflineRenderer renderer(rig.engine, stereo);
    rig.grid().launch(1, 0);
    CHECK(sounds(renderer.render(2000)));
}

TEST_CASE("The status area lists missing media without a dialog, once, until it is found",
          "[app][AUD-50][UI-22]")
{
    Rig rig;
    StatusModel status;

    CHECK(status.sync_media(rig.session.project()));
    REQUIRE(status.entries().size() == 1);
    const auto& entry = status.entries()[0];
    CHECK(entry.problem.kind == ProblemKind::missing_media);
    CHECK_THAT(entry.message, ContainsSubstring("media/loop.wav"));
    CHECK_THAT(entry.message, ContainsSubstring("2 clips"));
    // Looking again changes nothing, and does not count it twice.
    CHECK_FALSE(status.sync_media(rig.session.project()));
    CHECK(status.entries()[0].count == 1);

    // A dismissed one stays dismissed while the file stays missing.
    status.dismiss(entry.id);
    CHECK_FALSE(status.sync_media(rig.session.project()));
    CHECK(status.entries().empty());

    // It goes once the file is linked.
    StatusModel fresh;
    (void)fresh.sync_media(rig.session.project());
    REQUIRE(fresh.entries().size() == 1);
    REQUIRE(rig.relink.link("media/loop.wav", rig.found_copy("loop.wav")).empty());
    CHECK(fresh.sync_media(rig.session.project()));
    CHECK(fresh.entries().empty());
    // And is back, undone.
    REQUIRE(rig.session.undo());
    CHECK(fresh.sync_media(rig.session.project()));
    CHECK(fresh.entries().size() == 1);
}

TEST_CASE("Choosing a file relinks every clip that names it, as one undo step",
          "[app][AUD-50][PRJ-30]")
{
    Rig rig;
    const std::size_t steps = rig.session.history().size();
    const std::string before = project_document(rig.session.project());

    const std::string message = rig.relink.link("media/loop.wav", rig.found_copy("elsewhere.wav"));

    CHECK(message.empty());
    CHECK_FALSE(rig.grid().slot(0, 0).offline);
    CHECK_FALSE(rig.grid().slot(0, 1).offline);
    CHECK(rig.relink.missing().empty());
    CHECK(rig.session.history().size() == steps + 1);
    CHECK(rig.session.history().undo_name() == "Relink Media");
    // Copied into the Project, as an import is (AUD-2), under the file's name.
    CHECK(rig.session.project().tracks()[0].slots[0].clip.audio()->file == fs::path("media") / "elsewhere.wav");
    CHECK(rig.heard(0));
    CHECK(rig.heard(1));

    // Undo puts both clips back offline, and silent; redo brings the media back.
    REQUIRE(rig.session.undo());
    CHECK(project_document(rig.session.project()) == before);
    CHECK(rig.grid().slot(0, 0).offline);
    CHECK(rig.grid().slot(0, 1).offline);
    CHECK_FALSE(rig.heard(0));
    REQUIRE(rig.session.redo());
    CHECK_FALSE(rig.grid().slot(0, 0).offline);
    CHECK(rig.heard(0));
}

TEST_CASE("Undoing another edit does not lose media that was relinked", "[app][AUD-50][PRJ-30]")
{
    Rig rig;
    REQUIRE(rig.relink.link("media/loop.wav", rig.found_copy("loop.wav")).empty());
    rig.grid().rename_clip(0, 0, "Renamed");
    rig.grid().rename_clip(0, 1, "Again");

    REQUIRE(rig.session.undo());
    REQUIRE(rig.session.undo());
    CHECK(rig.grid().slot(0, 0).name == "loop");
    CHECK_FALSE(rig.grid().slot(0, 0).offline);
    CHECK(rig.heard(0));

    // Edits made while it was offline are not lost by linking, either.
    REQUIRE(rig.session.undo());
    CHECK(rig.grid().slot(0, 0).offline);
}

TEST_CASE("A file that cannot be used is refused with a message and changes nothing",
          "[app][AUD-50]")
{
    Rig rig;
    const std::string before = project_document(rig.session.project());
    const std::size_t steps = rig.session.history().size();
    const auto junk = rig.sources.write("junk.wav", evenflow::test::Bytes{'x', 'y'});
    const auto short_file = rig.sources.write("short.wav", float_wav_file(48000, {constant(10, 0.1f)}));

    const std::string message = rig.relink.link("media/loop.wav", junk);
    CHECK_FALSE(message.empty());
    CHECK_THAT(message, ContainsSubstring("loop.wav"));
    CHECK_FALSE(rig.relink.link("media/loop.wav", short_file).empty());
    CHECK_FALSE(rig.relink.link("media/loop.wav", rig.sources.path() / "nothing.wav").empty());

    CHECK(project_document(rig.session.project()) == before);
    CHECK(rig.session.history().size() == steps);
    CHECK(rig.grid().slot(0, 0).offline);
    CHECK_FALSE(fs::exists(rig.folder / "media" / "junk.wav"));
}

TEST_CASE("A search with one match links it by itself and the clip sounds again",
          "[app][AUD-50]")
{
    Rig rig;
    const std::size_t steps = rig.session.history().size();
    (void)rig.found_copy("loop.wav", "a/b");

    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    CHECK(rig.relink.searching());
    CHECK(rig.settle());

    CHECK_FALSE(rig.relink.searching());
    CHECK(rig.relink.choices().empty());
    CHECK(rig.relink.not_found().empty());
    CHECK_FALSE(rig.grid().slot(0, 0).offline);
    CHECK_FALSE(rig.grid().slot(0, 1).offline);
    CHECK(rig.heard(0));
    CHECK_THAT(rig.relink.report(), ContainsSubstring("Linked 1 file"));
    CHECK(rig.session.history().size() == steps + 1);
    CHECK(rig.session.history().undo_name() == "Relink Media");
}

TEST_CASE("A search with several matches offers them, and the user picks", "[app][AUD-50]")
{
    Rig rig;
    const std::string before = project_document(rig.session.project());
    (void)rig.found_copy("loop.wav", "one");
    const fs::path other = rig.scratch.path() / "found" / "two" / "loop.wav";
    fs::create_directories(other.parent_path());
    evenflow::test::write_file(other, float_wav_file(48000, {constant(4800, 0.75f)}));

    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    CHECK(rig.settle());

    // Nothing is linked until the user chooses.
    CHECK(project_document(rig.session.project()) == before);
    CHECK(rig.grid().slot(0, 0).offline);
    REQUIRE(rig.relink.choices().size() == 1);
    REQUIRE(rig.relink.choices()[0].candidates.size() == 2);
    CHECK(rig.relink.choices()[0].missing == fs::path("media") / "loop.wav");
    CHECK_THAT(rig.relink.report(), ContainsSubstring("1 file needs a choice"));

    CHECK_FALSE(rig.relink.choose(0, 5).empty());
    CHECK(rig.relink.choose(0, 1).empty());
    CHECK(rig.relink.choices().empty());
    CHECK_FALSE(rig.grid().slot(0, 0).offline);
    // It is the file the user picked: the louder one.
    OfflineRenderer renderer(rig.engine, stereo);
    rig.grid().launch(0, 0);
    const auto rendered = renderer.render(500);
    const auto loudest = *std::ranges::max_element(rendered[0]);
    CHECK(loudest > 0.5f);
}

TEST_CASE("A search that finds nothing leaves the clips offline and says so", "[app][AUD-50]")
{
    Rig rig;
    const std::string before = project_document(rig.session.project());
    (void)rig.found_copy("something-else.wav");

    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    CHECK(rig.settle());

    CHECK(project_document(rig.session.project()) == before);
    CHECK(rig.grid().slot(0, 0).offline);
    REQUIRE(rig.relink.not_found().size() == 1);
    CHECK(rig.relink.not_found()[0] == fs::path("media") / "loop.wav");
    CHECK_THAT(rig.relink.report(), ContainsSubstring("not found"));
    CHECK_THAT(rig.relink.report(), ContainsSubstring("loop.wav"));
}

TEST_CASE("One search answers for every missing file at once", "[app][AUD-50]")
{
    Rig rig;
    // Remove the second file too: reopen with both gone.
    fs::remove(rig.folder / "media" / "pad.wav");
    rig.session.open(rig.folder);
    REQUIRE(rig.relink.missing().size() == 2);
    (void)rig.found_copy("loop.wav", "x");
    evenflow::test::write_file(rig.scratch.path() / "found" / "pad.wav",
                               float_wav_file(48000, {constant(4800, 0.5f)}));
    const std::size_t steps = rig.session.history().size();

    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    CHECK(rig.settle());

    CHECK(rig.relink.missing().empty());
    // Both together are one undo step.
    CHECK(rig.session.history().size() == steps + 1);
    REQUIRE(rig.session.undo());
    CHECK(rig.relink.missing().size() == 2);
}

TEST_CASE("A search needs something missing, folders, and no search under way", "[app][AUD-50]")
{
    Rig found_all(false);
    CHECK_FALSE(found_all.relink.search({found_all.scratch.path()})); // nothing missing

    Rig rig;
    CHECK_FALSE(rig.relink.search({})); // nowhere to look
    REQUIRE(rig.relink.search({rig.scratch.path()}));
    CHECK_FALSE(rig.relink.search({rig.scratch.path()})); // one at a time
    rig.relink.cancel_search();
    (void)rig.settle();
}

TEST_CASE("A search that did not go everywhere links nothing by itself", "[app][AUD-50]")
{
    Rig rig;
    // Deeper than a search goes, so it cannot say that there is no other match.
    fs::path deep = "a";
    for (int n = 0; n < 33; ++n) {
        deep /= "a";
    }
    (void)rig.found_copy("other.wav", deep.string());
    (void)rig.found_copy("loop.wav");

    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    CHECK(rig.settle());

    CHECK(rig.grid().slot(0, 0).offline);
    REQUIRE(rig.relink.choices().size() == 1);
    REQUIRE(rig.relink.choices()[0].candidates.size() == 1);
    CHECK_THAT(rig.relink.report(), ContainsSubstring("1 file needs a choice"));
    CHECK(rig.relink.choose(0, 0).empty());
    CHECK_FALSE(rig.grid().slot(0, 0).offline);
}

TEST_CASE("Two missing files of one name are not both linked to a single match", "[app][AUD-50]")
{
    Rig rig(false);
    // The "kick.wav" of two kits, referenced in place, both gone.
    for (const std::string kit : {"808", "909"}) {
        const fs::path file = rig.scratch.path() / "kits" / kit / "kick.wav";
        fs::create_directories(file.parent_path());
        evenflow::test::write_file(
            file, float_wav_file(48000, {constant(4800, kit == "808" ? 0.25f : 0.75f)}));
        (void)rig.session.project().import_audio_clip(
            rig.session.project().tracks()[0].id, kit == "808" ? 0 : 1, file, false,
            MediaStorage::reference);
    }
    rig.session.save();
    rig.finish_overviews();
    fs::remove_all(rig.scratch.path() / "kits");
    rig.session.open(rig.folder);
    REQUIRE(rig.relink.missing().size() == 2);
    (void)rig.found_copy("kick.wav", "808");

    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    CHECK(rig.settle());

    CHECK(rig.grid().slot(0, 0).offline);
    CHECK(rig.grid().slot(0, 1).offline);
    REQUIRE(rig.relink.choices().size() == 2);
    // The user says whose it is; the other stays offline.
    CHECK(rig.relink.choose(0, 0).empty());
    CHECK_FALSE(rig.grid().slot(0, 0).offline);
    CHECK(rig.grid().slot(0, 1).offline);
    CHECK(rig.relink.choices().size() == 1);
}

TEST_CASE("A choice is dropped once its file is no longer offline", "[app][AUD-50]")
{
    Rig rig;
    // Another file stays missing.
    fs::remove(rig.folder / "media" / "pad.wav");
    rig.session.open(rig.folder);
    const fs::path first = rig.found_copy("loop.wav", "one");
    const fs::path other = rig.scratch.path() / "found" / "two" / "loop.wav";
    fs::create_directories(other.parent_path());
    evenflow::test::write_file(other, float_wav_file(48000, {constant(4800, 0.75f)}));
    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    CHECK(rig.settle());
    REQUIRE(rig.relink.choices().size() == 1);

    // Linked without the model.
    CHECK(rig.grid().relink_media({{.missing = fs::path("media") / "loop.wav", .file = first}}).empty());
    REQUIRE(rig.relink.missing().size() == 1);
    CHECK(rig.relink.poll());

    CHECK(rig.relink.choices().empty());
}

TEST_CASE("A search that ends after another Project was opened is dropped", "[app][AUD-50]")
{
    Rig rig;
    (void)rig.found_copy("loop.wav");
    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    // The user opens another Project meanwhile.
    rig.session.open(rig.folder);

    (void)rig.settle();

    // The new Project is as the document has it: the file is still missing.
    CHECK(rig.grid().slot(0, 0).offline);
    CHECK(rig.relink.choices().empty());
    CHECK(rig.relink.report().empty());
}

TEST_CASE("An offline clip keeps its settings, and edits that need the file are refused",
          "[app][AUD-50]")
{
    Rig rig;
    const std::string before = project_document(rig.session.project());
    rig.grid().select_slot(0, 0);
    const auto target = rig.clips.view().target;

    CHECK_FALSE(rig.clips.set_position(target, ClipModel::Field::start, "0.5").empty());
    CHECK_FALSE(rig.clips.set_loop(target, true).empty());
    CHECK_FALSE(rig.clips.set_stretch(target, true).empty());
    CHECK_FALSE(rig.clips.add_anchor(target, 1000).empty());
    CHECK_FALSE(rig.clips.fit_to_bars(target, 2).empty());
    CHECK(project_document(rig.session.project()) == before);

    // What does not need the file can be edited.
    CHECK(rig.clips.set_name(target, "Renamed").empty());
    CHECK(rig.clips.set_gain_db(target, -3.0).empty());
    CHECK(rig.grid().slot(0, 0).name == "Renamed");
    CHECK(rig.grid().slot(0, 0).offline);
}

TEST_CASE("Save As and Collect with a file missing do not fail and keep the reference",
          "[app][AUD-50][PRJ-11][PRJ-12]")
{
    Rig rig;
    std::size_t collected = 99;
    CHECK(rig.grid().collect_media(&collected).empty());
    CHECK(collected == 0);
    CHECK(rig.grid().slot(0, 0).offline);

    const fs::path target = rig.where.path() / "Copy";
    REQUIRE_NOTHROW(rig.session.save_as(target));
    CHECK(rig.grid().slot(0, 0).offline);
    CHECK(rig.session.project().tracks()[0].slots[0].clip.audio()->file == fs::path("media") / "loop.wav");
    // A file put where the reference says is found on the next open.
    fs::copy_file(rig.found_copy("loop.wav"), target / "media" / "loop.wav");
    rig.session.open(target);
    CHECK_FALSE(rig.grid().slot(0, 0).offline);
}

TEST_CASE("Saving a Project opened with a file missing writes the same document and keeps the "
          "clips offline",
          "[app][AUD-50][PRJ-3]")
{
    Rig rig;
    const std::string before = [&] {
        std::ifstream in(rig.folder / "project.json", std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }();
    CHECK_FALSE(rig.session.has_unsaved_changes());

    fs::remove(rig.folder / "project.json");
    rig.session.save();

    std::ifstream in(rig.folder / "project.json", std::ios::binary);
    CHECK(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) == before);
    CHECK(rig.grid().slot(0, 0).offline);
}

TEST_CASE("A recovery copy with a file missing opens, and the search can link it",
          "[app][AUD-50][PRJ-21]")
{
    Rig rig;
    const std::string document = project_document(rig.session.project());
    fs::create_directories(autosave_document_path(rig.folder).parent_path());
    evenflow::test::write_file(autosave_document_path(rig.folder),
                               evenflow::test::Bytes(document.begin(), document.end()));

    REQUIRE_NOTHROW(rig.session.open_recovered(rig.folder));

    CHECK(rig.grid().slot(0, 0).offline);
    CHECK_FALSE(rig.grid().slot(1, 0).offline);
    (void)rig.found_copy("loop.wav");
    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    CHECK(rig.settle());
    CHECK_FALSE(rig.grid().slot(0, 0).offline);
}

TEST_CASE("A match already inside the Project folder is referenced where it is, not copied again",
          "[app][AUD-50][AUD-2]")
{
    Rig rig;
    const fs::path inside = rig.folder / "samples" / "loop.wav";
    fs::create_directories(inside.parent_path());
    evenflow::test::write_file(inside, float_wav_file(48000, {constant(4800, 0.25f)}));

    REQUIRE(rig.relink.search({rig.folder}));
    CHECK(rig.settle());

    CHECK_FALSE(rig.grid().slot(0, 0).offline);
    CHECK(rig.session.project().tracks()[0].slots[0].clip.audio()->file == fs::path("samples") / "loop.wav");
    CHECK_FALSE(fs::exists(rig.folder / "media" / "loop.wav"));
}

TEST_CASE("A search finds a file whatever the case of its name", "[app][AUD-50]")
{
    Rig rig;
    (void)rig.found_copy("LOOP.WAV", "Nested/Deeper");

    REQUIRE(rig.relink.search({rig.scratch.path() / "found"}));
    CHECK(rig.settle());

    CHECK_FALSE(rig.grid().slot(0, 0).offline);
}
