// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/midi_bytes.hpp"
#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"

#include <evenflow/app/timeline_editor.hpp>
#include <evenflow/app/undo_history.hpp>

#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::copy_to_timeline;
using evenflow::test::TempFolder;
using Grip = TimelineEditor::Grip;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;
// A beat is 24 points wide, so the finest lines are eighths.
constexpr timeline_layout::Sight sight{.first = 0.0, .zoom = 24.0};
constexpr Tick eighth = quarter / 2;

// Rows: Keys, Sound (audio), Bass.
struct Rig {
    TempFolder folder;
    Project project{folder.path(), 4};
    Engine engine;
    TrackId keys = project.add_midi_track("Keys");
    TrackId sound = project.add_audio_track("Sound");
    TrackId bass = project.add_midi_track("Bass");
    ProjectEditor editor{project, engine};
    GridModel grid{editor, engine};
    TimelineModel timeline{editor, engine, grid};
    TimelineEditor edits{editor, grid, timeline};
    OfflineRenderer renderer{engine,
                             {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};
    ClipId phrase = make_phrase();

    ClipId make_phrase()
    {
        const ClipId clip = project.create_midi_clip(keys, 0).id;
        project.set_midi_clip_length(clip, 2 * bar);
        project.set_midi_clip_loop(clip, false);
        return clip;
    }
    // A step of its own, so that what is undone is only what came after.
    ClipId put(TrackId track, Tick at)
    {
        ClipId clip;
        (void)editor.edit("Put", [&] { clip = copy_to_timeline(project, phrase, track, at); });
        return clip;
    }
    void ready()
    {
        engine.update(project);
        (void)renderer.render(480);
    }
    void go_to(Tick tick)
    {
        timeline.locate(tick);
        (void)renderer.render(480);
    }
    [[nodiscard]] std::vector<std::pair<Tick, Tick>> on(TrackId track) const
    {
        std::vector<std::pair<Tick, Tick>> spans;
        for (const TimelineClip& clip : project.track(track).timeline) {
            spans.emplace_back(clip.position, clip.end(project.tempo()));
        }
        return spans;
    }
};
using Spans = std::vector<std::pair<Tick, Tick>>;

} // namespace

TEST_CASE("Clips are selected one by one, up to one, and within a span", "[app][TED-1]")
{
    Rig rig;
    const ClipId a = rig.put(rig.keys, 0);
    const ClipId b = rig.put(rig.keys, 4 * bar);
    const ClipId c = rig.put(rig.bass, 2 * bar);
    const ClipId d = rig.put(rig.bass, 8 * bar);
    rig.ready();
    TimelineEditor& edits = rig.edits;
    CHECK_FALSE(edits.anything_selected());
    edits.select(a);
    edits.select(c, true);
    CHECK(edits.clips() == std::vector{a, c});
    edits.select(a, true);
    CHECK(edits.clips() == std::vector{c});
    edits.select(a);
    edits.select_up_to(c);
    CHECK(edits.clips().size() == 2);
    edits.select_up_to(d);
    CHECK(edits.clips().size() == 4);

    edits.select_within(bar, 3 * bar, 2, 0, false);
    CHECK(edits.clips() == std::vector{a, c});
    edits.select_within(4 * bar, 5 * bar, 0, 0, true);
    CHECK(edits.clips() == std::vector{a, c, b});

    // A time selection is instead of those.
    edits.select_time(3 * bar, bar, 1, 2);
    CHECK(edits.clips().empty());
    REQUIRE(edits.time().has_value());
    CHECK(*edits.time()
          == TimelineEditor::TimeSelection{bar, 3 * bar, {rig.sound, rig.bass}});
    edits.select_time(bar, bar, 0, 2);
    CHECK_FALSE(edits.time().has_value());

    // One that goes is no longer selected.
    edits.select(b);
    CHECK(edits.remove().empty());
    CHECK_FALSE(edits.anything_selected());
}

TEST_CASE("All clips of the Timeline are selected, and the one that was shown stays so",
          "[app][UI-174][UI-20]")
{
    Rig rig;
    CHECK_FALSE(rig.edits.select_all());
    const ClipId a = rig.put(rig.keys, 0);
    const ClipId b = rig.put(rig.bass, 2 * bar);
    rig.ready();
    rig.edits.select(a);
    CHECK(rig.edits.select_all());
    CHECK(rig.edits.clips() == std::vector{b, a});
    CHECK(rig.grid.selected_clip() == a);
    CHECK(rig.grid.selected_clip_ids().size() == 2);
    const auto range = rig.edits.selected_range();
    REQUIRE(range);
    CHECK(range->start == 0);
    CHECK(range->end == 4 * bar);
}

