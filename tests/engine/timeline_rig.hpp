// SPDX-License-Identifier: AGPL-3.0-or-later

// A track of notes and a track of sound for tests of the Timeline, and what a plain, slow
// reference works out from the document (TEST-13).

#pragma once

#include "unity_level.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <random>
#include <vector>

namespace evenflow::test::timeline {

using namespace evenflow::engine;

constexpr std::int64_t rate = 48'000;
constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;
// More than any fade lasts.
constexpr std::size_t fade = 1'000;

// The first frame, counted from tick `from` with the transport running from there at a steady
// tempo, whose position is at or after tick t: from first principles, as in
// midi_playback_test.cpp.
inline std::int64_t frame_of(Tick t, Tick from, Tempo tempo)
{
    const std::int64_t numerator = (t - from) * 6'000 * rate;
    const std::int64_t denominator = tempo.hundredths_of_bpm() * quarter;
    return (numerator + denominator - 1) / denominator;
}

struct Event {
    std::int64_t frame = 0;
    bool on = false;
    int pitch = 0;
    int velocity = 0;
    friend auto operator<=>(const Event&, const Event&) = default;
};
inline std::ostream& operator<<(std::ostream& out, const Event& event)
{
    return out << event.frame << (event.on ? " on " : " off ") << event.pitch << " at "
               << event.velocity;
}

// The notes of the track's Timeline up to tick `to`, played from tick `from`.
inline std::vector<Event> notes_by_hand(const Track& track, Tick from, Tick to, Tempo tempo)
{
    std::vector<Event> events;
    for (const TimelineClip& placed : track.timeline) {
        const MidiClip& clip = *placed.clip.midi();
        if (!clip.active) {
            continue;
        }
        const Tick end = placed.position + placed.plays_for();
        Tick at = placed.position; // of the pass
        // A start marker behind the loop is not heard.
        const bool behind = clip.loop && clip.start >= clip.loop_end();
        for (Tick first = behind ? clip.loop_begin() : clip.start; at < end; first = clip.loop_begin()) {
            const Tick last = clip.loop ? clip.loop_end() : clip.region_end();
            for (const MidiNote& note : clip.notes) {
                if (note.start < first || note.start >= last
                    || at + note.start - first >= end) {
                    continue;
                }
                const Tick begins = at + note.start - first;
                const Tick ends = std::min(at + std::min(note.end(), last) - first, end);
                if (ends <= from || begins >= to) {
                    continue;
                }
                events.push_back({frame_of(std::max(begins, from), from, tempo), true, note.pitch,
                                  note.velocity});
                if (ends < to) {
                    events.push_back({frame_of(ends, from, tempo), false, note.pitch, 0});
                }
            }
            at += last - first;
            if (!clip.loop) {
                break;
            }
        }
    }
    std::ranges::sort(events);
    return events;
}

// A MIDI Track that sends to a port, played by a device with blocks of so many frames.
struct Notes {
    explicit Notes(std::uint32_t block, Tempo tempo = Tempo{})
        : device(engine, {.sample_rate = static_cast<double>(rate),
                          .max_block_frames = block,
                          .input_channels = 0,
                          .output_channels = 2,
                          .midi_output_ports = 1})
    {
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 1});
        project.set_tempo(tempo);
        evenflow::test::set_midi_outputs(engine, {{"Synth"}});
        engine.transport().set_tempo(tempo);
    }
    ~Notes() { device.stop(); }

    ClipId clip(const std::vector<MidiNote>& notes, Tick length = bar)
    {
        const ClipId id = project.create_midi_clip(track, 0).id;
        project.set_midi_clip_length(id, length);
        for (const MidiNote& note : notes) {
            project.add_midi_note(id, note);
        }
        return id;
    }
    // From tick `from`, which the transport is stopped to go to.
    void play(Tick from)
    {
        engine.update(project);
        if (!device.started()) {
            device.start();
        }
        REQUIRE(engine.transport().locate(from));
        REQUIRE(engine.transport().play());
    }
    [[nodiscard]] std::vector<Event> heard() const
    {
        std::vector<Event> events;
        for (const auto& event : device.midi_events(0)) {
            const bool on = event.message.is_note_on();
            events.push_back({static_cast<std::int64_t>(event.frame), on, event.message.data1,
                              on ? event.message.data2 : 0});
        }
        std::ranges::sort(events);
        return events;
    }

    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_midi_track("Notes");
    Engine engine;
    LoopbackDevice device;
};

// An Audio Track and noise two bars long at 120 BPM, for clips of every kind.
struct Sound {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = add_unity_track(project, "Audio");
    std::vector<float> noise;
    ClipId source{};

    Sound()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        std::minstd_rand random(7);
        for (int n = 0; n < 4 * rate; ++n) {
            // Never 0, so that what sounds is told from what does not.
            const float value = 0.1F + 0.3F * static_cast<float>(random() % 1000) / 1000.0F;
            noise.push_back(random() % 2 == 0 ? value : -value);
        }
        const auto file =
            sources.write("noise.wav", float_wav_file(static_cast<std::uint32_t>(rate), {noise}));
        source = project.import_audio_clip(track, 0, file, true).id;
        project.set_clip_anchors(source, {{.sample = 0, .tick = 0},
                                          {.sample = noise.size(), .tick = 2 * bar}});
        project.set_clip_source_tempo(source, Tempo::from_bpm(120.0));
        project.set_clip_tick_region(source, 0, 2 * bar);
        project.set_clip_loop(source, false);
        project.set_clip_declick(source, false);
    }
    [[nodiscard]] std::vector<float> render(std::size_t frames, std::uint32_t block,
                                            Tick from = 0) const
    {
        Engine engine;
        engine.transport().set_tempo(project.tempo());
        engine.update(project);
        OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                          .max_block_frames = block,
                                          .output_channels = 2});
        REQUIRE(engine.transport().locate(from));
        REQUIRE(engine.transport().play());
        return renderer.render(frames)[0];
    }
};

inline std::size_t first_difference(const std::vector<float>& a, const std::vector<float>& b)
{
    const auto at = std::ranges::mismatch(a, b);
    return static_cast<std::size_t>(at.in1 - a.begin());
}

} // namespace evenflow::test::timeline
