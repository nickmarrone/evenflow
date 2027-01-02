// SPDX-License-Identifier: AGPL-3.0-or-later

// A Project that uses everything milestone 3 adds is saved, opened, autosaved, undone and
// redone as any other, also while the performance is recorded (PRJ-44, acceptance scenario 42).

#include "../engine/unity_level.hpp"
#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::app::ProjectSession;
using evenflow::app::RecordModel;
using evenflow::test::copy_to_timeline;
using evenflow::test::float_wav_file;
using evenflow::test::set_timeline_length;
using evenflow::test::TempFolder;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;

struct Everything {
    TrackId audio;
    TrackId notes;
    ClipId phrase;
};

Everything use_everything(Project& project, const std::filesystem::path& file)
{
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId audio = evenflow::test::add_unity_track(project, "Voice");
    const TrackId notes = project.add_midi_track("Keys");
    const TrackId hall = project.add_return("Hall");

    // Clips of each kind: with fades, a crossfade, a loop, backwards, off, not stretched.
    const ClipId sound = project.import_audio_clip(audio, 0, file).id;
    project.set_clip_stretch(sound, true);
    const ClipId first = copy_to_timeline(project, sound, audio, 0);
    project.set_clip_loop(first, true, 0, bar);
    set_timeline_length(project, first, 2 * bar);
    project.set_clip_fade_in(first, {.length = quarter, .curve = 0.4});
    const ClipId second = copy_to_timeline(project, first, audio, 2 * bar);
    project.set_crossfade(first, Crossfade{.length = quarter / 2});
    project.reverse_clip(second);
    const ClipId third = copy_to_timeline(project, sound, audio, 5 * bar);
    project.set_clip_loop(third, false);
    project.set_clip_stretch(third, false);
    const ClipId phrase = project.create_midi_clip(notes, 0).id;
    for (int n = 0; n < 4; ++n) {
        project.add_midi_note(phrase, {.pitch = static_cast<std::uint8_t>(60 + n),
                                       .start = n * quarter,
                                       .length = quarter / 2,
                                       .velocity = 90});
    }
    (void)copy_to_timeline(project, phrase, notes, bar);
    project.set_clip_active(copy_to_timeline(project, phrase, notes, 3 * bar), false);

    // Automation of the Timeline and of clips, and Clip Modulation.
    project.set_automation(TrackVolumeDestination{audio},
                           {{.tick = 0, .value = -20.0, .curve = 0.5},
                            {.tick = 2 * bar, .value = 0.0},
                            {.tick = 2 * bar, .value = -6.0, .hold = true}});
    project.set_automation(MainVolumeDestination{}, {{.tick = 0, .value = -3.0}});
    project.set_automation(SendLevelDestination{audio, hall}, {{.tick = bar, .value = -12.0}});
    project.set_clip_automation(sound, TrackPanDestination{audio},
                                {{.tick = 0, .value = -0.5}, {.tick = bar, .value = 0.5}});
    const ModulatorId curves = project.add_clip_modulation(audio);
    (void)project.add_offset(curves, TrackPanDestination{audio}, 0.3);
    project.set_clip_curve(first, curves,
                           {{.tick = 0, .value = -1.0}, {.tick = quarter, .value = 1.0}});

    // The song's tempo, bars and loop range.
    project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                               {.tick = bar, .tempo = Tempo::from_bpm(120.0), .ramps = true},
                               {.tick = 3 * bar, .tempo = Tempo::from_bpm(90.0)}});
    project.set_signature_changes(
        {{}, {.tick = 4 * bar, .signature = {.numerator = 7, .denominator = 8}}});
    project.set_loop_range({.start = bar, .end = 3 * bar});
    project.set_loops(true);
    return {.audio = audio, .notes = notes, .phrase = phrase};
}

