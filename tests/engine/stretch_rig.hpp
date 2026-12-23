// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A track of clips in High quality, played below the engine's surface, where a test
// can count what their stretchers are fed and when.

#include "../../engine/src/track_player.hpp"

#include <evenflow/engine/transport.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace evenflow::test::stretch_rig {

using namespace evenflow::engine;

inline constexpr std::uint32_t rate = 48'000;
inline constexpr std::uint32_t block_frames = 128;
inline constexpr std::size_t fade_frames = 240;
inline constexpr std::size_t bar_frames = 96'000; // at 120 BPM
inline constexpr Tick bar = 4 * ticks_per_quarter_note;

// Into every stretcher of the test: the pushes, those of them that gave it a whole
// window to work on (the steps that take time), and the last ratio it was set to.
inline std::atomic<int> pushes{0};
inline std::atomic<int> steps{0};
inline std::atomic<double> last_ratio{0.0};
// How long a step takes longer than it need.
inline std::atomic<int> slow_step_us{0};

// Rubber Band, counting what it is fed.
class CountingEngine final : public StretchEngine {
public:
    CountingEngine(std::uint32_t sample_rate, PitchSetting pitch)
        : inner_(make_rubber_band_engine(sample_rate, pitch))
    {
    }
    void reset() noexcept EVENFLOW_REALTIME override { inner_->reset(); }
    void set_ratio(double ratio) noexcept EVENFLOW_REALTIME override
    {
        last_ratio = ratio;
        inner_->set_ratio(ratio);
    }
    std::size_t start_pad() const noexcept EVENFLOW_REALTIME override
    {
        return inner_->start_pad();
    }
    std::size_t start_delay() const noexcept EVENFLOW_REALTIME override
    {
        return inner_->start_delay();
    }
    std::size_t wanted() const noexcept EVENFLOW_REALTIME override { return inner_->wanted(); }
    void push(const float* left, const float* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME override
    {
        ++pushes;
        if (frames >= inner_->wanted()) {
            ++steps;
            const auto until =
                std::chrono::steady_clock::now() + std::chrono::microseconds(slow_step_us);
            while (std::chrono::steady_clock::now() < until) {
            }
        }
        inner_->push(left, right, frames);
    }
    std::size_t available() const noexcept EVENFLOW_REALTIME override
    {
        return inner_->available();
    }
    std::size_t pull(float* left, float* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME override
    {
        return inner_->pull(left, right, frames);
    }

private:
    std::unique_ptr<StretchEngine> inner_;
};

inline std::unique_ptr<StretchEngine> make_counting_engine(std::uint32_t sample_rate,
                                                           PitchSetting pitch)
{
    return std::make_unique<CountingEngine>(sample_rate, pitch);
}

// A track of two clips, each a bar of a tone made at 120 BPM that loops in High
// quality, with a transport at 100 BPM.
struct Rig {
    Transport transport;
    TrackPlayer player;
    std::shared_ptr<StretcherPool> stretchers =
        std::make_shared<StretcherPool>(rate, PitchSetting{}, make_counting_engine);
    std::vector<ClipNode> clips = {clip(1, 220.0), clip(2, 330.0)};
    std::vector<float> heard;
    std::vector<int> pushed;  // in each block
    std::vector<int> stepped; // the steps of those
    // Does the steps that a block leaves for the time after it, as the engine's
    // workers do, or leaves them to the next block; and how many there were.
    std::function<void(std::span<Stretcher* const>)> after_block;
    std::vector<int> left_over;

    Rig()
    {
        transport.prepare(rate);
        transport.set_tempo(Tempo::from_bpm(100.0));
        REQUIRE(transport.play());
        pushes = 0;
        steps = 0;
        slow_step_us = 0;
    }

    [[nodiscard]] ClipNode clip(std::uint32_t id, double frequency) const
    {
        std::vector<float> samples(bar_frames);
        for (std::size_t n = 0; n < samples.size(); ++n) {
            samples[n] = static_cast<float>(
                0.5 * std::cos(2.0 * std::numbers::pi * frequency * static_cast<double>(n) / rate));
        }
        const std::array anchors{Anchor{}, Anchor{.sample = bar_frames, .tick = bar}};
        const auto plan = std::make_shared<const StretchPlan>(
            StretchPlan{.stretchers = stretchers,
                        .map = AnchorMap(anchors, 1.0, 1.0),
                        .end_tick = static_cast<double>(bar),
                        .loop = true,
                        .loop_end_tick = static_cast<double>(bar)});
        return {.id = ClipId{id},
                .launch_quantization = {},
                .content = AudioClipNode{
                    .audio = std::make_shared<const AudioData>(
                        rate, std::vector<std::vector<float>>{samples}),
                    .settings = {.stretch = plan.get()},
                    .plan = plan}};
    }

    // Plays `blocks` blocks, in the first of which `ask(tick)` is called.
    template <typename Ask>
    void play(std::size_t blocks, Ask ask)
    {
        for (std::size_t b = 0; b < blocks; ++b) {
            const TransportBlock block = transport.process(block_frames);
            player.follow_transport(block);
            if (b == 0) {
                ask(block.first_tick());
            }
            player.begin_block(block, {.grid = clips});
            std::array<double, block_frames> left{};
            std::array<double, block_frames> right{};
            const int before = pushes;
            const int steps_before = steps;
            if (!player.idle()) {
                player.render_audio({.grid = clips}, left.data(), right.data(), block_frames,
                                    fade_frames, block.rate().ticks_per_sample());
            }
            pushed.push_back(pushes - before);
            stepped.push_back(steps - steps_before);
            std::array<Stretcher*, 8> waiting{};
            const std::size_t count = player.steps_left(waiting);
            left_over.push_back(static_cast<int>(count));
            if (after_block) {
                after_block(std::span(waiting).first(count));
            }
            for (const double sample : left) {
                heard.push_back(static_cast<float>(sample));
            }
        }
    }
    void play(std::size_t blocks)
    {
        play(blocks, [](Tick) {});
    }
    void launch(std::size_t clip, Tick asked) { player.launch(clips[clip], asked, LaunchQuantization{}); }

    [[nodiscard]] int most_pushed(std::size_t from = 0) const
    {
        return *std::max_element(pushed.begin() + static_cast<std::ptrdiff_t>(from), pushed.end());
    }
};

// A bar at 100 BPM.
inline constexpr std::size_t slow_bar_frames = 115'200;
inline constexpr std::size_t slow_bar_blocks = slow_bar_frames / block_frames;

} // namespace evenflow::test::stretch_rig
