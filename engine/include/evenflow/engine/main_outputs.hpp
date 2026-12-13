// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>

namespace evenflow::engine {

// The two output channels of the device Main goes to (TRK-13), counted from 0.
// A device without one of them plays the other only.
struct MainOutputs {
    std::uint32_t left = 0;
    std::uint32_t right = 1;

    [[nodiscard]] bool contains(std::uint32_t channel) const noexcept
    {
        return channel == left || channel == right;
    }

    friend bool operator==(const MainOutputs&, const MainOutputs&) = default;
};

} // namespace evenflow::engine
