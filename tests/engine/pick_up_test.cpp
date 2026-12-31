// SPDX-License-Identifier: AGPL-3.0-or-later

// How a control picks up a parameter that is somewhere else (MAP-6, MAP-8), and the codings of
// knobs without ends (MAP-7).

#include <evenflow/engine/pick_up.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <random>

using namespace evenflow::engine;
using Catch::Approx;

TEST_CASE("Wait does nothing until the control passes the value", "[engine][MAP-6][MAP-8]")
{
    PickUp knob;
    CHECK_FALSE(knob.waits_at());
    CHECK_FALSE(knob.move(PickUpMode::wait, 0.1, 0.5));
    CHECK(knob.waits_at() == Approx(0.1));
    CHECK_FALSE(knob.move(PickUpMode::wait, 0.45, 0.5));
    CHECK(knob.move(PickUpMode::wait, 0.52, 0.5) == Approx(0.52));
    CHECK_FALSE(knob.waits_at());
    CHECK(knob.move(PickUpMode::wait, 0.2, 0.52) == Approx(0.2));

    // Something else has moved it meanwhile.
    CHECK_FALSE(knob.move(PickUpMode::wait, 0.21, 0.8));
    CHECK(knob.waits_at() == Approx(0.21));
    // And from above.
    CHECK_FALSE(knob.move(PickUpMode::wait, 0.7, 0.8));
    CHECK_FALSE(knob.move(PickUpMode::wait, 0.65, 0.3));
    CHECK(knob.move(PickUpMode::wait, 0.3, 0.3) == Approx(0.3));
}

TEST_CASE("Jump sets the value at once", "[engine][MAP-6]")
{
    PickUp knob;
    CHECK(knob.move(PickUpMode::jump, 0.1, 0.9) == Approx(0.1));
    CHECK_FALSE(knob.waits_at());
}

TEST_CASE("Scale brings the control and the value to the ends together", "[engine][MAP-6]")
{
    const bool up = GENERATE(true, false);
    PickUp knob;
    double value = 0.6;
    double at = 0.4;
    CHECK_FALSE(knob.move(PickUpMode::scale, at, value)); // where it stands is known now
    for (int n = 1; n <= 20; ++n) {
        const double to = up ? 0.4 + 0.6 * n / 20.0 : 0.4 - 0.4 * n / 20.0;
        const auto moved = knob.move(PickUpMode::scale, to, value);
        REQUIRE(moved);
        CHECK((up ? *moved > value : *moved < value));
        value = *moved;
        at = to;
    }
    CHECK(at == Approx(up ? 1.0 : 0.0).margin(1e-9));
    CHECK(value == Approx(up ? 1.0 : 0.0).margin(1e-9));
}

TEST_CASE("No mode but Jump ever makes a jump", "[engine][MAP-6]")
{
    const PickUpMode mode = GENERATE(PickUpMode::wait, PickUpMode::scale);
    std::minstd_rand random(20261231);
    std::uniform_real_distribution<double> anywhere(0.0, 1.0);
    for (int turn = 0; turn < 500; ++turn) {
        PickUp knob;
        double value = anywhere(random);
        int at = static_cast<int>(random() % 128);
        for (int n = 0; n < 400; ++n) {
            if (random() % 60 == 0) {
                value = anywhere(random); // a Project is opened, a lane goes on
            }
            if (random() % 60 == 0) {
                // It is turned while nothing listens, as with another bank.
                at = static_cast<int>(random() % 128);
                knob = {};
            }
            const int before = at;
            at = std::clamp(at + static_cast<int>(random() % 7) - 3, 0, 127);
            const double moved = std::abs(at - before) / 127.0;
            if (const auto to = knob.move(mode, at / 127.0, value)) {
                const double most =
                    mode == PickUpMode::scale ? PickUp::most_scale * moved
                                              : std::max(moved, 1.0 / 127.0);
                REQUIRE(std::abs(*to - value) <= most + 1e-9);
                REQUIRE(*to >= 0.0);
                REQUIRE(*to <= 1.0);
                value = *to;
            }
        }
    }
}

TEST_CASE("A value outside what the control covers comes in without a jump", "[engine][MAP-6]")
{
    PickUp knob;
    CHECK_FALSE(knob.move(PickUpMode::wait, 0.9, 1.5));
    CHECK_FALSE(knob.move(PickUpMode::wait, 1.0, 1.5)); // it does not reach it
    PickUp scaled;
    double value = 1.5;
    double at = 0.5;
    (void)scaled.move(PickUpMode::scale, at, value);
    for (int n = 0; n < 50; ++n) {
        const double to = at - 0.01;
        const auto moved = scaled.move(PickUpMode::scale, to, value);
        REQUIRE(moved);
        CHECK(std::abs(*moved - value) <= PickUp::most_scale * 0.01 + 1e-9);
        value = *moved;
        at = to;
    }
    CHECK(value == Approx(0.0).margin(0.05));
}

TEST_CASE("Each coding of steps is read", "[engine][MAP-7]")
{
    CHECK(steps_of(StepCoding::twos_complement, 1) == 1);
    CHECK(steps_of(StepCoding::twos_complement, 127) == -1);
    CHECK(steps_of(StepCoding::twos_complement, 125) == -3);
    CHECK(steps_of(StepCoding::sign_and_size, 3) == 3);
    CHECK(steps_of(StepCoding::sign_and_size, 65) == -1);
    CHECK(steps_of(StepCoding::sign_and_size, 67) == -3);
    CHECK(steps_of(StepCoding::around_64, 65) == 1);
    CHECK(steps_of(StepCoding::around_64, 62) == -2);
    CHECK(steps_of(StepCoding::around_64, 64) == 0);
    CHECK(steps_of(StepCoding::twos_complement, 0) == 0);
    CHECK(steps_of(StepCoding::sign_and_size, 64) == 0);
}

TEST_CASE("Each coding is found from its first turns", "[engine][MAP-7]")
{
    const auto found = [](std::initializer_list<int> values) {
        StepCodingFinder finder;
        for (const int value : values) {
            finder.hear(static_cast<std::uint8_t>(value));
        }
        return finder.found();
    };
    CHECK(found({1, 2, 1, 127}) == StepCoding::twos_complement);
    CHECK(found({127, 126}) == StepCoding::twos_complement);
    CHECK(found({1, 3, 65}) == StepCoding::sign_and_size);
    CHECK(found({65, 1}) == StepCoding::sign_and_size);
    CHECK(found({65, 66, 63}) == StepCoding::around_64);
    CHECK(found({62}) == StepCoding::around_64);
    // One way only can mean two of them.
    CHECK_FALSE(found({}));
    CHECK_FALSE(found({1, 2, 1}));
    CHECK_FALSE(found({65, 66}));
    // A knob with ends sends anything.
    CHECK_FALSE(found({1, 63, 127}));
}
