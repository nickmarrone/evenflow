// SPDX-License-Identifier: AGPL-3.0-or-later

// The delay that latency compensation puts on a path (LAT-1, LAT-2).

#include <evenflow/engine/delay_line.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

using evenflow::engine::DelayLine;

namespace {

constexpr std::size_t fade = 8;

// 1, 2, 3...: every frame tells when it went in.
std::vector<double> counting(std::size_t from, std::size_t frames)
{
    std::vector<double> sound(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        sound[n] = static_cast<double>(from + n + 1);
    }
    return sound;
}

// What comes out when `sound` goes in, in blocks of `block` frames.
std::vector<double> through(DelayLine<1>& line, std::vector<double> sound, std::size_t block = 7)
{
    for (std::size_t done = 0; done < sound.size(); done += block) {
        line.process({sound.data() + done}, std::min(block, sound.size() - done), fade);
    }
    return sound;
}

double largest_step(std::span<const double> sound, double before)
{
    double largest = 0.0;
    for (const double sample : sound) {
        largest = std::max(largest, std::abs(sample - before));
        before = sample;
    }
    return largest;
}

} // namespace

TEST_CASE("A delay line gives back each sample its delay later", "[engine][delay_line][LAT-1]")
{
    for (const std::size_t delay : {1u, 2u, 7u, 8u, 100u}) {
        CAPTURE(delay);
        DelayLine<1> line;
        line.prepare(delay);
        CHECK(line.delay() == delay);
        const std::vector<double> out = through(line, counting(0, 300));
        for (std::size_t n = 0; n < out.size(); ++n) {
            REQUIRE(out[n] == (n < delay ? 0.0 : static_cast<double>(n - delay + 1)));
        }
    }
}

TEST_CASE("A delay line without a delay changes nothing", "[engine][delay_line][LAT-1]")
{
    DelayLine<1> line;
    line.prepare(0);
    CHECK(through(line, counting(0, 50)) == counting(0, 50));
    CHECK(line.drained());
}

TEST_CASE("A delay line keeps its channels apart", "[engine][delay_line][LAT-1]")
{
    DelayLine<2> line;
    line.prepare(3);
    std::vector<double> left = counting(0, 10);
    std::vector<double> right = counting(100, 10);
    line.process({left.data(), right.data()}, 10, fade);
    CHECK(left[2] == 0.0);
    CHECK(left[3] == 1.0);
    CHECK(right[3] == 101.0);
    CHECK(right[9] == 107.0);
}

TEST_CASE("A delay line goes on in the one that takes over", "[engine][delay_line][LAT-1]")
{
    DelayLine<1> before;
    before.prepare(20);
    static_cast<void>(through(before, counting(0, 50)));

    DelayLine<1> after;
    after.prepare(20);
    after.take_over_from(before);
    const std::vector<double> out = through(after, counting(50, 50));
    CHECK(out.front() == 31.0);
    CHECK(out.back() == 80.0);
    CHECK(largest_step(out, 30.0) == 1.0);

    // The old one has nothing left to say.
    CHECK(before.drained());
    CHECK(before.delay() == 0);
}

TEST_CASE("A delay line fades to a new delay", "[engine][delay_line][LAT-2]")
{
    // Steady sound, so that only a gain below or above 1 can be seen.
    const auto steady = [](std::size_t frames) { return std::vector<double>(frames, 1.0); };

    const auto change = [&](std::size_t from, std::size_t to, std::size_t heard) {
        DelayLine<1> before;
        before.prepare(from);
        static_cast<void>(through(before, steady(heard)));
        DelayLine<1> after;
        after.prepare(to);
        after.take_over_from(before);
        return through(after, steady(200));
    };

    SECTION("to a shorter one, or to one whose sound is still there, crossing over")
    {
        for (const std::vector<double>& out : {change(40, 10, 100), change(33, 60, 100)}) {
            CHECK(std::ranges::all_of(
                out, [](double sample) { return std::abs(sample - 1.0) < 1.0e-12; }));
        }
    }

    SECTION("to a longer one, waiting for the sound it asks for")
    {
        for (const std::size_t from : {0u, 5u}) {
            CAPTURE(from);
            const std::vector<double> out = change(from, 100, 64);
            CHECK(largest_step(out, 1.0) <= 1.0 / fade + 1.0e-12);
            CHECK(out[20] == 0.0);
            CHECK(out.back() == 1.0);
        }
    }

    SECTION("and the sound is then that much later")
    {
        DelayLine<1> before;
        before.prepare(10);
        static_cast<void>(through(before, counting(0, 100)));
        DelayLine<1> after;
        after.prepare(50);
        after.take_over_from(before);
        const std::vector<double> out = through(after, counting(100, 100));
        CHECK(out.back() == 150.0);
    }

    SECTION("one change after the other, if they come fast")
    {
        DelayLine<1> first;
        first.prepare(40);
        static_cast<void>(through(first, steady(100)));
        DelayLine<1> second;
        second.prepare(20);
        second.take_over_from(first);
        static_cast<void>(through(second, steady(3)));
        DelayLine<1> third;
        third.prepare(30);
        third.take_over_from(second);
        std::vector<double> out = through(third, steady(50));
        CHECK(std::ranges::all_of(
            out, [](double sample) { return std::abs(sample - 1.0) < 1.0e-12; }));
        out = through(third, counting(0, 60));
        CHECK(out.back() == 30.0);
    }
}

TEST_CASE("A delay line keeps its room when a shorter one takes over", "[engine][delay_line][LAT-2]")
{
    DelayLine<1> before;
    before.prepare(100);
    static_cast<void>(through(before, counting(0, 200)));
    DelayLine<1> after;
    after.prepare(0);
    after.take_over_from(before);
    const std::vector<double> out = through(after, counting(200, 50));
    CHECK(out.back() == 250.0); // no delay any more
}

TEST_CASE("A delay line knows when it is drained", "[engine][delay_line][SIG-3]")
{
    DelayLine<1> line;
    line.prepare(10);
    CHECK(line.drained());
    static_cast<void>(through(line, {1.0}));
    CHECK_FALSE(line.drained());
    static_cast<void>(through(line, std::vector<double>(9)));
    CHECK_FALSE(line.drained());
    const std::vector<double> last = through(line, std::vector<double>(1));
    CHECK(last.front() == 1.0);
    CHECK(line.drained());

    // Silence that is skipped counts as silence that went through.
    line.skip(5);
    static_cast<void>(through(line, {2.0}));
    const std::vector<double> out = through(line, std::vector<double>(40));
    CHECK(std::ranges::count(out, 0.0) == 39);
    CHECK(out[9] == 2.0);
}

TEST_CASE("A delay line knows when what comes out has gone in", "[engine][delay_line][LAT-4]")
{
    DelayLine<1> line;
    CHECK(line.filled());
    line.prepare(20);
    (void)through(line, counting(0, 12));
    CHECK_FALSE(line.filled());
    DelayLine<1> next;
    next.prepare(30);
    next.take_over_from(line);
    (void)through(next, counting(12, 10));
    CHECK_FALSE(next.filled());
    (void)through(next, counting(22, 8));
    CHECK(next.filled());
    next.clear();
    CHECK_FALSE(next.filled());
    next.skip(30); // silence counts too
    CHECK(next.filled());
}

TEST_CASE("A cleared delay line is silent", "[engine][delay_line][LAT-1]")
{
    DelayLine<1> line;
    line.prepare(10);
    static_cast<void>(through(line, counting(0, 30)));
    line.clear();
    CHECK(line.drained());
    CHECK(through(line, std::vector<double>(30)) == std::vector<double>(30));
}
