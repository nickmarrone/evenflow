// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A Project with clips on the Timeline, for the window's tests to open.

#include "material.hpp"
#include "app_window.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::test::ui {

inline constexpr engine::Tick song_bar = 4 * engine::ticks_per_quarter_note;

// At 120 BPM: a Group "Drums" of the Audio Tracks "Kick" and "Breaks", the MIDI Tracks "Bass",
// "Keys" and "Pad", and `more` empty ones. "Bass" plays "Root" from bar 1 to bar 17, round a
// loop of four bars; "Keys" has "Stabs" at bar 5 and "Chords", which is off, at bar 9.
inline void write_song(const std::filesystem::path& folder, int more = 0)
{
    using namespace engine;
    std::filesystem::create_directories(folder);
    Project project(folder, 4);
    // A hit at each of eight eighths.
    std::vector<float> hits(96'000);
    for (std::size_t n = 0; n < hits.size(); ++n) {
        const std::size_t into = n % 12'000;
        hits[n] = 0.8F * std::exp(-static_cast<float>(into) / 2'000.0F)
                  * static_cast<float>(std::sin(static_cast<double>(n) * 0.05));
    }
    const auto wav = folder.parent_path() / "Kick 4.wav";
    write_file(wav, float_wav_file(48'000, {hits}));
    const TrackId kick = project.add_audio_track("Kick");
    const TrackId breaks = project.add_audio_track("Breaks");
    const ClipId beat = project.import_audio_clip(kick, 0, wav).id;
    const ClipId cut = project.import_audio_clip(breaks, 0, wav).id;
    project.set_clip_name(cut, "Amen cut");
    for (int bar = 0; bar < 8; ++bar) {
        (void)project.copy_to_timeline(beat, kick, bar * song_bar);
    }
    (void)project.copy_to_timeline(cut, breaks, 4 * song_bar);
    (void)project.copy_to_timeline(cut, breaks, 6 * song_bar);

    const auto phrase = [&project](TrackId track, std::size_t scene, const char* name, Tick length,
                                   const std::vector<std::uint8_t>& pitches) {
        const ClipId clip = project.create_midi_clip(track, scene).id;
        project.set_midi_clip_length(clip, length);
        project.set_clip_name(clip, name);
        const Tick step = length / static_cast<Tick>(pitches.size());
        for (std::size_t n = 0; n < pitches.size(); ++n) {
            project.add_midi_note(clip, {.pitch = pitches[n],
                                         .start = static_cast<Tick>(n) * step,
                                         .length = step * 3 / 4,
                                         .velocity = 100});
        }
        return clip;
    };
    const TrackId bass = project.add_midi_track("Bass");
    const ClipId root = project.copy_to_timeline(
        phrase(bass, 0, "Root", 4 * song_bar, {36, 36, 43, 36, 41, 36, 48, 43}), bass, 0);
    project.set_timeline_length(root, 16 * song_bar);
    const TrackId keys = project.add_midi_track("Keys");
    (void)project.copy_to_timeline(phrase(keys, 0, "Stabs", song_bar, {60, 64, 67, 72}), keys,
                                   4 * song_bar);
    const ClipId chords = project.copy_to_timeline(
        phrase(keys, 1, "Chords", 4 * song_bar, {60, 65, 62, 67}), keys, 8 * song_bar);
    project.set_clip_active(chords, false);
    const TrackId pad = project.add_midi_track("Pad");
    (void)project.copy_to_timeline(phrase(pad, 0, "Wash", 8 * song_bar, {48, 55, 52, 59}), pad,
                                   8 * song_bar);
    const TrackId drums = project.group_tracks({kick, breaks}, "Drums");
    constexpr Colour yellow{.red = 0xe8, .green = 0xb9, .blue = 0x4a};
    constexpr Colour red{.red = 0xd9, .green = 0xa5, .blue = 0x84};
    constexpr Colour blue{.red = 0x9f, .green = 0xb4, .blue = 0xf2};
    for (const TrackId track : {kick, breaks, drums}) {
        project.set_track_colour(track, yellow);
    }
    project.set_track_colour(bass, red);
    for (const TrackId track : {keys, pad}) {
        project.set_track_colour(track, blue);
    }
    for (int n = 0; n < more; ++n) {
        (void)project.add_midi_track("More " + std::to_string(n + 1));
    }
    project.rename_scene(1, "Verse");
    save_project(project);
}

// The app with that Project open in the Timeline.
inline void open_song(AppWindow& app)
{
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / "Song");
    app.wait_for({"Grid", "track:Bass"});
    app.press("ctrl+t");
    app.wait_for({"Timeline", "track:Bass"});
}

} // namespace evenflow::test::ui
