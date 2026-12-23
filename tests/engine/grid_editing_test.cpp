// SPDX-License-Identifier: AGPL-3.0-or-later

// Editing the Grid (GRID-6): the Project's operations on tracks, Scenes and
// clips, and what they do to clips playing at the time, rendered offline.

#include "unity_level.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::Colour;
using evenflow::engine::Engine;
using evenflow::engine::IncompatibleSlot;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::Project;
using evenflow::engine::SceneId;
using evenflow::engine::TrackId;
using evenflow::engine::TrackKind;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr double sample_rate = 48000.0;
const AudioFormat stereo{.sample_rate = sample_rate, .max_block_frames = 64, .output_channels = 2};
const auto fade_frames = static_cast<std::size_t>(std::lround(sample_rate * Engine::fade_seconds));
constexpr std::size_t silent_after = 480; // 10 ms
constexpr std::size_t before_edit = 1000;
constexpr std::size_t after_edit = 4000;
constexpr float tolerance = 1e-6f;

std::vector<float> sine(std::size_t frames, double frequency, double amplitude)
{
    std::vector<float> samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(
            amplitude * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(n) / sample_rate));
    }
    return samples;
}

// Two tracks playing: A (a sine, in Scene 0) and B (a constant level, in
// Scene 1), both launched at once, plus an unrelated clip C on A in Scene 3,
// an empty Audio Track and an empty Scene 6.
struct Playing {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId a = evenflow::test::add_unity_track(project, "A");
    TrackId b = evenflow::test::add_unity_track(project, "B");
    TrackId empty = evenflow::test::add_unity_track(project, "Empty");
    std::vector<float> tone = sine(48000, 440.0, 0.25);
    ClipId clip_a{};
    ClipId clip_b{};
    ClipId clip_c{};
    Engine engine;

    Playing()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        clip_a = import(a, 0, "a", tone);
        clip_b = import(b, 1, "b", std::vector<float>(48000, 0.5f));
        clip_c = import(a, 3, "c", std::vector<float>(480, 0.125f));
    }

    ClipId import(TrackId track, std::size_t scene, const std::string& name,
                  const std::vector<float>& samples)
    {
        const auto file = sources.write(name + ".wav", float_wav_file(48000, {samples}));
        return project.import_audio_clip(track, scene, file).id;
    }

    // Plays both clips, applies `edit`, hands the Project to the engine and
    // keeps rendering. Returns the left channel after the edit.
    std::vector<float> render_with(const std::function<void(Playing&)>& edit)
    {
        engine.update(project);
        OfflineRenderer renderer(engine, stereo);
        REQUIRE(engine.launch_clip(a, clip_a));
        REQUIRE(engine.launch_clip(b, clip_b));
        const auto before = renderer.render(before_edit);
        for (std::size_t n = 0; n < before_edit; ++n) {
            REQUIRE(std::abs(before[0][n] - (tone[n] + 0.5f)) < tolerance);
        }
        edit(*this);
        engine.update(project);
        return renderer.render(after_edit)[0];
    }
};

// Both clips go on as if nothing happened: sample-continuous, no restart.
void require_untouched(const std::function<void(Playing&)>& edit)
{
    Playing playing;
    const auto after = playing.render_with(edit);
    for (std::size_t n = 0; n < after_edit; ++n) {
        REQUIRE(std::abs(after[n] - (playing.tone[before_edit + n] + 0.5f)) < tolerance);
    }
}

// Clip A goes on untouched and B fades out, without a click, to silence.
void require_b_fades(const std::function<void(Playing&)>& edit)
{
    Playing playing;
    const auto after = playing.render_with(edit);
    float previous = 0.5f; // B's level just before the edit
    for (std::size_t n = 0; n < after_edit; ++n) {
        const float b = after[n] - playing.tone[before_edit + n];
        REQUIRE(std::abs(b - previous) <= 0.5f / static_cast<float>(fade_frames) * 1.01f + tolerance);
        if (n >= silent_after) {
            REQUIRE(std::abs(b) < tolerance);
        }
        previous = b;
    }
    CHECK(after[0] - playing.tone[before_edit] < 0.5f); // fading, not still at full level
}

} // namespace

// Editing the document

