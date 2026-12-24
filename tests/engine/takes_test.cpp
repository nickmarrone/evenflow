// SPDX-License-Identifier: AGPL-3.0-or-later

// Takes: rows of clips beside a track's own, of which parts are put on it (TAKE-1 to TAKE-12,
// PRJ-49). What recordings make of them is in app/record_sound_test.cpp and
// app/record_notes_test.cpp, and random edits with takes in timeline_edit_test.cpp.

#include "../support/arrange.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/takes.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;
using evenflow::test::TempFolder;

namespace {

using Spans = std::vector<TickSpan>;

// The names in each row, from the uppermost down, as they are shown.
std::vector<std::vector<std::string>> rows(const Track& track)
{
    std::vector<std::vector<std::string>> all;
    for (auto row = track.takes.rbegin(); row != track.takes.rend(); ++row) {
        auto& names = all.emplace_back();
        for (const TimelineClip& take : *row) {
            names.push_back(take.clip->name);
        }
    }
    return all;
}

struct Takes : Sound {
    // A take of that part of the noise, which lies at tick 0 if `offset` is 0.
    ClipId take(const std::string& name, Tick from, Tick to, Tick offset = 0)
    {
        TimelineClip clip = project.as_on_timeline(source);
        clip.clip->name = name;
        clip.clip.audio()->start_tick = from - offset;
        clip.clip.audio()->end_tick = to - offset;
        clip.position = from;
        return project.add_takes(track, {clip}).front();
    }
    [[nodiscard]] const std::vector<TimelineClip>& clips() const
    {
        return project.track(track).timeline;
    }
    [[nodiscard]] Spans used(ClipId take) const
    {
        return parts_in_use(project.track(track), *project.find_take(take)->take,
                            project.tempo_map());
    }
};

// A MIDI Track and takes with a note on each beat, all of one pitch.
struct NoteTakes {
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Keys");

    ClipId take(const std::string& name, std::uint8_t pitch, Tick from, Tick to)
    {
        MidiClip clip;
        clip.name = name;
        clip.loop = false;
        clip.length = to - from;
        for (Tick at = 0; at < clip.length; at += quarter) {
            clip.notes.push_back({.pitch = pitch, .start = at, .length = quarter / 2});
        }
        TimelineClip placed;
        placed.length = clip.length;
        placed.position = from;
        placed.clip = std::move(clip);
        return project.add_takes(track, {placed}).front();
    }
    [[nodiscard]] const std::vector<TimelineClip>& clips() const
    {
        return project.track(track).timeline;
    }
    [[nodiscard]] Spans used(ClipId take) const
    {
        return parts_in_use(project.track(track), *project.find_take(take)->take,
                            project.tempo_map());
    }
};

} // namespace

TEST_CASE("The newest take is in the uppermost row, and those beside each other share one",
          "[engine][TAKE-1][TAKE-4]")
{
    Takes rig;
    rig.take("A", 0, quarter);
    rig.take("B", 2 * quarter, 3 * quarter);
    CHECK(rows(rig.project.track(rig.track)) == std::vector<std::vector<std::string>>{{"A", "B"}});
    rig.take("C", quarter, 3 * quarter); // over B
    rig.take("D", 0, quarter);           // would fit below too, but it is the newest
    rig.take("E", 0, bar);
    CHECK(rows(rig.project.track(rig.track))
          == std::vector<std::vector<std::string>>{{"E"}, {"D", "C"}, {"A", "B"}});

    // Those that belong together stay together.
    std::vector<TimelineClip> two{rig.project.track(rig.track).takes[0][0],
                                  rig.project.track(rig.track).takes[0][1]};
    two[0].position = 5 * quarter;
    two[0].clip->name = "F";
    two[1].clip->name = "G";
    (void)rig.project.add_takes(rig.track, two);
    CHECK(rows(rig.project.track(rig.track)).front() == std::vector<std::string>{"G", "F"});
    CHECK(rig.clips().empty());
}

