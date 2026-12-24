// SPDX-License-Identifier: AGPL-3.0-or-later

// Clip Automation (CLA-1 to CLA-6): in the document, and as it is heard against values worked
// out by a plain, slow reference from the points.

#include "../support/arrange.hpp"
#include "clip_curves.hpp"

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/clip_curves.hpp>
#include <evenflow/engine/automation_span.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace evenflow::test::clips;
using Catch::Approx;
using evenflow::test::copy_to_timeline;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

TEST_CASE("A clip in a Slot has Clip Automation for what is on its own track", "[engine][CLA-1]")
{
    Song song;
    Project& project = song.project;
    const ModulationDestination volume = TrackVolumeDestination{song.notes};
    project.set_clip_automation(song.clip, volume, rise);
    project.set_clip_automation(song.clip, TrackPanDestination{song.notes},
                                {{.tick = 5, .value = 0.5}}, quarter);
    REQUIRE(project.clip_automation(song.clip).size() == 2);
    CHECK(project.clip_automation(song.clip)[0].curve.points() == rise);
    CHECK(project.clip_automation(song.clip)[1].length == quarter);
    CHECK(project.clip_automation(song.sound).empty());

    SECTION("it is replaced, and goes without points")
    {
        project.set_clip_automation(song.clip, volume, {{.tick = 7, .value = -3.0}});
        REQUIRE(project.clip_automation(song.clip).size() == 2);
        CHECK(project.clip_automation(song.clip)[0].curve.points().front().tick == 7);
        project.set_clip_automation(song.clip, volume, {});
        CHECK(project.clip_automation(song.clip).size() == 1);
    }
    SECTION("what is not on the track, or cannot be, is refused")
    {
        const std::vector<ClipAutomation> before = project.clip_automation(song.clip);
        CHECK_THROWS_AS(project.set_clip_automation(song.clip, TrackVolumeDestination{song.audio},
                                                    rise),
                        std::out_of_range);
        CHECK_THROWS_AS(project.set_clip_automation(song.clip, MainVolumeDestination{}, rise),
                        std::out_of_range);
        CHECK_THROWS_AS(project.set_clip_automation(song.clip, volume, rise, 0),
                        std::invalid_argument);
        CHECK_THROWS_AS(project.set_clip_automation(song.clip, volume,
                                                    {{.tick = -1, .value = 0.0}}),
                        std::invalid_argument);
        CHECK(project.clip_automation(song.clip) == before);
    }
    SECTION("clips on the Timeline have none")
    {
        const ClipId placed = copy_to_timeline(project, song.clip, song.notes, 0);
        CHECK(project.clip_automation(placed).empty());
        CHECK_THROWS_AS(project.set_clip_automation(placed, volume, rise), std::invalid_argument);
        const ClipId put =
            project.place_clip(song.notes, project.as_on_timeline(song.clip), 8 * bar);
        CHECK(project.clip_automation(put).empty());
    }
    SECTION("it goes with a Device")
    {
        const DeviceId level = project.add_device(song.notes, CvLevelDevice{.output = "Mod"});
        project.set_clip_automation(song.clip, CvLevelDestination{level},
                                    {{.tick = 0, .value = 2.0}});
        REQUIRE(project.clip_automation(song.clip).size() == 3);
        project.remove_device(song.notes, level);
        CHECK(project.clip_automation(song.clip).size() == 2);
    }
    SECTION("it is saved, and opened as it was")
    {
        project.set_clip_automation(song.sound, TrackVolumeDestination{song.audio},
                                    {{.tick = 0, .value = -6.0, .curve = 0.25},
                                     {.tick = 100, .value = -9.5, .hold = true}});
        save_project(project);
        const Project opened = open_project(project.folder());
        CHECK(opened.clip_automation(song.clip) == project.clip_automation(song.clip));
        CHECK(opened.clip_automation(song.sound) == project.clip_automation(song.sound));
    }
    SECTION("it is undone")
    {
        const ProjectSnapshot before = project.snapshot();
        project.set_clip_automation(song.clip, volume, {});
        CHECK_FALSE(project.snapshot() == before);
        project.restore(before);
        CHECK(project.clip_automation(song.clip).size() == 2);
    }
}

