// SPDX-License-Identifier: AGPL-3.0-or-later

// One clip in the place of several (TED-9): what it plays against what they did.

#include "timeline_rig.hpp"

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/consolidate.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;

namespace {

ClipId put(Project& project, const TrackSpan& span, TimelineClip clip)
{
    project.clear_timeline(span.track, span.from, span.to);
    return project.place_clip(span.track, std::move(clip), span.from);
}

// Renders it and puts the new clip there.
ClipId consolidate(Project& project, const TrackSpan& span)
{
    const auto file = project.folder() / "media" / "made.wav";
    std::filesystem::create_directories(file.parent_path());
    ConsolidatingRender work =
        render_of(project, span, file, static_cast<std::uint32_t>(rate), 256);
    TimelineExport render(std::move(work.project), std::move(work.settings));
    while (render.running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    INFO(render.failure());
    REQUIRE(render.state() == TimelineExport::State::done);
    TimelineClip clip = consolidated_audio(project, span, file);
    CHECK(clip.clip.audio()->file == std::filesystem::path("media") / "made.wav");
    return put(project, span, std::move(clip));
}

// The loudest that the two are apart.
float apart(const std::vector<float>& a, const std::vector<float>& b)
{
    float most = 0.0F;
    for (std::size_t n = 0; n < a.size(); ++n) {
        if (std::abs(a[n] - b[n]) > most) {
            most = std::abs(a[n] - b[n]);
            UNSCOPED_INFO("frame " << n << ": " << a[n] << " and " << b[n]);
        }
    }
    return most;
}

} // namespace

TEST_CASE("Consolidated notes are those that were heard", "[engine][TED-9]")
{
    Notes rig(256);
    Project& project = rig.project;
    const ClipId phrase = rig.clip({{.pitch = 60, .start = 0, .length = quarter, .velocity = 90},
                                    {.pitch = 64, .start = quarter, .length = 2 * quarter},
                                    {.pitch = 67, .start = 3 * quarter, .length = 3 * quarter}});
    TimelineClip placed = project.as_on_timeline(phrase);
    placed.clip->loop = true;
    placed.length = 3 * bar + quarter; // the last pass is cut short
    project.place_clip(rig.track, placed, bar);
    // Begins in the middle of a note, which is not heard, and is cut in one, which is.
    placed.clip.midi()->start = 2 * quarter;
    placed.length = 2 * bar;
    const ClipId second = project.place_clip(rig.track, placed, 5 * bar);
    REQUIRE(project.split_clip(second, 5 * bar + 2 * quarter));
    placed.clip->active = false;
    project.place_clip(rig.track, placed, 8 * bar);

    // From the middle of a note to the middle of one.
    const Tick from = GENERATE(Tick{0}, bar + quarter + quarter / 2);
    const Tick to = GENERATE(5 * bar + 3 * quarter, 10 * bar);
    CAPTURE(from, to);
    const TrackSpan span{.track = rig.track, .from = from, .to = to};
    const auto before = notes_by_hand(project.track(rig.track), from, to, Tempo{});
    REQUIRE_FALSE(before.empty());
    const ClipId made = put(project, span, consolidated_notes(project, span));
    const auto found = clips_in(project, span);
    REQUIRE(found.size() == 1);
    CHECK(found[0].id() == made);
    CHECK(found[0].position == from);
    CHECK(found[0].end(project.tempo_map()) == to);
    CHECK(valid_notes(found[0].clip.midi()->notes));
    CHECK(found[0].clip->name == placed.clip->name);
    CHECK(notes_by_hand(project.track(rig.track), from, to, Tempo{}) == before);
}

TEST_CASE("A note that is consolidated from its middle on keeps that part of its curves",
          "[engine][TED-9][MPE-3]")
{
    Notes rig(256);
    Project& project = rig.project;
    const ClipId phrase = rig.clip(
        {{.pitch = 60,
          .start = 0,
          .length = 2 * quarter,
          .curves = NoteCurves().with(NoteExpressionKind::bend,
                                      {{.tick = 0, .value = 0.0},
                                       {.tick = 2 * quarter, .value = 8.0}})}});
    TimelineClip placed = project.as_on_timeline(phrase);
    placed.clip->loop = false;
    project.place_clip(rig.track, placed, 0);
    const TrackSpan span{.track = rig.track, .from = quarter, .to = 2 * quarter};
    const TimelineClip made = consolidated_notes(project, span);
    REQUIRE(made.clip.midi()->notes.size() == 1);
    const MidiNote& note = made.clip.midi()->notes.front();
    CHECK(note.start == 0);
    CHECK(note.length == quarter);
    CHECK(std::abs(note.curves.value_at(NoteExpressionKind::bend, 0) - 4.0) < 0.01);
    CHECK(std::abs(note.curves.value_at(NoteExpressionKind::bend, quarter / 2) - 6.0) < 0.02);
}

TEST_CASE("A consolidated clip sounds as those before it did", "[engine][TED-9][acceptance]")
{
    Sound rig;
    Project& project = rig.project;
    const Tempo tempo = GENERATE(Tempo::from_bpm(120.0), Tempo::from_bpm(127.35));
    CAPTURE(tempo.bpm());
    project.set_tempo(tempo);
    const TimelineClip whole = project.as_on_timeline(rig.source);
    // Stretched, or as fast as it is; softer, with fades, transposed, backwards, looped.
    const ClipId first = project.place_clip(rig.track, whole, 0);
    project.set_clip_gain_db(first, -6.0);
    REQUIRE(project.split_clip(first, bar / 2));
    TimelineClip own = whole;
    own.clip.audio()->stretch = false;
    own.clip.audio()->start = 1'001;
    own.clip.audio()->end = 90'000;
    const ClipId second = project.place_clip(rig.track, own, 2 * bar);
    project.set_clip_fade_in(second, {.length = 20'000, .curve = 0.5});
    const ClipId third = project.place_clip(rig.track, whole, 4 * bar);
    project.set_clip_stretch_mode(third, StretchMode::high_quality);
    project.set_clip_transpose(third, 3);
    TimelineClip turned = whole;
    turned.clip->loop = true;
    turned.clip->loop_length = bar;
    turned.length = 3 * bar;
    const ClipId fourth = project.place_clip(rig.track, turned, 6 * bar);
    project.reverse_clip(fourth);
    project.set_crossfade(third, Crossfade{.length = quarter});

    const Tick from = bar / 4;
    const TrackSpan span{.track = rig.track, .from = from, .to = 10 * bar};
    const auto frames = static_cast<std::size_t>(frame_of(10 * bar, from, tempo)) + 4'800;
    const std::vector<float> before = rig.render(frames, 256, from);
    const ClipId made = consolidate(project, span);
    REQUIRE(clips_in(project, span).size() == 1);
    CHECK(clips_in(project, span)[0].id() == made);
    const std::vector<float> after = rig.render(frames, 256, from);
    CHECK(apart(before, after) < 1.0e-6F);
    CHECK(project.track(rig.track).timeline.size() == 2); // the clip it was cut out of
}

TEST_CASE("A consolidated clip plays its file directly at each tempo it was made at",
          "[engine][TED-9][AUD-32]")
{
    Sound rig;
    Project& project = rig.project;
    TimelineClip own = project.as_on_timeline(rig.source);
    own.clip.audio()->stretch = false;
    project.place_clip(rig.track, own, 0);
    project.place_clip(rig.track, own, 3 * bar);
    project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                               {.tick = bar, .tempo = Tempo::from_bpm(90.0)},
                               {.tick = 4 * bar, .tempo = Tempo::from_bpm(150.0)}});
    const auto frames = static_cast<std::size_t>(14 * rate);
    const std::vector<float> before = rig.render(frames, 256);
    (void)consolidate(project, {.track = rig.track, .from = 0, .to = 6 * bar});
    CHECK(apart(before, rig.render(frames, 256)) < 1.0e-6F);

    // An Anchor for each beat of a ramp.
    Sound other;
    other.project.place_clip(other.track, own, 0);
    other.project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0), .ramps = true},
                                     {.tick = 2 * bar, .tempo = Tempo::from_bpm(90.0)}});
    const TrackSpan span{.track = other.track, .from = 0, .to = 3 * bar};
    (void)consolidate(other.project, span);
    const auto anchors = clips_in(other.project, span)[0].clip.audio()->anchors;
    REQUIRE(anchors.size() == 10);
    CHECK(anchors[3].tick == 3 * quarter);
    CHECK(anchors[8].tick == 2 * bar);
}

