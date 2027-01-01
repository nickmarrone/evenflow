// SPDX-License-Identifier: AGPL-3.0-or-later

// The curves of the selected clip (UI-129, CLA-2, CLA-3, CLM-1), without widgets.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/clip_curves_model.hpp>
#include <evenflow/app/lanes_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;
const AutomationPoints rise{{.tick = 0, .value = -20.0}, {.tick = bar, .value = 0.0}};

struct Rig {
    TempFolder scratch;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    ModulationModel modulation{session, engine};
    LanesModel lanes{session, engine, modulation};
    ClipCurvesModel curves{session, lanes};
    std::size_t place = session.grid().add_midi_track("Keys");
    TrackId track = session.grid().track_id(place);
    ModulationDestination volume = TrackVolumeDestination{track};
    ClipId clip{};

    Rig()
    {
        (void)session.editor().edit("Make", [&] {
            clip = session.project().create_midi_clip(track, 0).id;
            session.project().set_midi_clip_length(clip, 2 * bar);
        });
        session.grid().select_slot(place, 0);
    }
};

} // namespace

TEST_CASE("The curves of the selected clip are listed, and the one chosen stays",
          "[app][UI-129][CLA-1][CLA-3]")
{
    Rig rig;
    ClipCurvesModel& curves = rig.curves;
    auto view = curves.view();
    REQUIRE(view.shown);
    CHECK(view.items.empty());
    CHECK_FALSE(view.chosen);

    // A parameter that is chosen has no points yet.
    const auto offers = curves.offers();
    CHECK(std::ranges::any_of(offers, [&](const auto& offer) {
        return offer.destination == rig.volume && !offer.automated && !offer.open;
    }));
    curves.choose(rig.volume);
    view = curves.view();
    REQUIRE(view.chosen);
    CHECK(view.items[0].name == "Volume");
    CHECK_FALSE(view.items[0].drawn);
    CHECK(view.level == Approx(0.0));
    CHECK(view.from == 0);
    CHECK(view.to == 2 * bar);
    REQUIRE(curves.set_points(view.target, view.items[0].curve, rise, "Add Point").empty());
    CHECK(rig.session.history().undo_name() == "Add Point");
    CHECK(curves.view().points == rise);
    CHECK(curves.view().items[0].drawn);
    CHECK(curves.offers().front().automated);
    CHECK(curves.offers().front().open);

    // Its Sources are the track's, and listed whether they are drawn or not.
    REQUIRE(curves.add_source().empty());
    view = curves.view();
    REQUIRE(view.items.size() == 2);
    CHECK(view.chosen == 1U);
    CHECK(view.items[1].tag == "C1");
    CHECK(view.range == ClipCurve::range);
    const ModulatorId source = std::get<ModulatorId>(view.items[1].curve);
    REQUIRE(curves.set_points(view.target, source, {{.tick = 0, .value = 0.5}}, "Add Point")
                .empty());
    CHECK(rig.session.project().clip_curves(rig.clip).size() == 1);
    CHECK_FALSE(curves.set_points(view.target, source, {{.tick = 0, .value = 1.5}}, "Add Point")
                    .empty());

    // Another clip of the track shows the same Source, and has its own curve.
    (void)rig.session.editor().edit(
        "Make", [&] { (void)rig.session.project().create_midi_clip(rig.track, 1); });
    rig.session.grid().select_slot(rig.place, 1);
    view = curves.view();
    REQUIRE(view.chosen);
    CHECK(view.items[*view.chosen].curve == ClipCurvesModel::Curve{source});
    CHECK(view.points.empty());

    curves.choose(std::nullopt);
    rig.session.grid().select_slot(rig.place, 0);
    CHECK_FALSE(curves.view().chosen);
    CHECK(curves.view_of(source).points.size() == 1); // in its own tab
    curves.choose(rig.volume);
    CHECK(curves.view().points == rise);

    REQUIRE(curves.set_points(curves.view().target, rig.volume, {}, "Delete Points").empty());
    CHECK(rig.session.project().clip_automation(rig.clip).empty());
}

