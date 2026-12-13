// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/output_latency.hpp>

#include <catch2/catch_test_macros.hpp>

using evenflow::app::latency_text;
using evenflow::app::OutputLatency;

TEST_CASE("The output latency is the device's and the compensation together", "[app][LAT-3]")
{
    const OutputLatency latency{
        .sample_rate = 48000.0, .device_frames = 256, .compensation_frames = 336};
    CHECK(latency.total_ms() == 1000.0 * 592.0 / 48000.0);
    CHECK(latency_text(latency) == "12.3 ms (device 5.3 ms, plugins 7.0 ms)");
}

TEST_CASE("Without latent plugins only the total is told", "[app][LAT-3]")
{
    CHECK(latency_text({.sample_rate = 48000.0, .device_frames = 480, .compensation_frames = 0})
          == "10.0 ms");
    CHECK(latency_text({}) == "0.0 ms");
}

TEST_CASE("The parts of the latency add up to the total as written", "[app][LAT-3]")
{
    // 0.05 ms each: both would round up to 0.1, with a total of 0.1.
    CHECK(latency_text({.sample_rate = 100000.0, .device_frames = 5, .compensation_frames = 5})
          == "0.1 ms (device 0.1 ms, plugins 0.0 ms)");
}
