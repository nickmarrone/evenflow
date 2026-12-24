// SPDX-License-Identifier: AGPL-3.0-or-later

// Clip Modulation (CLM-1 to CLM-5): in the document, and as it is heard against values worked
// out by a plain, slow reference from the points.

#include "../support/arrange.hpp"
#include "clip_curves.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace evenflow::test::clips;
using evenflow::test::copy_to_timeline;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using Catch::Approx;
using evenflow::test::mappings_of;

namespace {

const AutomationPoints wave{{.tick = 0, .value = -1.0, .curve = 0.4},
                            {.tick = bar / 2, .value = 0.8},
                            {.tick = bar, .value = -0.25}};
const AutomationPoints flat{{.tick = 0, .value = 0.5}};

// Longer than it takes to go from one clip's value to another's.
constexpr std::int64_t few_ms = 480;

// The output by the clips: `wanted(frame)` but where a change was not long ago, where it is
// between what it was and what it will be.
template <typename Wanted>
void check_output(const Levels& rig, std::int64_t from, std::int64_t to,
                  const std::vector<std::int64_t>& changes, const Wanted& wanted,
                  double margin = 5.0e-5)
{
    for (std::int64_t n = from; n < to; ++n) {
        const double volts = rig.volts(0, static_cast<std::size_t>(n));
        const bool going = std::ranges::any_of(changes, [n](std::int64_t change) {
            return n >= change - 1 && n < change + few_ms;
        });
        INFO("frame " << n);
        if (going) {
            const double before = rig.volts(0, static_cast<std::size_t>(std::max<std::int64_t>(n - 1, 0)));
            REQUIRE(std::abs(volts - before) < 0.4);
        } else {
            REQUIRE(volts == Approx(wanted(n)).margin(margin));
        }
    }
}

// A Source of the track that moves the first CV output by 5 volts for 1.
ModulatorId source_on(Levels& rig, TrackId track)
{
    const ModulatorId source = rig.project.add_clip_modulation(track);
    rig.project.set_device(track, rig.levels[0], &CvLevelDevice::level_volts, 0.0);
    rig.project.add_offset(source, rig.level(0), 0.25);
    return source;
}

} // namespace

TEST_CASE("An Audio or MIDI Track has up to 8 Clip Modulation Sources", "[engine][CLM-1]")
{
    Song song;
    Project& project = song.project;
    const ModulatorId first = project.add_clip_modulation(song.notes);
    const ModulatorId second = project.add_clip_modulation(song.notes);
    CHECK(project.tag_of(first) == "C1");
    CHECK(project.tag_of(second) == "C2");
    CHECK(project.modulator(first).name == "Clip Modulation 1");
    CHECK(project.clip_modulation(song.notes) == std::vector{first, second});
    CHECK(project.clip_modulation(song.audio).empty());
    CHECK_FALSE(project.can_be_per_voice(first));

    SECTION("but no more, and none elsewhere")
    {
        while (project.clip_modulation(song.notes).size() < ClipModulation::most) {
            project.add_clip_modulation(song.notes);
        }
        CHECK_FALSE(project.can_add_clip_modulation(song.notes));
        CHECK_THROWS_AS(project.add_clip_modulation(song.notes), std::invalid_argument);
        CHECK_THROWS_AS(project.duplicate_modulator(first, true), std::invalid_argument);
        CHECK_THROWS_AS(project.paste_modulator(project, first, song.notes),
                        std::invalid_argument);
        CHECK(project.clip_modulation(song.notes).size() == ClipModulation::most);

        const TrackId back = project.add_return("Return");
        const TrackId group = project.add_group("Group");
        for (const std::optional<TrackId> owner :
             {std::optional(back), std::optional(group), std::optional(main_track),
              std::optional<TrackId>{}}) {
            CHECK_THROWS_AS(project.paste_modulator(project, first, owner),
                            std::invalid_argument);
            CHECK_THROWS_AS(project.move_modulator(first, owner), std::invalid_argument);
        }
        CHECK(project.modulator_track(first) == song.notes);
    }
    SECTION("a clip has a curve for each")
    {
        project.set_clip_curve(song.clip, first, wave);
        project.set_clip_curve(song.clip, second, flat, quarter);
        const ClipId placed = project.create_midi_clip_at(song.notes, bar, bar);
        project.set_clip_curve(placed, second, wave);
        REQUIRE(project.clip_curves(song.clip).size() == 2);
        CHECK(*project.clip_curves(song.clip)[0].points == wave);
        CHECK(project.clip_curves(song.clip)[1].length == quarter);
        CHECK(project.clip_curves(placed).size() == 1);

        const std::vector<ClipCurve> before = project.clip_curves(song.clip);
        CHECK_THROWS_AS(project.set_clip_curve(song.sound, first, wave), std::out_of_range);
        CHECK_THROWS_AS(project.set_clip_curve(song.clip, first, {{.tick = 0, .value = 1.1}}),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.set_clip_curve(song.clip, first, {{.tick = -1, .value = 0.0}}),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.set_clip_curve(song.clip, first, wave, 0), std::invalid_argument);
        CHECK(project.clip_curves(song.clip) == before);

        // It is saved, and opened as it was.
        save_project(project);
        const Project opened = open_project(project.folder());
        CHECK(opened.clip_modulation(song.notes) == std::vector{first, second});
        CHECK(opened.clip_curves(song.clip) == before);
        CHECK(opened.clip_curves(placed) == project.clip_curves(placed));

        // And undone.
        const ProjectSnapshot snapshot = project.snapshot();
        project.set_clip_curve(song.clip, first, {});
        CHECK(project.clip_curves(song.clip).size() == 1);
        CHECK_FALSE(project.snapshot() == snapshot);
        project.restore(snapshot);
        CHECK(project.clip_curves(song.clip) == before);
    }
    SECTION("a copy of the Source has the same curves")
    {
        project.set_clip_curve(song.clip, first, wave);
        const ModulatorId copy = project.duplicate_modulator(first, true);
        REQUIRE(project.clip_curves(song.clip).size() == 2);
        CHECK(project.clip_curves(song.clip)[1].source == copy);
        CHECK(*project.clip_curves(song.clip)[1].points == wave);
    }
}

