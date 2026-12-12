// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/path_text.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using namespace evenflow::engine;

namespace {

// Names outside any one Windows code page: Latin, Greek, Japanese and a
// character that takes two UTF-16 units.
const std::string many_scripts = "Caf\xC3\xA9 \xCE\xA9 \xE9\x9F\xB3 \xF0\x9D\x84\x9E.wav";

} // namespace

TEST_CASE("A path's name in any script comes through as UTF-8 and back", "[engine][PRJ-4]")
{
    const fs::path path = path_from_utf8(many_scripts);

    CHECK(path == fs::path(u8"Café Ω 音 \U0001D11E.wav"));
    CHECK(utf8(path) == many_scripts);
    CHECK(utf8(fs::path("folder") / path).ends_with(many_scripts));
    CHECK(utf8(path.extension()) == ".wav");
}

TEST_CASE("Generic path text has a slash between names on every platform", "[engine][PRJ-4]")
{
    const fs::path path = fs::path("Media") / path_from_utf8(many_scripts);

    CHECK(utf8_generic(path) == "Media/" + many_scripts);
    CHECK(path_from_utf8(utf8_generic(path)) == path);
}

TEST_CASE("An empty path is empty text", "[engine][PRJ-4]")
{
    CHECK(utf8(fs::path()).empty());
    CHECK(path_from_utf8("").empty());
}
