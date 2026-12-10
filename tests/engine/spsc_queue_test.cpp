// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/spsc_queue.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <thread>

using evenflow::engine::SpscQueue;

TEST_CASE("A queue hands values over in order until it is full", "[engine][RT-1]")
{
    SpscQueue<int, 4> queue;

    CHECK_FALSE(queue.try_pop().has_value());
    CHECK(queue.try_push(1));
    CHECK(queue.try_push(2));
    CHECK(queue.try_push(3));
    CHECK(queue.try_push(4));
    CHECK_FALSE(queue.try_push(5)); // full: the value is not taken

    CHECK(queue.try_pop() == std::optional<int>(1));
    CHECK(queue.try_push(6)); // room again
    CHECK(queue.try_pop() == std::optional<int>(2));
    CHECK(queue.try_pop() == std::optional<int>(3));
    CHECK(queue.try_pop() == std::optional<int>(4));
    CHECK(queue.try_pop() == std::optional<int>(6));
    CHECK_FALSE(queue.try_pop().has_value());
}

TEST_CASE("A queue passes every value between two threads in order", "[engine][RT-1]")
{
    // Small, so the producer often finds it full and the consumer empty.
    SpscQueue<std::uint32_t, 8> queue;
    constexpr std::uint32_t count = 200'000;

    std::thread producer([&queue] {
        for (std::uint32_t i = 0; i < count;) {
            if (queue.try_push(i)) {
                ++i;
            } else {
                std::this_thread::yield();
            }
        }
    });

    std::uint32_t expected = 0;
    std::uint32_t out_of_order = 0;
    while (expected < count) {
        if (const auto value = queue.try_pop()) {
            if (*value != expected) {
                ++out_of_order;
            }
            ++expected;
        } else {
            std::this_thread::yield();
        }
    }
    producer.join();

    CHECK(out_of_order == 0);
    CHECK_FALSE(queue.try_pop().has_value());
}