TEST_CASE("The part to consolidate goes from the first to the last clip with their crossfades",
          "[engine][TED-9]")
{
    Sound rig;
    Project& project = rig.project;
    const TimelineClip whole = project.as_on_timeline(rig.source);
    const ClipId first = project.place_clip(rig.track, whole, 0);
    const ClipId second = *project.split_clip(first, bar);
    const ClipId third = project.place_clip(rig.track, whole, 4 * bar);
    CHECK_FALSE(span_of(project, rig.track, {}));
    CHECK(span_of(project, rig.track, {third, first})
          == TrackSpan{.track = rig.track, .from = 0, .to = 6 * bar});
    CHECK(span_of(project, rig.track, {second})
          == TrackSpan{.track = rig.track, .from = bar, .to = 2 * bar});
    project.set_crossfade(first, Crossfade{.length = quarter});
    CHECK(span_of(project, rig.track, {second})
          == TrackSpan{.track = rig.track, .from = bar - quarter / 2, .to = 2 * bar});
}

TEST_CASE("The curves of Clip Modulation become one with the clips", "[engine][TED-9][CLM-1]")
{
    Notes rig(256);
    Project& project = rig.project;
    const ModulatorId source = project.add_clip_modulation(rig.track);
    const ClipId phrase = rig.clip({});
    project.set_clip_curve(phrase, source,
                           {{.tick = 0, .value = -1.0}, {.tick = bar, .value = 1.0}});
    TimelineClip placed = project.as_on_timeline(phrase);
    placed.clip->loop = true;
    placed.length = 2 * bar;
    project.place_clip(rig.track, placed, bar);
    placed.clip->curves.clear();
    project.place_clip(rig.track, placed, 4 * bar);

    const TimelineClip made =
        consolidated_notes(project, {.track = rig.track, .from = 0, .to = 6 * bar});
    REQUIRE(made.clip->curves.size() == 1);
    CHECK(made.clip->curves[0].source == source);
    const auto at = [&](Tick tick) {
        return ClipCurve::range.setting_at(
            travel_at(*made.clip->curves[0].points, ClipCurve::range, tick));
    };
    CHECK(std::abs(at(bar / 2)) < 1e-9);
    CHECK(std::abs(at(bar + bar / 4) + 0.5) < 1e-9);
    CHECK(std::abs(at(2 * bar + bar / 4) + 0.5) < 1e-9); // the second pass
    CHECK(std::abs(at(2 * bar + 3 * quarter) - 0.5) < 1e-9);
    CHECK(std::abs(at(3 * bar + quarter)) < 1e-9);
    CHECK(std::abs(at(5 * bar)) < 1e-9);
}
