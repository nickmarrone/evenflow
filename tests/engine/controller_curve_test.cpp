// SPDX-License-Identifier: AGPL-3.0-or-later

// The curves of the controllers in MIDI clips (MID-43 to MID-45): what they are, what they play,
// and that edits of clips take them along.

#include "midi_bytes.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/consolidate.hpp>
#include <evenflow/engine/controller_curve.hpp>
#include <evenflow/engine/midi_file.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <map>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using evenflow::test::midi_file_bytes;
using evenflow::test::MidiTrackBytes;

namespace {

constexpr MidiController bend{};
constexpr MidiController pressure{.kind = MidiController::Kind::channel_pressure};
constexpr MidiController control(std::uint8_t number)
{
    return {.kind = MidiController::Kind::control_change, .number = number};
}

AutomationPoints steps(const std::vector<std::pair<Tick, int>>& all)
{
    AutomationPoints points;
    for (const auto& [tick, value] : all) {
        points.push_back({.tick = tick, .value = static_cast<double>(value), .hold = true});
    }
    return points;
}

// What the port was told of a controller up to and with that frame.
std::optional<int> told(const Notes& rig, const MidiController& which, std::int64_t frame)
{
    std::optional<int> last;
    for (const auto& event : rig.device.midi_events(0)) {
        if (static_cast<std::int64_t>(event.frame) <= frame
            && MidiController::of(event.message) == which) {
            last = MidiController::step_of(event.message);
        }
    }
    return last;
}

const std::vector<ControllerCurve>& curves_of(const Project& project, ClipId clip)
{
    return project.find_clip(clip)->midi->controllers;
}

} // namespace