TEST_CASE("A curve has the length of its clip or one of its own", "[app][CLA-2][UI-129]")
{
    Rig rig;
    ClipCurvesModel& curves = rig.curves;
    curves.choose(rig.volume);
    const auto target = curves.view().target;
    REQUIRE(curves.set_points(target, rig.volume, rise, "Add Point").empty());
    CHECK(ClipCurvesModel::length_text(curves.view(), std::nullopt) == "The clip's");
    const auto lengths = ClipCurvesModel::lengths(curves.view());
    CHECK(ClipCurvesModel::length_text(curves.view(), lengths[0]) == "1/16");
    CHECK(ClipCurvesModel::length_text(curves.view(), lengths[2]) == "3/16");
    CHECK(ClipCurvesModel::length_text(curves.view(), quarter) == "1/4");
    CHECK(ClipCurvesModel::length_text(curves.view(), bar) == "1 bar");
    CHECK(ClipCurvesModel::length_text(curves.view(), 3 * bar) == "3 bars");
    REQUIRE(curves.set_length(target, rig.volume, quarter).empty());
    CHECK(curves.view().length == quarter);
    CHECK(curves.view().points == rise);
    // What is drawn later keeps it.
    REQUIRE(curves.set_points(target, rig.volume, {{.tick = 0, .value = -3.0}}, "Draw").empty());
    CHECK(curves.view().length == quarter);
    REQUIRE(curves.set_length(target, rig.volume, std::nullopt).empty());
    CHECK_FALSE(curves.view().length);

    CHECK(curves.text(rig.volume, -6.0) == "-6.0 dB");
    CHECK(curves.value(rig.volume, "-3") == Approx(-3.0));
}

TEST_CASE("A clip of the Timeline has curves of Sources only", "[app][UI-129][CLA-5]")
{
    Rig rig;
    ClipCurvesModel& curves = rig.curves;
    curves.choose(rig.volume);
    ClipId placed{};
    (void)rig.session.editor().edit("Make", [&] {
        placed = rig.session.project().create_midi_clip_at(rig.track, 0, bar);
    });
    rig.session.grid().select_track(rig.place);
    rig.session.grid().timeline_clips() = {placed};
    const auto view = curves.view();
    REQUIRE(view.shown);
    CHECK(view.on_timeline);
    CHECK_FALSE(view.chosen);
    CHECK(curves.offers().empty());
    REQUIRE(curves.add_source().empty());
    const auto now = curves.view();
    REQUIRE(now.chosen);
    CHECK(curves.text(now.items[*now.chosen].curve, -0.25) == "-25.0%");
    CHECK(curves.value(now.items[*now.chosen].curve, "40") == Approx(0.4));
}