TEST_CASE("Tracks are added, renamed, coloured, duplicated, moved and deleted", "[engine][GRID-6]")
{
    TempFolder folder;
    Project project(folder.path(), 3);
    const TrackId one = evenflow::test::add_unity_track(project, "One");
    const TrackId two = evenflow::test::add_unity_track(project, "Two");
    const TrackId midi = project.add_midi_track("Notes");
    CHECK(project.track(midi).kind == TrackKind::midi);
    CHECK(project.track(midi).slots.size() == 3);

    project.rename_track(one, "Drums");
    project.set_track_colour(one, Colour{.red = 0xff, .green = 0x88, .blue = 0x00});
    CHECK(project.track(one).name == "Drums");
    CHECK(project.track(one).colour == Colour{.red = 0xff, .green = 0x88, .blue = 0x00});
    project.set_track_colour(one, std::nullopt);
    CHECK_FALSE(project.track(one).colour.has_value());

    const TrackId copy = project.duplicate_track(one);
    REQUIRE(project.tracks().size() == 4);
    CHECK(project.tracks()[1].id == copy); // right after the original
    CHECK(project.track(copy).name == "Drums copy");
    CHECK(project.track(copy).slots.size() == 3);

    // Moving keeps every id.
    project.move_track(midi, 0);
    CHECK(project.tracks()[0].id == midi);
    CHECK(project.tracks()[1].id == one);
    CHECK(project.tracks()[2].id == copy);
    CHECK(project.tracks()[3].id == two);
    project.move_track(midi, 99); // clamped
    CHECK(project.tracks()[3].id == midi);
    CHECK(project.tracks()[0].id == one);
    project.move_track(two, 0);
    CHECK(project.tracks()[0].id == two);
    CHECK(project.tracks()[1].id == one);

    project.remove_track(one);
    CHECK(project.tracks().size() == 3);
    CHECK_THROWS_AS(project.track(one), std::out_of_range);
    CHECK_THROWS_AS(project.remove_track(one), std::out_of_range);
    CHECK_THROWS_AS(project.rename_track(one, "x"), std::out_of_range);
}

TEST_CASE("Duplicating a track copies its clips under new ids, sharing the audio",
          "[engine][GRID-6]")
{
    Playing p;
    const TrackId copy = p.project.duplicate_track(p.a);
    const auto& original = p.project.track(p.a).slots;
    const auto& duplicate = p.project.track(copy).slots;
    REQUIRE(duplicate[0].clip.is_audio());
    CHECK(duplicate[0].clip->id != p.clip_a);
    CHECK(duplicate[0].clip.audio()->audio == original[0].clip.audio()->audio);
    CHECK(duplicate[0].clip->name == "a");
    CHECK(duplicate[3].clip.is_audio());
    CHECK_FALSE(duplicate[1].clip.is_audio());
    CHECK(original[0].clip->id == p.clip_a); // the original is untouched
}

TEST_CASE("Scenes are added, renamed, coloured, duplicated, moved and deleted",
          "[engine][GRID-6][GRID-12]")
{
    Playing p;
    Project& project = p.project;
    CHECK(project.scene_count() == Project::default_scene_count);
    const std::vector<SceneId> ids = [&] {
        std::vector<SceneId> found;
        for (const auto& scene : project.scenes()) {
            found.push_back(scene.id);
        }
        return found;
    }();

    project.rename_scene(2, "Chorus");
    project.set_scene_colour(2, Colour{.red = 0x00, .green = 0xff, .blue = 0x00});
    CHECK(project.scenes()[2].name == "Chorus");
    CHECK(project.scenes()[2].colour == Colour{.red = 0x00, .green = 0xff, .blue = 0x00});

    // Moving a Scene moves its row; the Scene keeps its id, and its number
    // (position) changes.
    project.move_scene(1, 4);
    CHECK(project.scenes()[4].id == ids[1]);
    CHECK(project.scenes()[1].id == ids[2]);
    CHECK(project.scenes()[1].name == "Chorus");
    CHECK_FALSE(project.track(p.b).slots[1].clip.is_audio());
    REQUIRE(project.track(p.b).slots[4].clip.is_audio());
    CHECK(project.track(p.b).slots[4].clip->id == p.clip_b);
    CHECK(project.track(p.a).slots[0].clip->id == p.clip_a); // Scene 0 stayed
    CHECK(project.track(p.a).slots[2].clip->id == p.clip_c);  // Scene 3 came up one

    project.move_scene(4, 1); // and back
    CHECK(project.scenes()[1].id == ids[1]);
    CHECK(project.track(p.b).slots[1].clip->id == p.clip_b);

    const SceneId copy = project.duplicate_scene(1);
    REQUIRE(project.scene_count() == Project::default_scene_count + 1);
    CHECK(project.scenes()[2].id == copy);
    REQUIRE(project.track(p.b).slots[2].clip.is_audio());
    CHECK(project.track(p.b).slots[2].clip->id != p.clip_b);
    CHECK(project.track(p.b).slots[1].clip->id == p.clip_b);
    CHECK(project.track(p.b).slots.size() == project.scene_count());

    const SceneId added = project.add_scene("Bridge", 0);
    CHECK(project.scenes()[0].id == added);
    CHECK(project.scenes()[0].name == "Bridge");
    CHECK(project.track(p.a).slots[1].clip->id == p.clip_a);
    CHECK(project.track(p.a).slots.size() == project.scene_count());

    project.remove_scene(2); // the old Scene 1, holding B's clip
    CHECK_FALSE(std::any_of(project.track(p.b).slots.begin(), project.track(p.b).slots.end(),
                            [&](const auto& slot) { return slot.clip.audio() && slot.clip->id == p.clip_b; }));
    CHECK_THROWS_AS(project.remove_scene(99), std::out_of_range);
    CHECK_THROWS_AS(project.rename_scene(99, "x"), std::out_of_range);
    CHECK_THROWS_AS(project.move_scene(99, 0), std::out_of_range);
}

