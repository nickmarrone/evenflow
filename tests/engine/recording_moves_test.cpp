// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording the controls that are moved, Clip Automation, and tempo and time signature
// (REC-4, REC-5), and acceptance scenario 32.

#include "../support/arrange.hpp"
#include "../support/device.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/recording.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;
using evenflow::test::set_midi_outputs;

namespace {

const DestinationSurroundings nothing_around{.plugins = nullptr, .cv_span = {}};
constexpr std::int64_t bar_frames = 2 * rate; // at 120 BPM

struct Moved : Notes {
    Moved() : Notes(441)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        engine.recorder().set_on(true);
    }
    void run(std::int64_t frames)
    {
        device.step(static_cast<std::size_t>(frames));
        while (const auto event = engine.recorder().take_event()) {
            recording.take(*event, project);
        }
    }
    ClipId phrase(std::uint8_t pitch, std::size_t scene)
    {
        const ClipId id = project.create_midi_clip(track, scene).id;
        project.set_midi_clip_length(id, bar);
        for (int n = 0; n < 4; ++n) {
            project.add_midi_note(id, {.pitch = static_cast<std::uint8_t>(pitch + n),
                                       .start = n * quarter,
                                       .length = quarter / 2,
                                       .velocity = 90});
        }
        return id;
    }
    // Ends it, and gives the Project with what it has.
    Project finish()
    {
        engine.recorder().set_on(false);
        run(882);
        REQUIRE(recording.ended());
        Project after = project;
        written = recording.write(after, nothing_around, 0);
        return after;
    }
    [[nodiscard]] double value_at(const Project& of, const ModulationDestination& to,
                                  Tick tick) const
    {
        REQUIRE(of.lane(to) != nullptr);
        const DestinationRange range = destination_reach(of, nothing_around, to)->range;
        return part_of(of.lane(to)->points(), range, tick, tick + 1).front().value;
    }

    Recording recording;
    Recording::Written written;
};

} // namespace

TEST_CASE("A control that nothing drives is recorded from its first move to its release",
          "[engine][REC-4][AUT-10]")
{
    Moved rig;
    const ModulationDestination volume = TrackVolumeDestination{rig.track};
    const double own = destination_reach(rig.project, nothing_around, volume)->base_value;
    rig.play(0);
    rig.run(bar_frames);
    REQUIRE(rig.engine.recorder().state().now);
    rig.engine.controllers().take_over(volume, -20.0);
    rig.run(bar_frames / 2);
    CHECK(rig.engine.controllers().held(volume) != nullptr);
    REQUIRE(rig.engine.driven_base(volume));
    CHECK(std::abs(*rig.engine.driven_base(volume) + 20.0) < 0.01);
    rig.engine.update(rig.project); // an edit leaves it held
    rig.run(bar_frames / 2);
    rig.engine.controllers().take_over(volume, -10.0);
    rig.run(bar_frames);
    rig.engine.controllers().release(volume);
    rig.run(bar_frames);
    CHECK(rig.engine.controllers().held(volume) == nullptr);
    CHECK_FALSE(rig.engine.driven_base(volume)); // its own value counts again

    const Project after = rig.finish();
    CHECK(rig.written.tracks == std::vector{rig.track});
    CHECK(destination_reach(after, nothing_around, volume)->base_value == own);
    CHECK(std::abs(rig.value_at(after, volume, bar / 2) - own) < 1.0e-6);
    CHECK(std::abs(rig.value_at(after, volume, bar + quarter) + 20.0) < 1.0e-6);
    CHECK(std::abs(rig.value_at(after, volume, 2 * bar - quarter / 4) + 20.0) < 1.0e-6);
    CHECK(std::abs(rig.value_at(after, volume, 2 * bar + quarter) + 10.0) < 1.0e-6);
    CHECK(std::abs(rig.value_at(after, volume, 3 * bar + quarter) - own) < 1.0e-6);
    CHECK(after.lane(volume)->points().size() <= 8);
    CHECK(rig.project.lane(volume) == nullptr);
}

TEST_CASE("A control is recorded on past a jump, and what is not of the performance is not",
          "[engine][REC-4][REC-8]")
{
    Moved rig;
    const ModulationDestination pan = TrackPanDestination{rig.track};
    rig.play(0);
    rig.run(bar_frames / 2);
    rig.engine.controllers().take_over(pan, 0.5);
    rig.run(bar_frames / 2);
    REQUIRE(rig.engine.transport().locate(8 * bar));
    rig.run(bar_frames);
    const Project after = rig.finish();
    CHECK(std::abs(rig.value_at(after, pan, 8 * bar + quarter) - 0.5) < 1.0e-6);
    CHECK(std::abs(rig.value_at(after, pan, 4 * bar)) < 1.0e-6);
    // It is held still, now against the Lane.
    rig.engine.update(after);
    CHECK(rig.engine.controllers().held(pan) != nullptr);
    rig.engine.update(rig.project);
    CHECK(rig.engine.controllers().held(pan) == nullptr);
}

