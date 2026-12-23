// SPDX-License-Identifier: AGPL-3.0-or-later

// Consolidate as the user has it (TED-9): in the background, and one step.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/consolidator.hpp>

#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>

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
    TrackId keys = project.add_midi_track("Keys");
    TrackId sound = project.add_audio_track("Sound");
    EditLock lock;
    ProjectEditor editor{project, engine, {}, &lock};
    GridModel grid{editor, engine};
    TimelineModel timeline{editor, engine, grid};
    TimelineEditor edits{editor, grid, timeline};
    Consolidator made{editor, engine, edits};
    OfflineRenderer renderer{engine,
                             {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};

    Rig()
    {
        const auto file = sources.write(
            "Tone.wav", float_wav_file(48'000, {std::vector<float>(96'000, 0.5F)}));
        (void)editor.edit("Set up", [&] {
            project.create_midi_clip_at(keys, 0, bar);
            project.create_midi_clip_at(keys, 2 * bar, bar);
            const TimelineClip tone = project.read_audio_clip(file, false, MediaStorage::copy);
            project.place_clip(sound, tone, 0);
            project.place_clip(sound, tone, 2 * bar);
        });
        run();
    }
    void run()
    {
        editor.poll();
        (void)renderer.render(480);
    }
    [[nodiscard]] std::size_t clips(TrackId track) const
    {
        return project.track(track).timeline.size();
    }
    [[nodiscard]] std::size_t media() const
    {
        std::size_t files = 0;
        for (const auto& entry : std::filesystem::directory_iterator(folder.path() / "media")) {
            files += entry.is_regular_file() ? 1U : 0U;
        }
        return files;
    }
    std::string finish()
    {
        std::string said;
        while (made.running()) {
            run();
            said = made.poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return said;
    }
};

} // namespace

TEST_CASE("Clips become one on each track, in one step, while everything plays", "[app][TED-9]")
{
    Rig rig;
    CHECK_FALSE(rig.made.begin().empty()); // nothing is selected
    REQUIRE(rig.engine.transport().play());
    rig.run();
    rig.edits.select_time(0, 4 * bar, 0, 1);
    const std::size_t steps = rig.editor.history().position();
    REQUIRE(rig.made.begin().empty());
    CHECK(rig.made.running());
    CHECK_FALSE(rig.made.begin().empty()); // one at a time
    CHECK(rig.clips(rig.sound) == 2);      // until it is there
    CHECK(rig.finish().empty());
    CHECK(rig.engine.transport().state().playing);
    CHECK(rig.clips(rig.keys) == 1);
    REQUIRE(rig.clips(rig.sound) == 1);
    CHECK(rig.edits.clips().size() == 2);
    const TimelineClip& clip = rig.project.track(rig.sound).timeline[0];
    CHECK(clip.position == 0);
    CHECK(clip.length == 4 * bar);
    CHECK(clip.clip.audio()->file.generic_string() == "media/Tone consolidated.wav");
    CHECK(clip.clip.audio()->audio->frames() == 8 * 48'000);
    CHECK(rig.media() == 2);

    CHECK(rig.editor.history().position() == steps + 1);
    REQUIRE(rig.editor.undo());
    CHECK(rig.clips(rig.keys) == 2);
    CHECK(rig.clips(rig.sound) == 2);
    REQUIRE(rig.editor.redo());
    CHECK(rig.clips(rig.sound) == 1);
}

TEST_CASE("Notes alone are consolidated at once, and nothing is under Lock", "[app][TED-9][UI-110]")
{
    Rig rig;
    for (const TimelineClip& clip : rig.project.track(rig.keys).timeline) {
        rig.edits.select(clip.id(), true);
    }
    rig.lock.set(true);
    CHECK(rig.made.begin() == EditLock::message);
    rig.lock.set(false);
    CHECK(rig.made.begin().empty());
    CHECK_FALSE(rig.made.running());
    REQUIRE(rig.clips(rig.keys) == 1);
    CHECK(rig.project.track(rig.keys).timeline[0].length == 3 * bar);
    CHECK(rig.clips(rig.sound) == 2);
}

TEST_CASE("An edit of the clips cancels Consolidate, another does not", "[app][TED-9]")
{
    Rig rig;
    const auto select = [&rig] { rig.edits.select_time(0, 4 * bar, 1, 1); };
    select();
    REQUIRE(rig.made.begin().empty());
    (void)rig.editor.edit("Other", [&] { rig.project.create_midi_clip_at(rig.keys, 8 * bar, bar); });
    CHECK(rig.finish().empty());
    CHECK(rig.clips(rig.sound) == 1);
    REQUIRE(rig.editor.undo());
    const std::size_t files = rig.media();

    select();
    REQUIRE(rig.made.begin().empty());
    (void)rig.editor.edit("Gain", [&] {
        rig.project.set_clip_gain_db(rig.project.track(rig.sound).timeline[0].id(), -6.0);
    });
    CHECK_FALSE(rig.finish().empty());
    CHECK(rig.clips(rig.sound) == 2);
    CHECK(rig.media() == files); // nothing is left of it

    select();
    REQUIRE(rig.made.begin().empty());
    (void)rig.editor.edit("Tempo", [&] { rig.project.set_tempo(Tempo::from_bpm(90.0)); });
    CHECK_FALSE(rig.finish().empty());
    CHECK(rig.clips(rig.sound) == 2);
}