TEST_CASE("A move keeps the offset from the grid, and is drawn to edges", "[app][TED-2][TED-3]")
{
    Rig rig;
    const ClipId a = rig.put(rig.keys, bar + 100);
    (void)rig.put(rig.keys, 6 * bar + 777);
    rig.ready();
    TimelineEditor& edits = rig.edits;
    CHECK(edits.step(sight) == eighth);

    edits.begin_drag(a, Grip::move, 2 * bar);
    edits.drag(2 * bar + quarter + 900, 0, false, false, sight);
    REQUIRE(edits.ghosts().size() == 1);
    CHECK(edits.ghosts()[0].start == bar + quarter + 100);
    // Nothing is edited before the end.
    CHECK(rig.on(rig.keys)[0].first == bar + 100);
    // Its end near the start of the other.
    edits.drag(2 * bar + (3 * bar + 600), 0, false, false, sight);
    CHECK(edits.ghosts()[0].end == 6 * bar + 777);
    edits.drag(2 * bar + 1'234, 0, false, true, sight);
    CHECK(edits.ghosts()[0].start == bar + 100 + 1'234);
    CHECK(edits.finish_drag().empty());
    CHECK(rig.on(rig.keys)[0].first == bar + 1'334);
    REQUIRE(rig.editor.undo());
    CHECK(rig.on(rig.keys)[0].first == bar + 100);

    // Steps can be chosen, with triplets among them.
    const auto steps = edits.steps();
    CHECK(steps.front() == std::pair(8 * bar, std::string("8 bars")));
    CHECK(steps.back() == std::pair(quarter / 16 * 2 / 3, std::string("1/64 T")));
    edits.set_step(3); // a bar
    edits.begin_drag(a, Grip::move, 0);
    edits.drag(3 * quarter, 0, false, false, sight);
    CHECK(edits.ghosts()[0].start == 2 * bar + 100);
    edits.cancel_drag();
    CHECK(edits.ghosts().empty());
    CHECK(rig.on(rig.keys)[0].first == bar + 100);
    CHECK(rig.editor.history().can_redo()); // nothing was edited since
}

TEST_CASE("Clips are dragged together to tracks of their kind, or copied", "[app][TED-3][TED-4]")
{
    Rig rig;
    const ClipId a = rig.put(rig.keys, bar);
    const ClipId b = rig.put(rig.keys, 4 * bar);
    rig.ready();
    TimelineEditor& edits = rig.edits;
    edits.select(a);
    edits.select(b, true);
    edits.begin_drag(b, Grip::move, 4 * bar);
    // A row down is audio, two are notes.
    edits.drag(5 * bar, 1, false, false, sight);
    CHECK(edits.ghosts()[0].track == rig.keys);
    edits.drag(5 * bar, 2, true, false, sight);
    CHECK(edits.finish_drag().empty());
    CHECK(rig.on(rig.keys) == Spans{{bar, 3 * bar}, {4 * bar, 6 * bar}});
    CHECK(rig.on(rig.bass) == Spans{{2 * bar, 4 * bar}, {5 * bar, 7 * bar}});
    CHECK(edits.clips().size() == 2);
    CHECK_FALSE(edits.is_selected(a)); // the copies are

    // None before the start, and all keep their distance.
    edits.begin_drag(edits.clips().front(), Grip::move, 5 * bar);
    edits.drag(0, 0, false, false, sight);
    CHECK(edits.finish_drag().empty());
    CHECK(rig.on(rig.bass) == Spans{{0, 2 * bar}, {3 * bar, 5 * bar}});

    // With the keys: a step, and over the audio track to the next of notes.
    CHECK(edits.move_by(2, 0, sight).empty());
    CHECK(rig.on(rig.bass).front().first == quarter);
    CHECK(edits.move_by(0, -1, sight).empty());
    CHECK(rig.on(rig.bass).empty());
    CHECK(rig.on(rig.keys)
          == Spans{{quarter, 2 * bar + quarter}, {2 * bar + quarter, 3 * bar},
                   {3 * bar + quarter, 5 * bar + quarter}, {5 * bar + quarter, 6 * bar}});
}

TEST_CASE("Edges are dragged to the lines, no further than there are notes", "[app][TED-5][TED-6]")
{
    Rig rig;
    const ClipId a = rig.put(rig.keys, bar + 100);
    rig.ready();
    TimelineEditor& edits = rig.edits;
    edits.begin_drag(a, Grip::start, bar + 100);
    edits.drag(bar + quarter, 0, false, false, sight);
    CHECK(edits.ghosts()[0].start == bar + quarter);
    CHECK(edits.finish_drag().empty());
    CHECK(rig.on(rig.keys) == Spans{{bar + quarter, 3 * bar + 100}});
    edits.begin_drag(a, Grip::end, 3 * bar);
    edits.drag(9 * bar, 0, false, false, sight);
    CHECK(edits.ghosts()[0].end == 3 * bar + 100);
    edits.drag(2 * bar, 0, false, false, sight);
    CHECK(edits.finish_drag().empty());
    CHECK(rig.on(rig.keys) == Spans{{bar + quarter, 2 * bar}});

    edits.begin_drag(a, Grip::slip, bar);
    edits.drag(bar + eighth + 10, 0, false, false, sight);
    CHECK(edits.ghosts()[0].slid == eighth);
    CHECK(edits.finish_drag().empty());
    CHECK(rig.on(rig.keys) == Spans{{bar + quarter, 2 * bar}});
    CHECK(rig.project.find_clip(a)->midi->start == quarter - 100 - eighth);

    // By steps, as the keys do.
    CHECK(edits.change_by(Grip::end, -1, sight).empty());
    CHECK(rig.on(rig.keys) == Spans{{bar + quarter, 2 * bar - eighth}});
    CHECK(edits.change_by(Grip::slip, -1, sight).empty());
    CHECK(rig.project.find_clip(a)->midi->start == quarter - 100);
}

TEST_CASE("Clips are split at the position, or at the ends of a time selection", "[app][TED-7]")
{
    Rig rig;
    const ClipId a = rig.put(rig.keys, 0);
    (void)rig.put(rig.bass, 0);
    rig.ready();
    TimelineEditor& edits = rig.edits;
    CHECK(edits.split() == "Select the clips to split first.");
    edits.select(a);
    rig.go_to(3 * bar);
    CHECK(edits.split() == "No selected clip is at the position.");
    rig.go_to(bar);
    CHECK(edits.split().empty());
    CHECK(rig.on(rig.keys) == Spans{{0, bar}, {bar, 2 * bar}});
    CHECK(rig.on(rig.bass).size() == 1);

    edits.select_time(quarter, 3 * quarter, 0, 2);
    CHECK(edits.split().empty());
    CHECK(rig.on(rig.keys)
          == Spans{{0, quarter}, {quarter, 3 * quarter}, {3 * quarter, bar}, {bar, 2 * bar}});
    CHECK(rig.on(rig.bass) == Spans{{0, quarter}, {quarter, 3 * quarter}, {3 * quarter, 2 * bar}});
    REQUIRE(rig.editor.undo());
    CHECK(rig.on(rig.bass).size() == 1);
}

TEST_CASE("Clips and parts of them are cut, copied, pasted and duplicated", "[app][TED-15]")
{
    Rig rig;
    const ClipId a = rig.put(rig.keys, bar);
    const ClipId b = rig.put(rig.bass, 2 * bar);
    rig.ready();
    TimelineEditor& edits = rig.edits;
    edits.select(a);
    edits.select(b, true);
    const CopiedClips both = edits.copied();
    CHECK(both.count() == 2);

    rig.go_to(8 * bar);
    rig.grid.clear_selection();
    CHECK(edits.paste(both) == "Select the track to paste onto first.");
    rig.grid.select_track(*rig.grid.track_position(rig.keys));
    CHECK(edits.paste(both).empty());
    CHECK(rig.on(rig.keys).back() == std::pair(8 * bar, 10 * bar));
    CHECK(rig.on(rig.bass).back() == std::pair(9 * bar, 11 * bar));
    CHECK(edits.clips().size() == 2);
    // From the lowest track on there is one of notes, for two.
    rig.go_to(20 * bar);
    rig.grid.select_track(*rig.grid.track_position(rig.sound));
    CHECK(edits.paste(both) == "1 clip was left out: there is no track of the kind below.");
    CHECK(rig.on(rig.bass).back() == std::pair(20 * bar, 22 * bar));

    // Right after the original.
    edits.select(a);
    CHECK(edits.duplicate().empty());
    CHECK(rig.on(rig.keys)[1] == std::pair(3 * bar, 5 * bar));
    CHECK_FALSE(edits.is_selected(a));

    // Of a time selection, the parts in it.
    edits.select_time(bar + quarter, 2 * bar + quarter, 0, 2);
    const CopiedClips parts = edits.copied();
    REQUIRE(parts.rows.size() == 2);
    CHECK(parts.rows[0].clips[0].position == 0);
    CHECK(parts.rows[1].clips[0].position == 3 * quarter);
    CHECK(edits.remove("Cut").empty());
    CHECK(rig.on(rig.keys)[0] == std::pair(bar, bar + quarter));
    CHECK(rig.on(rig.keys)[1] == std::pair(2 * bar + quarter, 3 * bar));
    CHECK(rig.on(rig.bass)[0] == std::pair(2 * bar + quarter, 4 * bar));
}

TEST_CASE("Random edits of the Timeline are undone and redone, and saved as they are",
          "[app][TEST-14]")
{
    Rig rig;
    (void)rig.put(rig.keys, 0);
    (void)rig.put(rig.keys, 3 * bar);
    (void)rig.put(rig.bass, bar);
    rig.ready();
    std::minstd_rand random(11);
    const auto pick = [&random](int most) { return static_cast<int>(random() % static_cast<unsigned>(most)); };
    TimelineEditor& edits = rig.edits;
    std::vector<std::string> documents{project_document(rig.project)};
    CopiedClips kept;
    for (int step = 0; step < 150; ++step) {
        std::vector<ClipId> all;
        for (const TrackId track : {rig.keys, rig.bass}) {
            for (const TimelineClip& clip : rig.project.track(track).timeline) {
                all.push_back(clip.id());
            }
        }
        if (all.empty()) {
            rig.grid.select_track(*rig.grid.track_position(rig.keys));
            (void)edits.paste(kept);
        } else {
            const ClipId clip = all[static_cast<std::size_t>(pick(static_cast<int>(all.size())))];
            rig.grid.select_track(*rig.grid.track_position(rig.keys));
            if (pick(3) == 0) {
                edits.select_time(pick(40) * eighth, pick(80) * eighth, 0, 2);
            } else {
                edits.select(clip);
            }
            rig.go_to(pick(12 * static_cast<int>(bar)));
            switch (pick(7)) {
            case 0: (void)edits.split(); break;
            case 1: (void)edits.duplicate(); break;
            case 2: (void)edits.paste(kept); break;
            case 3:
                if (const CopiedClips now = edits.copied(); !now.rows.empty()) {
                    kept = now;
                }
                (void)edits.remove();
                break;
            default:
                edits.begin_drag(clip, static_cast<Grip>(pick(4)), 4 * bar);
                edits.drag(pick(8 * static_cast<int>(bar)), pick(5) - 2, pick(3) == 0, pick(2) == 0,
                           sight);
                (void)edits.finish_drag();
                break;
            }
        }
        const std::string now = project_document(rig.project);
        if (now != documents.back()) {
            documents.push_back(now);
        }
        for (const Track& track : rig.project.tracks()) {
            for (std::size_t n = 0; n + 1 < track.timeline.size(); ++n) {
                REQUIRE(track.timeline[n].end(rig.project.tempo())
                        <= track.timeline[n + 1].position);
            }
        }
    }
    CHECK(documents.size() > 60);
    save_project(rig.project);
    CHECK(project_document(open_project(rig.folder.path())) == documents.back());

    // All the way back, and forward again.
    std::vector<std::string> back{documents.back()};
    while (back.back() != documents.front()) {
        REQUIRE(rig.editor.undo());
        if (const std::string now = project_document(rig.project); now != back.back()) {
            back.push_back(now);
        }
    }
    std::ranges::reverse(back);
    CHECK(back == documents);
    while (rig.editor.history().can_redo()) {
        REQUIRE(rig.editor.redo());
    }
    CHECK(project_document(rig.project) == documents.back());
}

TEST_CASE("Clips are cropped to a time selection, and time is inserted and removed",
          "[app][TED-8][TED-16]")
{
    Rig rig;
    (void)rig.put(rig.keys, 0);
    (void)rig.put(rig.keys, 3 * bar);
    (void)rig.put(rig.bass, bar);
    rig.ready();
    TimelineEditor& edits = rig.edits;
    CHECK(edits.crop() == "Select time over the clips to crop first.");
    CHECK(edits.insert_time() == "Select as much time as to insert first.");
    CHECK(edits.remove_time() == "Select the time to remove first.");

    edits.select_time(bar, 2 * bar, 0, 2);
    CHECK(edits.crop().empty());
    CHECK(rig.on(rig.keys) == Spans{{bar, 2 * bar}, {3 * bar, 5 * bar}});
    CHECK(rig.on(rig.bass) == Spans{{bar, 2 * bar}});
    REQUIRE(rig.editor.undo());

    // On all tracks, whichever are selected.
    edits.select_time(bar, 2 * bar, 0, 0);
    CHECK(edits.insert_time().empty());
    CHECK(rig.on(rig.keys) == Spans{{0, bar}, {2 * bar, 3 * bar}, {4 * bar, 6 * bar}});
    CHECK(rig.on(rig.bass) == Spans{{2 * bar, 4 * bar}});
    CHECK(edits.time().has_value()); // the empty time
    CHECK(edits.remove_time().empty());
    CHECK_FALSE(edits.time().has_value());
    CHECK(rig.on(rig.keys) == Spans{{0, bar}, {bar, 2 * bar}, {3 * bar, 5 * bar}});
    CHECK(rig.on(rig.bass) == Spans{{bar, 3 * bar}});
}

TEST_CASE("Files go onto tracks of their kind, and on new ones where there are none",
          "[app][TED-18]")
{
    Rig rig;
    rig.ready();
    TempFolder sources;
    const auto tone = sources.write(
        "Tone.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(96'000, 0.5F)}));
    const auto hum = sources.write(
        "Hum.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(48'000, 0.25F)}));
    evenflow::test::MidiTrackBytes notes;
    notes.note_on(0, 0, 60, 100).note_off(480, 0, 60).end();
    const auto tune =
        sources.write("Tune.mid", evenflow::test::midi_file_bytes(1, 480, {notes, notes}));
    const auto broken = sources.write("Broken.wav", std::vector<std::uint8_t>{1, 2, 3});
    TimelineEditor& edits = rig.edits;

    const std::vector<std::filesystem::path> files{tone, broken, tune, hum};
    const std::string said = edits.import(files, rig.keys, 2 * bar);
    CHECK(said.find("Broken") != std::string::npos);
    // Tone on Sound, the first of the tune on Bass, and new tracks for the others.
    CHECK(rig.on(rig.keys).empty());
    CHECK(rig.on(rig.sound) == Spans{{2 * bar, 3 * bar}});
    CHECK(rig.on(rig.bass) == Spans{{2 * bar, 3 * bar}});
    REQUIRE(rig.project.tracks().size() == 5);
    CHECK(rig.project.tracks()[3].name == "Tune 2");
    CHECK(rig.project.tracks()[4].name == "Hum");
    CHECK(edits.clips().size() == 4);
    REQUIRE(rig.editor.undo());
    CHECK(rig.project.tracks().size() == 3);
    CHECK(rig.on(rig.bass).empty());
}

TEST_CASE("A new clip is a bar long, fills a gap, or is as long as the time selected",
          "[app][TED-18]")
{
    Rig rig;
    (void)rig.put(rig.keys, 0);
    (void)rig.put(rig.keys, 2 * bar + 3 * quarter);
    rig.ready();
    TimelineEditor& edits = rig.edits;
    CHECK(edits.add_clip(rig.keys, 2 * bar + quarter + 5, std::nullopt, sight).empty());
    CHECK(rig.on(rig.keys)[1] == std::pair(2 * bar + quarter, 2 * bar + 3 * quarter));
    CHECK(edits.clips().size() == 1);
    CHECK(edits.add_clip(rig.bass, bar + 7, std::nullopt, sight).empty());
    CHECK(rig.on(rig.bass) == Spans{{bar, 2 * bar}});
    edits.select_time(4 * bar, 7 * bar, 2, 2);
    const auto span = edits.time();
    CHECK(edits.add_clip(rig.bass, 5 * bar, span, sight).empty());
    CHECK(rig.on(rig.bass)[1] == std::pair(4 * bar, 7 * bar));
    CHECK(edits.add_clip(rig.sound, 0, std::nullopt, sight).empty());
    CHECK(rig.on(rig.sound).empty());
}

TEST_CASE("Clips are pasted from Slots to the Timeline and back", "[app][TED-19]")
{
    Rig rig;
    rig.ready();
    TimelineEditor& edits = rig.edits;
    const CopiedClips phrase = rig.grid.copied(*rig.grid.track_position(rig.keys), 0);
    REQUIRE(phrase.count() == 1);
    CHECK(rig.grid.copied(*rig.grid.track_position(rig.keys), 1).count() == 0);
    const auto landings = edits.landings(phrase, rig.sound, 4 * bar);
    REQUIRE(landings.size() == 1);
    CHECK(landings[0].track == rig.bass);
    CHECK(landings[0].start == 4 * bar);
    CHECK(landings[0].end == 6 * bar);
    CHECK(edits.put(phrase, rig.sound, 4 * bar).empty());
    CHECK(rig.on(rig.bass) == Spans{{4 * bar, 6 * bar}});

    // Two of one track go into Slots one below the other, past the last Scene.
    (void)rig.put(rig.bass, 8 * bar);
    edits.select_within(0, 20 * bar, 2, 2, false);
    const CopiedClips both = edits.copied();
    CHECK(rig.grid.paste_clips(both) == "Select the Slot to paste into first.");
    rig.grid.select_slot(*rig.grid.track_position(rig.bass), 3);
    CHECK(rig.grid.paste_clips(both).empty());
    CHECK(rig.project.scene_count() == 5);
    CHECK(rig.grid.slot(*rig.grid.track_position(rig.bass), 3).filled);
    CHECK(rig.grid.slot(*rig.grid.track_position(rig.bass), 4).filled);

    const CopiedClips audio{.rows = {{.midi = false, .clips = {TimelineClip{}}}}};
    rig.grid.select_slot(*rig.grid.track_position(rig.bass), 0);
    CHECK(rig.grid.paste_clips(audio)
          == "1 clip was left out: there is no track of the kind below.");
}

TEST_CASE("Fades are dragged at the ends of an audio clip", "[app][TED-11]")
{
    Rig rig;
    TempFolder sources;
    const auto file = sources.write(
        "Tone.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(192'000, 0.5F)}));
    TimelineEditor& edits = rig.edits;
    CHECK(edits.import({file}, rig.sound, 2 * bar).empty());
    REQUIRE(rig.on(rig.sound) == Spans{{2 * bar, 4 * bar}});
    const ClipId tone = rig.project.track(rig.sound).timeline.front().id();
    const auto clip = [&]() -> const TimelineClip& {
        return rig.project.track(rig.sound).timeline.front();
    };
    const auto drag = [&](bool at_end, Tick to, bool free = false) {
        edits.begin_fade(tone, at_end);
        REQUIRE(edits.held_fade());
        edits.drag_fade(to, free, sight);
        CHECK(edits.finish_fade().empty());
        CHECK_FALSE(edits.held_fade());
    };
    drag(false, 3 * bar + 100); // to the line
    CHECK(clip().fade_in.length == bar);
    drag(false, 3 * bar + 100, true);
    CHECK(clip().fade_in.length == bar + 100);
    REQUIRE(rig.editor.undo());
    drag(true, 0); // no further than the other
    CHECK(clip().fade_out.length == bar);
    drag(true, 9 * bar);
    CHECK(clip().fade_out.length == 0);

    // What is not let go of changes nothing.
    edits.begin_fade(tone, false);
    edits.drag_fade(2 * bar, false, sight);
    CHECK(edits.held_fade()->ticks == 0.0);
    edits.cancel_fade();
    CHECK(clip().fade_in.length == bar);

    // MIDI clips have none.
    edits.begin_fade(rig.put(rig.keys, 0), false);
    CHECK_FALSE(edits.held_fade());

    // One that is not stretched has them in frames: half a bar is a second.
    rig.project.set_clip_stretch(tone, false);
    rig.project.set_clip_fade_in(tone, {});
    drag(false, 2 * bar + bar / 2);
    CHECK(clip().fade_in.length == 48'000);
    const auto shown = rig.timeline.clips(1, 0, 9 * bar);
    REQUIRE(shown.size() == 1);
    CHECK(std::abs(shown.front().fade_in.ticks - static_cast<double>(bar) / 2) < 2.0);
}

TEST_CASE("Audio clips that touch are crossfaded, and that taken away", "[app][TED-13][TED-14]")
{
    Rig rig;
    TempFolder sources;
    const auto file = sources.write(
        "Tone.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(192'000, 0.5F)}));
    TimelineEditor& edits = rig.edits;
    CHECK(edits.import({file}, rig.sound, 0).empty());
    CHECK_FALSE(edits.crossfade().empty()); // nothing touches it
    const ClipId first = edits.clips().front();
    const auto second = rig.project.split_clip(first, bar);
    REQUIRE(second);
    CHECK(edits.crossfade().empty()); // with the next
    const auto crossfade = [&] { return rig.project.track(rig.sound).timeline.front().crossfade; };
    REQUIRE(crossfade());
    CHECK(crossfade()->length == quarter);
    const auto shown = rig.timeline.clips(1, 0, 9 * bar);
    REQUIRE(shown.size() == 2);
    REQUIRE(shown[0].crossfade_out);
    CHECK(shown[0].crossfade_out->reach == quarter / 2);
    CHECK(shown[1].crossfade_in == shown[0].crossfade_out);
    CHECK_FALSE(shown[1].crossfade_out);
    edits.select(*second, true);
    CHECK(edits.crossfade().empty());
    CHECK_FALSE(crossfade());
    REQUIRE(rig.editor.undo());
    CHECK(crossfade());
}

TEST_CASE("The selected audio clips are reversed, and turned back", "[app][TED-10]")
{
    Rig rig;
    TempFolder sources;
    const auto file = sources.write(
        "Tone.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(192'000, 0.5F)}));
    TimelineEditor& edits = rig.edits;
    edits.select(rig.put(rig.keys, 0));
    CHECK_FALSE(edits.reverse().empty()); // it has no audio
    CHECK(edits.import({file}, rig.sound, 0).empty());
    const ClipId clip = edits.clips().front();
    const auto second = rig.project.split_clip(clip, bar);
    REQUIRE(second);
    edits.select(*second, true);
    const auto before = rig.project.track(rig.sound).timeline;
    CHECK(edits.reverse().empty());
    for (const TimelineModel::ClipView& shown : rig.timeline.clips(1, 0, 9 * bar)) {
        CHECK(shown.reversed);
    }
    CHECK(edits.reverse().empty());
    CHECK(rig.project.track(rig.sound).timeline == before);
    REQUIRE(rig.editor.undo());
    CHECK(rig.timeline.clips(1, 0, 9 * bar).front().reversed);
}

// ---- Automation ---------------------------------------------------------------------------

namespace {

// "Keys" has a clip from bar 2 to bar 4. Its volume is up over that, from -20 dB to -10 dB, and
// the strength of an LFO of its own goes with it.
struct Automated : Rig {
    ClipId clip = put(keys, 2 * bar);
    ModulationDestination volume = TrackVolumeDestination{keys};
    AmountId strength;
    ModulationDestination own; // which only this track has

    Automated()
    {
        const ModulatorId lfo = project.add_lfo(keys);
        strength = project.add_offset(lfo, TrackPanDestination{keys}, 0.5);
        own = AmountDestination{strength};
        (void)editor.edit("Automate", [&] {
            project.set_automation(volume, {{.tick = 0, .value = -20.0, .hold = true},
                                            {.tick = 2 * bar, .value = -10.0, .hold = true},
                                            {.tick = 4 * bar, .value = -20.0}});
            project.set_automation(own, {{.tick = 0, .value = 0.0, .hold = true},
                                         {.tick = 2 * bar, .value = 1.0, .hold = true},
                                         {.tick = 4 * bar, .value = 0.0}});
        });
        ready();
    }
    [[nodiscard]] double at(const ModulationDestination& destination, Tick tick) const
    {
        const AutomationLane* const lane = project.lane(destination);
        if (lane == nullptr) {
            return -1'000.0;
        }
        const auto reach = destination_reach(project, {}, destination);
        return reach->range.setting_at(travel_at(lane->points(), reach->range, tick));
    }
};

bool near(double a, double b)
{
    return std::abs(a - b) < 1.0e-6;
}

} // namespace

TEST_CASE("The tempo is taken from the selected clip in one step", "[app][TMP-13]")
{
    Rig rig;
    TempFolder sources;
    const auto file = sources.write(
        "Tone.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(192'000, 0.5F)}));
    TimelineEditor& edits = rig.edits;
    CHECK_FALSE(edits.take_tempo().empty()); // nothing is selected
    edits.select(rig.put(rig.keys, 0));
    CHECK_FALSE(edits.take_tempo().empty()); // it has no audio
    CHECK(edits.import({file}, rig.sound, 2 * bar).empty());
    const ClipId clip = edits.clips().front();
    rig.project.set_clip_stretch(clip, true);
    // Four seconds: a bar in the first one and a half, a bar in the rest.
    rig.project.set_clip_anchors(clip, {{.sample = 0, .tick = 0},
                                        {.sample = 72'000, .tick = bar},
                                        {.sample = 192'000, .tick = 2 * bar}});
    rig.project.set_clip_tick_region(clip, 0, 2 * bar);
    const TempoMap before = rig.project.tempo_map();
    CHECK(edits.take_tempo().empty());
    const auto& changes = rig.project.tempo_map().tempos();
    REQUIRE(changes.size() == 4);
    CHECK(changes[1] == TempoChange{.tick = 2 * bar, .tempo = Tempo::from_bpm(160.0)});
    CHECK(changes[2] == TempoChange{.tick = 3 * bar, .tempo = Tempo::from_bpm(96.0)});
    CHECK(changes[3] == TempoChange{.tick = 4 * bar, .tempo = before.tempo_at(0)});
    REQUIRE(rig.editor.undo());
    CHECK(rig.project.tempo_map() == before);
}

TEST_CASE("A moved clip has its automation with it, or not, by the switch", "[app][TED-17]")
{
    Automated rig;
    TimelineEditor& edits = rig.edits;
    CHECK(edits.automation_follows());
    const bool follows = GENERATE(true, false);
    CAPTURE(follows);
    edits.set_automation_follows(follows);

    edits.select(rig.clip);
    edits.begin_drag(rig.clip, Grip::move, 2 * bar);
    edits.drag(8 * bar, 0, false, true, sight);
    REQUIRE(edits.finish_drag().empty());
    CHECK(rig.on(rig.keys) == Spans{{8 * bar, 10 * bar}});
    CHECK(near(rig.at(rig.volume, 9 * bar), follows ? -10.0 : -20.0));
    CHECK(near(rig.at(rig.volume, 3 * bar), follows ? -20.0 : -10.0));
    CHECK(near(rig.at(rig.own, 9 * bar), follows ? 1.0 : 0.0));
    CHECK(near(rig.at(rig.volume, 11 * bar), -20.0));
    REQUIRE(rig.editor.undo()); // one step
    CHECK(near(rig.at(rig.volume, 3 * bar), -10.0));
    CHECK(rig.on(rig.keys) == Spans{{2 * bar, 4 * bar}});
}

TEST_CASE("On another track only what every track has goes with a clip", "[app][TED-17]")
{
    Automated rig;
    TimelineEditor& edits = rig.edits;
    edits.select(rig.clip);
    edits.begin_drag(rig.clip, Grip::move, 2 * bar);
    edits.drag(2 * bar, 2, false, true, sight); // "Bass" is two rows down
    REQUIRE(edits.finish_drag().empty());
    CHECK(rig.on(rig.bass) == Spans{{2 * bar, 4 * bar}});
    const ModulationDestination there = TrackVolumeDestination{rig.bass};
    CHECK(near(rig.at(there, 3 * bar), -10.0));
    CHECK(near(rig.at(there, bar), 0.0)); // its own around it
    CHECK(near(rig.at(there, 5 * bar), 0.0));
    CHECK(near(rig.at(rig.volume, 3 * bar), -20.0));
    CHECK(near(rig.at(rig.own, 3 * bar), 1.0)); // stays where it was
}

TEST_CASE("Copies, duplicates and pastes bring their automation, and deleting leaves it",
          "[app][TED-15][TED-17]")
{
    Automated rig;
    TimelineEditor& edits = rig.edits;
    edits.select(rig.clip);
    REQUIRE(edits.duplicate().empty());
    CHECK(rig.on(rig.keys) == Spans{{2 * bar, 4 * bar}, {4 * bar, 6 * bar}});
    CHECK(near(rig.at(rig.volume, 3 * bar), -10.0));
    CHECK(near(rig.at(rig.volume, 5 * bar), -10.0));
    CHECK(near(rig.at(rig.own, 5 * bar), 1.0));
    CHECK(near(rig.at(rig.volume, 7 * bar), -20.0));

    edits.select(rig.clip);
    const CopiedClips copied = edits.copied();
    REQUIRE(edits.remove().empty());
    CHECK(near(rig.at(rig.volume, 3 * bar), -10.0)); // is still there
    REQUIRE(edits.put(copied, rig.bass, 10 * bar).empty());
    CHECK(near(rig.at(TrackVolumeDestination{rig.bass}, 11 * bar), -10.0));
    REQUIRE(edits.put(copied, rig.keys, 10 * bar).empty());
    CHECK(near(rig.at(rig.own, 11 * bar), 1.0));

    // With copies too, dragged with Ctrl.
    edits.select(rig.project.track(rig.keys).timeline.back().id());
    edits.begin_drag(edits.clips().front(), Grip::move, 10 * bar);
    edits.drag(14 * bar, 0, true, true, sight);
    REQUIRE(edits.finish_drag().empty());
    CHECK(near(rig.at(rig.volume, 11 * bar), -10.0));
    CHECK(near(rig.at(rig.volume, 15 * bar), -10.0));
}

TEST_CASE("Clip Automation goes into the lanes, and back into a clip in a Slot", "[app][CLA-5]")
{
    Automated rig;
    TimelineEditor& edits = rig.edits;
    const std::size_t keys = *rig.grid.track_position(rig.keys);
    const ClipId clip = rig.project.clip_at(rig.keys, 0);
    REQUIRE(rig.editor.edit("Draw", [&] {
        rig.project.set_clip_automation(clip, rig.volume, {{.tick = 0, .value = -30.0}});
        rig.project.set_clip_automation(clip, rig.own, {{.tick = 0, .value = 0.5}});
    }).empty());
    const bool follows = GENERATE(true, false);
    CAPTURE(follows);
    edits.set_automation_follows(follows); // which is not about what clips have themselves
    const CopiedClips phrase = rig.grid.copied(keys, 0);
    REQUIRE(edits.put(phrase, rig.keys, 10 * bar).empty());
    CHECK(near(rig.at(rig.volume, 9 * bar), -20.0));
    CHECK(near(rig.at(rig.volume, 11 * bar), -30.0));
    CHECK(near(rig.at(rig.own, 11 * bar), 0.5));
    CHECK(near(rig.at(rig.volume, 13 * bar), -20.0));
    CHECK(rig.project.clip_automation(edits.clips().front()).empty());

    // On another track the rest stays behind.
    CHECK(edits.put(phrase, rig.bass, 10 * bar).find("stayed behind") != std::string::npos);
    CHECK(near(rig.at(TrackVolumeDestination{rig.bass}, 11 * bar), -30.0));

    // Back, only with the switch on.
    edits.select(rig.clip);
    const CopiedClips copied = edits.copied();
    REQUIRE(rig.grid.put_clips(copied, keys, 2).empty());
    const auto& back = rig.project.clip_automation(rig.project.clip_at(rig.keys, 2));
    REQUIRE(back.size() == (follows ? 2U : 0U));
    if (follows) {
        CHECK(back[0].curve.points().front().value == -10.0);
        const std::string said =
            rig.grid.put_clips(copied, *rig.grid.track_position(rig.bass), 2);
        CHECK(said.find("stayed behind") != std::string::npos);
        CHECK(rig.project.clip_automation(rig.project.clip_at(rig.bass, 2)).size() == 1);
    }
}

TEST_CASE("A time selection has the open lanes of its tracks", "[app][TED-15]")
{
    Automated rig;
    TimelineEditor& edits = rig.edits;
    edits.set_automation_follows(false);
    edits.set_open_lanes([&](const ModulationDestination& lane) { return lane == rig.volume; });
    edits.select_time(3 * bar, 5 * bar, 0, 0);
    const CopiedClips copied = edits.copied();
    REQUIRE(copied.rows.size() == 1);
    REQUIRE(copied.rows[0].automation.size() == 1);
    CHECK(copied.rows[0].automation[0].parts.size() == 1);
    REQUIRE(edits.duplicate().empty());
    CHECK(near(rig.at(rig.volume, 5 * bar + quarter), -10.0));
    CHECK(near(rig.at(rig.volume, 6 * bar + quarter), -20.0));
    CHECK(near(rig.at(rig.own, 5 * bar + quarter), 0.0)); // is not open
    REQUIRE(edits.time()->from == 5 * bar);

    edits.select_time(2 * bar, 4 * bar, 0, 0);
    REQUIRE(edits.remove("Cut").empty());
    CHECK(near(rig.at(rig.volume, 3 * bar), -20.0));
    CHECK(near(rig.at(rig.own, 3 * bar), 1.0));
}

TEST_CASE("Inserted and removed time moves the automation of all tracks and of Main",
          "[app][TED-16]")
{
    Automated rig;
    rig.project.set_automation(MainVolumeDestination{},
                               {{.tick = 0, .value = 0.0, .hold = true},
                                {.tick = 2 * bar, .value = -6.0}});
    rig.ready();
    TimelineEditor& edits = rig.edits;
    edits.select_time(bar, 3 * bar, 2, 2);
    REQUIRE(edits.insert_time().empty());
    CHECK(near(rig.at(rig.volume, 3 * bar), -20.0));
    CHECK(near(rig.at(rig.volume, 5 * bar), -10.0));
    CHECK(near(rig.at(MainVolumeDestination{}, 3 * bar), 0.0));
    CHECK(near(rig.at(MainVolumeDestination{}, 4 * bar), -6.0));
    REQUIRE(edits.remove_time().empty());
    CHECK(near(rig.at(rig.volume, 3 * bar), -10.0));
    CHECK(near(rig.at(MainVolumeDestination{}, 2 * bar), -6.0));
    CHECK(near(rig.at(MainVolumeDestination{}, 2 * bar - 1), 0.0));
}

TEST_CASE("The Transport goes at the tempo that is first once the time before it is removed",
          "[app][TED-16][TMP-1]")
{
    Rig rig;
    rig.project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                                   {.tick = bar, .tempo = Tempo::from_bpm(90.0)}});
    rig.ready();
    TimelineEditor& edits = rig.edits;
    const auto plays_at = [&rig] {
        (void)rig.renderer.render(480);
        return rig.engine.transport().state().tempo;
    };
    REQUIRE(plays_at() == Tempo::from_bpm(120.0));
    edits.select_time(0, 2 * bar, 0, 0);
    REQUIRE(edits.remove_time().empty());
    REQUIRE(rig.project.tempo() == Tempo::from_bpm(90.0));
    CHECK(plays_at() == Tempo::from_bpm(90.0));
    REQUIRE(rig.editor.undo());
    CHECK(plays_at() == Tempo::from_bpm(120.0));
}
