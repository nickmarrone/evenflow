// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Writing FLAC (RFC 9639), as far as an export needs it: stereo with 16 or 24 bits, each
// block predicted from the samples before by one of the format's five fixed predictors
// (ADR 0019).

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace evenflow::engine::flac {

// Every frame has as many samples of each side, but the last, which may have fewer.
inline constexpr std::size_t block_frames = 4096;
// How many there can be in a file: what its head has room for.
inline constexpr std::uint64_t most_frames = (std::uint64_t{1} << 36) - 1;

// What the file begins with, always as long. `sample_rate` is at most 655'350.
[[nodiscard]] std::string head(std::uint32_t sample_rate, int bits, std::uint64_t frames);

// The frame with that number, from 0 on: 1 to block_frames samples, as many of one side as of
// the other, each within `bits`.
[[nodiscard]] std::string frame(std::span<const std::int32_t> left,
                                std::span<const std::int32_t> right, int bits,
                                std::uint32_t sample_rate, std::uint32_t number);

} // namespace evenflow::engine::flac
