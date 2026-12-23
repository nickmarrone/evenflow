// SPDX-License-Identifier: AGPL-3.0-or-later

// The window's sources take their colours and their type from the look only, so
// that what look_test.cpp measures is what is painted.

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>

namespace {

namespace fs = std::filesystem;

const fs::path app_sources = fs::path(EVENFLOW_SOURCE_DIR) / "app/src";

} // namespace

TEST_CASE("Every colour and font of the window comes from the look", "[app][UI-60][TEST-10]")
{
    const std::regex colour(
        R"(juce::Colours::(?!transparent)\w+|juce::Colour\s*[({]\s*0x|\{0xff[0-9a-f]{6}\}|Colour::fromHSV|\.contrasting\()");
    const std::regex font(R"(juce::FontOptions|juce::Font\s*[({]\s*[0-9])");
    std::size_t files = 0;
    for (const auto& entry : fs::directory_iterator(app_sources)) {
        const std::string name = entry.path().filename().string();
        if (name == "parts.cpp") {
            continue; // makes them, from the look
        }
        ++files;
        std::ifstream in(entry.path());
        std::string line;
        for (int number = 1; std::getline(in, line); ++number) {
            INFO(name << ':' << number << ": " << line);
            CHECK_FALSE(std::regex_search(line, colour));
            CHECK_FALSE(std::regex_search(line, font));
        }
    }
    CHECK(files > 40);
}
