// SPDX-License-Identifier: AGPL-3.0-or-later

// A Project whose media is missing or unusable opens, its clips offline and
// silent, and loses nothing; relinking brings the media back (AUD-50, PRJ-3,
// PRJ-4, PRJ-11, PRJ-12, PRJ-30).

#include "unity_level.hpp"
#include "finish_tasks.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/media.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::Bytes;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace {

constexpr double sample_rate = 48000.0;
const AudioFormat stereo{.sample_rate = sample_rate, .max_block_frames = 64, .output_channels = 2};

MediaServices services_in(const TempFolder& cache,
                          std::shared_ptr<BackgroundWorker> worker = nullptr)
{
    return MediaServices{.cache = std::make_shared<DecodeCache>(cache.path() / "cache"),
                         .worker = std::move(worker)};
}

std::string text_of(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<float> constant(std::size_t frames, float value)
{
    return std::vector<float>(frames, value);
}

// A saved Project of two Audio Tracks. "loop.wav" is on the first, in Scene 0
// (stretched, with Anchors, a region, a loop, gain and pitch) and Scene 1 (not
// stretched, a region, and the same file as Scene 0 is not used); "pad.wav" is
// on the second. Every setting is away from its default.
struct Saved {
    TempFolder sources;
    TempFolder folder;
    TempFolder cache;
    std::shared_ptr<BackgroundWorker> worker = std::make_shared<BackgroundWorker>();
    Project project{folder.path(), 3, services_in(cache, worker)};
    TrackId drums{};
    TrackId pads{};

    Saved()
    {
        const auto loop = sources.write("loop.wav", float_wav_file(48000, {constant(96000, 0.25f)}));
        const auto pad = sources.write("pad.wav", float_wav_file(48000, {constant(9600, 0.5f)}));
        project.set_launch_quantization(LaunchQuantization::none());
        drums = evenflow::test::add_unity_track(project, "Drums");
        pads = evenflow::test::add_unity_track(project, "Pads");
        (void)project.import_audio_clip(drums, 0, loop, true);
        (void)project.import_audio_clip(drums, 1, loop, true);
        (void)project.import_audio_clip(pads, 0, pad, false);
        // Stretched and looped, with pitch (AUD-43).
        project.set_clip_stretch_mode(project.clip_at(drums, 0), StretchMode::high_quality);
        project.set_clip_transpose(project.clip_at(drums, 0), 3);
        project.set_clip_detune_cents(project.clip_at(drums, 0), -12.5);
        project.set_clip_preserve_formants(project.clip_at(drums, 0), true);
        project.set_clip_gain_db(project.clip_at(drums, 0), -6.5);
        project.set_clip_tick_region(project.clip_at(drums, 0), 40'320, 4 * ticks_per_quarter_note);
        project.set_clip_loop(project.clip_at(drums, 0), true, 80'640, 161'280);
        project.set_clip_name(project.clip_at(drums, 0), "Loop \"A\"");
        project.set_clip_colour(project.clip_at(drums, 0), Colour{.red = 1, .green = 2, .blue = 3});
        // Not stretched, a region in frames of the file (AUD-40).
        project.set_clip_stretch(project.clip_at(drums, 1), false);
        project.set_clip_region(project.clip_at(drums, 1), 1000, 20'000);
        project.set_clip_declick(project.clip_at(drums, 1), false);
        project.set_clip_active(project.clip_at(drums, 1), false);
        project.set_clip_region(project.clip_at(pads, 0), 100, 9000);
        save_project(project);
        finish_overviews();
    }

    // Waits until no overview is being made, so that the files can be deleted.
    void finish_overviews() const { evenflow::test::finish_tasks(*worker); }

    [[nodiscard]] fs::path media(const std::string& name) const
    {
        return folder.path() / "media" / name;
    }
    [[nodiscard]] fs::path document() const { return folder.path() / "project.json"; }
    [[nodiscard]] Project reopen() const
    {
        return open_project(folder.path(), services_in(cache, worker));
    }
};

const AudioClip& clip_at(const Project& project, std::size_t track, std::size_t scene)
{
    return *project.tracks().at(track).slots.at(scene).clip.audio();
}

} // namespace

TEST_CASE("A Project whose media file is missing opens with its clips offline", "[engine][AUD-50]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));

    const Project opened = saved.reopen();

    // Every clip that names the file is offline, and says why.
    for (const std::size_t scene : {0u, 1u}) {
        const AudioClip& clip = clip_at(opened, 0, scene);
        CHECK(clip.offline());
        CHECK(clip.audio == nullptr);
        REQUIRE(clip.fault.has_value());
        CHECK(clip.fault->kind == MediaFault::Kind::missing);
        CHECK_THAT(clip.fault->message, ContainsSubstring("media/loop.wav"));
        CHECK_THAT(clip.fault->message, ContainsSubstring("missing"));
        CHECK(clip.file == fs::path("media") / "loop.wav");
    }
    // The rest of the Project is as it was.
    const AudioClip& pad = clip_at(opened, 1, 0);
    CHECK_FALSE(pad.offline());
    CHECK_FALSE(pad.fault.has_value());
    CHECK(pad.audio->frames() == 9600);

    const auto offline = opened.offline_media();
    REQUIRE(offline.size() == 1);
    CHECK(offline[0].file == fs::path("media") / "loop.wav");
    CHECK(offline[0].clips.size() == 2);
    CHECK(offline[0].fault.kind == MediaFault::Kind::missing);
}

TEST_CASE("Opening and saving with a file missing writes the same document", "[engine][AUD-50][PRJ-3]")
{
    Saved saved;
    const std::string before = text_of(saved.document());
    fs::remove(saved.media("loop.wav"));
    fs::remove(saved.media("pad.wav"));

    Project opened = saved.reopen();
    CHECK(clip_at(opened, 0, 0).offline());
    CHECK(clip_at(opened, 1, 0).offline());
    CHECK(project_document(opened) == before);

    // Saved to disk, too: the bytes of the file, not only the text in memory.
    fs::remove(saved.document());
    save_project(opened);
    CHECK(text_of(saved.document()) == before);

    // A clip keeps every setting while its file is away (AUD-40 to AUD-47):
    // none is clamped to, or worked out from, a length it cannot see.
    const AudioClip& looped = clip_at(opened, 0, 0);
    CHECK(looped.stretch);
    CHECK(looped.stretch_mode == StretchMode::high_quality);
    CHECK(looped.transpose == 3);
    CHECK(looped.detune_cents == -12.5);
    CHECK(looped.preserve_formants);
    CHECK(looped.gain_db == -6.5);
    CHECK(looped.start_tick == 40'320);
    CHECK(looped.end_tick == 4 * ticks_per_quarter_note);
    CHECK(looped.loop_start == 80'640);
    CHECK(looped.loop_length == 161'280);
    CHECK_FALSE(looped.anchors.empty());
    const AudioClip& plain = clip_at(opened, 0, 1);
    CHECK(plain.start == 1000);
    CHECK(plain.end == 20'000);
    CHECK_FALSE(plain.declick);
    CHECK_FALSE(plain.active);
}

TEST_CASE("A file that is there but cannot be decoded leaves its clips offline", "[engine][AUD-50]")
{
    Saved saved;
    // Not audio at all.
    evenflow::test::write_file(saved.media("loop.wav"), Bytes{'n', 'o', 't', ' ', 'a', 'u', 'd', 'i', 'o'});
    const std::string before = text_of(saved.document());

    Project opened = saved.reopen();

    const AudioClip& clip = clip_at(opened, 0, 0);
    CHECK(clip.offline());
    REQUIRE(clip.fault.has_value());
    CHECK(clip.fault->kind == MediaFault::Kind::unreadable);
    // It says which: the file is there, but cannot be read.
    CHECK_THAT(clip.fault->message, ContainsSubstring("could not be read"));
    CHECK_THAT(clip.fault->message, ContainsSubstring("media/loop.wav"));
    CHECK_FALSE(clip_at(opened, 1, 0).offline());
    CHECK(project_document(opened) == before);
}

TEST_CASE("A path that is a folder, not a file, leaves its clips offline", "[engine][AUD-50]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    fs::create_directories(saved.media("loop.wav"));

    const Project opened = saved.reopen();

    REQUIRE(clip_at(opened, 0, 0).fault.has_value());
    CHECK(clip_at(opened, 0, 0).fault->kind == MediaFault::Kind::unreadable);
}

TEST_CASE("A file that no longer holds what a clip plays leaves it offline", "[engine][AUD-50]")
{
    Saved saved;
    // Shorter than the region the clip plays (to frame 20000).
    evenflow::test::write_file(saved.media("loop.wav"),
                               float_wav_file(48000, {constant(500, 0.25f)}));
    const std::string before = text_of(saved.document());

    Project opened = saved.reopen();

    const AudioClip& clip = clip_at(opened, 0, 1);
    CHECK(clip.offline());
    REQUIRE(clip.fault.has_value());
    CHECK(clip.fault->kind == MediaFault::Kind::mismatched);
    CHECK_THAT(clip.fault->message, ContainsSubstring("not the file this clip was made from"));
    CHECK(project_document(opened) == before);
}

TEST_CASE("A document that is wrong in itself is still refused", "[engine][AUD-50][PRJ-2]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    TempFolder cache;
    const std::string document = text_of(saved.document());
    CHECK_THROWS_AS(read_project_document("{ not json", saved.folder.path(), services_in(cache)),
                    ProjectFileError);
    // A clip that starts after it ends is wrong whether or not its file is there.
    std::string broken = document;
    const auto at = broken.find("\"start\": 1000");
    REQUIRE(at != std::string::npos);
    broken.replace(at, 13, "\"start\": 20000");
    CHECK_THROWS_AS(read_project_document(broken, saved.folder.path(), services_in(cache)),
                    ProjectFileError);
}

TEST_CASE("A recovery copy with a missing file opens too", "[engine][AUD-50][PRJ-21]")
{
    Saved saved;
    const std::string document = text_of(saved.document());
    fs::remove(saved.media("loop.wav"));
    fs::create_directories(autosave_document_path(saved.folder.path()).parent_path());
    evenflow::test::write_file(autosave_document_path(saved.folder.path()),
                               Bytes(document.begin(), document.end()));

    const Project recovered = read_recovery(saved.folder.path(), services_in(saved.cache));

    CHECK(clip_at(recovered, 0, 0).offline());
    CHECK_FALSE(clip_at(recovered, 1, 0).offline());
    CHECK(project_document(recovered) == document);
}

TEST_CASE("An offline clip plays silence while another clip sounds", "[engine][AUD-50][RT-1][GRID-3]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    Project opened = saved.reopen();
    // The clip that is offline is not stretched in Scene 1, and active in 0.
    opened.set_clip_active(opened.clip_at(saved.drums, 1), true);
    const ClipId offline = clip_at(opened, 0, 1).id;
    const ClipId sounding = clip_at(opened, 1, 0).id;
    Engine engine;
    engine.update(opened);
    OfflineRenderer renderer(engine, stereo);

    // The offline clip launches and plays: silence, as a clip of its own.
    REQUIRE(engine.launch_clip(saved.drums, offline));
    const auto silent = renderer.render(2000);
    CHECK(std::ranges::all_of(silent[0], [](float sample) { return sample == 0.0f; }));
    CHECK(std::ranges::all_of(silent[1], [](float sample) { return sample == 0.0f; }));
    CHECK(engine.playback(saved.drums).clip == offline);

    // Beside it, another track's clip is heard as always.
    REQUIRE(engine.launch_clip(saved.pads, sounding));
    const auto both = renderer.render(2000);
    CHECK(std::ranges::any_of(both[0], [](float sample) { return sample != 0.0f; }));
    CHECK(engine.playback(saved.pads).clip == sounding);
    CHECK(engine.playback(saved.drums).clip == offline);

    // It stops like any clip, and a Scene launch takes it in its row.
    REQUIRE(engine.stop_track(saved.drums));
    (void)renderer.render(2000);
    CHECK_FALSE(engine.playback(saved.drums).clip.has_value());
    REQUIRE(engine.launch_scene(opened.scenes()[1].id));
    (void)renderer.render(200);
    CHECK(engine.playback(saved.drums).clip == offline);
}

TEST_CASE("An offline clip plays on, and its launch stays queued, through an edit",
          "[engine][AUD-50][RT-2]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    Project opened = saved.reopen();
    opened.set_clip_active(opened.clip_at(saved.drums, 1), true);
    const ClipId offline = clip_at(opened, 0, 1).id;
    Engine engine;
    engine.update(opened);
    OfflineRenderer renderer(engine, stereo);

    SECTION("playing")
    {
        REQUIRE(engine.launch_clip(saved.drums, offline));
        (void)renderer.render(2000);
        REQUIRE(engine.playback(saved.drums).clip == offline);
        opened.set_clip_gain_db(opened.clip_at(saved.pads, 0), -3.0);
        engine.update(opened);
        (void)renderer.render(2000);
        CHECK(engine.playback(saved.drums).clip == offline);
    }
    SECTION("queued")
    {
        opened.set_launch_quantization(LaunchQuantization{});
        engine.update(opened);
        REQUIRE(engine.transport().play());
        (void)renderer.render(2000);
        REQUIRE(engine.launch_clip(saved.drums, offline));
        (void)renderer.render(200);
        REQUIRE(engine.playback(saved.drums).pending == offline);
        opened.set_clip_gain_db(opened.clip_at(saved.pads, 0), -3.0);
        engine.update(opened);
        (void)renderer.render(200);
        CHECK(engine.playback(saved.drums).pending == offline);
    }
}

// Two clips name the file; it was replaced by one that only the second fits.
TEST_CASE("A file that one clip has loaded and another finds unfitting", "[engine][AUD-50]")
{
    Saved saved;
    // Scene 1: no Anchors, so only its region has to be inside the file.
    (void)saved.project.import_audio_clip(saved.drums, 1, saved.sources.path() / "loop.wav", false);
    saved.project.set_clip_region(saved.project.clip_at(saved.drums, 1), 1000, 20'000);
    save_project(saved.project);
    saved.finish_overviews();
    const Bytes whole = evenflow::test::read_file(saved.media("loop.wav"));
    evenflow::test::write_file(saved.media("loop.wav"),
                               float_wav_file(48000, {constant(30'000, 0.25f)}));
    Project opened = saved.reopen();
    REQUIRE(clip_at(opened, 0, 0).offline());
    REQUIRE_FALSE(clip_at(opened, 0, 1).offline());

    SECTION("Save As still copies it, and fails if it cannot")
    {
        TempFolder parent;
        saved.finish_overviews();
        fs::remove(saved.media("loop.wav"));
        CHECK_THROWS_AS(save_project_as(opened, parent.path() / "Copy"), fs::filesystem_error);
        CHECK(opened.folder() == saved.folder.path());
    }
    SECTION("the right file put back and linked is read again, not shared")
    {
        evenflow::test::write_file(saved.media("loop.wav"), whole);
        CHECK(opened.relink_media(fs::path("media") / "loop.wav", saved.media("loop.wav")) == 1);
        REQUIRE_FALSE(clip_at(opened, 0, 0).offline());
        CHECK(clip_at(opened, 0, 0).audio->frames() == 96'000);
    }
}

TEST_CASE("Save As keeps an offline clip and its reference", "[engine][AUD-50][PRJ-11]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    Project opened = saved.reopen();
    const std::string before = project_document(opened);
    TempFolder parent;
    const fs::path target = parent.path() / "Copy";

    REQUIRE_NOTHROW(save_project_as(opened, target));

    // The reference is exactly as it was; the file that was never there is not
    // made up, and the file that was is copied.
    CHECK(text_of(target / "project.json") == before);
    CHECK_FALSE(fs::exists(target / "media" / "loop.wav"));
    CHECK(fs::is_regular_file(target / "media" / "pad.wav"));
    CHECK(clip_at(opened, 0, 0).offline());
    CHECK(opened.folder() == target);

    // Opened from there, it is still offline, and a file put where the
    // reference says finds the clips again.
    const Project again = open_project(target, services_in(saved.cache));
    CHECK(clip_at(again, 0, 0).offline());
    fs::copy_file(saved.sources.path() / "loop.wav", target / "media" / "loop.wav");
    const Project found = open_project(target, services_in(saved.cache));
    CHECK_FALSE(clip_at(found, 0, 0).offline());
}

TEST_CASE("Save As copies a file that is there but cannot be decoded", "[engine][AUD-50][PRJ-11]")
{
    Saved saved;
    const Bytes junk{'j', 'u', 'n', 'k'};
    evenflow::test::write_file(saved.media("loop.wav"), junk);
    Project opened = saved.reopen();
    TempFolder parent;
    const fs::path target = parent.path() / "Copy";

    save_project_as(opened, target);

    CHECK(evenflow::test::read_file(target / "media" / "loop.wav") == junk);
    CHECK(clip_at(opened, 0, 0).offline());
}

TEST_CASE("Collect leaves an offline clip as it is and collects the rest", "[engine][AUD-50][PRJ-12]")
{
    Saved saved;
    TempFolder elsewhere;
    const auto kept = elsewhere.write("kept.wav", float_wav_file(48000, {constant(100, 0.5f)}));
    const auto gone = elsewhere.write("gone.wav", float_wav_file(48000, {constant(100, 0.5f)}));
    (void)saved.project.import_audio_clip(saved.pads, 1, kept, false, MediaStorage::reference);
    (void)saved.project.import_audio_clip(saved.pads, 2, gone, false, MediaStorage::reference);
    save_project(saved.project);
    saved.finish_overviews();
    fs::remove(gone);
    Project opened = saved.reopen();
    REQUIRE(clip_at(opened, 1, 2).offline());
    REQUIRE(clip_at(opened, 1, 2).file == gone);

    std::size_t collected = 0;
    REQUIRE_NOTHROW(collected = opened.collect_media());

    CHECK(collected == 1);
    CHECK(clip_at(opened, 1, 1).file == fs::path("media") / "kept.wav");
    CHECK_FALSE(clip_at(opened, 1, 1).offline());
    // The offline clip still names the file where it was, and is still offline.
    CHECK(clip_at(opened, 1, 2).file == gone);
    CHECK(clip_at(opened, 1, 2).offline());
}

TEST_CASE("Relinking points every clip that names the file at the chosen one", "[engine][AUD-50]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    Project opened = saved.reopen();
    const std::string before = project_document(opened);
    TempFolder found;
    const auto replacement = found.write("loop.wav", float_wav_file(48000, {constant(96000, 0.25f)}));

    const std::size_t relinked = opened.relink_media(fs::path("media") / "loop.wav", replacement);

    CHECK(relinked == 2);
    for (const std::size_t scene : {0u, 1u}) {
        const AudioClip& clip = clip_at(opened, 0, scene);
        CHECK_FALSE(clip.offline());
        CHECK_FALSE(clip.fault.has_value());
        CHECK(clip.audio->frames() == 96000);
        // Copied into the Project, the import rule (AUD-2), under the same name.
        CHECK(clip.file == fs::path("media") / "loop.wav");
    }
    CHECK(clip_at(opened, 0, 0).audio == clip_at(opened, 0, 1).audio);
    CHECK(fs::is_regular_file(saved.media("loop.wav")));
    // Nothing but the media changed: the document is what it was.
    CHECK(project_document(opened) == before);
    CHECK(opened.offline_media().empty());
}

TEST_CASE("A relinked file is copied in or referenced where it is", "[engine][AUD-50][AUD-2][PRJ-4]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    TempFolder found;
    const auto replacement = found.write("renamed.wav", float_wav_file(48000, {constant(96000, 0.25f)}));
    const fs::path missing = fs::path("media") / "loop.wav";

    SECTION("referenced in place")
    {
        Project opened = saved.reopen();
        (void)opened.relink_media(missing, replacement, MediaStorage::reference);
        CHECK(clip_at(opened, 0, 0).file == replacement);
        CHECK_FALSE(fs::exists(saved.media("renamed.wav")));
    }
    SECTION("copied, by the name it has")
    {
        Project opened = saved.reopen();
        (void)opened.relink_media(missing, replacement, MediaStorage::copy);
        CHECK(clip_at(opened, 0, 0).file == fs::path("media") / "renamed.wav");
        CHECK(fs::is_regular_file(saved.media("renamed.wav")));
    }
    SECTION("a file already inside the Project folder is referenced where it is")
    {
        const fs::path inside = saved.folder.path() / "elsewhere" / "loop2.wav";
        fs::create_directories(inside.parent_path());
        fs::copy_file(replacement, inside);
        Project opened = saved.reopen();
        (void)opened.relink_media(missing, inside, MediaStorage::copy);
        CHECK(clip_at(opened, 0, 0).file == fs::path("elsewhere") / "loop2.wav");
        CHECK(clip_at(opened, 0, 0).file.is_relative());
        // Not copied again.
        CHECK_FALSE(fs::exists(saved.media("loop2.wav")));
        CHECK_FALSE(fs::exists(saved.media("renamed.wav")));
        // Even when asked to reference in place: it is relative, inside.
        Project other = saved.reopen();
        (void)other.relink_media(missing, inside, MediaStorage::reference);
        CHECK(clip_at(other, 0, 0).file == fs::path("elsewhere") / "loop2.wav");
    }
}

TEST_CASE("A chosen file that is not audio, or does not fit, is refused and changes nothing",
          "[engine][AUD-50]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    Project opened = saved.reopen();
    const std::string before = project_document(opened);
    const fs::path missing = fs::path("media") / "loop.wav";
    TempFolder found;

    SECTION("not audio")
    {
        const auto junk = found.write("junk.wav", Bytes{'j', 'u', 'n', 'k'});
        CHECK_THROWS_AS(opened.relink_media(missing, junk), AudioFileError);
        CHECK_FALSE(fs::exists(saved.media("junk.wav")));
    }
    SECTION("shorter than the part the clips play")
    {
        const auto short_file = found.write("short.wav", float_wav_file(48000, {constant(500, 0.1f)}));
        CHECK_THROWS_AS(opened.relink_media(missing, short_file), std::invalid_argument);
        CHECK_FALSE(fs::exists(saved.media("short.wav")));
    }
    SECTION("a file that does not exist")
    {
        CHECK_THROWS(opened.relink_media(missing, found.path() / "nothing.wav"));
    }
    SECTION("a file that no offline clip names")
    {
        const auto good = found.write("good.wav", float_wav_file(48000, {constant(96000, 0.1f)}));
        CHECK_THROWS_AS(opened.relink_media(fs::path("media") / "other.wav", good),
                        std::invalid_argument);
    }
    CHECK(clip_at(opened, 0, 0).offline());
    CHECK(clip_at(opened, 0, 1).offline());
    CHECK(project_document(opened) == before);
}

TEST_CASE("An offline clip refuses the edits that need its file", "[engine][AUD-50]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    Project opened = saved.reopen();
    const std::string before = project_document(opened);

    CHECK_THROWS_AS(opened.set_clip_region(opened.clip_at(saved.drums, 1),
        0, 100), std::invalid_argument);
    CHECK_THROWS_AS(opened.set_clip_anchors(opened.clip_at(saved.drums, 0),
        {{.sample = 0, .tick = 0}}),
                    std::invalid_argument);
    // One with no Anchors would have to be fitted to a length it cannot see.
    saved.finish_overviews();
    fs::remove(saved.media("pad.wav"));
    Project both = saved.reopen();
    CHECK_THROWS_AS(both.set_clip_stretch(both.clip_at(saved.pads, 0),
        true), std::invalid_argument);
    CHECK(project_document(both) == before);
}

TEST_CASE("Undo and redo of a relink put the clips offline and back", "[engine][AUD-50][PRJ-30]")
{
    Saved saved;
    fs::remove(saved.media("loop.wav"));
    Project opened = saved.reopen();
    const ProjectSnapshot offline = opened.snapshot();
    TempFolder found;
    const auto replacement = found.write("loop.wav", float_wav_file(48000, {constant(96000, 0.25f)}));
    (void)opened.relink_media(fs::path("media") / "loop.wav", replacement);
    const ProjectSnapshot linked = opened.snapshot(&offline);
    // Another edit after the relink.
    opened.set_clip_name(opened.clip_at(saved.drums, 0), "Renamed");
    const ProjectSnapshot edited = opened.snapshot(&linked);

    CHECK_FALSE(offline == linked);
    opened.restore(offline);
    CHECK(clip_at(opened, 0, 0).offline());
    CHECK(clip_at(opened, 0, 0).fault.has_value());
    opened.restore(linked);
    CHECK_FALSE(clip_at(opened, 0, 0).offline());
    CHECK(clip_at(opened, 0, 0).audio->frames() == 96000);
    // Undoing the edit that came after leaves the media.
    opened.restore(edited);
    opened.restore(linked);
    CHECK_FALSE(clip_at(opened, 0, 0).offline());
    CHECK(clip_at(opened, 0, 0).name == "Loop \"A\"");
}
