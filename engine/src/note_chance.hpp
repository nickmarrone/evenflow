// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// What a MIDI effect leaves to chance. It is the same every time from where it is started, which
// is as the transport starts, stops or is moved (NEXT-14).
class NoteChance {
public:
    void start() noexcept EVENFLOW_REALTIME { state_ = seed; }
    // One of `count`, from 0. There is at least one.
    [[nodiscard]] std::size_t one_of(std::size_t count) noexcept EVENFLOW_REALTIME
    {
        state_ ^= state_ << 13U;
        state_ ^= state_ >> 7U;
        state_ ^= state_ << 17U;
        return static_cast<std::size_t>((state_ >> 32U) * count >> 32U);
    }
    // Whether something happens that does so in `percent` of all cases.
    [[nodiscard]] bool happens(double percent) noexcept EVENFLOW_REALTIME
    {
        constexpr std::size_t parts = 1'000'000;
        return static_cast<double>(one_of(parts)) < percent / 100.0 * parts;
    }

private:
    static constexpr std::uint64_t seed = 0x9E37'79B9'7F4A'7C15;
    std::uint64_t state_ = seed;
};

} // namespace evenflow::engine
