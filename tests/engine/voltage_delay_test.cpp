// SPDX-License-Identifier: AGPL-3.0-or-later

// The delay of a CV output's voltages (CV-6, LAT-1, LAT-2).

#include <evenflow/engine/voltage_delay.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <vector>

using evenflow::engine::VoltageDelay;

namespace {

// What comes out when from+1, from+2... go in: every frame tells when it went in.
std::vector<double> through(VoltageDelay& delay, std::size_t from, std::size_t frames,
                            std::size_t block = 7)
{
    std::vector<double> volts(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        volts[n] = static_cast<double>(from + n + 1);
    }
    for (std::size_t done = 0; done < frames; done += block) {
        delay.process(volts.data() + done, std::min(block, frames - done));
    }
    return volts;
}

VoltageDelay prepared(std::size_t frames)
{
    VoltageDelay delay;
    delay.prepare(frames);
    return delay;
}

// What is due at frame `n` of the count with a delay of `frames`: 0 V before the
// first.
double due(std::size_t n, std::size_t frames)
{
    return n < frames ? 0.0 : static_cast<double>(n - frames + 1);
}

} // namespace

TEST_CASE("A voltage delay puts out every frame as late as it says", "[engine][CV-6][LAT-1]")
{
    const std::size_t frames = GENERATE(std::size_t{0}, std::size_t{1}, std::size_t{7},
                                        std::size_t{8}, std::size_t{100});
    CAPTURE(frames);
    VoltageDelay delay = prepared(frames);
    const std::vector<double> out = through(delay, 0, 300);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE(out[n] == due(n, frames));
    }
    delay.clear();
    CHECK(through(delay, 0, 300) == out);
}

TEST_CASE("A voltage delay that was never prepared changes nothing", "[engine][CV-6]")
{
    VoltageDelay delay;
    CHECK(through(delay, 0, 3) == std::vector<double>{1.0, 2.0, 3.0});
}

TEST_CASE("A longer voltage delay holds the voltage, and repeats and skips nothing",
          "[engine][CV-6][LAT-2]")
{
    const std::size_t before = GENERATE(std::size_t{0}, std::size_t{5}, std::size_t{64});
    const std::size_t after = GENERATE(std::size_t{65}, std::size_t{70}, std::size_t{1000});
    CAPTURE(before, after);
    VoltageDelay old = prepared(before);
    const double last = through(old, 0, 200).back();
    REQUIRE(last == due(199, before));
    VoltageDelay longer = prepared(after);
    longer.take_over_from(old);
    const std::vector<double> out = through(longer, 200, 2000);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE(out[n] == std::max(last, due(200 + n, after)));
    }
}

TEST_CASE("A shorter voltage delay jumps to what is due", "[engine][CV-6][LAT-2]")
{
    const std::size_t after = GENERATE(std::size_t{0}, std::size_t{30}, std::size_t{99});
    CAPTURE(after);
    VoltageDelay old = prepared(100);
    (void)through(old, 0, 250);
    VoltageDelay shorter = prepared(after);
    shorter.take_over_from(old);
    const std::vector<double> out = through(shorter, 250, 300);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE(out[n] == due(250 + n, after));
    }
}

TEST_CASE("A voltage delay taken over while it holds goes on holding", "[engine][CV-6][LAT-2]")
{
    VoltageDelay first = prepared(10);
    const double last = through(first, 0, 50).back();
    VoltageDelay second = prepared(60);
    second.take_over_from(first);
    (void)through(second, 50, 20);
    VoltageDelay third = prepared(60);
    third.take_over_from(second);
    const std::vector<double> out = through(third, 70, 100);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE(out[n] == std::max(last, due(70 + n, 60)));
    }
}