TEST_CASE("Clip Automation goes along to another track as far as that has it", "[engine][CLA-6]")
{
    Song song;
    Project& project = song.project;
    const TrackId to = project.add_midi_track("Other");
    const TrackId back = project.add_return("Return");
    const DeviceId level = project.add_device(song.notes, CvLevelDevice{.output = "Mod"});
    const std::vector<ModulationDestination> all{
        TrackVolumeDestination{song.notes}, TrackPanDestination{song.notes},
        TrackMuteDestination{song.notes}, SendLevelDestination{song.notes, back},
        CvLevelDestination{level}};
    for (const ModulationDestination& destination : all) {
        project.set_clip_automation(song.clip, destination, {{.tick = 3, .value = 0.0}});
    }
    const auto of = [&](ClipId clip) {
        std::vector<ModulationDestination> found;
        for (const ClipAutomation& automation : project.clip_automation(clip)) {
            found.push_back(automation.curve.destination);
        }
        return found;
    };
    const std::vector<ModulationDestination> there{
        TrackVolumeDestination{to}, TrackPanDestination{to}, TrackMuteDestination{to},
        SendLevelDestination{to, back}};

    SECTION("copied")
    {
        CHECK(of(project.copy_midi_clip(song.notes, 0, to, 0).id) == there);
        CHECK(of(song.clip) == all);
    }
    SECTION("pasted")
    {
        CHECK(of(project.put_in_slot(to, 0, project.as_on_timeline(song.clip))) == there);
    }
    SECTION("moved")
    {
        project.move_clip(song.notes, 0, to, 0);
        CHECK(of(song.clip) == there);
    }
    SECTION("on its own track it keeps all")
    {
        project.move_clip(song.notes, 0, song.notes, 1);
        CHECK(of(song.clip) == all);
        CHECK(of(project.copy_midi_clip(song.notes, 1, song.notes, 0).id) == all);
    }
    SECTION("with its track, it is of what the copy has")
    {
        const TrackId copy = project.duplicate_track(song.notes);
        const std::vector<ModulationDestination> found =
            of(project.track(copy).slots.front().clip.midi()->id);
        REQUIRE(found.size() == all.size());
        for (const ModulationDestination& destination : found) {
            CHECK(project.track_of(destination) == copy);
        }
    }
}

TEST_CASE("Clip Automation stays at the sound when Stretch is switched, and goes on when it is "
          "turned round",
          "[engine][CLA-2]")
{
    Song song;
    Project& project = song.project;
    const ModulationDestination volume = TrackVolumeDestination{song.audio};
    const auto ticks = [&] {
        std::vector<Tick> all;
        for (const AutomationPoint& point :
             project.clip_automation(song.sound).front().curve.points()) {
            all.push_back(point.tick);
        }
        return all;
    };
    // Half as fast in its second bar: that lasts 3 of the file's 4 seconds.
    project.set_clip_anchors(song.sound,
                             {{.sample = 0, .tick = 0},
                              {.sample = static_cast<std::size_t>(rate), .tick = bar},
                              {.sample = 4 * static_cast<std::size_t>(rate), .tick = 2 * bar}});
    project.set_clip_automation(song.sound, volume,
                                {{.tick = 0, .value = -20.0},
                                 {.tick = bar, .value = -10.0},
                                 {.tick = 2 * bar, .value = 0.0}});
    project.set_clip_stretch(song.sound, false);
    const Tick second = ClipAutomation::ticks_per_second;
    CHECK(ticks() == std::vector<Tick>{0, second, 4 * second});
    project.set_clip_stretch(song.sound, true);
    CHECK(ticks() == std::vector<Tick>{0, bar, 2 * bar});

    project.set_clip_tick_region(song.sound, bar, 2 * bar);
    project.reverse_clip(song.sound);
    const Tick start = project.find_clip(song.sound)->audio->start_tick;
    CHECK(ticks()[1] == start);
    project.reverse_clip(song.sound);
    CHECK(ticks()[1] == bar);
}

