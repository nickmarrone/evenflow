// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/performance_monitor.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

using evenflow::engine::AudioBlock;
using evenflow::engine::AudioFormat;
using evenflow::engine::Engine;
using evenflow::engine::PerformanceMonitor;

namespace {

// A clock the test controls: each reading advances time by `step`, so a block
// (two readings) "takes" `step`.
struct FakeClock {
    std::int64_t now = 0;
    std::int64_t step = 0;

    PerformanceMonitor::Clock clock()
    {
        return {[](void* self) noexcept {
                    auto& c = *static_cast<FakeClock*>(self);
                    const std::int64_t t = c.now;
                    c.now += c.step;
                    return t;
                },
                this};
    }
};

void run_blocks(Engine& engine, int count, std::uint32_t frames)
{
    std::array<float, 512> left{};
    std::array<float, 512> right{};
    std::array<float*, 2> outputs{left.data(), right.data()};
    for (int i = 0; i < count; ++i) {
        engine.process(AudioBlock{.inputs = {}, .outputs = outputs, .frames = frames});
    }
}

} // namespace

TEST_CASE("A block that overruns its deadline is counted and the engine goes on", "[engine][RT-4]")
{
    FakeClock fake;
    Engine engine(fake.clock());
    // 480 frames at 48 kHz last 10 ms.
    engine.prepare(AudioFormat{.sample_rate = 48000.0, .max_block_frames = 480});
    const auto& monitor = engine.performance();

    fake.step = 5'000'000; // 5 ms
    run_blocks(engine, 3, 480);
    CHECK(monitor.dropouts() == 0);

    fake.step = 11'000'000; // 11 ms: a stall
    run_blocks(engine, 2, 480);
    CHECK(monitor.dropouts() == 2);

    // It keeps rendering after a dropout: the transport still advances.
    (void)engine.transport().play();
    fake.step = 1'000'000;
    run_blocks(engine, 4, 480);
    CHECK(monitor.dropouts() == 2);
    CHECK(engine.transport().state().tick > 0);
}

TEST_CASE("CPU load is the smoothed share of each block's time that was used", "[engine][RT-4]")
{
    FakeClock fake;
    Engine engine(fake.clock());
    engine.prepare(AudioFormat{.sample_rate = 48000.0, .max_block_frames = 480});
    const auto& monitor = engine.performance();
    CHECK(monitor.cpu_load() == 0.0);

    fake.step = 5'000'000; // half of 10 ms
    run_blocks(engine, 500, 480);
    CHECK(monitor.cpu_load() == Catch::Approx(0.5).margin(0.01));

    fake.step = 1'000'000;
    run_blocks(engine, 500, 480);
    CHECK(monitor.cpu_load() == Catch::Approx(0.1).margin(0.01));
}

TEST_CASE("Xruns the device reports join the dropout count", "[engine][RT-4]")
{
    PerformanceMonitor monitor;
    monitor.report_xrun();
    monitor.report_xrun();
    CHECK(monitor.dropouts() == 2);
}

TEST_CASE("The default clock gives no dropout on a quiet engine", "[engine][RT-4][serial]")
{
    // This one runs against the real clock, so it runs alone ([serial]), and
    // even then a busy machine (a shared CI runner) can make a single run miss
    // a 100 ms deadline. A quiet engine
    // that misses deadlines because of a bug misses them every time, so it is
    // enough that one of a few runs is clean.
    constexpr int attempts = 3;
    std::uint64_t fewest = std::numeric_limits<std::uint64_t>::max();
    for (int attempt = 0; attempt < attempts && fewest != 0; ++attempt) {
        Engine engine;
        const AudioFormat format{.sample_rate = 48000.0, .max_block_frames = 4800};
        (void)evenflow::engine::render_offline(engine, format, 48000);
        fewest = std::min<std::uint64_t>(fewest, engine.performance().dropouts());
    }
    CHECK(fewest == 0);
}
