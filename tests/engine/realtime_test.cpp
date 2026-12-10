// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/realtime.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>

namespace {

// A function marked real-time that does nothing a real-time function may not.
// Under RealtimeSanitizer a call to it is checked; elsewhere it is an ordinary
// function.
float sum(const std::array<float, 4>& values) noexcept EVENFLOW_REALTIME;

float sum(const std::array<float, 4>& values) noexcept EVENFLOW_REALTIME
{
    float total = 0.0F;
    for (const float value : values) {
        total += value;
    }
    return total;
}

class Counter {
public:
    void add(std::size_t amount) noexcept EVENFLOW_REALTIME { count_ += amount; }
    [[nodiscard]] std::size_t count() const noexcept EVENFLOW_REALTIME { return count_; }

private:
    std::size_t count_ = 0;
};

} // namespace

TEST_CASE("A function marked real-time runs normally when it does nothing unsafe",
          "[engine][RT-1][PLAT-2]")
{
    CHECK(sum({1.0F, 2.0F, 3.0F, 4.0F}) == 10.0F);

    Counter counter;
    counter.add(2);
    counter.add(3);
    CHECK(counter.count() == 5);
}

// DEMONSTRATION ONLY (ticket 4): must fail the RealtimeSanitizer job. Reverted
// in the next commit.
namespace {
int* volatile demo_allocation = nullptr;
void allocate_in_marked_function() noexcept EVENFLOW_REALTIME;
void allocate_in_marked_function() noexcept EVENFLOW_REALTIME
{
    demo_allocation = new int{1};
}
} // namespace

TEST_CASE("DEMONSTRATION: allocation in a marked function", "[engine][RT-1]")
{
    allocate_in_marked_function();
    delete demo_allocation;
    SUCCEED();
}
