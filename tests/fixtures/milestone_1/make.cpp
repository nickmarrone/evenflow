// SPDX-License-Identifier: AGPL-3.0-or-later

// Made project.json and played.txt here, built with the engine of milestone 1 (commit
// 77ea757) and never to be run with a newer one: what they hold is what that version
// saved and played. Kept to show what is in them. It is not part of any build.

#include "project.hpp"

#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/stretch.hpp>

#include <fstream>
#include <iomanip>

int main(int argc, char** argv)
{
    using namespace evenflow;
    using namespace evenflow::engine;
    if (argc != 2) {
        return 2;
    }
    const std::filesystem::path folder = argv[1];
    std::filesystem::create_directories(folder);
    test::write_file(folder / "loop.wav", test::milestone_1::sound());

    Project project(folder / "Song", 3);
    project.set_tempo(Tempo::from_bpm(100.0));
    project.set_main_volume(-3.0);
    project.rename_scene(0, "First");
    const TrackId drums = project.add_audio_track("Drums");
    (void)project.import_audio_clip(drums, 0, folder / "loop.wav");
    project.set_clip_source_tempo(drums, 0, Tempo::from_bpm(120.0));
    project.set_clip_stretch(drums, 0, true);
    project.set_clip_stretch_mode(drums, 0, StretchMode::repitch);
    project.set_clip_loop(drums, 0, true);
    project.set_clip_gain_db(drums, 0, -2.0);
    project.set_track_volume(drums, -6.0);
    project.set_track_pan(drums, -0.25);
    (void)project.add_device(drums, ClockDevice{.output = "Clock"});

    const TrackId loop = project.add_audio_track("Loop");
    (void)project.import_audio_clip(loop, 0, folder / "loop.wav");
    project.set_clip_region(loop, 0, 12'000, 72'000);
    project.set_track_pan(loop, 0.5);
    (void)project.import_audio_clip(loop, 1, folder / "loop.wav", true);
    project.set_clip_stretch_mode(loop, 1, StretchMode::high_quality);

    const TrackId bass = project.add_midi_track("Bass");
    (void)project.create_midi_clip(bass, 0);
    project.set_midi_clip_length(bass, 0, 4 * ticks_per_quarter_note);
    project.set_midi_clip_loop(bass, 0, true);
    for (int n = 0; n < 8; ++n) {
        project.add_midi_note(bass, 0,
                              {.pitch = static_cast<std::uint8_t>(48 + 5 * (n % 3)),
                               .start = n * ticks_per_quarter_note / 2,
                               .length = ticks_per_quarter_note / 3,
                               .velocity = static_cast<std::uint8_t>(60 + 8 * n)});
    }
    PitchGateDevice voltages;
    voltages.voices.front() = {.pitch = "Pitch", .gate = "Gate"};
    (void)project.add_device(bass, voltages);

    const ModulatorId everywhere = project.add_lfo();
    project.set_lfo_rate(everywhere, 1.5);
    (void)project.add_offset(everywhere, TrackVolumeDestination{drums}, 0.2);
    const AmountId range = project.add_offset(everywhere, TrackVolumeDestination{loop}, 1.0);
    project.set_amount_range(range, -20.0, -3.0);
    project.set_amount_curve(range, 0.4);
    const ModulatorId own = project.add_lfo(loop);
    project.set_lfo_rate(own, 0.3);
    project.set_track_mute(project.add_audio_track("Muted"), true);
    save_project(project);

    std::ofstream played(folder / "played.txt");
    played << std::setprecision(9);
    for (const double number : test::milestone_1::play(open_project(folder / "Song"))) {
        played << number << '\n';
    }
    return 0;
}
