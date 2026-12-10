// SPDX-License-Identifier: AGPL-3.0-or-later

// Smoke test: the CLAP headers compile (as system headers, under our warning
// settings) and report the pinned ABI (ADR 0005).

#include <clap/clap.h>

#include <catch2/catch_test_macros.hpp>

#include <string_view>

TEST_CASE("The CLAP headers compile and report a 1.x ABI", "[third_party][ADR-0005]")
{
    constexpr clap_version_t version = CLAP_VERSION;
    CHECK(version.major == 1);
    CHECK(clap_version_is_compatible(version));
    CHECK(std::string_view{CLAP_PLUGIN_FACTORY_ID} == "clap.plugin-factory");

    const clap_plugin_descriptor_t descriptor{};
    CHECK(descriptor.id == nullptr);
    CHECK(sizeof(clap_process_t) > 0);
}
