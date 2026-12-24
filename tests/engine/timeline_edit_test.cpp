// SPDX-License-Identifier: AGPL-3.0-or-later

// Edits of the Timeline (TED-3 to TED-7, TEST-14). What a clip plays at each tick is worked
// out here by going through it a tick at a time, and compared before and after.

#include "../support/arrange.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/takes.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;
using evenflow::test::set_timeline_length;
using evenflow::test::TempFolder;

namespace {

// What sounds on a track at a tick: the clip's name, and where in its notes or sound.
using Heard = std::optional<std::pair<std::string, Tick>>;

Heard heard_at(const Track& track, Tick tick, Tempo tempo)
{
    for (std::size_t n = track.timeline.size(); n-- > 0;) {
        const TimelineClip& placed = track.timeline[n];
        if (placed.position > tick) {
            continue;
        }
        if (placed.end(tempo) <= tick) {
            return std::nullopt;
        }
        const Tick after = tick - placed.position;
        const auto walk = [&](Tick start, Tick begin, Tick end, bool loops, bool behind) {
            Tick at = loops && start >= end ? (behind ? begin : begin + (start - begin) % (end - begin))
                                            : start;
            Tick left = after;
            while (loops && left >= end - at) {
                left -= end - at;
                at = begin;
            }
            return at + left;
        };
        if (placed.clip.midi()) {
            const MidiClip& clip = *placed.clip.midi();
            return std::pair(clip.name, walk(clip.start, clip.loop_begin(), clip.loop_end(),
                                             clip.loop, true));
        }
        const AudioClip& clip = *placed.clip.audio();
        if (!clip.stretch) {
            const auto frames = TickRate(clip.audio->sample_rate(), tempo)
                                    .samples_until({.tick = placed.position}, tick);
            return std::pair(clip.name, static_cast<Tick>(clip.start) + frames);
        }
        const Tick begin = clip.loop_start.value_or(clip.start_tick);
        return std::pair(clip.name,
                         walk(clip.start_tick, begin,
                              begin + clip.loop_length.value_or(clip.region_end_tick() - begin),
                              clip.loop, false));
    }
    return std::nullopt;
}

// At many ticks up to `to`, as the ticks between are alike.
std::vector<Heard> heard(const Track& track, Tick to, Tempo tempo, Tick step = 997)
{
    std::vector<Heard> all;
    for (Tick tick = 0; tick < to; tick += step) {
        all.push_back(heard_at(track, tick, tempo));
    }
    return all;
}

void check_order(const Project& project)
{
    for (const Track& track : project.tracks()) {
        for (std::size_t n = 0; n < track.timeline.size(); ++n) {
            const TimelineClip& clip = track.timeline[n];
            REQUIRE(clip.position >= 0);
            REQUIRE(clip.plays_for() > 0);
            if (n + 1 < track.timeline.size()) {
                const Tick next = track.timeline[n + 1].position;
                if (clip.by_ticks()) {
                    REQUIRE(clip.end(project.tempo()) <= next);
                } else {
                    // Its end is a sample, which can be a little after the tick it stands for.
                    REQUIRE(TickRate(clip.clip.audio()->audio->sample_rate(), project.tempo())
                                .samples_until({.tick = clip.position}, next)
                            >= clip.plays_for() - 1);
                }
            }
        }
    }
}

struct Notebook {
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Keys");
    TrackId other = project.add_midi_track("Bass");
    TrackId audio = project.add_audio_track("Audio");

    // Four bars, of which a part plays, with a loop or without.
    ClipId put(const std::string& name, Tick at, Tick length, bool loop = false)
    {
        const std::size_t scene = scenes_++;
        while (project.scene_count() <= scene) {
            (void)project.add_scene();
        }
        const ClipId source = project.create_midi_clip(track, scene).id;
        project.set_midi_clip_length(source, 4 * bar);
        project.set_clip_name(source, name);
        project.set_midi_clip_region(source, bar, 3 * bar);
        project.set_midi_clip_loop(source, loop, 2 * bar, bar);
        const ClipId id = copy_to_timeline(project, source, track, at);
        if (loop) {
            set_timeline_length(project, id, length);
        } else {
            project.set_midi_clip_region(id, bar, bar + length);
        }
        return id;
    }
    [[nodiscard]] const std::vector<TimelineClip>& clips() const
    {
        return project.track(track).timeline;
    }

private:
    std::size_t scenes_ = 0;
};

} // namespace