TEST_CASE("Clips are renamed, coloured, copied, duplicated, moved and deleted",
          "[engine][GRID-6]")
{
    Playing p;
    Project& project = p.project;
    project.set_clip_name(project.clip_at(p.a, 0), "Lead");
    project.set_clip_colour(project.clip_at(p.a, 0),
        Colour{.red = 0x12, .green = 0x34, .blue = 0x56});
    CHECK(project.track(p.a).slots[0].clip->name == "Lead");
    CHECK(project.track(p.a).slots[0].clip->colour == Colour{.red = 0x12, .green = 0x34, .blue = 0x56});
    CHECK_THROWS_AS(project.set_clip_name(project.clip_at(p.a, 5),
        "x"), std::invalid_argument); // empty Slot
    CHECK_THROWS_AS(project.set_clip_name(project.clip_at(p.a, 99), "x"), std::out_of_range);

    // Copying: a new id, the same audio and settings, the source stays.
    const auto& copy = project.copy_clip(p.a, 0, p.b, 5);
    CHECK(copy.id != p.clip_a);
    CHECK(copy.name == "Lead");
    CHECK(copy.colour == Colour{.red = 0x12, .green = 0x34, .blue = 0x56});
    CHECK(copy.audio == project.track(p.a).slots[0].clip.audio()->audio);
    CHECK(project.track(p.a).slots[0].clip->id == p.clip_a);

    // Duplicating: into the next empty Slot below, which for A's Scene 0 is 1.
    CHECK(project.duplicate_clip(p.a, 0) == 1);
    CHECK(project.duplicate_clip(p.a, 0) == 2);
    CHECK(project.duplicate_clip(p.a, 0) == 4); // 3 is taken
    CHECK(project.duplicate_clip(p.a, 3) == 5);
    CHECK(project.duplicate_clip(p.a, 0) == 6);
    CHECK(project.duplicate_clip(p.a, 0) == 7);
    CHECK_FALSE(project.duplicate_clip(p.a, 0).has_value()); // the track is full
    CHECK_FALSE(project.duplicate_clip(p.a, 7).has_value());

    // Moving: the same clip, with its id, in a new Slot.
    project.move_clip(p.b, 1, p.empty, 2);
    CHECK_FALSE(project.track(p.b).slots[1].clip.is_audio());
    CHECK(project.track(p.empty).slots[2].clip->id == p.clip_b);
    project.move_clip(p.empty, 2, p.empty, 2); // onto itself: nothing
    CHECK(project.track(p.empty).slots[2].clip->id == p.clip_b);
    // Onto a filled Slot it replaces the clip there.
    project.move_clip(p.empty, 2, p.a, 0);
    CHECK(project.track(p.a).slots[0].clip->id == p.clip_b);
    CHECK_THROWS_AS(project.move_clip(p.empty, 2, p.a, 0), std::invalid_argument);
    CHECK_THROWS_AS(project.copy_clip(p.empty, 2, p.a, 0), std::invalid_argument);

    project.remove_clip(p.a, 0);
    CHECK_FALSE(project.track(p.a).slots[0].clip.is_audio());
}