TEST_CASE("Clip Automation follows the loop of its clip, or a length of its own, to the sample",
          "[engine][CLA-2][CLA-3]")
{
    const std::uint32_t block = GENERATE(64U, 441U, 4'096U);
    CAPTURE(block);
    const Tempo tempo = Tempo::from_bpm(131.7);
    Levels rig(block);
    Project& project = rig.project;
    const TrackId track = project.add_midi_track("Notes");
    rig.put_on(track);
    project.set_tempo(tempo);
    project.set_launch_quantization(LaunchQuantization{});
    const ClipId clip = project.create_midi_clip(track, 0).id;
    project.set_midi_clip_length(clip, 2 * bar);
    const Tick start = quarter / 3;
    const Tick loop_begin = quarter + 77;
    const Tick loop_end = 2 * quarter + 1'234;
    project.set_midi_clip_region(clip, start, 2 * bar);
    project.set_midi_clip_loop(clip, true, loop_begin, loop_end - loop_begin);
    const AutomationPoints with_loop{{.tick = 0, .value = -5.0, .curve = 0.6},
                                     {.tick = quarter + 1'000, .value = 4.0},
                                     {.tick = quarter + 40'000, .value = 4.5, .hold = true},
                                     {.tick = quarter + 60'000, .value = -2.0},
                                     {.tick = 3 * quarter, .value = 9.0}};
    const AutomationPoints alone{{.tick = 0, .value = 0.0}, {.tick = quarter, .value = 5.0}};
    const Tick length = quarter / 5 + 13;
    project.set_clip_automation(clip, rig.level(0), with_loop);
    project.set_clip_automation(clip, rig.level(1), alone, length);
    rig.engine.transport().set_tempo(tempo);
    rig.update();
    REQUIRE(rig.engine.transport().play());
    rig.run(1'000);
    REQUIRE(rig.engine.launch_clip(track, clip));
    rig.run(120'000);
    // An edit of something else, as it plays.
    project.set_track_volume(track, -3.0);
    rig.update();
    rig.run(120'000);
    const std::int64_t starts = frame_of(bar, 0, tempo);
    const double per_frame = TickRate(rate, tempo).ticks_per_sample();
    for (std::int64_t n = starts - 100; n < 230'000; ++n) {
        INFO("frame " << n << ", which started at " << starts);
        const auto frame = static_cast<std::size_t>(n);
        if (n < starts) {
            REQUIRE(rig.volts(0, frame) == Approx(1.0).margin(1.0e-5));
            REQUIRE(rig.volts(1, frame) == Approx(-1.0).margin(1.0e-5));
            continue;
        }
        const double since =
            static_cast<double>(n) * per_frame - static_cast<double>(bar);
        const double place =
            round_loop(static_cast<double>(start) + since, static_cast<double>(loop_begin),
                       static_cast<double>(loop_end));
        REQUIRE(rig.volts(0, frame)
                == Approx(value_at(with_loop, place, per_frame)).margin(2.0e-5));
        REQUIRE(rig.volts(1, frame)
                == Approx(value_at(alone, round_loop(since, 0.0, static_cast<double>(length)),
                                   per_frame))
                       .margin(2.0e-5));
    }
}

TEST_CASE("From clip to clip the automation changes on the launch's sample, and stops with the "
          "last",
          "[engine][CLA-4][CV-5][scenario-37]")
{
    const std::uint32_t block = GENERATE(64U, 441U, 4'096U);
    CAPTURE(block);
    Levels rig(block);
    Project& project = rig.project;
    const TrackId track = project.add_midi_track("Notes");
    rig.put_on(track);
    project.set_launch_quantization(LaunchQuantization{});
    const std::array<ClipId, 2> clips{project.create_midi_clip(track, 0).id,
                                      project.create_midi_clip(track, 1).id};
    const AutomationPoints first{{.tick = 0, .value = -5.0}, {.tick = bar, .value = 5.0}};
    const AutomationPoints second{{.tick = 0, .value = 3.0}, {.tick = bar, .value = 2.0}};
    project.set_clip_automation(clips[0], rig.level(0), first);
    project.set_clip_automation(clips[1], rig.level(0), second);
    project.set_clip_automation(clips[0], rig.level(1), second);
    rig.update();
    REQUIRE(rig.engine.transport().play());
    rig.run(1'000);
    REQUIRE(rig.engine.launch_clip(track, clips[0]));
    rig.run(100'000);
    REQUIRE(rig.engine.launch_clip(track, clips[1]));
    rig.run(96'000);
    REQUIRE(rig.engine.stop_track(track));
    rig.run(120'000);
    const double per_frame = TickRate(rate, Tempo{}).ticks_per_sample();
    // A bar is two seconds.
    for (std::size_t n = 0; n < 310'000; ++n) {
        INFO("frame " << n);
        const double place = static_cast<double>(n % 96'000) * per_frame;
        const std::size_t bars = n / 96'000;
        REQUIRE(rig.volts(0, n)
                == Approx(bars == 1   ? value_at(first, place, per_frame)
                          : bars == 2 ? value_at(second, place, per_frame)
                                      : 1.0)
                       .margin(2.0e-5));
        REQUIRE(rig.volts(1, n)
                == Approx(bars == 1 ? value_at(second, place, per_frame) : -1.0).margin(2.0e-5));
    }
}

TEST_CASE("In a clip that is not stretched, places are in seconds, and its end lets go",
          "[engine][CLA-2][CLA-4]")
{
    const std::uint32_t block = GENERATE(64U, 441U, 4'096U);
    CAPTURE(block);
    const Tempo tempo = Tempo::from_bpm(97.3);
    TempFolder sources;
    Levels rig(block);
    Project& project = rig.project;
    const TrackId track = project.add_audio_track("Audio");
    rig.put_on(track);
    project.set_tempo(tempo);
    project.set_launch_quantization(LaunchQuantization{});
    const auto file = sources.write(
        "tone.wav", float_wav_file(static_cast<std::uint32_t>(rate),
                                   {std::vector<float>(static_cast<std::size_t>(rate), 0.1F)}));
    const ClipId clip = project.import_audio_clip(track, 0, file, true).id;
    const bool stretched = GENERATE(false, true);
    CAPTURE(stretched);
    project.set_clip_anchors(clip, {{.sample = 0, .tick = 0},
                                    {.sample = static_cast<std::size_t>(rate), .tick = bar}});
    project.set_clip_tick_region(clip, 0, bar);
    project.set_clip_loop(clip, false);
    project.set_clip_stretch(clip, stretched);
    if (!stretched) {
        project.set_clip_region(clip, 12'000, 40'123);
    }
    const Tick tenth = ClipAutomation::ticks_per_second / 10;
    const AutomationPoints points{{.tick = 0, .value = 0.0},
                                  {.tick = 4 * tenth, .value = 6.0},
                                  {.tick = 5 * tenth, .value = -6.0, .hold = true},
                                  {.tick = 6 * tenth, .value = 2.0}};
    project.set_clip_automation(clip, rig.level(0), points);
    rig.engine.transport().set_tempo(tempo);
    rig.update();
    REQUIRE(rig.engine.transport().play());
    rig.run(1'000);
    REQUIRE(rig.engine.launch_clip(track, clip));
    rig.run(260'000);
    const std::int64_t starts = frame_of(bar, 0, tempo);
    const double per_frame = stretched ? TickRate(rate, tempo).ticks_per_sample()
                                       : static_cast<double>(ClipAutomation::ticks_per_second)
                                             / static_cast<double>(rate);
    const double begins = stretched ? 0.0 : 12'000.0 * per_frame;
    const double ends = stretched ? static_cast<double>(bar) : 40'123.0 * per_frame;
    for (std::int64_t n = 0; n < 250'000; ++n) {
        INFO("frame " << n << ", which started at " << starts);
        const double place = begins + static_cast<double>(n - starts) * per_frame;
        REQUIRE(rig.volts(0, static_cast<std::size_t>(n))
                == Approx(n < starts || place >= ends - 1.0e-5
                              ? 1.0
                              : value_at(points, place, per_frame))
                       .margin(2.0e-5));
    }
}

TEST_CASE("Clip Automation is where a looping audio clip is, also in Legato and after a nudge",
          "[engine][CLA-2][GRID-36][GRID-50]")
{
    const std::uint32_t block = GENERATE(64U, 4'096U);
    const StretchMode mode = GENERATE(StretchMode::repitch, StretchMode::high_quality);
    CAPTURE(block, mode == StretchMode::high_quality);
    const Tempo tempo = Tempo::from_bpm(131.7);
    TempFolder sources;
    Levels rig(block);
    Project& project = rig.project;
    const TrackId track = project.add_audio_track("Audio");
    rig.put_on(track);
    project.set_tempo(tempo);
    project.set_launch_quantization(LaunchQuantization{});
    const auto file = sources.write(
        "tone.wav", float_wav_file(static_cast<std::uint32_t>(rate),
                                   {std::vector<float>(2 * static_cast<std::size_t>(rate), 0.1F)}));
    const AutomationPoints points{{.tick = 0, .value = -4.0}, {.tick = 2 * bar, .value = 8.0}};
    std::array<ClipId, 2> clips{};
    for (std::size_t n = 0; n < clips.size(); ++n) {
        clips[n] = project.import_audio_clip(track, n, file, true).id;
        project.set_clip_anchors(clips[n], {{.sample = 0, .tick = 0},
                                            {.sample = static_cast<std::size_t>(rate), .tick = bar}});
        project.set_clip_tick_region(clips[n], 0, bar);
        project.set_clip_loop(clips[n], true, quarter, 2 * quarter + 555);
        project.set_clip_stretch_mode(clips[n], mode);
        project.set_clip_automation(clips[n], rig.level(n), points);
    }
    project.set_clip_legato(clips[1], true);
    rig.engine.transport().set_tempo(tempo);
    rig.update();
    REQUIRE(rig.engine.transport().play());
    rig.run(1'000);
    REQUIRE(rig.engine.launch_clip(track, clips[0]));
    rig.run(100'000);
    REQUIRE(rig.engine.launch_clip(track, clips[1]));
    rig.run(150'000);
    const double per_frame = TickRate(rate, tempo).ticks_per_sample();
    const std::int64_t starts = frame_of(bar, 0, tempo);
    const std::int64_t changes = frame_of(2 * bar, 0, tempo);
    for (std::int64_t n = 0; n < 200'000; ++n) {
        INFO("frame " << n << ", started at " << starts << ", changed at " << changes);
        const double place =
            round_loop(static_cast<double>(n - starts) * per_frame, static_cast<double>(quarter),
                       static_cast<double>(3 * quarter + 555));
        const double value = value_at(points, place, per_frame);
        const auto frame = static_cast<std::size_t>(n);
        REQUIRE(rig.volts(0, frame)
                == Approx(n >= starts && n < changes ? value : 1.0).margin(5.0e-5));
        REQUIRE(rig.volts(1, frame) == Approx(n >= changes ? value : -1.0).margin(5.0e-5));
    }
    // A sixteenth further, at some moment: it is that far on from then.
    const std::size_t before = (251'000 / block + 1) * block;
    project.set_launch_quantization(
        LaunchQuantization{.grid = QuantizationGrid::sixteenth_note});
    rig.update();
    REQUIRE(rig.engine.nudge(track, 1));
    rig.run(20'000);
    const std::size_t last = before + 10'000;
    const double nudged = round_loop(static_cast<double>(static_cast<std::int64_t>(last) - starts)
                                             * per_frame
                                         + static_cast<double>(quarter / 4),
                                     static_cast<double>(quarter),
                                     static_cast<double>(3 * quarter + 555));
    CHECK(rig.volts(1, last) == Approx(value_at(points, nudged, per_frame)).margin(5.0e-4));
}

namespace {

constexpr std::size_t ramp = 240; // 5 ms, as everything that glides takes
constexpr DestinationRange ten{.min = 0.0, .max = 10.0};
const ModulationDestination volume = TrackVolumeDestination{TrackId{1}};

// A Destination with a Lane that stands at 5, and two clips, at 8 and at 2; its control is at 3.
struct Ordered {
    DestinationValues values;
    DestinationValues::Index index = 0;

    explicit Ordered(const std::vector<ModulationAmount>& amounts = {},
                     const DestinationRange& range = ten, std::size_t lateness = 0)
    {
        values.add_modulator({.id = ModulatorId{1}, .kind = Lfo{.rate_hz = 5.0}});
        index = values.add(volume, range);
        values.set_lateness(index, lateness);
        values.connect(amounts);
        (void)values.add_lane(AutomationLane(volume, {{.tick = 0, .value = 5.0}}));
        const auto at = [](double value) {
            return std::make_shared<const AutomationPoints>(
                AutomationPoints{{.tick = 0, .value = value}});
        };
        (void)values.add_clip_automation(volume, {{.points = at(8.0), .clip = ClipId{1}},
                                                  {.points = at(2.0), .clip = ClipId{2}}});
        values.reserve_block(512);
        values.set_base(index, 3.0);
    }
    std::vector<double> run(const std::vector<ClipPart>& parts)
    {
        std::size_t frames = 0;
        for (const ClipPart& part : parts) {
            frames += part.frames;
        }
        values.set_clip_parts(index, parts);
        values.run(frames, {.seconds_per_frame = 1.0 / 48'000.0, .ticks_per_frame = 3.0}, ramp);
        std::vector<double> all;
        for (std::size_t n = 0; n < frames; ++n) {
            all.push_back(values.at(index).at(n));
        }
        return all;
    }
};

ClipPart part(std::size_t frames, std::uint64_t clip)
{
    return {.frames = frames, .clip = ClipId{clip}, .per_frame = 3.0};
}

} // namespace

TEST_CASE("Clip Automation goes before the Lane, and after the Range mapping and the hand",
          "[engine][AUT-7][CLA-1][MOD-26]")
{
    Ordered one;
    CHECK(one.run({part(500, 0)}).back() == Approx(5.0));
    CHECK(one.run({part(500, 1)}).back() == Approx(8.0));
    CHECK(one.values.base_setting(volume) == Approx(8.0));
    CHECK(one.run({part(500, 1)}).back() == Approx(8.0));

    SECTION("the Lane still rests or counts under it")
    {
        one.values.set_lane_counts(one.index, false);
        CHECK(one.run({part(500, 1)}).back() == Approx(8.0));
        CHECK(one.run({part(500, 0)}).back() == Approx(3.0));
        one.values.set_lane_counts(one.index, true);
        CHECK(one.run({part(500, 0)}).back() == Approx(5.0));
    }
    SECTION("a hand holds it, from clip to clip, and gives it back where it is due")
    {
        one.values.take_over(volume, 6.0);
        CHECK(one.run({part(500, 1)}).back() == Approx(6.0));
        CHECK(one.run({part(200, 2), part(300, 0)}).back() == Approx(6.0));
        CHECK(one.run({part(500, 2)}).back() == Approx(6.0));
        one.values.release(volume, 100);
        CHECK(one.run({part(500, 2)}).back() == Approx(2.0));
    }
    SECTION("a Range mapping sets it alone")
    {
        Ordered mapped({{.id = AmountId{2},
                         .source = ModulatorId{1},
                         .destination = volume,
                         .mode = ModulationMode::range,
                         .minimum = 1.0,
                         .maximum = 1.0}});
        (void)mapped.run({part(500, 1)});
        CHECK(mapped.run({part(500, 1)}).back() == Approx(1.0));
    }
}

TEST_CASE("From clip to clip a value goes over in a few milliseconds, but not in CV",
          "[engine][CLA-4]")
{
    const std::size_t lateness = GENERATE(0U, 300U);
    CAPTURE(lateness);
    const auto follow = [&](Ordered& one) {
        std::vector<double> all = one.run({part(500, 0)});
        for (const std::vector<ClipPart>& parts :
             {std::vector<ClipPart>{part(400, 1), part(100, 2)},
              std::vector<ClipPart>{part(20, 0), part(480, 1)},
              std::vector<ClipPart>{part(500, 1)},
              std::vector<ClipPart>{part(100, 1), part(400, 0)},
              std::vector<ClipPart>{part(500, 0)}}) {
            const std::vector<double> more = one.run(parts);
            all.insert(all.end(), more.begin(), more.end());
        }
        return all;
    };
    Ordered smooth({}, ten, lateness);
    const std::vector<double> gone = follow(smooth);
    for (std::size_t n = 1; n < gone.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(std::abs(gone[n] - gone[n - 1]) < 0.2);
    }
    CHECK(gone[500 + lateness + 399] == Approx(8.0));
    CHECK(gone[500 + lateness + 499] < 6.0); // on its way to 2, for 100 of 240 frames
    CHECK(gone.back() == Approx(5.0));

    Ordered raw({}, {.min = 0.0, .max = 10.0, .smoothed = false}, lateness);
    const std::vector<double> jumped = follow(raw);
    // Which clip is heard, from which frame.
    const std::vector<std::pair<std::size_t, double>> due{
        {0, 5.0}, {500, 8.0}, {900, 2.0}, {1'000, 5.0}, {1'020, 8.0}, {2'100, 5.0}};
    for (std::size_t n = 200; n < jumped.size(); ++n) {
        double wanted = 5.0;
        for (const auto& [from, value] : due) {
            wanted = n >= from + lateness ? value : wanted;
        }
        INFO("frame " << n);
        REQUIRE(jumped[n] == Approx(wanted));
    }
}

namespace {

// A clip in the first Slot of its track, with automation of both levels.
ClipId make_clip(Levels& rig, evenflow::test::TempFolder& sources, int kind, TrackId& track)
{
    Project& project = rig.project;
    ClipId clip{};
    if (kind == 0) {
        track = project.add_midi_track("Notes");
        clip = project.create_midi_clip(track, 0).id;
        project.set_midi_clip_length(clip, 2 * bar);
        // It begins inside its loop.
        project.set_midi_clip_region(clip, quarter, 2 * bar);
        project.set_midi_clip_loop(clip, true, quarter / 3, 3 * quarter + 77);
    } else {
        track = project.add_audio_track("Audio");
        const auto file = sources.write(
            "one.wav",
            float_wav_file(static_cast<std::uint32_t>(rate),
                           {std::vector<float>(4 * static_cast<std::size_t>(rate), 0.1F)}));
        clip = project.import_audio_clip(track, 0, file, true).id;
        project.set_clip_stretch(clip, kind == 1);
        if (kind == 1) {
            project.set_clip_tick_region(clip, quarter, 5 * quarter);
        } else {
            project.set_clip_region(clip, 10'000, 130'000);
        }
    }
    rig.put_on(track);
    project.set_launch_quantization(LaunchQuantization{});
    project.set_clip_automation(clip, rig.level(0),
                                {{.tick = 0, .value = -5.0, .curve = 0.6},
                                 {.tick = 2 * quarter, .value = 4.0},
                                 {.tick = 2 * quarter, .value = 1.0, .hold = true},
                                 {.tick = 3 * quarter, .value = -2.0},
                                 {.tick = 6 * quarter, .value = 9.0}});
    project.set_clip_automation(clip, rig.level(1),
                                {{.tick = 0, .value = 0.0}, {.tick = quarter, .value = 5.0}},
                                quarter + 131);
    return clip;
}

} // namespace

TEST_CASE("A clip with Clip Automation sounds the same after it is copied to the Timeline",
          "[engine][CLA-5][scenario-37]")
{
    const int kind = GENERATE(0, 1, 2);
    const bool and_back = GENERATE(false, true);
    CAPTURE(kind, and_back);
    const Tempo tempo = Tempo::from_bpm(97.3);
    evenflow::test::TempFolder sources;
    const auto play = [&](Levels& rig, TrackId track, std::optional<ClipId> launched) {
        rig.project.set_tempo(tempo);
        rig.engine.transport().set_tempo(tempo);
        rig.update();
        REQUIRE(rig.engine.transport().play());
        rig.run(1'000);
        if (launched) {
            REQUIRE(rig.engine.launch_clip(track, *launched));
        }
        rig.run(300'000);
    };

    Levels grid(441);
    TrackId track{};
    const ClipId launched = make_clip(grid, sources, kind, track);
    play(grid, track, launched);

    Levels other(441);
    const ClipId clip = make_clip(other, sources, kind, track);
    other.project.set_tempo(tempo);
    Project& project = other.project;
    TimelineClip copy = project.as_on_timeline(clip);
    const auto parts = automation_in(project, {}, copy);
    REQUIRE(parts.size() == 2);
    const ClipId placed = project.place_clip(track, copy, bar);
    const Tick end = project.track(track).timeline.front().end(tempo);
    for (const LanePart& part : parts) {
        put_automation(project, {}, part.destination, bar, end, part.points);
    }
    std::int64_t lasts = frame_of(end, 0, tempo) - frame_of(bar, 0, tempo);
    if (and_back) {
        // What the Lanes have goes back into a Slot.
        const TimelineClip there = project.as_on_timeline(placed);
        const auto lanes = automation_of(project, {}, track, bar, end);
        const ClipId back = project.put_in_slot(track, 1, there);
        for (const LanePart& lane : lanes) {
            project.set_clip_automation(back, lane.destination,
                                        for_clip(project, {}, lane, 0, there));
        }
        project.remove_clip(placed);
        for (const LanePart& lane : lanes) {
            project.set_automation(lane.destination, {});
        }
        play(other, track, back);
    } else {
        play(other, track, std::nullopt);
    }

    const std::int64_t starts = frame_of(bar, 0, tempo);
    CAPTURE(starts, lasts);
    REQUIRE(lasts > 50'000);
    // Places on the Timeline are whole ticks, and there are more than three of them in a frame;
    // where a level jumps the frame may be the next.
    std::int64_t apart = 0;
    for (std::int64_t n = starts; n < starts + lasts - 2; ++n) {
        const auto frame = static_cast<std::size_t>(n);
        INFO("frame " << n - starts);
        for (const std::size_t level : {0U, 1U}) {
            if (std::abs(grid.volts(level, frame) - other.volts(level, frame)) > 2.0e-3) {
                ++apart;
                REQUIRE(std::min(std::abs(grid.volts(level, frame + 1) - other.volts(level, frame)),
                                 std::abs(grid.volts(level, frame) - other.volts(level, frame + 1)))
                        < 2.0e-3);
            }
        }
    }
    CHECK(apart < 8);
}