TEST_CASE("What a clip is moved onto gives way to it", "[engine][TED-3][TED-4]")
{
    Notebook book;
    const ClipId under = book.put("Under", 4 * bar, 2 * bar);
    const ClipId moved = book.put("Moved", 10 * bar, bar);
    const auto ends = [&book](std::size_t n) {
        return std::pair(book.clips()[n].position, book.clips()[n].end(book.project.tempo()));
    };

    SECTION("in part, at its end")
    {
        CHECK(book.project.move_clips({{moved, book.track, 5 * bar + quarter}})
              == std::vector{moved});
        REQUIRE(book.clips().size() == 2);
        CHECK(book.clips()[0].id() == under);
        CHECK(ends(0) == std::pair(4 * bar, 5 * bar + quarter));
        CHECK(ends(1) == std::pair(5 * bar + quarter, 6 * bar + quarter));
    }
    SECTION("in part, at its start: what is left stays where it is")
    {
        (void)book.project.move_clips({{moved, book.track, 3 * bar + quarter}});
        REQUIRE(book.clips().size() == 2);
        CHECK(ends(1) == std::pair(4 * bar + quarter, 6 * bar));
        CHECK(book.clips()[1].clip.midi()->start == bar + quarter);
    }
    SECTION("in its middle: it becomes two")
    {
        (void)book.project.move_clips({{moved, book.track, 4 * bar + 2 * quarter}});
        REQUIRE(book.clips().size() == 3);
        CHECK(book.clips()[0].id() == under);
        CHECK(book.clips()[1].id() == moved);
        CHECK(book.clips()[2].id() != under);
        CHECK(ends(0) == std::pair(4 * bar, 4 * bar + 2 * quarter));
        CHECK(ends(2) == std::pair(5 * bar + 2 * quarter, 6 * bar));
        CHECK(book.clips()[2].clip.midi()->start == 2 * bar + 2 * quarter);
    }
    SECTION("whole: it goes")
    {
        (void)book.project.move_clips({{under, book.track, 9 * bar}});
        REQUIRE(book.clips().size() == 1);
        CHECK(book.clips()[0].id() == under);
    }
    SECTION("together, past each other's old places, and to another track")
    {
        (void)book.project.move_clips({{under, book.track, 9 * bar}, {moved, book.track, 15 * bar}});
        CHECK(book.clips().size() == 2);
        (void)book.project.move_clips({{moved, book.other, 0}});
        CHECK(book.project.track(book.other).timeline.size() == 1);
        CHECK(book.clips().size() == 1);
    }
    SECTION("a copy, which leaves the first where it is")
    {
        const auto copies = book.project.move_clips({{moved, book.track, 12 * bar}}, true);
        REQUIRE(book.clips().size() == 3);
        CHECK(book.clips()[2].id() == copies.front());
        CHECK(copies.front() != moved);
    }
    SECTION("where it cannot go, nothing changes")
    {
        const auto before = book.clips();
        CHECK_THROWS_AS(book.project.move_clips({{under, book.track, 0}, {moved, book.audio, 0}}),
                        IncompatibleSlot);
        CHECK_THROWS_AS(book.project.move_clips({{under, book.track, 0}, {moved, book.track, -1}}),
                        std::invalid_argument);
        CHECK(book.clips() == before);
    }
}

TEST_CASE("A trimmed clip plays what it played, up to where that ends", "[engine][TED-5]")
{
    Notebook book;
    const ClipId clip = book.put("Verse", 4 * bar, 2 * bar);
    const auto placed = [&]() -> const TimelineClip& { return book.clips().front(); };
    book.project.trim_clip(clip, 4 * bar + quarter, 5 * bar);
    CHECK(placed().position == 4 * bar + quarter);
    CHECK(placed().clip.midi()->start == bar + quarter);
    CHECK(placed().clip.midi()->end == 2 * bar);

    // Four bars of notes there are, and no more.
    book.project.trim_clip(clip, 0, 40 * bar);
    CHECK(placed().position == 3 * bar);
    CHECK(placed().clip.midi()->start == 0);
    CHECK(placed().end(book.project.tempo()) == 7 * bar);
    // To nothing it does not go.
    book.project.trim_clip(clip, 5 * bar, 5 * bar);
    CHECK(placed().position == 3 * bar);

    // Nor over the clip beside it.
    (void)book.put("Next", 8 * bar, bar);
    book.project.move_clips({{clip, book.track, 6 * bar}});
    CHECK(book.clips().size() == 1);
}

TEST_CASE("A clip with a loop is made longer either way", "[engine][TED-5]")
{
    Notebook book;
    // From bar 2 of its notes on, round their third bar.
    const ClipId clip = book.put("Round", 4 * bar, 4 * bar, true);
    const Tempo tempo = book.project.tempo();
    const auto before = heard(book.project.track(book.track), 8 * bar, tempo);
    book.project.trim_clip(clip, 4 * bar, 11 * bar + quarter);
    CHECK(book.clips().front().end(tempo) == 11 * bar + quarter);
    CHECK(heard(book.project.track(book.track), 8 * bar, tempo) == before);

    // Cut in its loop, it goes back through that, to the start of the Timeline.
    book.project.trim_clip(clip, 6 * bar + quarter, 11 * bar);
    book.project.trim_clip(clip, -bar, 11 * bar);
    CHECK(book.clips().front().position == 0);
    CHECK(heard_at(book.project.track(book.track), 6 * bar, tempo)->second == 2 * bar);
    CHECK(heard_at(book.project.track(book.track), quarter, tempo)->second == 2 * bar + quarter);
}

