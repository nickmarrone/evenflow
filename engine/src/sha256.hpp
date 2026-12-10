// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// SHA-256 (FIPS 180-4), the content hash that keys the decode cache (AUD-3).
// Not for security; a hash long enough that two files never share one.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace evenflow::engine::detail {

class Sha256 {
public:
    void update(std::span<const std::uint8_t> bytes) noexcept;
    // The digest as 64 lowercase hex digits. The object is spent afterwards.
    [[nodiscard]] std::string finish_hex() noexcept;

private:
    void compress(const std::uint8_t* block) noexcept;

    std::array<std::uint32_t, 8> state_{0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    std::array<std::uint8_t, 64> block_{};
    std::size_t block_used_ = 0;
    std::uint64_t total_bytes_ = 0;
};

[[nodiscard]] inline std::string sha256_hex(std::span<const std::uint8_t> bytes)
{
    Sha256 hash;
    hash.update(bytes);
    return hash.finish_hex();
}

} // namespace evenflow::engine::detail