TEST_CASE("The curves go with their clip", "[engine][CLM-4]")
{
    Song song;
    Project& project = song.project;
    const ModulatorId first = project.add_clip_modulation(song.notes);
    const ModulatorId second = project.add_clip_modulation(song.notes);
    project.add_offset(second, TrackPanDestination{song.notes}, 0.5);
    project.set_clip_curve(song.clip, first, wave);
    project.set_clip_curve(song.clip, second, flat);
    const TrackId other = project.add_midi_track("Other");

    SECTION("to the Timeline, and copied there")
    {
        const ClipId placed = copy_to_timeline(project, song.clip, song.notes, 0);
        CHECK(project.clip_curves(placed) == project.clip_curves(song.clip));
        const ClipId copy = project.move_clips({{placed, song.notes, 8 * bar}}, true).front();
        CHECK(project.clip_curves(copy) == project.clip_curves(song.clip));
    }
    SECTION("to another track, whose Sources they are of in their order")
    {
        const ModulatorId there = project.add_clip_modulation(other);
        project.put_in_slot(other, 0, project.as_on_timeline(song.clip));
        const std::vector<ModulatorId> sources = project.clip_modulation(other);
        REQUIRE(sources.size() == 2);
        CHECK(sources[0] == there);
        const std::vector<ClipCurve>& curves = project.clip_curves(project.clip_at(other, 0));
        REQUIRE(curves.size() == 2);
        CHECK(curves[0].source == sources[0]);
        CHECK(*curves[0].points == wave);
        CHECK(curves[1].source == sources[1]);
        CHECK(*curves[1].points == flat);
        // Without mappings.
        CHECK(mappings_of(project).size() == 1);
        CHECK(project.clip_curves(song.clip)[0].source == first);
    }
    SECTION("moved along the Timeline of another track")
    {
        project.set_clip_curve(song.clip, first, {});
        const ClipId placed = copy_to_timeline(project, song.clip, song.notes, 0);
        const ClipId moved = project.move_clips({{placed, other, bar}}).front();
        const std::vector<ModulatorId> sources = project.clip_modulation(other);
        REQUIRE(sources.size() == 2);
        REQUIRE(project.clip_curves(moved).size() == 1);
        CHECK(project.clip_curves(moved)[0].source == sources[1]);
    }
    SECTION("with a track that is duplicated")
    {
        const TrackId copy = project.duplicate_track(song.notes);
        const std::vector<ModulatorId> sources = project.clip_modulation(copy);
        REQUIRE(sources.size() == 2);
        const std::vector<ClipCurve>& curves = project.clip_curves(project.clip_at(copy, 0));
        REQUIRE(curves.size() == 2);
        CHECK(curves[0].source == sources[0]);
        CHECK(curves[1].source == sources[1]);
    }
    SECTION("into both pieces of one that is split")
    {
        project.set_clip_curve(song.clip, second, wave, quarter);
        const ClipId placed = copy_to_timeline(project, song.clip, song.notes, bar);
        const Tick on = quarter / 3;
        const std::optional<ClipId> rest = project.split_clip(placed, bar + on);
        REQUIRE(rest);
        CHECK(project.clip_curves(placed) == project.clip_curves(song.clip));
        REQUIRE(project.clip_curves(*rest).size() == 2);
        CHECK(*project.clip_curves(*rest)[0].points == wave);
        // What goes round by itself stays where it was in time.
        CHECK(*project.clip_curves(*rest)[1].points
              == turned_by(wave, ClipCurve::range, quarter, on));
    }
}