TEST_CASE("What a clip plays slides under its edges", "[engine][TED-6]")
{
    Notebook book;
    const ClipId clip = book.put("Verse", 4 * bar, 2 * bar);
    book.project.slip_clip(clip, quarter);
    const auto& placed = book.clips().front();
    CHECK(placed.position == 4 * bar);
    CHECK(placed.clip.midi()->start == 3 * quarter);
    CHECK(placed.clip.midi()->end == 2 * bar + 3 * quarter);
    book.project.slip_clip(clip, 20 * bar);
    CHECK(book.clips().front().clip.midi()->start == 0);
    book.project.slip_clip(clip, -20 * bar);
    CHECK(book.clips().front().clip.midi()->end == 4 * bar);
    CHECK(book.clips().front().plays_for() == 2 * bar);

    const ClipId round = book.put("Round", 10 * bar, 4 * bar, true);
    book.project.slip_clip(round, -(bar + quarter));
    CHECK(heard_at(book.project.track(book.track), 10 * bar, book.project.tempo())->second
          == 2 * bar + quarter);
    CHECK(book.clips()[1].length == 4 * bar);
}

TEST_CASE("A split is not heard", "[engine][TED-7][TLN-8]")
{
    enum class Kind { by_frames, repitch, high_quality, loop };
    const Kind kind = GENERATE(Kind::by_frames, Kind::repitch, Kind::high_quality, Kind::loop);
    CAPTURE(static_cast<int>(kind));
    Sound sound;
    Project& project = sound.project;
    project.set_tempo(Tempo::from_bpm(131.0));
    const ClipId whole = copy_to_timeline(project, sound.source, sound.track, quarter + 77);
    if (kind == Kind::by_frames) {
        project.set_clip_stretch(whole, false);
        project.set_clip_region(whole, 500, 190'000);
    } else {
        project.set_clip_stretch_mode(whole, kind == Kind::repitch ? StretchMode::repitch
                                                                   : StretchMode::high_quality);
    }
    if (kind == Kind::loop) {
        project.set_clip_loop(whole, true, quarter, bar);
        set_timeline_length(project, whole, 3 * bar);
    }
    const auto frames = static_cast<std::size_t>(6 * rate);
    const std::vector<float> before = sound.render(frames, 441);
    const auto second = project.split_clip(whole, 6 * quarter + 4'321);
    REQUIRE(second.has_value());
    REQUIRE(project.split_clip(whole, 2 * quarter + 1).has_value());
    REQUIRE(project.split_clip(*second, 7 * quarter + 11).has_value());
    const auto& pieces = project.track(sound.track).timeline;
    REQUIRE(pieces.size() == 4);
    for (std::size_t n = 0; n + 1 < pieces.size(); ++n) {
        CHECK(plays_on_into(pieces[n], pieces[n + 1], project.tempo()));
    }
    CHECK(first_difference(before, sound.render(frames, 441)) == before.size());

    // At its edges and outside there is nothing to cut.
    CHECK_FALSE(project.split_clip(whole, quarter + 77).has_value());
    CHECK_FALSE(project.split_clip(whole, 20 * bar).has_value());
}

TEST_CASE("Random edits keep the Timeline in order, and change only what they are about",
          "[engine][TEST-14][TED-4][TED-5][TED-7]")
{
    const unsigned seed = GENERATE(1U, 2U, 3U, 4U, 5U, 6U);
    CAPTURE(seed);
    std::minstd_rand random(seed);
    const auto pick = [&random](Tick least, Tick most) {
        return least + static_cast<Tick>(random() % static_cast<std::uint64_t>(most - least + 1));
    };
    Sound sound;
    Project& project = sound.project;
    project.set_tempo(Tempo::from_bpm(seed % 2 == 0 ? 120.0 : 133.7));
    const Tempo tempo = project.tempo();
    const TrackId second = project.add_audio_track("Second");
    const TrackId keys = project.add_midi_track("Keys");
    const ClipId phrase = project.create_midi_clip(keys, 0).id;
    project.set_midi_clip_length(phrase, 2 * bar);
    project.set_clip_name(phrase, "Phrase");
    for (int n = 0; n < 5; ++n) {
        const ClipId audio = copy_to_timeline(project, sound.source, sound.track, n * 3 * bar);
        if (n % 3 == 0) {
            project.set_clip_stretch(audio, false);
            project.set_clip_region(audio, 1'000, 80'000);
        } else if (n % 3 == 1) {
            project.set_clip_loop(audio, true, quarter, bar + quarter);
        }
        project.set_clip_name(audio, "Audio " + std::to_string(n));
        const ClipId notes = copy_to_timeline(project, phrase, keys, n * 3 * bar);
        project.set_midi_clip_loop(notes, n % 2 == 0, quarter, 3 * quarter);
        project.set_clip_name(notes, "Notes " + std::to_string(n));
    }
    constexpr Tick all = 20 * bar;
    for (int step = 0; step < 120; ++step) {
        std::vector<std::pair<TrackId, ClipId>> clips;
        for (const Track& track : project.tracks()) {
            for (const TimelineClip& clip : track.timeline) {
                clips.emplace_back(track.id, clip.id());
            }
        }
        if (clips.empty()) {
            break;
        }
        const auto [track, clip] = clips[static_cast<std::size_t>(random() % clips.size())];
        const TimelineClip was = *project.find_clip(clip)->timeline;
        const Tick end = was.end(tempo);
        const auto before = heard(project.track(track), all, tempo);
        const auto what = pick(0, 5);
        CAPTURE(step, what, was.position, end);
        // The part of the track that may sound different.
        Tick from = 0;
        Tick to = 0;
        switch (what) {
        case 0: {
            const TrackId there = track == keys ? keys : random() % 2 == 0 ? sound.track : second;
            const Tick position = pick(0, 16 * bar);
            const bool copy = random() % 3 == 0;
            const Tick lasts = end - was.position;
            const auto moved = project.move_clips({{clip, there, position}}, copy);
            // It plays the same there.
            const TimelineClip now = *project.find_clip(moved.front())->timeline;
            CHECK(now.plays_for() == was.plays_for());
            from = copy ? position : std::min(position, was.position);
            to = std::max(position + lasts + 1, copy ? 0 : end);
            break;
        }
        case 1: {
            // It goes silent at most where it was cut.
            const Tick cut = pick(was.position, end);
            (void)project.split_clip(clip, cut);
            break;
        }
        case 2: {
            // Shorter: silent where it was, the same where it is.
            const Tick a = pick(was.position, end);
            const Tick b = pick(a, end);
            project.trim_clip(clip, a, end);
            if (b > a) {
                project.trim_clip(clip, a, b);
            }
            const TimelineClip now = *project.find_clip(clip)->timeline;
            const auto after = heard(project.track(track), all, tempo);
            for (std::size_t n = 0; n < after.size(); ++n) {
                const Tick tick = static_cast<Tick>(n) * 997;
                if (tick >= now.position && tick < now.end(tempo) && after[n] != before[n]) {
                    // Frames are counted from another tick then: one more or less.
                    REQUIRE(after[n].has_value());
                    REQUIRE(before[n].has_value());
                    REQUIRE_FALSE(now.by_ticks());
                    REQUIRE(std::abs(after[n]->second - before[n]->second) <= 1);
                }
            }
            from = was.position;
            to = end;
            break;
        }
        case 3: {
            // One after the other, so that every compiler makes the same edits.
            const Tick earlier = pick(0, was.position);
            const Tick later = end + pick(0, 2 * bar);
            project.trim_clip(clip, earlier, later);
            const TimelineClip now = *project.find_clip(clip)->timeline;
            CHECK(now.position <= was.position);
            // Whole frames counted from another tick can end just before a tick, not after it.
            CHECK(now.end(tempo) >= end - (now.by_ticks() ? 0 : 4));
            from = 0;
            to = all;
            const auto after = heard(project.track(track), all, tempo);
            for (std::size_t n = 0; n < after.size(); ++n) {
                if (before[n]) {
                    REQUIRE(after[n].has_value());
                    REQUIRE(after[n]->first == before[n]->first);
                    REQUIRE(std::abs(after[n]->second - before[n]->second)
                            <= (now.by_ticks() ? 0 : 1));
                }
            }
            break;
        }
        case 4:
            from = pick(0, 16 * bar);
            to = from + pick(10, bar);
            project.clear_timeline(track, from, to);
            // The last sample before can be a little after the tick, but no whole one.
            CHECK_FALSE(heard_at(project.track(track), from + 4, tempo).has_value());
            CHECK_FALSE(heard_at(project.track(track), to - 1, tempo).has_value());
            break;
        default:
            project.slip_clip(clip, pick(-2 * bar, 2 * bar));
            CHECK(project.find_clip(clip)->timeline->plays_for() == was.plays_for());
            from = was.position;
            to = end;
            break;
        }
        check_order(project);
        const auto after = heard(project.track(track), all, tempo);
        for (std::size_t n = 0; n < after.size(); ++n) {
            const Tick tick = static_cast<Tick>(n) * 997;
            if (tick < from || tick >= to) {
                INFO("at tick " << tick);
                REQUIRE(after[n].has_value() == before[n].has_value());
                if (after[n]) {
                    REQUIRE(after[n]->first == before[n]->first);
                    // Audio that is not stretched is counted in whole frames from its start.
                    REQUIRE(std::abs(after[n]->second - before[n]->second) <= 1);
                }
            }
        }
        if (step % 20 == 19) {
            save_project(project);
            const Project opened = open_project(project.folder());
            REQUIRE(project_document(opened) == project_document(project));
        }
    }
}

TEST_CASE("Time is inserted on all tracks, and removed again", "[engine][TED-16]")
{
    Sound sound;
    Project& project = sound.project;
    project.set_tempo(Tempo::from_bpm(131.0));
    const Tempo tempo = project.tempo();
    const ClipId across = copy_to_timeline(project, sound.source, sound.track, bar);
    const ClipId frames = copy_to_timeline(project, sound.source, sound.track, 4 * bar);
    project.set_clip_stretch(frames, false);
    project.set_clip_region(frames, 500, 90'000);
    const TrackId keys = project.add_midi_track("Keys");
    const ClipId phrase = project.create_midi_clip(keys, 0).id;
    (void)copy_to_timeline(project, phrase, keys, bar);
    (void)copy_to_timeline(project, phrase, keys, 6 * bar);
    project.set_loop_range({bar, 3 * bar});
    const Tick at = GENERATE(as<Tick>{}, 0, bar, bar + quarter + 77, 2 * bar, 4 * bar + 2 * quarter + 5);
    CAPTURE(at);
    const std::vector<Heard> before = heard(project.track(sound.track), 10 * bar, tempo, 101);
    const std::vector<Heard> notes = heard(project.track(keys), 10 * bar, tempo, 101);
    const LoopRange loop = project.loop_range();
    const Project as_it_was = project;

    project.insert_time(at, 3 * bar);
    check_order(project);
    for (Tick tick = 0; tick < 13 * bar; tick += 101) {
        CAPTURE(tick);
        for (const TrackId track : {keys, sound.track}) {
            const Heard now = heard_at(project.track(track), tick, tempo);
            if (tick >= at + 4 && tick < at + 3 * bar) {
                REQUIRE_FALSE(now.has_value());
            } else if (tick < at || tick >= at + 3 * bar) {
                const Heard was = heard_at(as_it_was.track(track), tick < at ? tick : tick - 3 * bar, tempo);
                REQUIRE(now.has_value() == was.has_value());
                REQUIRE((!now || std::abs(now->second - was->second) <= 1));
            }
        }
    }
    CHECK(project.loop_range().start == (bar >= at ? 4 * bar : bar));
    CHECK(project.loop_range().end == (3 * bar > at ? 6 * bar : 3 * bar));

    project.remove_time(at, at + 3 * bar);
    check_order(project);
    CHECK(project.loop_range() == loop);
    CHECK(heard(project.track(keys), 10 * bar, tempo, 101) == notes);
    const auto after = heard(project.track(sound.track), 10 * bar, tempo, 101);
    for (std::size_t n = 0; n < after.size(); ++n) {
        REQUIRE(after[n].has_value() == before[n].has_value());
        if (after[n]) {
            // A piece of plain audio is counted in whole frames from its own start.
            REQUIRE(std::abs(after[n]->second - before[n]->second) <= 1);
        }
    }
    // But for the cut it is the same document.
    const auto& timeline = project.track(sound.track).timeline;
    std::size_t pieces = 0;
    for (std::size_t n = 0; n + 1 < timeline.size(); ++n) {
        pieces += plays_on_into(timeline[n], timeline[n + 1], tempo) ? 1U : 0U;
    }
    CHECK(timeline.size() - pieces == 2);
    CHECK(timeline.front().id() == across);
}

TEST_CASE("Time that is removed takes what is in it along", "[engine][TED-16]")
{
    Notebook book;
    (void)book.put("First", 0, 2 * bar);
    (void)book.put("Gone", 3 * bar, bar);
    (void)book.put("Last", 6 * bar, 2 * bar);
    book.project.set_loop_range({3 * bar, 4 * bar});
    book.project.remove_time(bar, 7 * bar);
    REQUIRE(book.clips().size() == 2);
    CHECK(book.clips()[0].end(book.project.tempo()) == bar);
    CHECK(book.clips()[1].position == bar);
    CHECK(book.clips()[1].clip.midi()->start == 2 * bar);
    CHECK(book.project.loop_range() == LoopRange{bar, bar + LoopRange::least});
    CHECK_THROWS_AS(book.project.insert_time(-1, bar), std::invalid_argument);
}

TEST_CASE("A clip taken to the Timeline and back has its launch settings, and plays the same",
          "[engine][TED-19][TLN-2]")
{
    Sound sound;
    Project& project = sound.project;
    const TrackId keys = project.add_midi_track("Keys");
    const ClipId phrase = project.create_midi_clip(keys, 0).id;
    project.set_midi_clip_length(phrase, 4 * bar);
    project.set_midi_clip_region(phrase, bar, 3 * bar);
    project.set_midi_clip_loop(phrase, true, 2 * bar, bar);
    for (const ClipId clip : {phrase, sound.source}) {
        const TrackId track = project.find_clip(clip)->track;
        project.set_clip_launch_mode(clip, LaunchMode::gate);
        project.set_clip_legato(clip, true);
        project.set_clip_launch_quantization(clip, LaunchQuantization::none());
        const ClipId placed = copy_to_timeline(project, clip, track, 5 * bar);
        const ClipId back =
            project.put_in_slot(track, 2, project.as_on_timeline(placed));
        CHECK(back != placed);
        CHECK(back != clip);
        const auto was = project.find_clip(clip);
        const auto now = project.find_clip(back);
        if (was->midi != nullptr) {
            MidiClip same = *now->midi;
            same.id = clip;
            CHECK(same == *was->midi);
        } else {
            CHECK(now->audio->launch_mode == LaunchMode::gate);
            CHECK(now->audio->legato);
            CHECK(now->audio->launch_quantization == was->audio->launch_quantization);
            CHECK(now->audio->loop == was->audio->loop);
            CHECK(now->audio->start_tick == was->audio->start_tick);
            CHECK(now->audio->region_end_tick() == was->audio->region_end_tick());
        }
    }
    CHECK_THROWS_AS(project.put_in_slot(sound.track, 0, project.as_on_timeline(phrase)),
                    IncompatibleSlot);

    // Cut on the Timeline, its loop goes on in the Slot.
    const ClipId placed = copy_to_timeline(project, phrase, keys, 20 * bar);
    set_timeline_length(project, placed, 5 * bar);
    project.trim_clip(placed, 21 * bar + quarter, 22 * bar);
    const ClipId cut = project.put_in_slot(keys, 1, project.as_on_timeline(placed));
    const MidiClip& in_slot = *project.find_clip(cut)->midi;
    CHECK(in_slot.loop);
    CHECK(in_slot.start == 2 * bar + quarter);
    CHECK(in_slot.loop_begin() == 2 * bar);
    CHECK(in_slot.loop_end() == 3 * bar);
}

TEST_CASE("An empty clip is made on the Timeline of a MIDI Track", "[engine][TED-18]")
{
    Notebook book;
    const ClipId made = book.project.create_midi_clip_at(book.track, bar, 2 * bar);
    REQUIRE(book.clips().size() == 1);
    CHECK(book.clips()[0].id() == made);
    CHECK(book.clips()[0].end(book.project.tempo()) == 3 * bar);
    CHECK(book.clips()[0].clip.midi()->notes.empty());
    CHECK_THROWS_AS(book.project.create_midi_clip_at(book.track, bar, 0), std::invalid_argument);
    CHECK_THROWS_AS(book.project.create_midi_clip_at(book.audio, bar, bar), IncompatibleSlot);
}

TEST_CASE("A clip gives the song its tempo over its length, from Anchor to Anchor",
          "[engine][TMP-13]")
{
    TimelineClip placed;
    placed.position = 4 * bar;
    AudioClip audio;
    audio.name = "Drums";
    audio.audio = std::make_shared<const AudioData>(
        48'000, std::vector<std::vector<float>>{std::vector<float>(480'000, 0.1F)});
    audio.stretch = true;
    // A bar at 120 BPM lasts 96 000 frames: one a little faster, one a little slower.
    audio.anchors = {{.sample = 0, .tick = 0},
                     {.sample = 95'000, .tick = bar},
                     {.sample = 193'000, .tick = 2 * bar},
                     {.sample = 289'000, .tick = 3 * bar}};
    audio.end_tick = 3 * bar;
    placed.clip = audio;
    const auto change = [](Tick tick, double bpm, bool ramps = false) {
        return TempoChange{.tick = tick, .tempo = Tempo::from_bpm(bpm), .ramps = ramps};
    };
    const TempoMap song{Tempo::from_bpm(100.0)};
    const auto own = [&](std::size_t n) {
        const double seconds =
            static_cast<double>(audio.anchors[n + 1].sample - audio.anchors[n].sample) / 48'000.0;
        return 60.0 * 4.0 / seconds;
    };

    SECTION("one from each Anchor to the next, and the tempo of before after it")
    {
        const TakenTempo taken = tempo_taken_from(placed, song);
        CHECK(taken.refusal.empty());
        CHECK(taken.changes
              == std::vector{change(0, 100.0), change(4 * bar, 121.26), change(5 * bar, 117.55),
                             change(6 * bar, 120.0), change(7 * bar, 100.0)});
        for (std::size_t n = 0; n < 3; ++n) {
            CHECK(std::abs(taken.changes[n + 1].tempo.bpm() - own(n)) <= 0.0051);
        }
    }
    SECTION("only for what it plays, on past its last Anchor, and in place of the first tempo")
    {
        audio.start_tick = bar + bar / 2;
        audio.end_tick = 4 * bar;
        placed.clip = audio;
        placed.position = 0;
        CHECK(tempo_taken_from(placed, song).changes
              == std::vector{change(0, 117.55), change(bar / 2, 120.0),
                             change(2 * bar + bar / 2, 100.0)});
    }
    SECTION("again each time it loops")
    {
        audio.loop = true;
        audio.loop_start = bar;
        audio.loop_length = 2 * bar;
        placed.clip = audio;
        placed.length = 6 * bar;
        CHECK(tempo_taken_from(placed, song).changes
              == std::vector{change(0, 100.0), change(4 * bar, 121.26), change(5 * bar, 117.55),
                             change(6 * bar, 120.0), change(7 * bar, 117.55),
                             change(8 * bar, 120.0), change(9 * bar, 117.55),
                             change(10 * bar, 100.0)});
    }
    SECTION("changes under it go, and those around it stay")
    {
        const TempoMap changing({change(0, 100.0), change(5 * bar, 90.0), change(7 * bar, 80.0),
                                 change(9 * bar, 70.0)},
                                {{}});
        CHECK(tempo_taken_from(placed, changing).changes
              == std::vector{change(0, 100.0), change(4 * bar, 121.26), change(5 * bar, 117.55),
                             change(6 * bar, 120.0), change(7 * bar, 80.0), change(9 * bar, 70.0)});
    }
    SECTION("a ramp stops at the clip, and goes on behind it")
    {
        const TempoMap ramp({change(0, 100.0, true), change(10 * bar, 200.0)}, {{}});
        const TakenTempo taken = tempo_taken_from(placed, ramp);
        REQUIRE(taken.changes.size() == 7);
        CHECK(taken.changes[0] == change(0, 100.0, true));
        CHECK(taken.changes[1].tick == 4 * bar - TempoMap::step);
        CHECK(taken.changes[5].tick == 7 * bar);
        CHECK(taken.changes[5].ramps);
        const TempoMap after(taken.changes, {{}});
        for (Tick tick = 0; tick < 10 * bar; tick += bar / 4) {
            if (tick < 4 * bar || tick >= 7 * bar) {
                CAPTURE(tick);
                CHECK(std::abs(after.tempo_at(tick).bpm() - ramp.tempo_at(tick).bpm()) < 0.05);
            }
        }
    }
    SECTION("not without a tempo, or with one that a song cannot have")
    {
        audio.anchors[2].sample = 95'100;
        placed.clip = audio;
        CHECK(tempo_taken_from(placed, song).refusal.find("BPM") != std::string::npos);
        audio.stretch = false;
        placed.clip = audio;
        CHECK_FALSE(tempo_taken_from(placed, song).refusal.empty());
        audio.stretch = true;
        audio.audio = nullptr;
        placed.clip = audio;
        CHECK_FALSE(tempo_taken_from(placed, song).refusal.empty());
    }
}

TEST_CASE("Random edits with takes keep them as they are, and right about what is in use",
          "[engine][TEST-14][TAKE-2][TAKE-4][TAKE-9][TAKE-11]")
{
    const unsigned seed = GENERATE(1U, 2U, 3U, 4U, 5U, 6U);
    CAPTURE(seed);
    std::minstd_rand random(seed);
    const auto pick = [&random](Tick least, Tick most) {
        return least + static_cast<Tick>(random() % static_cast<std::uint64_t>(most - least + 1));
    };
    Sound sound;
    Project& project = sound.project;
    project.set_tempo(Tempo::from_bpm(seed % 2 == 0 ? 120.0 : 133.7));
    const Tempo tempo = project.tempo();
    const TrackId keys = project.add_midi_track("Keys");
    const ClipId phrase = project.create_midi_clip(keys, 0).id;
    project.set_midi_clip_length(phrase, 2 * bar);
    for (int n = 0; n < 16; ++n) {
        project.add_midi_note(phrase, {.pitch = static_cast<std::uint8_t>(40 + n),
                                        .start = n * quarter / 2,
                                        .length = quarter / 3});
    }
    for (int n = 0; n < 5; ++n) {
        const ClipId audio = copy_to_timeline(project, sound.source, sound.track, n * 3 * bar);
        if (n % 3 == 0) {
            project.set_clip_stretch(audio, false);
            project.set_clip_region(audio, 1'000, 80'000);
        } else if (n % 3 == 1) {
            project.set_clip_loop(audio, true, quarter, bar + quarter);
        }
        const ClipId notes = copy_to_timeline(project, phrase, keys, n * 3 * bar);
        project.set_midi_clip_loop(notes, n % 2 == 0, quarter, 3 * quarter);
    }
    // The frame of the noise that is heard there.
    const auto frame_heard = [&](const Track& track, Tick tick) -> std::optional<double> {
        const Heard heard = heard_at(track, tick, tempo);
        if (!heard) {
            return std::nullopt;
        }
        const auto next = std::ranges::upper_bound(track.timeline, tick, {}, &TimelineClip::position);
        const bool by_ticks = std::prev(next)->by_ticks();
        const auto place = static_cast<double>(heard->second);
        return by_ticks ? place * static_cast<double>(sound.noise.size()) / (2.0 * bar) : place;
    };
    const auto takes_of = [&project](TrackId track) { return project.track(track).takes; };
    for (int step = 0; step < 100; ++step) {
        const TrackId track = random() % 3 == 0 ? keys : sound.track;
        const auto& clips = project.track(track).timeline;
        std::vector<ClipId> takes;
        for (const auto& row : project.track(track).takes) {
            for (const TimelineClip& take : row) {
                takes.push_back(take.id());
            }
        }
        const auto takes_before = takes_of(track);
        const ProjectSnapshot before = project.snapshot();
        const auto what = pick(0, 9);
        CAPTURE(step, what);
        const std::optional<ClipId> clip =
            clips.empty() ? std::nullopt
                          : std::optional(clips[static_cast<std::size_t>(random() % clips.size())].id());
        bool moves_takes = false;
        if (what >= 6 && what <= 7 && !takes.empty()) {
            const ClipId take = takes[static_cast<std::size_t>(random() % takes.size())];
            const TimelineClip whole = *project.find_take(take)->take;
            const Tick from = pick(whole.position, whole.end(tempo));
            const Tick to = pick(from, whole.end(tempo));
            const auto used = project.use_take(take, from, to);
            if (used) {
                // At each tick it plays there what the take has.
                Track alone;
                alone.timeline = {whole};
                for (Tick tick = from + 3; tick + 3 < to; tick += 997) {
                    const Heard now = heard_at(project.track(track), tick, tempo);
                    REQUIRE(now.has_value());
                    REQUIRE(std::abs(now->second - heard_at(alone, tick, tempo)->second) <= 1);
                }
            }
        } else if (what >= 4 && what <= 7) {
            const Tick from = pick(0, 14 * bar);
            project.keep_as_takes(track, from, from + pick(quarter, 4 * bar));
            moves_takes = true;
        } else if (what == 8) {
            project.insert_time(pick(0, 14 * bar), pick(1, bar));
            moves_takes = true;
        } else if (what == 9) {
            const Tick from = pick(0, 14 * bar);
            project.remove_time(from, from + pick(1, bar));
            moves_takes = true;
        } else if (clip) {
            const TimelineClip was = *project.find_clip(*clip)->timeline;
            const Tick end = was.end(tempo);
            switch (what) {
            case 0: (void)project.move_clips({{*clip, track, pick(0, 14 * bar)}}, random() % 2 == 0); break;
            case 1: (void)project.split_clip(*clip, pick(was.position, end)); break;
            case 2: project.trim_clip(*clip, pick(was.position, end - 1), end); break;
            default: project.slip_clip(*clip, pick(-bar, bar)); break;
            }
        }
        check_order(project);
        if (!moves_takes) {
            CHECK(takes_of(track) == takes_before);
        }
        for (const Track& each : project.tracks()) {
            for (const auto& row : each.takes) {
                REQUIRE_FALSE(row.empty());
                for (std::size_t n = 0; n + 1 < row.size(); ++n) {
                    // One without Stretch ends on a sample, which can be just after a tick.
                    REQUIRE(row[n].end(tempo) <= row[n + 1].position + 4);
                }
            }
        }
        const Track& audio = project.track(sound.track);
        for (const auto& row : audio.takes) {
            for (const TimelineClip& take : row) {
                Track alone;
                alone.timeline = {take};
                const std::vector<TickSpan> used = parts_in_use(audio, take, project.tempo_map());
                const auto near_an_edge = [&](Tick tick) {
                    const auto near = [&](const TimelineClip& each) {
                        return std::abs(each.position - tick) < 4 || std::abs(each.end(tempo) - tick) < 4;
                    };
                    return near(take) || std::ranges::any_of(audio.timeline, near);
                };
                for (Tick tick = take.position; tick < take.end(tempo); tick += 4'999) {
                    const auto on_track = frame_heard(audio, tick);
                    const double apart =
                        on_track ? std::abs(*on_track - *frame_heard(alone, tick)) : 1.0e9;
                    if (near_an_edge(tick) || std::abs(apart - same_sound * rate) < 10.0) {
                        continue;
                    }
                    INFO("at tick " << tick << ", " << apart << " frames apart");
                    REQUIRE(std::ranges::any_of(used, [tick](const TickSpan& span) {
                                return tick >= span.from && tick < span.to;
                            })
                            == (apart < same_sound * rate));
                }
            }
        }
        const ProjectSnapshot after = project.snapshot(&before);
        project.restore(before);
        CHECK(project.snapshot() == before);
        project.restore(after);
        CHECK(project.snapshot() == after);
        if (step % 20 == 19) {
            save_project(project);
            REQUIRE(project_document(open_project(project.folder())) == project_document(project));
        }
    }
}