TEST_CASE("An audio clip is refused on a MIDI Track, and the Project is left as it was",
          "[engine][GRID-1][GRID-6]")
{
    Playing p;
    const TrackId midi = p.project.add_midi_track("Notes");
    CHECK(evenflow::engine::accepts_audio_clips(TrackKind::audio));
    CHECK_FALSE(evenflow::engine::accepts_audio_clips(TrackKind::midi));

    CHECK_THROWS_AS(p.project.move_clip(p.a, 0, midi, 0), IncompatibleSlot);
    CHECK_THROWS_AS(p.project.copy_clip(p.a, 0, midi, 0), IncompatibleSlot);
    const auto file = p.sources.write("x.wav", float_wav_file(48000, {std::vector<float>(10, 0.1f)}));
    CHECK_THROWS_AS(p.project.import_audio_clip(midi, 0, file), IncompatibleSlot);

    CHECK(p.project.track(p.a).slots[0].clip->id == p.clip_a);
    CHECK_FALSE(p.project.track(midi).slots[0].clip.is_audio());
    // Nothing was copied into the Project folder either.
    CHECK_FALSE(std::filesystem::exists(p.folder.path() / "media" / "x.wav"));
}

// Editing while clips play

TEST_CASE("Edits that touch neither playing clip leave both sample-continuous",
          "[engine][GRID-6][RT-2]")
{
    using Edit = std::function<void(Playing&)>;
    const std::vector<std::pair<std::string, Edit>> edits = {
        {"add a track", [](Playing& p) { (void)p.project.add_audio_track("New"); }},
        {"add a MIDI Track", [](Playing& p) { (void)p.project.add_midi_track("Notes"); }},
        {"add a Scene on top", [](Playing& p) { (void)p.project.add_scene("New", 0); }},
        {"delete an empty Scene", [](Playing& p) { p.project.remove_scene(6); }},
        {"delete an empty track", [](Playing& p) { p.project.remove_track(p.empty); }},
        {"delete an unrelated clip", [](Playing& p) { p.project.remove_clip(p.a, 3); }},
        {"rename and colour everything",
         [](Playing& p) {
             p.project.rename_track(p.a, "x");
             p.project.set_track_colour(p.b, Colour{.red = 0x11, .green = 0x22, .blue = 0x33});
             p.project.rename_scene(0, "x");
             p.project.set_scene_colour(1, Colour{.red = 0x11, .green = 0x22, .blue = 0x33});
             p.project.set_clip_name(p.project.clip_at(p.a, 0), "x");
             p.project.set_clip_colour(p.project.clip_at(p.b, 1),
                 Colour{.red = 0x11, .green = 0x22, .blue = 0x33});
         }},
        {"duplicate the playing tracks",
         [](Playing& p) {
             (void)p.project.duplicate_track(p.a);
             (void)p.project.duplicate_track(p.b);
         }},
        {"duplicate the playing clips' Scenes",
         [](Playing& p) {
             (void)p.project.duplicate_scene(1);
             (void)p.project.duplicate_scene(0);
         }},
        {"duplicate and copy the playing clips",
         [](Playing& p) {
             (void)p.project.duplicate_clip(p.a, 0);
             (void)p.project.copy_clip(p.b, 1, p.empty, 4);
         }},
        {"reorder tracks",
         [](Playing& p) {
             p.project.move_track(p.b, 0);
             p.project.move_track(p.a, 2);
         }},
        {"reorder Scenes",
         [](Playing& p) {
             p.project.move_scene(0, 5);
             p.project.move_scene(1, 0);
         }},
        {"move a playing clip to another Slot of its track",
         [](Playing& p) {
             p.project.move_clip(p.b, 1, p.b, 6);
             p.project.move_clip(p.a, 0, p.a, 2);
         }},
    };
    for (const auto& [name, edit] : edits) {
        DYNAMIC_SECTION(name)
        {
            require_untouched(edit);
        }
    }
}

