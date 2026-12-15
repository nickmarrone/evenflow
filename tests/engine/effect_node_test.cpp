// SPDX-License-Identifier: AGPL-3.0-or-later

// What an effect that comes with Evenflow is given and kept from in a chain, whatever
// it does itself: an effect made for the test takes the place of the real one. How
// each real one sounds is in its own test (utility_effect_test.cpp).

#include "../../engine/src/effect_node.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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
              std::size_t /*count*/) noexcept EVENFLOW_REALTIME override
    {
    }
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

namespace {

// A custom effect type that rings out when off (FX-6).
const EffectType& ringing_type()
{
    static const EffectType type = [] {
        EffectType made = effect_type(EffectKind::utility);
        made.rings_out = true;
        return made;
    }();
    return type;
}

// Puts out a constant while it rings, and remembers the last input it heard.
class RingingEcho final : public BuiltInEffect {
public:
    void process(Settings /*settings*/, const ModulationTime& /*time*/, double* left,
                 double* right, std::size_t count) noexcept EVENFLOW_REALTIME override
    {
        ++processes;
        last_input = 0.0;
        for (std::size_t n = 0; n < count; ++n) {
            last_input = std::max({last_input, std::abs(left[n]), std::abs(right[n])});
        }
        for (std::size_t n = 0; n < count; ++n) {
            left[n] = level;
            right[n] = level;
        }
    }
    void skip(Settings /*settings*/, const ModulationTime& /*time*/,
              std::size_t /*count*/) noexcept EVENFLOW_REALTIME override
    {
        ++skips;
    }
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME override { return ringing; }
    void reset() noexcept EVENFLOW_REALTIME override
    {
        ringing = false;
        last_input = 0.0;
    }

    bool ringing = true;
    double level = 0.25;
    double last_input = 0.0;
    int processes = 0;
    int skips = 0;
};

} // namespace

TEST_CASE("An effect that rings out keeps its tail beside the dry signal and then rests",
          "[engine][FX-6][FX-5][SIG-3]")
{
    Rig rig;
    rig.node.type = &ringing_type();
    auto made = std::make_unique<RingingEcho>();
    RingingEcho* const echo = made.get();
    rig.node.playing.effect = std::move(made);

    // On: the effect puts out what it makes of the sound (here 0.25).
    rig.play(1.0, 480);
    CHECK(rig.all(0.25));
    CHECK(rig.node.rings());

    // Off: its input closes, its output is added to the full dry signal.
    rig.node.enabled = false;
    double previous = 0.25;
    double largest = 0.0;
    for (int block = 0; block < 20; ++block) {
        rig.play(1.0, 480);
        for (std::size_t n = 0; n < frames; ++n) {
            largest = std::max(largest, std::abs(rig.left[n] - previous));
            previous = rig.left[n];
        }
        CHECK(rig.left.back() == rig.right.back());
    }
    CHECK(rig.all(1.25)); // the dry signal at 1, and the tail at 0.25
    CHECK(echo->last_input == 0.0); // the input is closed
    CHECK(largest < 0.01);
    CHECK(rig.node.rings());

    // On again: the input opens over 10 ms, without a click.
    rig.node.enabled = true;
    previous = 1.25;
    largest = 0.0;
    for (int block = 0; block < 20; ++block) {
        rig.play(1.0, 480);
        for (std::size_t n = 0; n < frames; ++n) {
            largest = std::max(largest, std::abs(rig.left[n] - previous));
            previous = rig.left[n];
        }
    }
    CHECK(rig.all(0.25));
    CHECK(largest < 0.01);
    CHECK(echo->last_input == 1.0);

    // On silence with a silent effect it skips, at no cost (FX-5).
    echo->ringing = false;
    const int skips_before = echo->skips;
    rig.play(0.0, 480);
    CHECK(echo->skips == skips_before + 1);

    // Switched off with nothing left to ring, it rests and passes the dry signal.
    Rig quiet;
    quiet.node.type = &ringing_type();
    auto silent_effect = std::make_unique<RingingEcho>();
    RingingEcho* const silent = silent_effect.get();
    silent->ringing = false;
    quiet.node.playing.effect = std::move(silent_effect);
    quiet.node.enabled = false;
    quiet.play(1.0, 480);
    CHECK(quiet.all(1.0));
    CHECK(silent->processes == 0);
    CHECK_FALSE(quiet.node.rings());
}

TEST_CASE("A frozen delay that is switched off rings out and then rests",
          "[engine][FX-6][DLY-6][FX-5]")
{
    EffectDevice device = EffectDevice::of(EffectKind::delay);
    device.id = DeviceId{1};
    device.values[DelaySetting::synced] = 0.0;
    device.values[DelaySetting::left_time] = 10.0;
    device.values[DelaySetting::feedback] = 50.0;
    DestinationValues values;
    EffectNode node(device, 48000.0, values);
    node.reserve_block(480);
    values.connect({});
    values.reserve_block(480);
    std::vector<double> left(480);
    std::vector<double> right(480);
    double loudest = 0.0;
    const auto play = [&](int blocks, double level) {
        for (int block = 0; block < blocks; ++block) {
            std::fill(left.begin(), left.end(), level);
            std::fill(right.begin(), right.end(), level);
            node.set_bases(values);
            const ModulationTime time{.seconds_per_frame = 1.0 / 48000.0, .playing = true};
            values.run(480, time, 480);
            node.process(values, time, left.data(), right.data(), 480, 480);
            loudest = 0.0;
            for (const double sample : left) {
                loudest = std::max(loudest, std::abs(sample));
            }
        }
    };
    play(10, 0.25);
    device.values[DelaySetting::freeze] = 1.0;
    node.set(device);
    play(200, 0.0);
    CHECK(loudest > 0.2); // it holds on to what was in it
    CHECK(node.rings());

    node.enabled = false;
    play(2, 0.0);
    CHECK(loudest > 0.01); // the echoes go on
    play(60, 0.0);
    CHECK(loudest == 0.0);
    CHECK_FALSE(node.rings());
}
