// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/app/patch_cable.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using evenflow::app::CablePoint;
using evenflow::app::hanging_cable;

namespace {

// How far the middle of the cable is under the straight line between its ends.
double sag(CablePoint from, CablePoint to, std::size_t number = 0)
{
    const auto cable = hanging_cable(from, to, number);
    const double middle = (cable[0].y + 3.0 * cable[1].y + 3.0 * cable[2].y + cable[3].y) / 8.0;
    return middle - (from.y + to.y) / 2.0;
}

} // namespace

TEST_CASE("A cable hangs from its two plugs, lower the further apart they are", "[app][UI-95]")
{
    const CablePoint from{100.0, 50.0};
    const auto cable = hanging_cable(from, {400.0, 250.0});
    CHECK(cable.front().x == from.x);
    CHECK(cable.front().y == from.y);
    CHECK(cable.back().x == 400.0);
    CHECK(cable.back().y == 250.0);

    CHECK(sag(from, from) == Approx(20.0)); // also where they meet
    CHECK(sag(from, {200.0, 50.0}) == Approx(40.0));
    CHECK(sag(from, {600.0, 50.0}) == Approx(120.0));
    // Whichever way it goes.
    CHECK(sag({600.0, 50.0}, from) == Approx(120.0));
    CHECK(sag(from, {100.0, 550.0}) == Approx(120.0));
    // The next one lies beside it.
    CHECK(sag(from, {600.0, 50.0}, 1) > sag(from, {600.0, 50.0}) + 5.0);
}
