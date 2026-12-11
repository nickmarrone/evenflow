// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/cv_calibration_flow.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <optional>
#include <vector>

using evenflow::app::CvCalibrationFlow;
using Step = CvCalibrationFlow::Step;

namespace {

// What the flow asked to hold, in order.
using Held = std::vector<std::optional<double>>;

CvCalibrationFlow::Hold into(Held& held)
{
    return [&held](std::optional<double> volts) { held.push_back(volts); };
}

} // namespace

TEST_CASE("Calibrating holds the low then the high level and derives the result", "[app][CV-3]")
{
    Held held;
    CvCalibrationFlow flow(10.0, into(held));
    CHECK(flow.step() == Step::low);
    CHECK(flow.held_volts() == 0.0);

    // An output that gives 0.1 V + 0.98 times what it is asked for.
    REQUIRE(flow.enter_reading(0.1));
    CHECK(flow.step() == Step::high);
    CHECK(flow.held_volts() == 5.0);
    CHECK_FALSE(flow.result());

    REQUIRE(flow.enter_reading(5.0));
    CHECK(flow.step() == Step::done);
    REQUIRE(flow.result());
    CHECK(flow.result()->offset_volts == Catch::Approx(0.1));
    CHECK(flow.result()->gain == Catch::Approx(0.98));
    CHECK(held == Held{0.0, 5.0, std::nullopt});
    CHECK_FALSE(flow.enter_reading(1.0));
}

TEST_CASE("The high test level fits an output of small span", "[app][CV-3]")
{
    Held held;
    CvCalibrationFlow flow(1.0, into(held));
    REQUIRE(flow.enter_reading(0.0));
    CHECK(flow.held_volts() == Catch::Approx(0.9));
}

TEST_CASE("A reading no calibration can come of is refused", "[app][CV-3]")
{
    Held held;
    CvCalibrationFlow flow(10.0, into(held));
    CHECK_FALSE(flow.enter_reading(std::numeric_limits<double>::quiet_NaN()));
    CHECK(flow.step() == Step::low);
    REQUIRE(flow.enter_reading(1.0));
    // The meter did not move, or moved the wrong way.
    CHECK_FALSE(flow.enter_reading(1.0));
    CHECK_FALSE(flow.enter_reading(-4.0));
    CHECK(flow.step() == Step::high);
    CHECK(flow.enter_reading(6.0));
}

TEST_CASE("Leaving calibration early ends the hold", "[app][CV-3]")
{
    Held held;
    {
        CvCalibrationFlow flow(10.0, into(held));
    }
    CHECK(held == Held{0.0, std::nullopt});
}
