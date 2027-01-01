// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The left and the right sample as one number, which a processor works on at once. What is
// written for it does the same to each side.

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cmath>
#include <cstddef>

namespace evenflow::engine {

class Both {
public:
    Both() = default;
    Both(double each) noexcept EVENFLOW_REALTIME : sides_{each, each} {}
    Both(double left, double right) noexcept EVENFLOW_REALTIME : sides_{left, right} {}

    [[nodiscard]] double operator[](std::size_t side) const noexcept EVENFLOW_REALTIME
    {
        return sides_[side];
    }
    // What `of` makes of each side.
    template <typename Of>
    [[nodiscard]] Both each(Of&& of) const noexcept EVENFLOW_REALTIME
    {
        return {of(sides_[0]), of(sides_[1])};
    }

#if defined(__GNUC__) || defined(__clang__)
    friend Both operator+(Both a, Both b) noexcept EVENFLOW_REALTIME { return Both(a.sides_ + b.sides_); }
    friend Both operator-(Both a, Both b) noexcept EVENFLOW_REALTIME { return Both(a.sides_ - b.sides_); }
    friend Both operator*(Both a, Both b) noexcept EVENFLOW_REALTIME { return Both(a.sides_ * b.sides_); }
    friend Both operator/(Both a, Both b) noexcept EVENFLOW_REALTIME { return Both(a.sides_ / b.sides_); }

private:
    using Sides = double __attribute__((vector_size(16)));
    explicit Both(Sides sides) noexcept EVENFLOW_REALTIME : sides_(sides) {}
    Sides sides_{};
#else
    friend Both operator+(Both a, Both b) noexcept { return {a[0] + b[0], a[1] + b[1]}; }
    friend Both operator-(Both a, Both b) noexcept { return {a[0] - b[0], a[1] - b[1]}; }
    friend Both operator*(Both a, Both b) noexcept { return {a[0] * b[0], a[1] * b[1]}; }
    friend Both operator/(Both a, Both b) noexcept { return {a[0] / b[0], a[1] / b[1]}; }

private:
    std::array<double, 2> sides_{};
#endif

public:
    Both& operator+=(Both other) noexcept EVENFLOW_REALTIME { return *this = *this + other; }
};

// The louder side.
[[nodiscard]] inline double loudest(double sample) noexcept EVENFLOW_REALTIME
{
    return std::abs(sample);
}
[[nodiscard]] inline double loudest(Both sample) noexcept EVENFLOW_REALTIME
{
    return std::fmax(std::abs(sample[0]), std::abs(sample[1]));
}

} // namespace evenflow::engine
