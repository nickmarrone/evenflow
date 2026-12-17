// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A Project whose tracks each play one level, on a device of eight outputs, for the
// tests of where the mix sends them: what each output settles at tells which tracks
// are heard there, and how many times.

#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::test {

using namespace evenflow::engine;

constexpr std::uint32_t channel_count = 8;
inline const AudioFormat eight{
    .sample_rate = 48000.0, .max_block_frames = 64, .output_channels = channel_count};
// Long enough for any ramp or fade to have finished.
constexpr std::size_t settled_after = 2880; // 60 ms

// Every strip here is panned hard left, where its gain is exactly 1, so a track
// adds its level to the left side of where it goes once for each way it is heard
// on. These three make a sum that tells how many ways for each.
constexpr float one = 1.0f / 8;
constexpr float two = 1.0f / 64;
constexpr float three = 1.0f / 512;
constexpr double ways(double of_one, double of_two, double of_three)
{
    return of_one / 8.0 + of_two / 64.0 + of_three / 512.0;
}

// The device's outputs: Main on the first two, then a stereo output and two mono
// ones.
inline const std::vector<HardwareOutput> hardware{
    {.name = "Out 3/4", .left = 2, .right = 3},
    {.name = "Out 5", .left = 4, .right = {}},
    {.name = "Out 6", .left = 5, .right = {}},
};

// A Project whose Audio Tracks each play one level, and an engine playing it on a
// device of eight outputs.
struct Mix {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    OfflineRenderer renderer{engine, eight};
    std::map<TrackId, ClipId> clips;

    Mix()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        engine.set_outputs(MainOutputs{}, {}, hardware);
    }

    TrackId track(float level, std::optional<TrackId> group = {})
    {
        const std::string name = "clip" + std::to_string(clips.size());
        const TrackId id = project.add_audio_track(name);
        const auto file = sources.write(
            name + ".wav", float_wav_file(48000, {std::vector<float>(192000, level)}));
        clips[id] = project.import_audio_clip(id, 0, file).id;
        project.set_track_group(id, group);
        project.set_track_pan(id, -1.0);
        return id;
    }
    TrackId group()
    {
        const TrackId id = project.add_group("Group");
        project.set_track_pan(id, -1.0);
        return id;
    }
    TrackId add_return()
    {
        const TrackId id = project.add_return("Return");
        project.set_track_pan(id, -1.0);
        return id;
    }
    void launch_all()
    {
        engine.update(project);
        for (const auto& [track, clip] : clips) {
            REQUIRE(engine.launch_clip(track, clip));
        }
        (void)renderer.render(settled_after);
    }
    // What each output channel settles at.
    std::vector<double> settled()
    {
        engine.update(project);
        (void)renderer.render(settled_after);
        std::vector<double> levels;
        for (const auto& channel : renderer.render(64)) {
            levels.push_back(static_cast<double>(channel.back()));
        }
        return levels;
    }
};

// Each channel's level, the ones not named silent.
inline std::vector<double> levels(std::map<std::uint32_t, double> named)
{
    std::vector<double> all(channel_count, 0.0);
    for (const auto& [channel, level] : named) {
        all[channel] = level;
    }
    return all;
}

inline bool near(const std::vector<double>& played, const std::vector<double>& expected)
{
    for (std::size_t c = 0; c < expected.size(); ++c) {
        if (played[c] != Catch::Approx(expected[c]).margin(1e-6)) {
            return false;
        }
    }
    return true;
}

// The largest step between two samples in a row, the first after `before`.
inline float largest_step(const std::vector<float>& samples, float before)
{
    float largest = 0.0f;
    for (const float sample : samples) {
        largest = std::max(largest, std::abs(sample - before));
        before = sample;
    }
    return largest;
}

} // namespace evenflow::test