TEST_CASE("The Clip Automation that was heard is written into the Lanes, pass by pass",
          "[engine][REC-5][CLA-5]")
{
    Moved rig;
    const ClipId clip = rig.phrase(60, 0);
    const ModulationDestination pan = TrackPanDestination{rig.track};
    rig.project.set_clip_automation(clip, pan, {{.tick = 0, .value = -1.0},
                                                {.tick = bar, .value = 1.0}});
    rig.project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::one_bar});
    rig.play(0);
    rig.run(bar_frames / 2);
    REQUIRE(rig.engine.launch_clip(rig.track, clip)); // at 1 bar
    rig.run(2 * bar_frames);
    rig.engine.controllers().take_over(pan, 0.25); // at 2.5 bars, and a hand goes before it
    rig.run(bar_frames);
    const Project after = rig.finish();
    CHECK(std::abs(rig.value_at(after, pan, bar / 2)) < 1.0e-6);
    CHECK(std::abs(rig.value_at(after, pan, bar + bar / 4) + 0.5) < 0.01);
    CHECK(std::abs(rig.value_at(after, pan, 2 * bar + bar / 4) + 0.5) < 0.01);
    CHECK(std::abs(rig.value_at(after, pan, 3 * bar) - 0.25) < 1.0e-6);
    REQUIRE(after.tracks().front().timeline.size() == 1);
    CHECK(after.tracks().front().timeline.front().clip->automation.empty());
}

TEST_CASE("A tempo and a time signature that are set become changes where they were heard",
          "[engine][REC-5][TMP-11]")
{
    Moved rig;
    const auto three = TimeSignature{.numerator = 3, .denominator = 4};
    SECTION("in a song without changes")
    {
        rig.play(0);
        rig.run(bar_frames);
        rig.project.set_tempo(Tempo::from_bpm(150.0));
        rig.project.set_time_signature(three);
        rig.engine.update(rig.project);
        rig.run(bar_frames);
        const Project after = rig.finish();
        CHECK(rig.written.tempo);
        const auto& tempos = after.tempo_map().tempos();
        REQUIRE(tempos.size() == 2);
        CHECK(tempos[0].tempo == Tempo::from_bpm(120.0));
        CHECK(tempos[1].tempo == Tempo::from_bpm(150.0));
        CHECK(std::abs(tempos[1].tick - bar) <= quarter / 40);
        const auto& signatures = after.tempo_map().signatures();
        REQUIRE(signatures.size() == 2);
        CHECK(signatures[0].signature == TimeSignature{});
        CHECK(signatures[1].signature == three);
    }
    SECTION("held against the changes of the song")
    {
        rig.project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                                       {.tick = 2 * bar, .tempo = Tempo::from_bpm(90.0)},
                                       {.tick = 8 * bar, .tempo = Tempo::from_bpm(100.0)}});
        rig.play(0);
        rig.run(bar_frames);
        rig.engine.transport().hold_tempo(Tempo::from_bpm(120.0 * 1.25));
        rig.run(2 * bar_frames); // to 3.5 bars
        const Project after = rig.finish();
        CHECK(rig.written.tempo);
        const TempoMap& song = after.tempo_map();
        CHECK(song.tempo_at(bar / 2) == Tempo::from_bpm(120.0));
        CHECK(song.tempo_at(bar + quarter) == Tempo::from_bpm(150.0));
        CHECK(song.tempo_at(3 * bar) == Tempo::from_bpm(150.0));
        CHECK(song.tempo_at(5 * bar) == Tempo::from_bpm(90.0));
        CHECK(song.tempo_at(9 * bar) == Tempo::from_bpm(100.0));
    }
    SECTION("nothing if none was set")
    {
        rig.play(0);
        rig.run(bar_frames);
        const Project after = rig.finish();
        CHECK_FALSE(rig.written.anything());
        CHECK(after.tempo_map() == rig.project.tempo_map());
    }
}

