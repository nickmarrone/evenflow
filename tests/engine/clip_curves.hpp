// SPDX-License-Identifier: AGPL-3.0-or-later

// Clips with curves of their own (Clip Automation, Clip Modulation), and what a plain, slow
// reference works out from the points.

#pragma once

#include "output_tap.hpp"
#include "timeline_rig.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/automation.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::test::clips {

using namespace evenflow::test::timeline;

inline const AutomationPoints rise{{.tick = 0, .value = -20.0}, {.tick = bar, .value = 0.0}};

// An Audio Track and a MIDI Track, each with a clip in its first Slot.
struct Song {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId audio = project.add_audio_track("Audio");
    TrackId notes = project.add_midi_track("Notes");
    ClipId sound{};
    ClipId clip = project.create_midi_clip(notes, 0).id;

    Song()
    {
        const auto file = sources.write(
            "one.wav", float_wav_file(static_cast<std::uint32_t>(rate),
                                      {std::vector<float>(4 * static_cast<std::size_t>(rate), 0.1F)}));
        sound = project.import_audio_clip(audio, 0, file, true).id;
        project.set_clip_anchors(
            sound, {{.sample = 0, .tick = 0},
                    {.sample = 4 * static_cast<std::size_t>(rate), .tick = 2 * bar}});
        project.set_clip_source_tempo(sound, Tempo::from_bpm(120.0));
        project.set_clip_tick_region(sound, 0, 2 * bar);
    }
};

// The value at a place in a clip that plays `per_frame` ticks in a frame: a point's own on the
// first frame at or after it.
inline double value_at(const AutomationPoints& points, double place, double per_frame)
{
    const double early = 1.0e-5;
    std::size_t passed = 0;
    while (passed < points.size() && static_cast<double>(points[passed].tick) <= place + early) {
        ++passed;
    }
    if (passed == 0) {
        return points.front().value;
    }
    const AutomationPoint& a = points[passed - 1];
    const double after = place - static_cast<double>(a.tick);
    if (passed == points.size() || a.hold || after < per_frame - early) {
        return a.value;
    }
    const AutomationPoint& b = points[passed];
    return a.value
           + bent(after / static_cast<double>(b.tick - a.tick), a.curve) * (b.value - a.value);
}

inline double round_loop(double place, double begin, double end)
{
    while (place >= end - 1.0e-5) {
        place -= end - begin;
    }
    return place;
}

// Two CV levels on a Track, which show what becomes of their values on every sample.
struct Levels {
    static constexpr double span = 10.0;

    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    evenflow::test::Tap tap{engine};
    std::size_t block = 0;
    LoopbackDevice device;
    std::array<DeviceId, 2> levels{};

    explicit Levels(std::uint32_t frames)
        : block(frames), device(tap, {.sample_rate = static_cast<double>(rate),
                       .max_block_frames = frames,
                       .input_channels = 4,
                       .output_channels = 4,
                       .midi_output_ports = 1})
    {
        evenflow::test::set_cv_outputs(engine, {{"One", 2, span}, {"Two", 3, span}});
    }
    ~Levels() { device.stop(); }

    void put_on(TrackId track)
    {
        levels = {project.add_device(track, CvLevelDevice{.output = "One", .level_volts = 1.0}),
                  project.add_device(track, CvLevelDevice{.output = "Two", .level_volts = -1.0})};
    }
    void update() { engine.update(project); }
    void run(std::size_t frames)
    {
        for (std::size_t done = 0; done < frames; done += block) {
            device.step(block);
        }
    }
    [[nodiscard]] double volts(std::size_t level, std::size_t frame) const
    {
        return static_cast<double>(tap.output(2 + level, frame)) * span;
    }
    [[nodiscard]] ModulationDestination level(std::size_t n) const
    {
        return CvLevelDestination{levels[n]};
    }
};

} // namespace evenflow::test::clips
