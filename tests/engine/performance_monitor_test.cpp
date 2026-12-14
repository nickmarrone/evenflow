// SPDX-License-Identifier: AGPL-3.0-or-later

#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/performance_monitor.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

using evenflow::engine::AudioBlock;
using evenflow::engine::AudioFormat;
using evenflow::engine::BlockPhase;
using evenflow::engine::Engine;
using evenflow::engine::PerformanceMonitor;

namespace {

// A clock the test controls: each reading advances time by `each`, and the first
// one after begin() by `block` as well, so that a block takes that long however
// often it looks at the clock.
struct FakeClock {
    std::int64_t now = 0;
    std::int64_t each = 0;
    std::int64_t block = 0;
    bool first = true;

    void begin() noexcept { first = true; }

    PerformanceMonitor::Clock clock()
    {
        return {[](void* self) noexcept {
                    auto& c = *static_cast<FakeClock*>(self);
                    const std::int64_t t = c.now;
                    c.now += c.each + (c.first ? c.block : 0);
                    c.first = false;
                    return t;
                },
                this};
    }
};

void run_blocks(Engine& engine, FakeClock& clock, int count, std::uint32_t frames)
{
    std::array<float, 512> left{};
    std::array<float, 512> right{};
    std::array<float*, 2> outputs{left.data(), right.data()};
    for (int i = 0; i < count; ++i) {
        clock.begin();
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

    fake.block = 5'000'000; // 5 ms
    run_blocks(engine, fake, 3, 480);
    CHECK(monitor.dropouts() == 0);

    fake.block = 11'000'000; // 11 ms: a stall
    run_blocks(engine, fake, 2, 480);
    CHECK(monitor.dropouts() == 2);

    // It keeps rendering after a dropout: the transport still advances.
    (void)engine.transport().play();
    fake.block = 1'000'000;
    run_blocks(engine, fake, 4, 480);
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

    fake.block = 5'000'000; // half of 10 ms
    run_blocks(engine, fake, 500, 480);
    CHECK(monitor.cpu_load() == Catch::Approx(0.5).margin(0.01));

    fake.block = 1'000'000;
    run_blocks(engine, fake, 500, 480);
    CHECK(monitor.cpu_load() == Catch::Approx(0.1).margin(0.01));
}

TEST_CASE("The slowest block is kept, with what its time went on", "[engine][RT-4]")
{
    FakeClock fake;
    PerformanceMonitor monitor(fake.clock());
    monitor.prepare(48000.0);
    CHECK(monitor.slowest_block().seconds == 0.0);

    const auto block = [&](std::int64_t tracks, std::int64_t threads, std::int64_t end) {
        const std::int64_t begin = monitor.begin_block();
        fake.now += tracks;
        monitor.end_phase(BlockPhase::tracks);
        fake.now += threads;
        monitor.end_phase(BlockPhase::threads);
        fake.now += tracks;
        monitor.end_phase(BlockPhase::tracks);
        fake.now += end;
        monitor.end_block(begin, 480);
    };
    block(1'000'000, 500'000, 250'000);
    block(2'000'000, 3'000'000, 1'000'000); // the slowest
    block(2'000'000, 0, 0);

    const auto slowest = monitor.slowest_block();
    CHECK(slowest.seconds == Catch::Approx(0.008));
    CHECK(slowest.available == Catch::Approx(0.010));
    // A phase that comes back adds up, and what no phase ended for is the rest.
    CHECK(slowest.in(BlockPhase::tracks) == Catch::Approx(0.004));
    CHECK(slowest.in(BlockPhase::threads) == Catch::Approx(0.003));
    CHECK(slowest.in(BlockPhase::rest) == Catch::Approx(0.001));
    CHECK(slowest.in(BlockPhase::plugins) == 0.0);

    monitor.prepare(48000.0);
    CHECK(monitor.slowest_block().seconds == 0.0);
}

TEST_CASE("The engine says what each part of a block took", "[engine][RT-4]")
{
    FakeClock fake;
    fake.each = 1'000; // every reading is 1 us after the last
    Engine engine(fake.clock());
    const evenflow::test::TempFolder folder;
    evenflow::engine::Project project{folder.path()};
    (void)project.add_audio_track("One");
    (void)project.add_audio_track("Two");
    engine.update(project);
    engine.prepare(AudioFormat{.sample_rate = 48000.0, .max_block_frames = 480});
    run_blocks(engine, fake, 1, 480);

    const auto slowest = engine.performance().slowest_block();
    double sum = 0.0;
    for (const double phase : slowest.phases) {
        sum += phase;
    }
    CHECK(sum == Catch::Approx(slowest.seconds));
    CHECK(slowest.in(BlockPhase::modulation) > 0.0);
    CHECK(slowest.in(BlockPhase::tracks) > 0.0);
    CHECK(slowest.in(BlockPhase::threads) > 0.0);
    CHECK(slowest.in(BlockPhase::main) > 0.0);
    CHECK(slowest.in(BlockPhase::rest) > 0.0);
    CHECK(slowest.in(BlockPhase::plugins) == 0.0); // it has none
}

TEST_CASE("What is done ahead between blocks counts in the load, not as a dropout",
          "[engine][RT-4][PERF-1]")
{
    FakeClock fake;
    PerformanceMonitor monitor(fake.clock());
    monitor.prepare(48000.0);

    // 480 frames last 10 ms. Each block takes 3 ms, and the work left after it is
    // over `ahead` later, in two parts; the next block begins 10 ms after the last.
    const auto blocks = [&](int count, std::int64_t ahead) {
        for (int n = 0; n < count; ++n) {
            const std::int64_t next = fake.now + 10'000'000;
            const std::int64_t begin = monitor.begin_block();
            fake.now += 3'000'000;
            monitor.begin_ahead();
            monitor.end_block(begin, 480);
            if (ahead != 0) {
                fake.now += ahead / 2;
                monitor.ended_ahead();
                fake.now += ahead - ahead / 2;
                monitor.ended_ahead();
            }
            fake.now = std::max(fake.now, next);
        }
    };
    blocks(500, 0);
    CHECK(monitor.cpu_load() == Catch::Approx(0.3).margin(0.005));
    CHECK(monitor.load_ahead() == 0.0);
    blocks(500, 2'000'000);
    CHECK(monitor.cpu_load() == Catch::Approx(0.5).margin(0.005));
    CHECK(monitor.load_ahead() == Catch::Approx(0.2).margin(0.005));
    CHECK(monitor.dropouts() == 0);
    CHECK(monitor.slowest_block().seconds == Catch::Approx(0.003));
    blocks(500, 0);
    CHECK(monitor.load_ahead() == Catch::Approx(0.0).margin(0.005));

    // What is still going on when the next block begins counts up to there: from
    // then on, it is that block that waits for it.
    for (int n = 0; n < 500; ++n) {
        const std::int64_t begin = monitor.begin_block();
        fake.now += 1'000'000;
        monitor.ended_ahead(); // of the block before
        fake.now += 2'000'000;
        monitor.begin_ahead();
        monitor.end_block(begin, 480);
        fake.now += 7'000'000;
    }
    CHECK(monitor.load_ahead() == Catch::Approx(0.7).margin(0.005));
    CHECK(monitor.cpu_load() == Catch::Approx(1.0).margin(0.005));
    CHECK(monitor.dropouts() == 0);

    monitor.prepare(48000.0);
    CHECK(monitor.load_ahead() == 0.0);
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
