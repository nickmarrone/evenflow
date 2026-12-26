// SPDX-License-Identifier: AGPL-3.0-or-later

// The take rows without their window: selecting and choosing (UI-148, TAKE-5, TAKE-7),
// listening (TAKE-8), and the takes themselves (TAKE-10).

#include "recording_bench.hpp"

#include <evenflow/app/takes_model.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <utility>
#include <functional>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <vector>

using namespace evenflow::test;

namespace {

using Spans = std::vector<TickSpan>;
constexpr Tick bar = 4 * beat;

// Three takes of a bar over each other, each a level of its own, on the track "Song".
struct Rig {
    Bench bench;
    TimelineModel timeline{bench.session->editor(), bench.engine, bench.session->grid()};
    TimelineEditor clips{bench.session->editor(), bench.session->grid(), timeline};
    TakesModel takes{bench.session->editor(), bench.engine, bench.session->grid(), timeline, clips};
    TrackId track = bench.song;

    Rig()
    {
        for (const float level : {0.1F, 0.2F, 0.3F}) {
            (void)add(level, 0, bar);
        }
        takes.switch_track(track);
    }
    // At 120 BPM, so half a second for each beat.
    ClipId add(float level, Tick from, Tick length)
    {
        const std::string name = "Song " + std::to_string(++files_);
        const std::filesystem::path file = bench.folder.path() / (name + ".wav");
        write_file(file, float_wav_file(48'000, {std::vector<float>(
                                                    static_cast<std::size_t>(length / beat) * second / 2,
                                                    level)}));
        ClipId id{};
        (void)bench.session->editor().edit("Take", [&] {
            TimelineClip take = project().read_audio_clip(file, false, MediaStorage::copy);
            take.position = from;
            id = project().add_takes(track, {take}).front();
        });
        return id;
    }
    Project& project() { return bench.project(); }
    const std::vector<TimelineClip>& on_track() { return bench.clips(track); }
    Spans used(std::size_t row)
    {
        Spans all;
        for (const TakesModel::TakeView& take : takes.takes(track, row, 0, 100 * bar)) {
            all.insert(all.end(), take.used.begin(), take.used.end());
        }
        return all;
    }
    // What is heard at that tick, long after anything changed.
    float level_at(Tick tick)
    {
        REQUIRE(bench.engine.transport().locate(tick));
        bench.run(1);
        REQUIRE(bench.engine.transport().play());
        bench.run(second / 5);
        const float level = bench.sent.back();
        bench.engine.transport().stop();
        bench.run(1'024);
        return level;
    }

private:
    int files_ = 0;
};

bool near(float a, float b)
{
    return std::abs(a - b) < 0.002F;
}

} // namespace

TEST_CASE("Take rows open only where there are takes, and are named", "[app][UI-147][TAKE-10]")
{
    Rig rig;
    CHECK(rig.takes.rows(rig.track) == 3);
    CHECK(rig.takes.open(rig.track));
    CHECK(rig.takes.name(rig.track, 0) == "Take 1");
    const ClipId first = rig.project().track(rig.track).takes[0][0].id();
    CHECK(rig.takes.rename(first, "the soft one").empty());
    CHECK(rig.takes.name(rig.track, 0) == "Take 1, the soft one");
    CHECK(rig.takes.set_colour(first, Colour{1, 2, 3}).empty());
    CHECK(rig.takes.colour(first) == Colour{1, 2, 3});
    CHECK(rig.takes.takes(rig.track, 0, 0, bar)[0].clip.colour == Colour{1, 2, 3});
    CHECK(rig.takes.takes(rig.track, 0, bar, 2 * bar).empty());

    const auto kept = rig.takes.remembered();
    CHECK(kept == std::vector{static_cast<std::uint64_t>(rig.track)});
    rig.takes.switch_track(rig.track);
    CHECK_FALSE(rig.takes.open(rig.track));
    rig.takes.open_again(kept);
    CHECK(rig.takes.open(rig.track));

    TrackId bare{};
    (void)rig.bench.session->editor().edit("Add", [&] { bare = rig.project().add_audio_track("Bare"); });
    rig.takes.switch_track(bare);
    CHECK_FALSE(rig.takes.open(bare));
    rig.takes.switch_tracks({bare, rig.track}); // all that have any are
    CHECK_FALSE(rig.takes.open(rig.track));
}

