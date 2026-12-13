// SPDX-License-Identifier: AGPL-3.0-or-later

// A clip in High quality whose launch waits for its boundary gets its stretcher
// ready over the blocks before it, not all in the block it starts in (PERF-1).
// The tests count the windows the stretchers are fed, below the engine's
// surface, since the sound is the same either way.

#include "../../engine/src/track_player.hpp"

#include <evenflow/engine/transport.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

using namespace evenflow::engine;

namespace {

constexpr std::uint32_t rate = 48'000;
constexpr std::uint32_t block_frames = 128;
constexpr std::size_t fade_frames = 240;
constexpr std::size_t bar_frames = 96'000; // at 120 BPM
constexpr Tick bar = 4 * ticks_per_quarter_note;

int pushes = 0; // into every stretcher of the test

// Rubber Band, counting what it is fed.
class CountingEngine final : public StretchEngine {
public:
    CountingEngine(std::uint32_t sample_rate, PitchSetting pitch)
        : inner_(make_rubber_band_engine(sample_rate, pitch))
    {
    }
    void reset() noexcept EVENFLOW_REALTIME override { inner_->reset(); }
    void set_ratio(double ratio) noexcept EVENFLOW_REALTIME override { inner_->set_ratio(ratio); }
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

std::unique_ptr<StretchEngine> make_counting_engine(std::uint32_t sample_rate, PitchSetting pitch)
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
    std::vector<int> pushed; // in each block

    Rig()
    {
        transport.prepare(rate);
        transport.set_tempo(Tempo::from_bpm(100.0));
        REQUIRE(transport.play());
        pushes = 0;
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
                .launch_step = bar,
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
            player.begin_block(block);
            std::array<double, block_frames> left{};
            std::array<double, block_frames> right{};
            const int before = pushes;
            if (!player.idle()) {
                player.render_audio(clips, left.data(), right.data(), block_frames, fade_frames,
                                    block.rate().ticks_per_sample());
            }
            pushed.push_back(pushes - before);
            for (const double sample : left) {
                heard.push_back(static_cast<float>(sample));
            }
        }
    }
    void play(std::size_t blocks)
    {
        play(blocks, [](Tick) {});
    }
    void launch(std::size_t clip, Tick asked) { player.launch(clips[clip], asked, bar); }

    [[nodiscard]] int most_pushed(std::size_t from = 0) const
    {
        return *std::max_element(pushed.begin() + static_cast<std::ptrdiff_t>(from), pushed.end());
    }
};

// A bar at 100 BPM.
constexpr std::size_t slow_bar_frames = 115'200;
constexpr std::size_t slow_bar_blocks = slow_bar_frames / block_frames;

} // namespace

TEST_CASE("A launch that waits gets its stretcher ready a little at a time",
          "[engine][PERF-1][AUD-34]")
{
    Rig quantized;
    quantized.play(slow_bar_blocks, [&](Tick now) { quantized.launch(0, now + 1); });
    CHECK(std::ranges::all_of(quantized.heard, [](float sample) { return sample == 0.0F; }));
    quantized.play(200);

    Rig at_once;
    at_once.play(200, [&](Tick now) { at_once.player.launch(at_once.clips[0], now, 0); });

    // What a launch at once takes in its first block is spread over many.
    CHECK(at_once.pushed.front() > 6);
    CHECK(quantized.most_pushed() <= 2);
    // And it sounds exactly the same.
    const std::span<const float> from_the_bar =
        std::span(quantized.heard).subspan(slow_bar_frames);
    CHECK(std::ranges::equal(from_the_bar, at_once.heard));
    CHECK(std::ranges::any_of(at_once.heard, [](float sample) { return sample != 0.0F; }));
}

TEST_CASE("A launch asked for shortly before its boundary is as ready as it can be",
          "[engine][PERF-1]")
{
    Rig rig;
    rig.play(slow_bar_blocks - 12);
    rig.play(12, [&](Tick now) { rig.launch(0, now); });
    rig.play(100);
    CHECK(rig.most_pushed() <= 3);
    CHECK(rig.player.playing() == ClipId{1});
}

TEST_CASE("Launches that are replaced or taken back leave no stretcher behind",
          "[engine][PERF-1][GRID-5]")
{
    Rig rig;
    // Near the boundary, so that each begins to get ready.
    rig.play(slow_bar_blocks - 150);
    for (int round = 0; round < 6; ++round) {
        rig.play(5, [&](Tick now) { rig.launch(0, now); });
        rig.play(5, [&](Tick now) { rig.launch(1, now); });
        rig.play(5, [&](Tick now) { rig.player.stop(now, bar); });
    }
    CHECK(std::ranges::any_of(rig.pushed, [](int count) { return count > 0; }));
    std::vector<Stretcher*> taken;
    while (Stretcher* const stretcher = rig.stretchers->take()) {
        taken.push_back(stretcher);
    }
    CHECK(taken.size() == StretcherPool::size);
    for (Stretcher* const stretcher : taken) {
        StretcherPool::give_back(stretcher);
    }
    // And the next launch is ready on time.
    const std::size_t from = rig.pushed.size();
    rig.play(slow_bar_blocks + 100, [&](Tick now) { rig.launch(1, now); });
    CHECK(rig.most_pushed(from) <= 2);
    CHECK(rig.player.playing() == ClipId{2});
}

TEST_CASE("An edit before a launch's boundary reaches the clip that starts",
          "[engine][PERF-1][RT-2]")
{
    Rig rig;
    rig.play(slow_bar_blocks - 20, [&](Tick now) { rig.launch(0, now + 1); });
    REQUIRE(std::ranges::any_of(rig.pushed, [](int count) { return count > 0; }));
    {
        // The clip is now another tone; the old graph lasts until it is followed.
        const ClipNode before = std::exchange(rig.clips[0], rig.clip(1, 550.0));
        rig.player.follow(rig.clips, fade_frames);
    }
    rig.play(20);
    rig.play(200);

    Rig fresh;
    fresh.clips[0] = fresh.clip(1, 550.0);
    fresh.play(200, [&](Tick now) { fresh.player.launch(fresh.clips[0], now, 0); });
    // Rubber Band's reset() leaves a trace in the first milliseconds of what a
    // used stretcher plays next, so the two are compared after those.
    double furthest = 0.0;
    for (std::size_t n = 4'800; n < fresh.heard.size(); ++n) {
        const double off = static_cast<double>(rig.heard[slow_bar_frames + n])
                           - static_cast<double>(fresh.heard[n]);
        furthest = std::max(furthest, std::abs(off));
    }
    CHECK(furthest < 0.002);
}
