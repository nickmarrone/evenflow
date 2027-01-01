// SPDX-License-Identifier: AGPL-3.0-or-later

// Tempo sync between programs (TEST-29): in a network of their own.

#include <evenflow/engine/tempo_sync.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace evenflow::engine;

TEST_CASE("Tempo sync is off until it is switched on", "[engine][SYNC-19]")
{
    TempoSync sync;
    CHECK_FALSE(sync.on());
    CHECK(sync.others() == 0);
    CHECK_FALSE(sync.starts_and_stops_together());
    CHECK(sync.hear(256, 48'000, 4 * ticks_per_quarter_note) == nullptr);
    CHECK_FALSE(sync.quantum());
    sync.set_quantum(99);
    CHECK(sync.quantum() == TempoSync::most_beats);
    sync.set_quantum(std::nullopt);
    CHECK_FALSE(sync.quantum());
}

#ifdef EVENFLOW_TEMPO_SYNC_PEERS
TEST_CASE("Two Evenflows and another program keep time over the network",
          "[engine][serial][TEST-29][SYNC-19][SYNC-20][SYNC-21][SYNC-22][SYNC-23]"
          "[acceptance][scenario-76]")
{
    // A namespace of its own has no network but the loopback.
    const std::string alone = "bwrap --dev-bind / / --unshare-net ";
    if (std::system((alone + "true > /dev/null 2>&1").c_str()) != 0) {
        SKIP("bubblewrap (bwrap) is missing, or may not make a network of its own");
    }
    std::FILE* const run =
        popen((alone + "'" EVENFLOW_TEMPO_SYNC_PEERS "' 2>&1").c_str(), "r");
    REQUIRE(run != nullptr);
    std::string said;
    std::array<char, 256> part{};
    while (std::fgets(part.data(), static_cast<int>(part.size()), run) != nullptr) {
        said += part.data();
    }
    INFO(said);
    CHECK(pclose(run) == 0);
}
#endif
