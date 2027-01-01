// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// Some of the 128 pitches, which are gone through in order without a look at the others: of
// those that sound there are few, and they are asked for with every value of their expression.
class PitchSet {
public:
    void add(std::uint8_t pitch) noexcept EVENFLOW_REALTIME
    {
        words_[pitch / bits] |= bit_of(pitch);
    }
    void remove(std::uint8_t pitch) noexcept EVENFLOW_REALTIME
    {
        words_[pitch / bits] &= ~bit_of(pitch);
    }
    [[nodiscard]] bool has(std::uint8_t pitch) const noexcept EVENFLOW_REALTIME
    {
        return (words_[pitch / bits] & bit_of(pitch)) != 0;
    }
    [[nodiscard]] bool empty() const noexcept EVENFLOW_REALTIME
    {
        return words_[0] == 0 && words_[1] == 0;
    }
    // Calls function(pitch) for each that is in it now, the lowest first. It may take them out.
    template <typename Function>
    void for_each(Function function) const noexcept EVENFLOW_REALTIME
    {
        const std::array<std::uint64_t, 2> now = words_;
        for (std::size_t n = 0; n < now.size(); ++n) {
            for (std::uint64_t left = now[n]; left != 0; left &= left - 1) {
                function(static_cast<std::uint8_t>(
                    n * bits + static_cast<std::size_t>(std::countr_zero(left))));
            }
        }
    }

private:
    static constexpr std::size_t bits = 64;
    static constexpr std::uint64_t bit_of(std::uint8_t pitch) noexcept
    {
        return std::uint64_t{1} << (pitch % bits);
    }
    std::array<std::uint64_t, 2> words_{};
};

} // namespace evenflow::engine