TEST_CASE("A take, or the part of it that is selected, is put on the track",
          "[app][UI-148][TAKE-5][TAKE-9]")
{
    Rig rig;
    CHECK_FALSE(rig.takes.use().empty()); // nothing is selected
    CHECK(rig.takes.use_row(rig.track, 0).empty());
    CHECK(rig.used(0) == Spans{{0, bar}});
    rig.takes.select(rig.track, 2, 3 * beat, beat); // from right to left
    CHECK(rig.takes.selected() == TakesModel::Selected{rig.track, 2, beat, 3 * beat});
    CHECK(rig.takes.use().empty());
    CHECK(rig.used(2) == Spans{{beat, 3 * beat}});
    CHECK(rig.used(0) == Spans{{0, beat}, {3 * beat, bar}});
    CHECK(rig.bench.session->undo());
    CHECK(rig.used(0) == Spans{{0, bar}});

    // Either a take is selected or a clip.
    rig.clips.select(rig.on_track()[0].id());
    CHECK_FALSE(rig.takes.selected());
    rig.takes.select(rig.project().track(rig.track).takes[1][0].id());
    CHECK_FALSE(rig.clips.anything_selected());
    CHECK(rig.takes.selected() == TakesModel::Selected{rig.track, 1, 0, bar});

    // Of a row with several it is the one at the position, if there is one.
    (void)rig.add(0.4F, 2 * bar, bar);
    rig.takes.clear_selection();
    REQUIRE(rig.bench.engine.transport().locate(bar + beat));
    rig.bench.run(256);
    CHECK_FALSE(rig.takes.use_row(rig.track, 2).empty());
    rig.takes.select_next(rig.track, 2, true, 5 * bar);
    CHECK(rig.takes.selected()->from == 2 * bar);
    rig.takes.select_next(rig.track, 2, true, 0);
    CHECK(rig.takes.selected()->from == 2 * bar);
    rig.takes.select_next(rig.track, 2, false, 0);
    CHECK(rig.takes.selected()->from == 0);

    rig.bench.session->edit_lock().set(true);
    const auto before = rig.on_track();
    CHECK_FALSE(rig.takes.use().empty());
    CHECK(rig.on_track() == before);
}

TEST_CASE("Next and previous take keep the edges of what is selected", "[app][TAKE-7]")
{
    Rig rig;
    CHECK_FALSE(rig.takes.use_next(true).empty()); // nothing is selected
    rig.takes.select(rig.track, 2, beat, 3 * beat);
    CHECK(rig.takes.use().empty());
    CHECK(rig.takes.use_next(true).empty());
    CHECK(rig.takes.selected()->row == 1);
    CHECK(rig.used(1) == Spans{{beat, 3 * beat}});
    CHECK(rig.used(2).empty());

    // The clip that it made.
    rig.clips.select(rig.on_track()[0].id());
    CHECK(rig.takes.use_next(true).empty());
    CHECK(rig.used(0) == Spans{{beat, 3 * beat}});
    REQUIRE(rig.on_track().size() == 1);
    CHECK(rig.clips.is_selected(rig.on_track()[0].id()));
    CHECK(rig.takes.use_next(true) == "There is no take below.");
    CHECK(rig.takes.use_next(false).empty());
    CHECK(rig.used(1) == Spans{{beat, 3 * beat}});
    CHECK(rig.bench.session->undo());
    CHECK(rig.used(0) == Spans{{beat, 3 * beat}});

    // Over one that is shorter and back again.
    (void)rig.add(0.4F, 0, 2 * beat);
    rig.clips.select(rig.on_track()[0].id());
    for (int n = 0; n < 3; ++n) {
        CHECK(rig.takes.use_next(false).empty());
    }
    CHECK(rig.used(3) == Spans{{beat, 2 * beat}});
    CHECK(rig.used(2) == Spans{{2 * beat, 3 * beat}});
    CHECK(rig.takes.use_next(false) == "There is no take above.");
    CHECK(rig.takes.use_next(true).empty());
    CHECK(rig.used(2) == Spans{{beat, 3 * beat}});

    // A time, which stays selected.
    const std::size_t row = rig.bench.session->grid().track_position(rig.track).value();
    rig.clips.select_time(2 * beat, bar, row, row);
    CHECK(rig.takes.use_next(true).empty());
    CHECK(rig.used(1) == Spans{{2 * beat, bar}});
    CHECK(rig.clips.time().has_value());
}

