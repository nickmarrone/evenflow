// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace evenflow::engine {

// The `x` for which `a` times x is `b`, of the first `count` rows and columns, by Gauss with the
// largest pivot of each column. For tables that the UI thread makes.
template <std::size_t Most>
[[nodiscard]] std::array<double, Most> solved(std::array<std::array<double, Most>, Most> a,
                                              std::array<double, Most> b,
                                              std::size_t count = Most) noexcept
{
    for (std::size_t column = 0; column < count; ++column) {
        std::size_t best = column;
        for (std::size_t row = column + 1; row < count; ++row) {
            best = std::abs(a[row][column]) > std::abs(a[best][column]) ? row : best;
        }
        std::swap(a[column], a[best]);
        std::swap(b[column], b[best]);
        for (std::size_t row = column + 1; row < count; ++row) {
            const double share = a[row][column] / a[column][column];
            for (std::size_t n = column; n < count; ++n) {
                a[row][n] -= share * a[column][n];
            }
            b[row] -= share * b[column];
        }
    }
    std::array<double, Most> x{};
    for (std::size_t row = count; row-- > 0;) {
        double left = b[row];
        for (std::size_t n = row + 1; n < count; ++n) {
            left -= a[row][n] * x[n];
        }
        x[row] = left / a[row][row];
    }
    return x;
}

} // namespace evenflow::engine
