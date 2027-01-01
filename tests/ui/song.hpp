// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A Project with clips on the Timeline, for the window's tests to open.

#include "../support/arrange.hpp"
#include "app_window.hpp"
#include "material.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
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
        (void)copy_to_timeline(project, beat, kick, bar * song_bar);
    }
    (void)copy_to_timeline(project, cut, breaks, 4 * song_bar);
    (void)copy_to_timeline(project, cut, breaks, 6 * song_bar);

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
    const ClipId root = copy_to_timeline(
        project, phrase(bass, 0, "Root", 4 * song_bar, {36, 36, 43, 36, 41, 36, 48, 43}), bass, 0);
    set_timeline_length(project, root, 16 * song_bar);
    const TrackId keys = project.add_midi_track("Keys");
    (void)copy_to_timeline(project, phrase(keys, 0, "Stabs", song_bar, {60, 64, 67, 72}), keys,
                                   4 * song_bar);
    const ClipId chords = copy_to_timeline(
        project, phrase(keys, 1, "Chords", 4 * song_bar, {60, 65, 62, 67}), keys, 8 * song_bar);
    project.set_clip_active(chords, false);
    const TrackId pad = project.add_midi_track("Pad");
    (void)copy_to_timeline(project, phrase(pad, 0, "Wash", 8 * song_bar, {48, 55, 52, 59}), pad,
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

// 64 tracks with 2000 clips between them (PERF-10), of four bars each, one after the other.
inline void write_long_song(const std::filesystem::path& folder)
{
    using namespace engine;
    std::filesystem::create_directories(folder);
    Project project(folder, 4);
    std::vector<float> sound(96'000);
    for (std::size_t n = 0; n < sound.size(); ++n) {
        sound[n] = 0.05F * static_cast<float>(std::sin(static_cast<double>(n) * 0.03));
    }
    const auto wav = folder.parent_path() / "Long.wav";
    write_file(wav, float_wav_file(48'000, {sound}));
    constexpr int tracks = 64;
    constexpr int clips = 2000;
    std::vector<std::pair<TrackId, ClipId>> from;
    for (int n = 0; n < tracks; ++n) {
        const std::string name = "Track " + std::to_string(n + 1);
        if (n % 4 == 0) {
            const TrackId track = project.add_audio_track(name);
            from.emplace_back(track, project.import_audio_clip(track, 0, wav).id);
            continue;
        }
        const TrackId track = project.add_midi_track(name);
        const ClipId clip = project.create_midi_clip(track, 0).id;
        project.set_midi_clip_length(clip, 4 * song_bar);
        for (int step = 0; step < 32; ++step) {
            project.add_midi_note(clip, {.pitch = static_cast<std::uint8_t>(48 + step * 7 % 24),
                                         .start = step * song_bar / 8,
                                         .length = song_bar / 10,
                                         .velocity = 100});
        }
        from.emplace_back(track, clip);
    }
    for (int n = 0; n < clips; ++n) {
        const auto& [track, clip] = from[static_cast<std::size_t>(n % tracks)];
        (void)copy_to_timeline(project, clip, track, n / tracks * 4 * song_bar);
    }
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

// The app with the song of write_song() in it. It knows where the bars are, as the ruler tells
// it, so that no test reckons with a zoom or with where the view stands.
class SongStage {
public:
    struct With {
        int more = 0; // further tracks
        bool sound = false;
        std::function<void(engine::Project&)> edit{}; // before it is opened
        bool opened = true; // in the Timeline; else open() does that, or the test itself
    };

    explicit SongStage(const With& with);

    void open() { open_song(app); }

    // Where `bar` begins, across `in`, `y` below its upper edge. 9.25 is the second beat of
    // four in the ninth bar.
    [[nodiscard]] Point at(const Path& in, double bar, int y) const;
    // How wide so many bars are, from the first in sight on.
    [[nodiscard]] int bars(double count) const;

    AppWindow app;

private:
    // On the screen, from the ruler's left.
    [[nodiscard]] double x_of(double bar) const;
    [[nodiscard]] std::vector<std::pair<int, int>> in_sight() const;
};

// A part of the song on the Timeline.
inline Path clip_named(const std::string& name)
{
    return {"Timeline", "clip:" + name};
}

} // namespace evenflow::test::ui