TEST_CASE("The next take is heard without a click while the loop goes round", "[app][TAKE-7]")
{
    Rig rig;
    CHECK(rig.takes.use_row(rig.track, 2).empty());
    rig.project().set_loop_range({.start = 0, .end = bar});
    rig.project().set_loops(true);
    rig.bench.session->editor().hand_over();
    rig.clips.select(rig.on_track()[0].id());
    REQUIRE(rig.bench.engine.transport().play());
    rig.bench.run(second / 2);
    const std::size_t from = rig.bench.sent.size();
    for (const float level : {0.2F, 0.1F, 0.2F, 0.3F}) {
        CHECK(rig.takes.use_next(level < rig.bench.sent.back()).empty());
        rig.bench.run(second / 3 + 77);
        CHECK(near(rig.bench.sent.back(), level));
    }
    // Every join is a slope; only where the loop goes round do the files begin and end.
    float steepest = 0.0F;
    for (std::size_t n = from; n < rig.bench.sent.size(); ++n) {
        steepest = std::max(steepest, std::abs(rig.bench.sent[n] - rig.bench.sent[n - 1]));
    }
    CHECK(steepest < 0.01F);
}

TEST_CASE("A row that is listened to plays in place of the clips, and is not kept",
          "[app][TAKE-8]")
{
    Rig rig;
    CHECK(rig.takes.use_row(rig.track, 0).empty());
    CHECK(near(rig.level_at(beat), 0.1F));
    const std::size_t steps = rig.bench.session->history().position();
    rig.bench.session->edit_lock().set(true); // it is no edit
    rig.takes.switch_listening(rig.track, 2);
    CHECK(rig.takes.listens(rig.track, 2));
    CHECK(near(rig.level_at(beat), 0.3F));
    rig.takes.switch_listening(rig.track, 1); // one at a time
    CHECK_FALSE(rig.takes.listens(rig.track, 2));
    CHECK(near(rig.level_at(beat), 0.2F));
    CHECK(rig.bench.session->history().position() == steps);
    rig.bench.session->edit_lock().set(false);

    // Edits of the track go on under it, and the export has the clips.
    rig.project().set_track_pan(rig.track, -1.0);
    CHECK(rig.takes.use_row(rig.track, 2).empty());
    CHECK(near(rig.level_at(beat), 0.2F));
    Engine other;
    other.update(rig.project());
    OfflineRenderer renderer(
        other, {.sample_rate = 48'000.0, .max_block_frames = 256, .output_channels = 2});
    REQUIRE(other.transport().play());
    CHECK(near(renderer.render(10'000)[0].back(), 0.3F));

    // The row keeps being heard when one under it goes, and not once it has gone itself.
    CHECK(rig.takes.remove(rig.project().track(rig.track).takes[0][0].id()).empty());
    CHECK(rig.takes.listens(rig.track, 0));
    CHECK(near(rig.level_at(beat), 0.2F));
    CHECK(rig.takes.remove(rig.project().track(rig.track).takes[0][0].id()).empty());
    CHECK_FALSE(rig.takes.listens(rig.track, 0));
    CHECK(near(rig.level_at(beat), 0.3F));
}

TEST_CASE("Listen rests while Main is recorded", "[app][TAKE-8][TRK-33]")
{
    Rig rig;
    CHECK(rig.takes.use_row(rig.track, 0).empty());
    TrackId whole{};
    (void)rig.bench.session->editor().edit("Take Main", [&] {
        whole = rig.project().add_audio_track("Whole");
        rig.project().set_main_input(whole);
    });
    rig.bench.run(256);
    rig.bench.engine.recorder().arm(whole, true);
    rig.takes.switch_listening(rig.track, 2);
    CHECK(near(rig.level_at(beat), 0.3F));
    rig.bench.record().toggle();
    rig.bench.run(256);
    CHECK(rig.bench.engine.recorder().records_main());
    CHECK(near(rig.level_at(beat), 0.1F));
    CHECK(rig.takes.listens(rig.track, 2));
    // Stopping the transport ended the recording.
    rig.bench.run_until([&] { return !rig.bench.engine.recorder().records_main(); });
    // What was recorded is then on that track, and sounds too.
    rig.bench.run_until([&] { return !rig.bench.clips(whole).empty(); });
    CHECK(rig.bench.session->editor()
              .edit("Mute", [&] { rig.project().set_track_mute(whole, true); })
              .empty());
    CHECK(near(rig.level_at(beat), 0.3F));
}

TEST_CASE("Takes are deleted, and copied to a track and a Slot", "[app][TAKE-10]")
{
    Rig rig;
    rig.takes.select(rig.track, 1, beat, 2 * beat);
    const CopiedClips copied = rig.takes.copied();
    REQUIRE(copied.count() == 1);
    CHECK(copied.rows[0].clips[0].position == 0);
    REQUIRE(rig.bench.engine.transport().locate(2 * bar));
    rig.bench.run(256);
    CHECK(rig.clips.paste(copied).empty());
    REQUIRE(rig.on_track().size() == 1);
    CHECK(rig.on_track()[0].position == 2 * bar);
    CHECK(rig.on_track()[0].end(rig.project().tempo_map()) == 2 * bar + beat);
    CHECK(rig.bench.session->grid()
              .put_clips(copied, *rig.bench.session->grid().track_position(rig.track), 0)
              .empty());
    CHECK_FALSE(rig.project().track(rig.track).slots[0].empty());

    CHECK(rig.takes.use_row(rig.track, 0).empty());
    CHECK(rig.takes.can_remove_unused({rig.track}));
    CHECK(rig.takes.remove_unused({rig.track}).empty());
    CHECK(rig.takes.rows(rig.track) == 1);
    CHECK_FALSE(rig.takes.can_remove_unused({rig.track}));
    CHECK_FALSE(rig.takes.remove_unused({rig.track}).empty());
    rig.takes.select_next(rig.track, 0, true, 0);
    CHECK(rig.takes.remove_selected().empty());
    CHECK(rig.takes.rows(rig.track) == 0);
    CHECK_FALSE(rig.takes.open(rig.track));
    CHECK(rig.bench.session->undo());
    CHECK(rig.takes.open(rig.track));
}

TEST_CASE("With Lock on, of all that records and is recorded only an empty Slot of an armed track "
          "is filled",
          "[app][UI-154]")
{
    Rig rig;
    Bench& bench = rig.bench;
    ProjectSession& session = *bench.session;
    const TrackId armed = bench.armed("Voice", "Mic");
    const TrackId other = bench.armed("Other", "Line");
    session.inputs().click(other, false);
    REQUIRE_FALSE(bench.engine.recorder().is_armed(other));
    const ClipId take = rig.project().track(rig.track).takes[1][0].id();
    rig.takes.select(take);
    int told = 0;
    session.edit_lock().on_held_back = [&told] { ++told; };
    session.edit_lock().set(true);
    const std::string before = project_document(rig.project());
    const std::vector<std::pair<const char*, std::function<void()>>> held{
        {"Arm", [&] { (void)session.inputs().click(other, false); }},
        {"Arm this alone", [&] { (void)session.inputs().click(other, true); }},
        {"Record", [&] { session.recorder().toggle(); }},
        {"Punch", [&] { session.recorder().set_punches(!session.recorder().settings().punches); }},
        {"Add notes",
         [&] { session.recorder().set_adds_notes(!session.recorder().settings().adds_notes); }},
        {"Use", [&] { (void)rig.takes.use(); }},
        {"Use of a row", [&] { (void)rig.takes.use_row(rig.track, 1); }},
        {"a take named", [&] { (void)rig.takes.rename(take, "Best"); }},
        {"a take coloured", [&] { (void)rig.takes.set_colour(take, Colour{1, 2, 3}); }},
        {"a take deleted", [&] { (void)rig.takes.remove(take); }},
        {"the selected takes deleted", [&] { (void)rig.takes.remove_selected(); }},
        {"the unused takes deleted", [&] { (void)rig.takes.remove_unused({rig.track}); }},
        {"an input chosen",
         [&] {
             const auto at = *session.grid().track_position(other);
             (void)session.mixer().set_hardware_input(at, "Both");
         }},
    };
    for (const auto& [what, try_it] : held) {
        CAPTURE(what);
        told = 0;
        try_it();
        CHECK(told > 0);
        CHECK(project_document(rig.project()) == before);
        CHECK(session.recorder().state() == RecordModel::State::off);
        CHECK(bench.engine.recorder().is_armed(armed));
        CHECK_FALSE(bench.engine.recorder().is_armed(other));
    }

    // What is no edit goes on: listening, the count-in, and letting go of an armed track.
    told = 0;
    rig.takes.switch_listening(rig.track, 0);
    CHECK(rig.takes.listens(rig.track, 0));
    rig.takes.switch_listening(rig.track, 0);
    session.recorder().set_count_in(2);
    CHECK(session.recorder().settings().count_in == 2);
    CHECK(session.slots().press(armed, 0).empty());
    CHECK(session.slots().busy());
    bench.run(5 * second); // two bars of count-in, and a second
    CHECK(session.slots().press(armed, 0).empty());
    bench.run_until([&] { return !session.slots().busy(); });
    CHECK_FALSE(rig.project().track(armed).slots[0].empty());
    (void)session.inputs().click(armed, false);
    CHECK_FALSE(bench.engine.recorder().is_armed(armed));
    CHECK(told == 0);
}