TEST_CASE("Without the Source its mappings and curves are gone", "[engine][CLM-5][MOD-12]")
{
    Song song;
    Project& project = song.project;
    const ModulatorId first = project.add_clip_modulation(song.notes);
    const ModulatorId second = project.add_clip_modulation(song.notes);
    project.add_offset(first, TrackPanDestination{song.audio}, 0.5);
    project.set_clip_curve(song.clip, first, wave);
    project.set_clip_curve(song.clip, second, flat);
    const ClipId placed = copy_to_timeline(project, song.clip, song.notes, 0);
    const ProjectSnapshot before = project.snapshot();
    project.remove_modulator(first);
    CHECK(mappings_of(project).empty());
    for (const ClipId clip : {song.clip, placed}) {
        REQUIRE(project.clip_curves(clip).size() == 1);
        CHECK(project.clip_curves(clip)[0].source == second);
    }
    project.restore(before);
    CHECK(mappings_of(project).size() == 1);
    CHECK(project.clip_curves(placed).size() == 2);
}

TEST_CASE("Clip Modulation puts out the curve of the clip that is launched, and else 0",
          "[engine][CLM-2][CLM-3][CLA-2][scenario-37]")
{
    const std::uint32_t block = GENERATE(64U, 441U, 4'096U);
    CAPTURE(block);
    Levels rig(block);
    Project& project = rig.project;
    const TrackId track = project.add_midi_track("Notes");
    rig.put_on(track);
    const ModulatorId source = source_on(rig, track);
    project.set_launch_quantization(LaunchQuantization{});
    const std::array<ClipId, 3> clips{project.create_midi_clip(track, 0).id,
                                      project.create_midi_clip(track, 1).id,
                                      project.create_midi_clip(track, 2).id};
    const Tick length = quarter / 5 + 13;
    const AutomationPoints alone{{.tick = 0, .value = 0.0}, {.tick = quarter / 5, .value = 0.1}};
    project.set_clip_curve(clips[0], source, wave);
    project.set_clip_curve(clips[1], source, alone, length);
    rig.update();
    REQUIRE(rig.engine.transport().play());
    rig.run(1'000);
    // A bar is two seconds. The third clip has none.
    for (const ClipId clip : clips) {
        REQUIRE(rig.engine.launch_clip(track, clip));
        rig.run(96'000);
    }
    REQUIRE(rig.engine.launch_clip(track, clips[0]));
    rig.run(50'000);
    // An edit of something else, as it plays, is not heard.
    project.set_track_volume(track, -3.0);
    rig.update();
    rig.run(60'000);
    REQUIRE(rig.engine.stop_track(track));
    rig.run(96'000);

    const double per_frame = TickRate(rate, Tempo{}).ticks_per_sample();
    check_output(rig, 0, 490'000, {96'000, 192'000, 288'000, 384'000, 480'000},
                 [&](std::int64_t n) {
                     const double place = static_cast<double>(n % 96'000) * per_frame;
                     switch (n / 96'000) {
                     case 1:
                     case 4: return 5.0 * value_at(wave, place, per_frame);
                     case 2:
                         return 5.0
                                * value_at(alone,
                                           round_loop(place, 0.0, static_cast<double>(length)),
                                           per_frame);
                     default: return 0.0;
                     }
                 });
}

TEST_CASE("On the Timeline each clip has its own curve, and cutting one is not heard",
          "[engine][CLM-3][CLM-4][TLN-8][scenario-37]")
{
    const std::uint32_t block = GENERATE(64U, 441U, 4'096U);
    const bool cut = GENERATE(false, true);
    CAPTURE(block, cut);
    Levels rig(block);
    Project& project = rig.project;
    const TrackId track = project.add_midi_track("Notes");
    rig.put_on(track);
    const ModulatorId source = source_on(rig, track);
    const ClipId one = project.create_midi_clip_at(track, bar, bar);
    const ClipId two = project.create_midi_clip_at(track, 2 * bar, bar);
    const ClipId alone = project.create_midi_clip_at(track, 4 * bar, bar);
    const Tick length = quarter / 3 + 7;
    const AutomationPoints round{{.tick = 0, .value = 0.2}, {.tick = length, .value = 0.25}};
    project.set_clip_curve(one, source, wave);
    project.set_clip_curve(two, source, flat);
    project.set_clip_curve(alone, source, round, length);
    if (cut) {
        const std::optional<ClipId> rest = project.split_clip(one, bar + quarter + 1'234);
        REQUIRE(rest);
        REQUIRE(project.split_clip(*rest, bar + 3 * quarter + 5));
        REQUIRE(project.split_clip(alone, 4 * bar + quarter + 77));
    }
    rig.update();
    REQUIRE(rig.engine.transport().play());
    rig.run(500'000);

    const double per_frame = TickRate(rate, Tempo{}).ticks_per_sample();
    check_output(rig, 0, 490'000, {96'000, 192'000, 288'000, 384'000, 480'000},
                 [&](std::int64_t n) {
                     const double place = static_cast<double>(n % 96'000) * per_frame;
                     switch (n / 96'000) {
                     case 1: return 5.0 * value_at(wave, place, per_frame);
                     case 2: return 2.5;
                     case 4:
                         return 5.0
                                * value_at(round,
                                           round_loop(place, 0.0, static_cast<double>(length)),
                                           per_frame);
                     default: return 0.0;
                     }
                 },
                 // The first frame after a cut has the value of the cut's tick, up to a frame
                 // before it.
                 cut ? 4.0e-5 : 2.0e-5);
}

TEST_CASE("The curve of an audio clip that is not stretched stays at its sound",
          "[engine][CLM-3][CLA-2]")
{
    const bool cut = GENERATE(false, true);
    CAPTURE(cut);
    TempFolder sources;
    Levels rig(441);
    Project& project = rig.project;
    const TrackId track = project.add_audio_track("Audio");
    rig.put_on(track);
    const ModulatorId source = source_on(rig, track);
    const auto file = sources.write(
        "one.wav", float_wav_file(static_cast<std::uint32_t>(rate),
                                  {std::vector<float>(3 * static_cast<std::size_t>(rate), 0.1F)}));
    const ClipId clip = project.import_audio_clip(track, 0, file, false).id;
    project.set_clip_stretch(clip, false);
    // In seconds, of which it is two and a half long at any tempo.
    const Tick second = ClipAutomation::ticks_per_second;
    const AutomationPoints points{{.tick = 0, .value = -0.5}, {.tick = 2 * second, .value = 0.5}};
    project.set_clip_curve(clip, source, points);
    const Tempo tempo = Tempo::from_bpm(97.3);
    project.set_tempo(tempo);
    const ClipId placed = copy_to_timeline(project, clip, track, bar);
    if (cut) {
        REQUIRE(project.split_clip(placed, bar + quarter + 1'234));
    }
    rig.engine.transport().set_tempo(tempo);
    rig.update();
    REQUIRE(rig.engine.transport().play());
    rig.run(300'000);
    const std::int64_t starts = frame_of(bar, 0, tempo);
    const double per_frame = static_cast<double>(second) / static_cast<double>(rate);
    check_output(rig, 0, 290'000, {starts, starts + 3 * rate}, [&](std::int64_t n) {
        return n < starts || n >= starts + 3 * rate
                   ? 0.0
                   : 5.0
                         * value_at(points, static_cast<double>(n - starts) * per_frame, per_frame);
    });
}
