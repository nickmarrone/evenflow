// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a part of a Project costs: the Project plays with it and without it, in turns, on one
// thread, and the cost is the difference.

#include "benchmark.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace evenflow::benchmark {

inline constexpr double sample_rate = 48000.0;
inline constexpr std::size_t block_frames = 128;

// An engine playing `project`'s first Scene on one thread.
struct Player {
    // `set_up` is called before the engine gets the Project, for its plugins.
    explicit Player(const engine::Project& project,
                    const std::function<void(engine::Engine&)>& set_up = {})
    {
        if (set_up) {
            set_up(engine);
        }
        engine.set_render_threads(1);
        engine.update(project);
        renderer = std::make_unique<engine::OfflineRenderer>(
            engine, engine::AudioFormat{.sample_rate = sample_rate,
                                        .max_block_frames = block_frames,
                                        .output_channels = 2});
        if (!engine.launch_scene(project.scenes().front().id)) {
            throw std::runtime_error("the engine took no launch");
        }
        (void)renderer->render(64 * block_frames); // the launch's fades
    }

    // Seconds one block takes.
    double time_block()
    {
        const auto begin = std::chrono::steady_clock::now();
        (void)renderer->render(block_frames);
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    }

    engine::Engine engine;
    std::unique_ptr<engine::OfflineRenderer> renderer;
};

inline double median(std::vector<double> values)
{
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, middle);
    return *middle;
}

// In percent of one core.
struct Cost {
    double base = 0.0; // without
    double more = 0.0; // what `with` takes beyond that
};

// `done` is told how much is, from 0 to 1.
// Each has time_block(), as a Player.
template <typename Played>
Cost compare(Played& without, Played& with, std::size_t rounds,
             const std::function<void(double)>& done)
{
    std::vector<double> seconds_without;
    std::vector<double> seconds_with;
    for (std::size_t round = 0; round < rounds; ++round) {
        seconds_without.push_back(without.time_block());
        seconds_with.push_back(with.time_block());
        done(static_cast<double>(round) / static_cast<double>(rounds));
    }
    const double block_seconds = static_cast<double>(block_frames) / sample_rate;
    const double base = 100.0 * median(std::move(seconds_without)) / block_seconds;
    return {.base = base,
            .more = 100.0 * median(std::move(seconds_with)) / block_seconds - base};
}

} // namespace evenflow::benchmark