TEST_CASE("Removing a playing clip fades it out while the other goes on", "[engine][GRID-6][RT-2]")
{
    using Edit = std::function<void(Playing&)>;
    const std::vector<std::pair<std::string, Edit>> edits = {
        {"delete its clip", [](Playing& p) { p.project.remove_clip(p.b, 1); }},
        {"delete its track", [](Playing& p) { p.project.remove_track(p.b); }},
        {"delete its Scene", [](Playing& p) { p.project.remove_scene(1); }},
        {"move it to another track",
         [](Playing& p) { p.project.move_clip(p.b, 1, p.empty, 1); }},
        {"replace it by moving another clip onto it",
         [](Playing& p) { p.project.move_clip(p.a, 3, p.b, 1); }},
        {"replace it by copying another clip onto it",
         [](Playing& p) { (void)p.project.copy_clip(p.a, 3, p.b, 1); }},
    };
    for (const auto& [name, edit] : edits) {
        DYNAMIC_SECTION(name)
        {
            require_b_fades(edit);
        }
    }
}

TEST_CASE("A track's id keeps its pending launch and playback through a reorder",
          "[engine][GRID-5][GRID-6]")
{
    Playing p;
    p.project.set_launch_quantization(LaunchQuantization{.grid = evenflow::engine::QuantizationGrid::one_bar});
    p.engine.update(p.project);
    OfflineRenderer renderer(p.engine, stereo);
    REQUIRE(p.engine.transport().play());
    (void)renderer.render(100);
    // 120 BPM in 4/4: a bar is 96000 frames.
    REQUIRE(p.engine.launch_clip(p.b, p.clip_b));
    (void)renderer.render(64);
    REQUIRE(p.engine.playback(p.b).pending == p.clip_b);

    p.project.move_track(p.b, 0);
    p.project.move_scene(1, 5);
    p.project.rename_track(p.b, "Moved");
    p.engine.update(p.project);
    (void)renderer.render(64);
    CHECK(p.engine.playback(p.b).pending == p.clip_b);

    const auto quiet = renderer.render(96000 - 100 - 128 - 1);
    CHECK(std::all_of(quiet[0].begin(), quiet[0].end(), [](float s) { return s == 0.0f; }));
    const auto started = renderer.render(2);
    CHECK(started[0][0] == 0.0f);
    CHECK(started[0][1] == 0.5f); // the first sample at or after the bar line
    CHECK(p.engine.playback(p.b).clip == p.clip_b);
}

TEST_CASE("Duplicating a soloed track does not solo the copy", "[engine][GRID-6][MIX-4]")
{
    TempFolder folder;
    Project project{folder.path()};
    const TrackId soloed = project.add_audio_track("Soloed");
    (void)project.add_audio_track("Other");
    project.set_track_volume(soloed, -6.0);
    project.set_track_solo(soloed, true);

    const TrackId copy = project.duplicate_track(soloed);
    // Solo stays exclusive (MIX-4): only the original is soloed. The rest of
    // the strip comes with the copy.
    CHECK(project.track(soloed).mixer.solo);
    CHECK_FALSE(project.track(copy).mixer.solo);
    CHECK(project.track(copy).mixer.volume_db == -6.0);
}

TEST_CASE("A clip is found by its id wherever it is, and edited there", "[engine][GRID-6]")
{
    TempFolder folder;
    Project project{folder.path()};
    const TrackId a = project.add_midi_track("A");
    const TrackId b = project.add_midi_track("B");
    const ClipId clip = project.create_midi_clip(a, 1).id;
    CHECK(project.clip_at(a, 1) == clip);
    const auto before = project.find_clip(clip);
    REQUIRE(before);
    CHECK(before->track == a);
    CHECK(before->scene == 1);
    CHECK(before->audio == nullptr);
    CHECK(before->id() == clip);

    project.move_clip(a, 1, b, 2);
    project.set_clip_name(clip, "Riff");
    project.add_midi_note(clip, {.pitch = 60, .start = 0, .length = 100, .velocity = 90});
    const auto after = project.find_clip(clip);
    REQUIRE(after);
    CHECK(after->track == b);
    CHECK(after->scene == 2);
    CHECK(after->midi->name == "Riff");
    CHECK(after->midi->notes.size() == 1);

    CHECK_THROWS_AS((void)project.clip_at(a, 1), std::invalid_argument);
    CHECK_THROWS_AS((void)project.clip_at(a, 99), std::out_of_range);
    CHECK_THROWS_AS(project.set_clip_gain_db(clip, 0.0), std::invalid_argument); // no audio
    project.remove_clip(b, 2);
    CHECK_FALSE(project.find_clip(clip));
    CHECK_THROWS_AS(project.set_clip_name(clip, "Gone"), std::out_of_range);
}
