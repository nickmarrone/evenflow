// SPDX-License-Identifier: AGPL-3.0-or-later

// What an effect that comes with Evenflow is given and kept from in a chain, whatever
// it does itself: an effect made for the test takes the place of the real one. How
// each real one sounds is in its own test (utility_effect_test.cpp).

#include "../../engine/src/effect_node.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <memory>
#include <vector>

using namespace evenflow::engine;

namespace {

constexpr std::size_t frames = 32;
constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
constexpr double infinity = std::numeric_limits<double>::infinity();

// Adds up all that it hears, so one sample that is broken breaks all that follow.
class Sum final : public BuiltInEffect {
public:
    explicit Sum(int& resets) : resets_(resets) {}

    void process(Settings /*settings*/, const ModulationTime& /*time*/, double* left,
                 double* right, std::size_t count) noexcept EVENFLOW_REALTIME override
    {
        for (std::size_t n = 0; n < count; ++n) {
            left[n] = sum_[0] += left[n];
            right[n] = sum_[1] += right[n];
        }
    }
    void skip(Settings /*settings*/, const ModulationTime& /*time*/,
              std::size_t /*count*/) noexcept EVENFLOW_REALTIME override {}
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override { return true; }
    void reset() noexcept EVENFLOW_REALTIME override
    {
        sum_ = {};
        ++resets_;
    }
    void break_with(double value) { sum_[1] = value; }

private:
    std::array<double, 2> sum_{};
    int& resets_;
};

struct Rig {
    int resets = 0;
    DestinationValues values;
    EffectNode node;
    Sum* sum = nullptr;
    std::vector<double> left;
    std::vector<double> right;

    explicit Rig(bool enabled = true) : node(device(enabled), 48000.0, values)
    {
        auto made = std::make_unique<Sum>(resets);
        sum = made.get();
        node.playing.effect = std::move(made);
        values.connect({});
        values.reserve_block(frames);
        node.reserve_block(frames);
    }
    static EffectDevice device(bool enabled)
    {
        EffectDevice made = EffectDevice::of(EffectKind::utility);
        made.id = DeviceId{1};
        made.enabled = enabled;
        return made;
    }
    // Plays a block of `level` on both sides.
    void play(double level, std::size_t fade_frames = 1)
    {
        left.assign(frames, level);
        right.assign(frames, level);
        node.process(values, time, left.data(), right.data(), frames, fade_frames);
    }
    ModulationTime time{.seconds_per_frame = 1.0 / 48000.0, .playing = true};
    [[nodiscard]] bool all(double level) const
    {
        const auto is = [level](double sample) { return sample == level; };
        return std::ranges::all_of(left, is) && std::ranges::all_of(right, is);
    }
};

} // namespace

TEST_CASE("An effect that puts out a broken signal is silenced and reset, and told of once",
          "[engine][SIG-5][FX-1]")
{
    for (const double broken : {not_a_number, infinity, -infinity}) {
        CAPTURE(broken);
        Rig rig;
        rig.play(1.0);
        CHECK(rig.left.back() == 32.0);
        CHECK_FALSE(rig.node.take_broken());

        rig.sum->break_with(broken);
        rig.play(1.0);
        CHECK(rig.all(0.0));
        CHECK(rig.resets == 1);
        CHECK(rig.node.take_broken());
        CHECK_FALSE(rig.node.take_broken());

        // It plays on from nothing.
        rig.play(1.0);
        CHECK(rig.left.back() == 32.0);
        CHECK(rig.right.back() == 32.0);
        CHECK_FALSE(rig.node.take_broken());

        // Block after block, it is told of only as it begins.
        for (int n = 0; n < 3; ++n) {
            rig.sum->break_with(broken);
            rig.play(1.0);
            CHECK(rig.all(0.0));
            CHECK(rig.node.take_broken() == (n == 0));
        }
        CHECK(rig.resets == 4);
    }
}

TEST_CASE("An effect that breaks while it is switched on or off leaves the sound beside it",
          "[engine][SIG-5][TRK-3]")
{
    Rig rig(false);
    rig.node.playing.on.set_target(1.0, 0); // it was on until now
    rig.sum->break_with(not_a_number);
    rig.play(1.0, 2 * frames);
    CHECK(rig.node.take_broken());
    CHECK(rig.resets == 1);
    // Half-way through the fade, half of the sound goes past it.
    CHECK(rig.left.front() < 0.1);
    CHECK(rig.left.back() > 0.45);
    CHECK(rig.left.back() < 0.55);
    CHECK(rig.right.back() == rig.left.back());

    // Off, it is not asked.
    rig.play(1.0, 1);
    rig.play(1.0, 1);
    rig.sum->break_with(not_a_number);
    rig.play(1.0, 1);
    CHECK(rig.all(1.0));
    CHECK_FALSE(rig.node.take_broken());
}

TEST_CASE("That an effect broke is told of even if an edit comes between", "[engine][SIG-5][RT-2]")
{
    Rig rig;
    rig.sum->break_with(not_a_number);
    rig.play(1.0);
    Rig next;
    next.node.take_over_from(rig.node);
    CHECK(next.node.take_broken());
    CHECK_FALSE(next.node.take_broken());
}
