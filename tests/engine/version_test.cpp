// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/version.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string_view>

TEST_CASE("The engine reports the project version", "[engine][PLAT-2]")
{
    CHECK(evenflow::engine::version() == std::string_view{EVENFLOW_EXPECTED_VERSION});
}
