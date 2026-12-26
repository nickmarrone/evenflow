// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A Project of milestone 1 and how it is played, for PRJ-40. make.cpp here saved it with
// milestone 1's own engine and wrote down what that played; milestone_1_project_test.cpp
// opens it and compares. So this may only use what both versions have, but for the CV outputs,
// which that engine took by Engine::set_cv_outputs().

#include "../../engine/wav_writer.hpp"
#include "../../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <vector>

namespace evenflow::test::milestone_1 {

// The sound its clips play: two seconds, made of whole numbers so that it is the same
// everywhere.
inline Bytes sound()
{
    Bytes data;
    for (int n = 0; n < 96'000; ++n) {
        const int into_beat = n % 24'000;
        const int click = into_beat < 2'000 ? (2'000 - into_beat) * (n % 40 < 20 ? 6 : -6) : 0;
        const int ramp = (n % 437) * 20 - 4'370;
        append_i16(data, static_cast<std::int16_t>(ramp + click));
        append_i16(data, static_cast<std::int16_t>(ramp - click));
    }
    return wav_file({.sample_rate = 48000}, data);
}

// In each stretch of frames of each channel, its first sample and the sum of all.
inline constexpr std::size_t stretch = 480;
inline constexpr std::size_t stretches = 400; // 4 seconds
inline constexpr std::size_t channels = 5;    // Main, then Pitch, Gate and Clock

inline std::vector<double> play(const engine::Project& project)
{
    engine::Engine engine;
    set_cv_outputs(engine, {{"Pitch", 2, 10.0}, {"Gate", 3, 10.0}, {"Clock", 4, 10.0}});
    engine.update(project);
    // The engine of milestone 1 left the tempo to its callers, and this one gave none: what it
    // played is at the Transport's own, not at the Project's.
    engine.transport().set_tempo(engine::Tempo::from_bpm(120.0));
    engine::OfflineRenderer renderer(engine, {.sample_rate = 48000.0,
                                              .max_block_frames = 256,
                                              .output_channels = channels});
    if (!engine.launch_scene(project.scenes().front().id)) {
        throw std::runtime_error("the engine took no launch");
    }
    const engine::RenderedChannels heard = renderer.render(stretch * stretches);
    std::vector<double> numbers;
    for (const std::vector<float>& channel : heard) {
        for (std::size_t from = 0; from < channel.size(); from += stretch) {
            double sum = 0.0;
            for (std::size_t n = from; n < from + stretch; ++n) {
                sum += static_cast<double>(channel[n]);
            }
            numbers.push_back(static_cast<double>(channel[from]));
            numbers.push_back(sum);
        }
    }
    return numbers;
}

} // namespace evenflow::test::milestone_1