TEST_CASE("A controller's curve goes through its steps", "[engine][MID-43]")
{
    const ControllerCurve slope(control(1), {{.tick = 0, .value = 10.0},
                                             {.tick = quarter, .value = 90.0},
                                             {.tick = quarter, .value = 20.0}});
    CHECK(slope.value_at(0) == 10);
    CHECK(slope.value_at(quarter / 2) == 50);
    CHECK(slope.value_at(quarter - 1) == 90);
    CHECK(slope.value_at(quarter) == 20);
    CHECK(slope.value_at(2 * bar) == 20);
    // Each of them, once.
    REQUIRE(slope.steps().size() == 82);
    for (std::size_t n = 0; n < 81; ++n) {
        CHECK(slope.steps()[n].value == static_cast<int>(n) + 10);
    }
    CHECK(slope.next_change(quarter - 1) == quarter);
    CHECK_FALSE(slope.next_change(quarter));

    // What is played keeps each step, and drops what says nothing new.
    ControllerTake take;
    take.add(100, MidiMessage::pitch_bend(3, 9'000));
    take.add(100, MidiMessage::pitch_bend(3, 9'001));
    take.add(150, MidiMessage::pitch_bend(3, 9'001));
    take.add(200, MidiMessage::control_change(0, 7, 5));
    take.add(200, MidiMessage::note_on(0, 60, 100));
    take.add(200, MidiMessage::program_change(0, 4));
    take.add(200, MidiMessage::control_change(0, 123, 0)); // to the whole device
    const std::vector<ControllerCurve> made = take.curves();
    REQUIRE(made.size() == 2);
    CHECK(made[0].controller == bend);
    CHECK(made[0].points() == steps({{0, 0}, {100, 9'001 - 8'192}}));
    CHECK(made[1].controller == control(7));
    CHECK(made[1].points() == steps({{200, 5}}));

    CHECK(points_refusal(control(120), steps({{0, 0}})));
    CHECK(points_refusal(control(1), steps({{0, 128}})));
    CHECK(points_refusal(control(1), {{.tick = 0, .value = 1.5}}));
    CHECK(points_refusal(bend, steps({{0, -8'193}})));
    CHECK(points_refusal(bend, {}));
    CHECK_FALSE(points_refusal(bend, steps({{0, -8'192}, {5, 8'191}})));
}

TEST_CASE("A clip plays its controllers, from wherever it begins", "[engine][MID-43][MID-44]")
{
    const std::uint32_t block = GENERATE(16u, 128u, 441u, 4096u);
    const Tick from = GENERATE(Tick{0}, quarter / 2, bar + 3 * quarter + 7);
    CAPTURE(block, from);
    Notes rig(block);
    const ClipId clip = rig.clip({{.pitch = 60, .start = quarter / 2, .length = quarter}});
    AutomationPoints wheel;
    for (int n = 0; n < 200; ++n) {
        wheel.push_back({.tick = n * 1'600, .value = (n * 37 % 160) * 50.0 + 1.0, .hold = true});
    }
    rig.project.set_controller_curve(clip, bend, wheel);
    rig.project.set_controller_curve(clip, control(64), steps({{0, 127}}));
    rig.project.set_controller_curve(clip, pressure,
                                     {{.tick = 0, .value = 1.0}, {.tick = bar, .value = 127.0}});
    rig.project.set_controller_curve(clip, control(1), steps({{quarter, 80}, {2 * quarter, 40}}));
    TimelineClip placed = rig.project.as_on_timeline(clip);
    placed.clip->loop = true;
    placed.length = 2 * bar + quarter;
    rig.project.place_clip(rig.track, placed, 0);
    rig.play(from);
    const std::int64_t ends = frame_of(2 * bar + quarter, from, Tempo{});
    rig.device.step(static_cast<std::size_t>(ends) + 10'000);

    const MidiClip& plays = *rig.project.track(rig.track).timeline[0].clip.midi();
    std::size_t wrong = 0;
    for (const ControllerCurve& curve : plays.controllers) {
        for (std::int64_t frame = 0; frame < ends; frame += 25) {
            const Tick at = (from + frame * 336 / 100) % bar;
            const auto heard = told(rig, curve.controller, frame);
            wrong += heard == curve.value_at(at) ? 0U : 1U;
        }
        // Then what would hang goes back, and the wheel beside it stays.
        const auto after = told(rig, curve.controller, ends);
        CHECK(after == (curve.controller.rests() ? 0 : curve.value_at(quarter - 1)));
    }
    CHECK(wrong == 0);
    // Before the first note, though it is on the same frame.
    const auto& events = rig.device.midi_events(0);
    REQUIRE(events.size() > 4);
    for (std::size_t n = 0; n < 4; ++n) {
        CHECK(events[n].frame == 0);
        CHECK(MidiController::of(events[n].message));
    }
}

TEST_CASE("A stopped or replaced clip leaves no bend, pressure or pedal", "[engine][MID-44]")
{
    const int how = GENERATE(0, 1, 2, 3);
    CAPTURE(how);
    Notes rig(128);
    rig.project.set_launch_quantization(LaunchQuantization::none());
    const ClipId clip = rig.clip({{.pitch = 60, .start = 0, .length = bar}});
    const ClipId other = rig.project.create_midi_clip(rig.track, 1).id;
    rig.project.set_controller_curve(other, bend, steps({{0, 77}}));
    for (const auto& [which, value] : std::map<MidiController, int>{
             {bend, 5'000}, {pressure, 90}, {control(64), 127}, {control(1), 50}}) {
        rig.project.set_controller_curve(clip, which, steps({{0, value}}));
    }
    rig.engine.update(rig.project);
    rig.device.start();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.device.step(10'000);
    CHECK(told(rig, bend, 10'000) == 5'000);
    if (how == 0) {
        REQUIRE(rig.engine.transport().stop());
    } else if (how == 1) {
        REQUIRE(rig.engine.launch_clip(rig.track, other));
    } else if (how == 2) {
        rig.project.remove_clip(rig.track, 0);
        rig.engine.update(rig.project);
    } else {
        rig.engine.stop_all_sound();
    }
    rig.device.step(10'000);
    CHECK(told(rig, bend, 20'000) == (how == 1 ? 77 : 0));
    CHECK(told(rig, pressure, 20'000) == 0);
    CHECK(told(rig, control(64), 20'000) == 0);
    CHECK(told(rig, control(1), 20'000) == 50);
}

TEST_CASE("Controller curves are saved, undone, and copied with their clip",
          "[engine][MID-43][PRJ-49]")
{
    Notes rig(128);
    Project& project = rig.project;
    const ClipId clip = rig.clip({{.pitch = 60, .start = 0, .length = quarter}});
    const ProjectSnapshot before = project.snapshot();
    project.set_controller_curve(clip, control(7), steps({{0, 100}, {quarter, 0}}));
    project.set_controller_curve(clip, bend, {{.tick = 5, .value = -8'192.0, .curve = 0.5},
                                              {.tick = 900, .value = 8'191.0}});
    project.set_controller_curve(clip, pressure, steps({{0, 3}}));
    const std::vector<ControllerCurve> made = curves_of(project, clip);
    REQUIRE(made.size() == 3);
    CHECK(made[0].controller == bend);
    CHECK(made[1].controller == pressure);
    CHECK_THROWS_AS(project.set_controller_curve(clip, bend, steps({{0, 9'000}})),
                    std::invalid_argument);
    CHECK(curves_of(project, clip) == made);

    const ClipId placed = project.place_clip(rig.track, project.as_on_timeline(clip), bar);
    CHECK(curves_of(project, placed) == made);
    // Cut in two and joined again.
    REQUIRE(project.split_clip(placed, bar + quarter / 2));
    for (const TimelineClip& half : project.track(rig.track).timeline) {
        CHECK(half.clip.midi()->controllers == made);
    }

    save_project(project);
    const Project opened = open_project(project.folder());
    CHECK(curves_of(opened, clip) == made);
    CHECK(curves_of(opened, placed) == made);

    project.set_controller_curve(clip, bend, {});
    CHECK(curves_of(project, clip).size() == 2);
    project.restore(before);
    CHECK(curves_of(project, clip).empty());
}

TEST_CASE("The controllers of consolidated clips are those that were heard", "[engine][MID-43][TED-9]")
{
    Notes rig(128);
    Project& project = rig.project;
    const ClipId clip = rig.clip({{.pitch = 60, .start = 0, .length = quarter}});
    project.set_controller_curve(clip, bend, {{.tick = 0, .value = 0.0},
                                              {.tick = 3 * quarter, .value = 6'000.0}});
    project.set_controller_curve(clip, control(1), steps({{0, 9}, {quarter, 80}}));
    TimelineClip placed = project.as_on_timeline(clip);
    placed.clip->loop = true;
    placed.length = 2 * bar;
    project.place_clip(rig.track, placed, bar);
    placed.clip.midi()->start = 2 * quarter; // begins in the middle
    placed.length = bar;
    project.place_clip(rig.track, placed, 4 * bar);

    const Tick from = GENERATE(Tick{0}, bar + quarter / 2);
    CAPTURE(from);
    const TrackSpan span{.track = rig.track, .from = from, .to = 6 * bar};
    const auto play = [&] {
        rig.play(from);
        rig.device.clear_midi_events();
        const std::int64_t begins = static_cast<std::int64_t>(rig.device.frames_run());
        rig.device.step(static_cast<std::size_t>(frame_of(6 * bar, from, Tempo{})) - 100);
        std::vector<int> all;
        for (std::int64_t frame = 0; frame < frame_of(6 * bar, from, Tempo{}) - 200; frame += 480) {
            all.push_back(told(rig, bend, begins + frame).value_or(0));
            all.push_back(told(rig, control(1), begins + frame).value_or(-1));
        }
        REQUIRE(rig.engine.transport().stop());
        rig.device.step(1'000);
        return all;
    };
    const std::vector<int> before = play();
    TimelineClip made = consolidated_notes(project, span);
    REQUIRE(made.clip.midi()->controllers.size() == 2);
    project.clear_timeline(rig.track, span.from, span.to);
    project.place_clip(rig.track, std::move(made), span.from);
    const std::vector<int> after = play();
    REQUIRE(after.size() == before.size());
    std::size_t wrong = 0;
    for (std::size_t n = 0; n < after.size(); ++n) {
        // A slope that was cut begins at a whole step.
        // A wheel is where its first step puts it from the start of the clip on.
        if (std::abs(after[n] - before[n]) > 1 && before[n] != -1) {
            UNSCOPED_INFO("at " << n << ": " << after[n] << " and " << before[n]);
            ++wrong;
        }
    }
    CHECK(wrong == 0);
}

TEST_CASE("An imported MIDI file brings its controllers", "[engine][MID-45][MID-2]")
{
    MidiTrackBytes track;
    track.control_change(0, 0, 7, 90)
        .note_on(0, 0, 60, 100)
        .pitch_bend(240, 0, 16'383)
        .channel_pressure(0, 0, 44)
        .program_change(0, 0, 5)
        .pitch_bend(240, 0, 8'192)
        .note_off(0, 0, 60)
        .end();
    evenflow::test::TempFolder folder;
    const auto file = folder.path() / "in.mid";
    evenflow::test::write_bytes(file, midi_file_bytes(0, 480, {track}));
    Project project(folder.path() / "song", 1);
    const TrackId keys = project.add_midi_track("Keys");
    (void)project.import_midi_file(keys, 0, file);
    const MidiClip& clip = *project.find_clip(project.clip_at(keys, 0))->midi;
    CHECK(clip.notes.size() == 1);
    REQUIRE(clip.controllers.size() == 3);
    CHECK(clip.controllers[0].controller == bend);
    CHECK(clip.controllers[0].points()
          == steps({{0, 0}, {quarter / 2, 8'191}, {quarter, 0}}));
    CHECK(clip.controllers[1].points() == steps({{0, 0}, {quarter / 2, 44}}));
    CHECK(clip.controllers[2].controller == control(7));
    CHECK(clip.controllers[2].points() == steps({{0, 90}}));
}