RenderedChannels play(const Project& project)
{
    Engine engine;
    engine.transport().set_tempo(project.tempo());
    engine.update(project);
    OfflineRenderer renderer(
        engine, {.sample_rate = 48'000.0, .max_block_frames = 256, .output_channels = 2});
    REQUIRE(engine.transport().play());
    return renderer.render(500'000);
}

} // namespace

TEST_CASE("A Project with everything of milestone 3 in it is saved, undone, and recovered from "
          "the middle of a recording",
          "[app][PRJ-44][REC-6][acceptance][scenario-42]")
{
    using namespace std::chrono_literals;
    TempFolder scratch;
    TempFolder elsewhere;
    std::vector<float> samples(192'000);
    for (std::size_t n = 0; n < samples.size(); ++n) {
        samples[n] = 0.3F * static_cast<float>(n % 200) / 200.0F;
    }
    const auto file = scratch.write("tone.wav", float_wav_file(48'000, {samples}));
    const std::filesystem::path folder = elsewhere.path() / "Song";
    Engine engine;
    Autosaver::Time now{};
    const auto clock = [&now] { return now; };

    std::string saved;
    RenderedChannels heard;
    Everything song{};
    {
        ProjectSession session(engine, scratch.path() / "Untitled", {}, clock);
        const std::string empty = project_document(session.project());
        const ProjectSnapshot before = session.project().snapshot();
        song = use_everything(session.project(), file);
        saved = project_document(session.project());
        const ProjectSnapshot after = session.project().snapshot(&before);
        session.project().restore(before);
        session.project().set_loops(false); // the switch is no undo step (TR-18)
        CHECK(project_document(session.project()) == empty);
        session.project().restore(after);
        session.project().set_loops(true);
        CHECK(project_document(session.project()) == saved);
        session.save_as(folder);
        heard = play(session.project());

        // Recorded into it: a phrase from the Grid, and a volume moved by hand.
        session.project().set_loops(false);
        engine.update(session.project());
        OfflineRenderer renderer(
            engine, {.sample_rate = 48'000.0, .max_block_frames = 256, .output_channels = 2});
        const auto run = [&](std::size_t frames) {
            for (std::size_t done = 0; done < frames; done += 4'800) {
                (void)renderer.render(4'800);
                session.recorder().poll();
            }
        };
        std::filesystem::last_write_time(folder / "project.json",
                                         std::filesystem::file_time_type::clock::now() - 30s);
        run(4'800);
        session.recorder().toggle();
        REQUIRE(engine.launch_clip(song.notes, song.phrase));
        run(24'000);
        REQUIRE(session.recorder().state() == RecordModel::State::records);
        engine.controllers().take_over(TrackPanDestination{song.notes}, 0.7);
        run(72'000);
        now += 120s;
        session.poll_autosave();
        session.finish_autosave();
        run(48'000);
        // It is killed here: nothing more is written. What it records at its own end stays in
        // memory.
    }
    ProjectSession next(engine, scratch.path() / "Untitled 2", {}, clock);
    REQUIRE(ProjectSession::has_recovery(folder));
    next.open(folder);
    CHECK(project_document(next.project()) == saved);
    CHECK(play(next.project()) == heard);
    CHECK(std::ranges::any_of(heard[0], [](float sample) { return sample != 0.0F; }));

    next.open_recovered(folder);
    const Project& recovered = next.project();
    const auto& clips = recovered.track(song.notes).timeline;
    REQUIRE_FALSE(clips.empty());
    CHECK(clips.front().position == 0); // from the launch
    CHECK(clips.front().plays_for() > bar / 2);
    REQUIRE(recovered.lane(TrackPanDestination{song.notes}) != nullptr);
    CHECK(std::ranges::any_of(recovered.lane(TrackPanDestination{song.notes})->points(),
                              [](const AutomationPoint& point) { return point.value == 0.7; }));
    // And the rest is as it was.
    CHECK(recovered.track(song.audio).timeline.size() == 3);
    CHECK(recovered.lanes().size() == 4);
    CHECK(recovered.loop_range() == LoopRange{.start = bar, .end = 3 * bar});
}