TEST_CASE("Acceptance scenario 32: a performance becomes a song",
          "[engine][REC-1][REC-2][REC-4][REC-5][scenario-32]")
{
    Moved rig;
    const TrackId pad = rig.project.add_audio_track("Pad");
    const DeviceId filter = rig.project.add_device(pad, EffectDevice::of(EffectKind::filter));
    const ModulationDestination cutoff =
        EffectSettingDestination{filter, FilterSetting::frequency};
    std::vector<ClipId> clips;
    for (std::size_t scene = 0; scene < 4; ++scene) {
        clips.push_back(rig.phrase(static_cast<std::uint8_t>(40 + 10 * scene), scene));
    }
    rig.project.set_scene_tempo(1, Tempo::from_bpm(132.0));
    rig.project.set_scene_tempo(3, Tempo::from_bpm(97.5));
    rig.project.set_clip_next_action(
        clips[2], {.on = true, .a = {.what = NextChoice::next}, .times = 2});
    const DestinationRange range = destination_reach(rig.project, nothing_around, cutoff)->range;

    // What the filter does, at each tick where a block ended.
    std::vector<std::pair<Tick, double>> heard;
    const auto look = [&](Engine& engine, std::vector<std::pair<Tick, double>>& into) {
        if (const auto base = engine.driven_base(cutoff)) {
            into.emplace_back(engine.transport().state().tick, range.travel_of_setting(*base));
        }
    };
    rig.play(0);
    constexpr int blocks = 120 * static_cast<int>(rate) / 441;
    for (int n = 0; n < blocks; ++n) {
        if (n % 700 == 350) {
            const auto scenes = rig.project.scenes();
            REQUIRE(rig.engine.launch_scene(scenes[static_cast<std::size_t>(n / 700) % 4].id));
        } else if (n % 900 == 600) {
            REQUIRE(rig.engine.launch_clip(rig.track, clips[static_cast<std::size_t>(n / 900) % 4]));
        } else if (n % 1'100 == 800) {
            REQUIRE(rig.engine.nudge(rig.track, n % 2 == 0 ? 1 : -1));
        }
        if (n % 2'500 > 1'000) { // the hand moves for a while, then rests
            const double at = static_cast<double>(n % 2'500 - 1'000) / 1'500.0;
            const double travel = 0.5 + 0.4 * std::sin(2.0 * std::numbers::pi * at);
            rig.engine.controllers().take_over(cutoff, range.setting_at(travel));
        }
        rig.run(441);
        look(rig.engine, heard);
        while (const auto change = rig.engine.take_scene_change()) {
            if (change->tempo) {
                rig.project.set_tempo(*change->tempo); // as the app does (GRID-46)
                rig.engine.update(rig.project);
            }
        }
    }
    const Project after = rig.finish();
    CHECK(rig.written.tempo);
    CHECK(after.tempo_map().changes_tempo());

    Engine engine;
    LoopbackDevice device(engine, {.sample_rate = static_cast<double>(rate),
                                   .max_block_frames = 441,
                                   .input_channels = 0,
                                   .output_channels = 2,
                                   .midi_output_ports = 1});
    set_midi_outputs(engine, {{"Synth"}});
    engine.transport().set_tempo(after.tempo());
    engine.update(after);
    device.start();
    REQUIRE(engine.transport().play());
    std::vector<std::pair<Tick, double>> again;
    for (int n = 0; n < blocks; ++n) {
        device.step(441);
        look(engine, again);
    }
    std::vector<std::pair<std::int64_t, std::int64_t>> notes_heard;
    std::vector<std::pair<std::int64_t, std::int64_t>> notes_again;
    const auto collect = [](LoopbackDevice& of, std::vector<std::pair<std::int64_t, std::int64_t>>& into) {
        for (const auto& event : of.midi_events(0)) {
            if (event.message.is_note_on()
                && event.frame < static_cast<std::uint64_t>(blocks) * 441) {
                into.emplace_back(event.message.data1,
                                  static_cast<std::int64_t>(event.frame));
            }
        }
        std::ranges::sort(into);
    };
    collect(rig.device, notes_heard);
    collect(device, notes_again);
    device.stop();
    CHECK(notes_heard.size() > 100);
    REQUIRE(notes_heard.size() == notes_again.size());
    for (std::size_t n = 0; n < notes_heard.size(); ++n) {
        CAPTURE(n, notes_heard[n], notes_again[n]);
        CHECK(notes_heard[n].first == notes_again[n].first);
        CHECK(std::abs(notes_heard[n].second - notes_again[n].second) <= 1);
    }
    REQUIRE(heard.size() > 1'000);
    double worst = 0.0;
    std::size_t compared = 0;
    for (const auto& [tick, travel] : heard) {
        const auto there = std::ranges::lower_bound(again, tick, {},
                                                    &std::pair<Tick, double>::first);
        if (there != again.end() && there->first - tick <= 2) {
            worst = std::max(worst, std::abs(there->second - travel));
            ++compared;
        }
    }
    CHECK(compared > 1'000);
    CHECK(worst <= 0.005);
}