TEST_CASE("A take is silent and no clip to an edit, and sounds once it is used",
          "[engine][TAKE-2][TAKE-5][TAKE-12]")
{
    enum class Kind { by_frames, repitch, high_quality };
    const Kind kind = GENERATE(Kind::by_frames, Kind::repitch, Kind::high_quality);
    CAPTURE(static_cast<int>(kind));
    Takes rig;
    Project& project = rig.project;
    const ClipId recorded = copy_to_timeline(project, rig.source, rig.track, quarter + 77);
    if (kind == Kind::by_frames) {
        project.set_clip_stretch(recorded, false);
        project.set_clip_region(recorded, 500, 90'000);
    } else {
        project.set_clip_stretch_mode(recorded, kind == Kind::repitch ? StretchMode::repitch
                                                                      : StretchMode::high_quality);
    }
    project.set_clip_gain_db(recorded, -3.0);
    project.set_clip_fade_in(recorded, {.length = 5'000});
    constexpr auto frames = static_cast<std::size_t>(5 * rate);
    const std::vector<float> before = rig.render(frames, 441);
    project.keep_as_takes(rig.track, 0, 8 * bar);
    REQUIRE(project.track(rig.track).takes.size() == 1);
    const ClipId take = project.track(rig.track).takes[0][0].id();
    CHECK(rig.render(frames, 441) == before);

    project.remove_clip(recorded);
    CHECK(std::ranges::all_of(rig.render(frames, 441), [](float sample) { return sample == 0.0F; }));
    CHECK_FALSE(project.find_clip(take));
    CHECK_THROWS_AS(project.remove_clip(take), std::out_of_range);
    CHECK_THROWS_AS(project.move_clips({{take, rig.track, 0}}), std::out_of_range);
    CHECK_THROWS_AS(project.set_clip_gain_db(take, 0.0), std::out_of_range);
    CHECK_THROWS_AS(project.use_take(recorded, 0, bar), std::out_of_range);

    const ProjectSnapshot unused = project.snapshot();
    const auto used = project.use_take(take, 0, 8 * bar);
    REQUIRE(used);
    CHECK(*used != take);
    CHECK(rig.clips().size() == 1);
    CHECK(rig.render(frames, 441) == before);
    CHECK(rig.used(take)
          == Spans{{quarter + 77, project.find_take(take)->take->end(project.tempo_map())}});
    project.restore(unused);
    CHECK(rig.clips().empty());
    CHECK(project.find_take(take));
    CHECK_FALSE(project.use_take(take, 0, quarter)); // where it has nothing

    const TrackId group = project.add_group("Group");
    CHECK_THROWS(project.add_takes(group, {project.track(rig.track).takes[0][0]}));
    CHECK_THROWS_AS(project.add_takes(project.add_midi_track("Keys"),
                                      {project.track(rig.track).takes[0][0]}),
                    IncompatibleSlot);
}

TEST_CASE("A take that is used is heard while the song plays", "[engine][TAKE-5]")
{
    Takes rig;
    const ClipId take = rig.take("A", 0, 2 * bar);
    Engine engine;
    engine.update(rig.project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = 256,
                                      .output_channels = 2});
    REQUIRE(engine.transport().play());
    const auto silent = renderer.render(24'000)[0];
    CHECK(std::ranges::all_of(silent, [](float sample) { return sample == 0.0F; }));
    REQUIRE(rig.project.use_take(take, 0, 2 * bar));
    engine.update(rig.project);
    (void)renderer.render(4'096); // it comes in
    const std::vector<float> now = renderer.render(4'096)[0];
    const std::span<const float> played = std::span(rig.noise).subspan(24'000 + 4'096, 4'096);
    CHECK(std::ranges::equal(now, played));
}

TEST_CASE("The part of a take that is used replaces what is there, with crossfades",
          "[engine][TAKE-5][TAKE-6]")
{
    Takes rig;
    Project& project = rig.project;
    const ClipId a = rig.take("A", 0, 6 * quarter);
    const ClipId b = rig.take("B", 0, 6 * quarter, -quarter); // a beat later in the noise
    REQUIRE(project.use_take(a, 0, bar));
    REQUIRE(project.use_take(b, quarter, 2 * quarter));
    REQUIRE(rig.clips().size() == 3);
    CHECK(rig.clips()[1].clip->name == "B");
    CHECK(rig.clips()[1].position == quarter);
    CHECK(rig.clips()[1].end(project.tempo_map()) == 2 * quarter);
    // 10 ms at 120 BPM.
    const Crossfade short_one{.length = quarter / 50 + 1, .shape = Crossfade::Shape::equal_power};
    CHECK(rig.clips()[0].crossfade == short_one);
    CHECK(rig.clips()[1].crossfade == short_one);
    CHECK_FALSE(rig.clips()[2].crossfade);
    CHECK(rig.used(a) == Spans{{0, quarter}, {2 * quarter, bar}});
    CHECK(rig.used(b) == Spans{{quarter, 2 * quarter}});

    // A take that goes on where its own part ends needs none.
    REQUIRE(project.use_take(b, 2 * quarter, 3 * quarter));
    REQUIRE(rig.clips().size() == 4);
    CHECK_FALSE(rig.clips()[1].crossfade);
    CHECK(rig.clips()[2].crossfade == short_one);
    CHECK(rig.used(b) == Spans{{quarter, 3 * quarter}});

    // Where one has little sound beyond the cut, the crossfade is as short as that.
    const Tick little = quarter / 200;
    const ClipId c = rig.take("C", bar, 5 * quarter, bar - little);
    REQUIRE(project.use_take(c, bar, 5 * quarter));
    REQUIRE(rig.clips().size() == 5);
    CHECK(rig.clips()[3].crossfade == short_one);
    CHECK(crossfade_reach(rig.clips(), 3, project.tempo_map()) == little);

    // And none at all where it has no more: its first sample is at the cut.
    const ClipId d = rig.take("D", 5 * quarter, 6 * quarter, 5 * quarter);
    REQUIRE(project.use_take(d, 5 * quarter, 6 * quarter));
    CHECK_FALSE(rig.clips()[4].crossfade);
}

TEST_CASE("Notes are cut where a part that is used begins and ends", "[engine][TAKE-5][TAKE-6]")
{
    NoteTakes rig;
    const ClipId a = rig.take("A", 60, 0, bar);
    const ClipId b = rig.take("B", 64, 0, bar);
    REQUIRE(rig.project.use_take(a, 0, bar));
    REQUIRE(rig.project.use_take(b, quarter, 9 * quarter / 4)); // half of the note on beat 3
    REQUIRE(rig.clips().size() == 3);
    CHECK(std::ranges::none_of(rig.clips(), [](const TimelineClip& clip) {
        return clip.crossfade.has_value();
    }));
    std::vector<std::pair<int, int>> played;
    for (const Event& event :
         notes_by_hand(rig.project.track(rig.track), 0, bar, rig.project.tempo())) {
        if (event.on) {
            played.emplace_back(static_cast<int>(event.frame), event.pitch);
        }
    }
    CHECK(played
          == std::vector<std::pair<int, int>>{{0, 60}, {24'000, 64}, {48'000, 64}, {72'000, 60}});
}

TEST_CASE("What the track uses is worked out from what it plays", "[engine][TAKE-9]")
{
    Takes rig;
    Project& project = rig.project;
    const ClipId take = rig.take("A", 0, 6 * quarter);
    CHECK(rig.used(take).empty());
    const ClipId clip = project.use_take(take, 0, bar).value();
    CHECK(rig.used(take) == Spans{{0, bar}});

    project.trim_clip(clip, quarter, 3 * quarter);
    CHECK(rig.used(take) == Spans{{quarter, 3 * quarter}});
    project.set_clip_name(clip, "Something else");
    project.set_clip_gain_db(clip, -6.0);
    CHECK(rig.used(take) == Spans{{quarter, 3 * quarter}});
    project.set_clip_active(clip, false);
    CHECK(rig.used(take).empty());
    project.set_clip_active(clip, true);
    project.slip_clip(clip, quarter / 8);
    CHECK(rig.used(take).empty()); // the same file at another time
    project.slip_clip(clip, -quarter / 8);
    CHECK(rig.used(take) == Spans{{quarter, 3 * quarter}});
    (void)project.move_clips({{clip, rig.track, 2 * quarter}});
    CHECK(rig.used(take).empty());
    (void)project.move_clips({{clip, rig.track, quarter}});
    (void)project.split_clip(clip, 2 * quarter);
    CHECK(rig.used(take) == Spans{{quarter, 3 * quarter}});

    // One beat of it round and round: the first time is the take.
    project.remove_clip(rig.clips()[1].id());
    project.set_clip_loop(clip, true, quarter, quarter);
    evenflow::test::set_timeline_length(project, clip, 4 * quarter);
    CHECK(rig.used(take) == Spans{{quarter, 2 * quarter}});

    // Without Stretch it is the same at the tempo that it was played at.
    project.remove_clip(clip);
    const ClipId plain = project.use_take(take, 0, bar).value();
    project.set_clip_stretch(plain, false);
    project.set_clip_region(plain, 0, 96'000);
    CHECK(rig.used(take) == Spans{{0, bar}});
    project.set_tempo_changes({{.tick = 0}, {.tick = 2 * quarter, .tempo = Tempo::from_bpm(90.0)}});
    const Spans first = rig.used(take);
    REQUIRE(first.size() == 1);
    CHECK(first.front().from == 0);
    // A few milliseconds on, they are one apart.
    CHECK(first.front().to >= 2 * quarter);
    CHECK(first.front().to < 2 * quarter + quarter / 100);
}

TEST_CASE("At another speed the same sound is in use only where it is at the same place",
          "[engine][TAKE-9]")
{
    Takes rig;
    const ClipId plain = rig.take("A", 0, 2 * bar);
    // Half as slow again, and with the other a bar in.
    TimelineClip slower = *rig.project.find_take(plain)->take;
    AudioClip& audio = *slower.clip.audio();
    REQUIRE(audio.anchors.size() == 2);
    audio.anchors[1].tick = audio.anchors[1].tick * 3 / 2;
    audio.start_tick = bar / 2;
    audio.end_tick = audio.start_tick + 2 * bar;
    const ClipId slow = rig.project.add_takes(rig.track, {slower}).front();
    REQUIRE(rig.project.use_take(slow, 0, 2 * bar));
    CHECK(rig.used(slow) == Spans{{0, 2 * bar}});
    const Spans used = rig.used(plain);
    REQUIRE(used.size() == 1);
    CHECK(used[0].from < bar);
    CHECK(used[0].to > bar);
    // A millisecond apart is three milliseconds from there: they drift by a third.
    const auto off = static_cast<double>(bar - used[0].from);
    CHECK(std::abs(off - 0.003 * 2.0 * static_cast<double>(quarter)) < 5.0);
    CHECK(std::abs(static_cast<double>(used[0].to - bar) - off) <= 2.0);
}

TEST_CASE("Of notes, those are in use that the track plays at the same time", "[engine][TAKE-9]")
{
    NoteTakes rig;
    Project& project = rig.project;
    const ClipId a = rig.take("A", 60, 0, 2 * bar);
    const ClipId b = rig.take("B", 64, 0, 2 * bar);
    const ClipId clip = project.use_take(a, 0, 2 * bar).value();
    CHECK(rig.used(a) == Spans{{0, 2 * bar}});
    CHECK(rig.used(b).empty());
    REQUIRE(project.use_take(b, bar, bar + quarter));
    CHECK(rig.used(a) == Spans{{0, bar}, {bar + quarter, 2 * bar}});
    CHECK(rig.used(b) == Spans{{bar, bar + quarter}});
    // One note more, for as long as it lasts.
    project.add_midi_note(clip, {.pitch = 72, .start = quarter, .length = quarter});
    CHECK(rig.used(a) == Spans{{0, quarter}, {2 * quarter, bar}, {bar + quarter, 2 * bar}});
}

TEST_CASE("What gives way becomes a take, but not twice", "[engine][TAKE-1]")
{
    Takes rig;
    Project& project = rig.project;
    const ClipId clip = copy_to_timeline(project, rig.source, rig.track, quarter);
    project.set_clip_name(clip, "Imported");
    project.keep_as_takes(rig.track, 2 * quarter, bar);
    REQUIRE(project.track(rig.track).takes.size() == 1);
    const TimelineClip take = project.track(rig.track).takes[0][0];
    CHECK(take.position == 2 * quarter);
    CHECK(take.end(project.tempo_map()) == bar);
    CHECK(take.clip->name == "Imported");
    CHECK(rig.clips().size() == 1);
    CHECK(rig.clips()[0].id() == clip);
    project.keep_as_takes(rig.track, 2 * quarter, bar);
    project.keep_as_takes(rig.track, 3 * quarter, bar);
    project.keep_as_takes(rig.track, 0, quarter); // where there is nothing
    CHECK(project.track(rig.track).takes.size() == 1);
    project.keep_as_takes(rig.track, 0, bar); // more than there is
    CHECK(project.track(rig.track).takes.size() == 2);

    NoteTakes keys;
    (void)keys.project.create_midi_clip_at(keys.track, 0, bar);
    keys.project.keep_as_takes(keys.track, 0, bar);
    CHECK(keys.project.track(keys.track).takes.empty()); // without a note
}

TEST_CASE("Takes move with time that is inserted or removed, and with their track",
          "[engine][TAKE-11]")
{
    Takes rig;
    Project& project = rig.project;
    const ClipId a = rig.take("A", 0, bar);
    const ClipId b = rig.take("B", 5 * quarter, 6 * quarter);
    const ClipId clip = project.use_take(a, 0, bar).value();
    (void)project.move_clips({{clip, rig.track, bar}});
    CHECK(project.find_take(a)->take->position == 0);

    project.insert_time(quarter, bar);
    REQUIRE(project.track(rig.track).takes.size() == 1);
    const auto& row = project.track(rig.track).takes[0];
    REQUIRE(row.size() == 3);
    CHECK(row[0].id() == a);
    CHECK(row[0].end(project.tempo_map()) == quarter);
    CHECK(row[1].position == quarter + bar);
    CHECK(row[1].clip.audio()->start_tick == quarter);
    CHECK(row[2].id() == b);
    CHECK(row[2].position == bar + 5 * quarter);

    const TrackId copy = project.duplicate_track(rig.track);
    REQUIRE(project.track(copy).takes.size() == 1);
    REQUIRE(project.track(copy).takes[0].size() == 3);
    CHECK(project.track(copy).takes[0][2].position == bar + 5 * quarter);
    CHECK(project.track(copy).takes[0][2].id() != b);
    project.remove_track(copy);

    project.remove_time(quarter, quarter + bar);
    REQUIRE(row.size() == 3);
    CHECK(row[1].position == quarter);
    CHECK(row[2].position == 5 * quarter);
    project.remove_time(0, 2 * bar);
    CHECK(project.track(rig.track).takes.empty()); // and no row without one
}

TEST_CASE("Takes are saved row by row, and shared from one undo step to the next",
          "[engine][PRJ-49][PRJ-30]")
{
    Takes rig;
    Project& project = rig.project;
    rig.take("A", 0, quarter);
    const ClipId b = rig.take("B", 2 * quarter, 3 * quarter);
    rig.take("C", 0, bar);
    TimelineClip broken = *project.find_take(b)->take;
    broken.position = 2 * bar;
    broken.broken_off = true;
    const ClipId broken_off = project.add_takes(rig.track, {broken}).front();
    CHECK(project_document(project).find("\"schema_version\": 1") != std::string::npos);
    save_project(project);
    const Project opened = open_project(project.folder());
    CHECK(project_document(opened) == project_document(project));
    CHECK(rows(opened.track(rig.track)) == rows(project.track(rig.track)));
    CHECK(opened.find_take(b)->take->position == 2 * quarter);
    CHECK_FALSE(opened.find_take(b)->take->broken_off);
    REQUIRE(opened.track(rig.track).takes.back().size() == 2);
    CHECK(opened.track(rig.track).takes.back()[1].broken_off);
    project.remove_take(broken_off);

    const ProjectSnapshot before = project.snapshot();
    CHECK(project.snapshot(&before).bytes_beyond(before) == before.bytes_beyond(before));
    rig.take("D", 0, bar);
    const ProjectSnapshot after = project.snapshot(&before);
    CHECK_FALSE(after == before);
    CHECK(after.bytes_beyond(before) < after.bytes_beyond(ProjectSnapshot{}) - 2 * sizeof(TimelineClip));
    project.restore(before);
    CHECK(rows(project.track(rig.track))
          == std::vector<std::vector<std::string>>{{"C"}, {"A", "B"}});
    CHECK(project.find_take(b)->row == 0);
    CHECK(project.snapshot() == before);
    project.restore(after);
    CHECK(rows(project.track(rig.track)).size() == 3);
}

TEST_CASE("A take is named, coloured and deleted, and those that are not used go together",
          "[engine][TAKE-10]")
{
    Takes rig;
    Project& project = rig.project;
    const ClipId a = rig.take("A", 0, bar);
    const ClipId b = rig.take("B", 0, bar, -quarter); // another part of the sound
    const ClipId c = rig.take("C", 0, quarter);
    const ClipId d = rig.take("D", 2 * quarter, bar); // beside C
    REQUIRE(project.use_take(a, 0, quarter));
    const std::vector<TimelineClip> played = rig.clips();

    project.set_take_name(b, "The soft one");
    project.set_take_colour(b, Colour{10, 20, 30});
    CHECK(project.find_take(b)->take->clip->name == "The soft one");
    CHECK(project.find_take(b)->take->clip->colour == Colour{10, 20, 30});
    project.remove_take(c);
    CHECK(rows(project.track(rig.track))
          == std::vector<std::vector<std::string>>{{"D"}, {"The soft one"}, {"A"}});
    CHECK(project.remove_unused_takes(rig.track) == 2);
    CHECK(rows(project.track(rig.track)) == std::vector<std::vector<std::string>>{{"A"}});
    CHECK(rig.clips() == played);
    project.remove_take(a);
    CHECK(project.track(rig.track).takes.empty());
    CHECK(rig.clips() == played);
    CHECK_THROWS_AS(project.set_take_name(d, "Gone"), std::out_of_range);
    CHECK_THROWS_AS(project.set_take_colour(d, std::nullopt), std::out_of_range);
    CHECK_THROWS_AS(project.remove_take(d), std::out_of_range);
}

TEST_CASE("A row of takes is listened to in place of the clips", "[engine][TAKE-8]")
{
    Takes rig;
    const ClipId a = rig.take("A", 0, bar);
    const ClipId b = rig.take("B", 0, quarter, -quarter);
    REQUIRE(rig.project.use_take(a, 0, bar));
    Project heard = rig.project;
    heard.play_takes(rig.track, rig.project.find_take(b)->row);
    REQUIRE(heard.track(rig.track).timeline.size() == 1);
    CHECK(heard.track(rig.track).timeline[0].id() == b);
    CHECK(heard.track(rig.track).takes.empty());
    CHECK(rig.clips().size() == 1);
    CHECK_THROWS_AS(rig.project.play_takes(rig.track, 7), std::out_of_range);
}