TEST_CASE("The curve of an audio clip lies under its sound", "[app][UI-129][CLA-2]")
{
    Rig rig;
    ProjectSession& session = rig.session;
    const std::size_t place = session.grid().add_audio_track("Audio");
    const TrackId audio = session.grid().track_id(place);
    const auto file = rig.scratch.write(
        "one.wav", float_wav_file(48'000, {std::vector<float>(4 * 48'000, 0.1F)}));
    ClipId clip{};
    (void)session.editor().edit("Make", [&] {
        Project& project = session.project();
        clip = project.import_audio_clip(audio, 0, file, true).id;
        // The second bar has three of its four seconds.
        project.set_clip_anchors(clip, {{.sample = 0, .tick = 0},
                                        {.sample = 48'000, .tick = bar},
                                        {.sample = 4 * 48'000, .tick = 2 * bar}});
    });
    session.grid().select_slot(place, 0);
    auto view = rig.curves.view();
    CHECK_FALSE(view.seconds);
    auto wave = rig.curves.waveform(view.target);
    REQUIRE(wave);
    CHECK(wave->position_of(static_cast<double>(bar)) == Approx(0.25));
    CHECK(wave->tick_at(0.25) == Approx(static_cast<double>(bar)));

    (void)session.editor().edit("Switch",
                                [&] { session.project().set_clip_stretch(clip, false); });
    view = rig.curves.view();
    CHECK(view.seconds);
    CHECK(view.to == 4 * ClipAutomation::ticks_per_second);
    wave = rig.curves.waveform(view.target);
    REQUIRE(wave);
    CHECK(wave->position_of(static_cast<double>(ClipAutomation::ticks_per_second))
          == Approx(0.25));
    CHECK(ClipCurvesModel::position_of(
              view, ClipCurvesModel::position_text(view, ClipAutomation::ticks_per_second))
          == ClipAutomation::ticks_per_second);
    CHECK_FALSE(rig.curves.waveform({view.target.project, rig.clip}));
}

TEST_CASE("Under notes there are the velocities, the controllers or the clip's curves",
          "[app][UI-150][MID-43]")
{
    Rig rig;
    ClipCurvesModel& curves = rig.curves;
    using Below = ClipCurvesModel::Below;
    const ClipCurvesModel::Curve bend = MidiController{};
    const ClipCurvesModel::Curve wheel =
        MidiController{.kind = MidiController::Kind::control_change, .number = 1};
    CHECK(curves.view().below == Below::velocities);
    curves.choose_below(Below::controller);
    auto view = curves.view();
    REQUIRE(view.chosen);
    CHECK(view.items.size() == 122);
    CHECK(view.items[*view.chosen].curve == bend);
    CHECK(view.items[*view.chosen].name == "Pitch bend");
    CHECK(view.range.min == -8'192.0);
    CHECK(curves.set_points(view.target, wheel, {{.tick = 0, .value = 64.4}}, "Draw").empty());
    // One the clip has comes first, and to begin with.
    curves.choose_below(Below::velocities);
    CHECK_FALSE(curves.view().chosen);
    curves.choose_below(Below::controller);
    view = curves.view();
    CHECK(view.chosen == 0);
    CHECK(view.items[0].curve == wheel);
    CHECK(view.items[0].name == "CC 1: Modulation wheel");
    CHECK(view.items[0].drawn);
    CHECK(view.points == AutomationPoints{{.tick = 0, .value = 64.0}});
    CHECK(curves.text(wheel, 64.0) == "64");
    CHECK(curves.value(wheel, "127") == 127.0);
    CHECK(curves.text(bend, -8'192.0) == "-8192");

    // In semitones where the device says how far it bends.
    (void)rig.session.editor().edit("Device", [&] {
        (void)rig.session.project().add_device(rig.track, PitchGateDevice{});
    });
    CHECK(curves.text(bend, 4'096.0) == "1.00 semitones");
    CHECK(curves.value(bend, "-2") == -8'192.0);
    CHECK(curves.value(bend, "2") == 8'191.0);

    // A Source's own tab does not mind; a curve that is chosen shows here.
    CHECK(curves.add_source().empty());
    CHECK(curves.view().below == Below::curve);
    const ModulatorId source = rig.session.project().clip_modulation(rig.track).front();
    curves.choose_below(Below::velocities);
    CHECK(curves.view_of(source).chosen);
    CHECK_FALSE(curves.view().chosen);
    CHECK(curves.set_points(view.target, wheel, {}, "Clear").empty());
    CHECK(rig.session.project().find_clip(rig.clip)->midi->controllers.empty());
}

TEST_CASE("The curves of the selected note are drawn, in front of those of the others",
          "[app][MPE-4]")
{
    using Kind = NoteExpressionKind;
    Rig rig;
    Project& project = rig.session.project();
    const AutomationPoints bent{{.tick = 0, .value = 0.0}, {.tick = quarter, .value = 7.0}};
    (void)rig.session.editor().edit("Notes", [&] {
        project.add_midi_note(rig.clip, {.pitch = 60,
                                         .start = quarter,
                                         .length = quarter,
                                         .curves = NoteCurves().with(Kind::bend, bent)});
        project.add_midi_note(rig.clip, {.pitch = 64, .start = quarter, .length = quarter});
    });
    std::optional<int> selected;
    rig.curves.set_selected_notes([&](const MidiNote& note) { return selected == note.pitch; });
    rig.curves.choose(Kind::bend);
    auto view = rig.curves.view();
    CHECK(view.below == ClipCurvesModel::Below::note);
    REQUIRE(view.items.size() == 3);
    CHECK(view.items[0].name == "Bend");
    CHECK_FALSE(view.note);
    CHECK(view.others.size() == 1);
    CHECK(view.range.max == 12.0);
    // Nothing to draw into.
    CHECK_FALSE(rig.curves.set_points(view.target, Kind::bend, bent, "Draw").empty());

    // Its points lie where the note does in the clip.
    selected = 60;
    view = rig.curves.view();
    REQUIRE(view.note);
    CHECK(view.others.empty());
    REQUIRE(view.points.size() == 2);
    CHECK(view.points[0].tick == quarter);
    CHECK(view.points[1].tick == 2 * quarter);
    CHECK(rig.curves.text(Kind::bend, 7.0) == "7.00 semitones");
    CHECK(rig.curves.value(Kind::pressure, "50") == Approx(0.5));

    // Those of one that is drawn to, kept within it, and only there.
    selected = 64;
    CHECK(rig.curves
              .set_points(view.target, Kind::bend,
                          {{.tick = 0, .value = 1.0}, {.tick = 2 * quarter, .value = 15.0}}, "Draw")
              .empty());
    const auto& notes = project.find_clip(rig.clip)->midi->notes;
    REQUIRE(notes.size() == 2);
    CHECK(notes[0].curves.points(Kind::bend) == bent);
    REQUIRE(notes[1].curves.points(Kind::bend).size() == 2);
    CHECK(notes[1].curves.points(Kind::bend)[0].tick == 0);
    CHECK(notes[1].curves.points(Kind::bend)[1].tick == quarter);
    CHECK(rig.curves.view().range.max == 24.0); // so far that it is seen
}
