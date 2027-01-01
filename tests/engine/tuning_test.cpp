// SPDX-License-Identifier: AGPL-3.0-or-later

// Scale files and keyboard mappings, and the pitches they give (SCL-1, SCL-2, SCL-3). The files
// are written here; what they are to sound like is worked out from their ratios.

#include <evenflow/engine/tuning.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

using Catch::Approx;
using namespace evenflow::engine;

namespace {

const std::string equal = [] {
    std::string text = "! equal.scl\n!\nTwelve equal steps\n 12\n!\n";
    for (int step = 1; step < 12; ++step) {
        text += " " + std::to_string(step * 100) + ".0\n";
    }
    return text + " 2/1\n";
}();

constexpr const char* just = "! just.scl\r\n"
                             "!\r\n"
                             "Five just steps\r\n"
                             " 5\r\n"
                             "!\r\n"
                             " 9/8 a tone\r\n"
                             " 5/4\r\n"
                             " 3/2\r\n"
                             " 884.358713 the sixth\r\n"
                             " 2\r\n";

// The black keys play the five, and the white ones nothing.
constexpr const char* black = "! Map\n"
                              "12\n0\n127\n61\n66\n370.0\n5\n"
                              "0\nx\n1\nx\nx\n2\nx\n3\nx\n4\n"; // the last two are not there

std::size_t wrong_line(const std::string& scale)
{
    try {
        (void)read_scale_file(scale);
    } catch (const TuningError& error) {
        return error.line();
    }
    return 0;
}

} // namespace

TEST_CASE("Without a tuning, and with an equal one, nothing is different", "[engine][SCL-1]")
{
    CHECK(Tuning().changes_nothing());
    CHECK(Tuning(440.0).changes_nothing());
    const Tuning from_file(read_scale_file(equal), std::nullopt);
    CHECK(from_file.changes_nothing());
    CHECK(from_file == Tuning());
    CHECK(Tuning().frequency(69) == 440.0);
}

TEST_CASE("The reference moves equal temperament and a scale without a mapping", "[engine][SCL-3]")
{
    const Tuning lower(432.0);
    CHECK(lower.frequency(69) == Approx(432.0).epsilon(1e-12));
    CHECK(lower.frequency(57) == Approx(216.0).epsilon(1e-12));
    CHECK_FALSE(lower.changes_nothing());
    const Tuning scale(read_scale_file(just), std::nullopt, 432.0);
    CHECK(scale.frequency(60) == Approx(261.6255653 * 432.0 / 440.0).epsilon(1e-9));
}

TEST_CASE("A scale file gives each key the next degree from note 60 on", "[engine][SCL-1][SCL-2]")
{
    const ScaleFile file = read_scale_file(just);
    CHECK(file.description == "Five just steps");
    REQUIRE(file.cents.size() == 5);
    CHECK(file.cents[2] == Approx(701.9550008654).epsilon(1e-10));
    const Tuning tuning(file, std::nullopt);
    const double first = 261.6255653006;
    CHECK(tuning.frequency(60) == Approx(first).epsilon(1e-10));
    CHECK(tuning.frequency(61) == Approx(first * 9 / 8).epsilon(1e-10));
    CHECK(tuning.frequency(63) == Approx(first * 3 / 2).epsilon(1e-10));
    CHECK(tuning.frequency(65) == Approx(first * 2).epsilon(1e-10));
    CHECK(tuning.frequency(67) == Approx(first * 2 * 5 / 4).epsilon(1e-10));
    CHECK(tuning.frequency(59) == Approx(first / 2 * 5 / 3).epsilon(1e-9));
    CHECK(tuning.frequency(55) == Approx(first / 2).epsilon(1e-10));
    for (int key = 0; key < 128; ++key) {
        CHECK(tuning.plays(static_cast<std::uint8_t>(key)));
    }
}

TEST_CASE("A keyboard mapping says which key plays what, and some play nothing", "[engine][SCL-2]")
{
    const KeyboardMapping map = read_keyboard_mapping(black);
    REQUIRE(map.degrees.size() == 12);
    CHECK_FALSE(map.degrees[1]);
    CHECK_FALSE(map.degrees[11]);
    // The reference does not move what has one of its own.
    const Tuning tuning(read_scale_file(just), map, 415.0);
    CHECK(tuning.frequency(66) == Approx(370.0).epsilon(1e-10)); // the third degree, 5/4
    CHECK(tuning.frequency(61) == Approx(370.0 * 4 / 5).epsilon(1e-10));
    CHECK(tuning.frequency(63) == Approx(370.0 * 4 / 5 * 9 / 8).epsilon(1e-10));
    CHECK(tuning.frequency(73) == Approx(370.0 * 4 / 5 * 2).epsilon(1e-10));
    CHECK(tuning.frequency(49) == Approx(370.0 * 4 / 5 / 2).epsilon(1e-10));
    CHECK_FALSE(tuning.plays(60));
    CHECK_FALSE(tuning.plays(62));
    CHECK(tuning.plays(70));

    KeyboardMapping part = map;
    part.first = 61;
    part.last = 66;
    const Tuning some(read_scale_file(just), part);
    CHECK(some.plays(61));
    CHECK_FALSE(some.plays(73));
    part.reference_key = 60;
    CHECK_THROWS_AS(Tuning(read_scale_file(just), part), std::invalid_argument);
}

TEST_CASE("A file that breaks the format is refused with the line that is wrong", "[engine][SCL-2]")
{
    CHECK(wrong_line(just) == 0);
    CHECK(wrong_line("") == 1);
    CHECK(wrong_line("Scale\nmany\n") == 2);
    CHECK(wrong_line("Scale\n0\n") == 2);
    CHECK(wrong_line("Scale\n2\n3/2\n") == 4);
    CHECK(wrong_line("! a\nScale\n2\n! b\n3/0\n2/1\n") == 5);
    CHECK(wrong_line("Scale\n2\n-3/2\n2/1\n") == 3);
    CHECK(wrong_line("Scale\n2\n70a.1\n2/1\n") == 3);
    CHECK(wrong_line("Scale\n1\nfifth\n") == 3);
    try {
        (void)read_keyboard_mapping("12\n0\n200\n");
        FAIL("the last key is none");
    } catch (const TuningError& error) {
        CHECK(error.line() == 3);
        CHECK(std::string(error.what())
              == "Line 3: the last key is to be a whole number from 0 to 127.");
    }
    CHECK_THROWS_AS(read_keyboard_mapping("0\n0\n127\n60\n69\n-1\n0\n"), TuningError);
    CHECK_THROWS_AS(read_keyboard_mapping("1\n0\n127\n60\n69\n440\n0\nseven\n"), TuningError);
}
