// SPDX-License-Identifier: AGPL-3.0-or-later

#include "flac_writer.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <utility>
#include <vector>

namespace evenflow::engine::flac {
namespace {

// Bits into bytes, the highest first.
class BitWriter {
public:
    void put(std::uint64_t value, int bits)
    {
        for (int left = bits; left > 0;) {
            const int now = std::min(left, 8 - filled_);
            left -= now;
            const auto part = static_cast<std::uint32_t>((value >> left) & ((1U << now) - 1U));
            last_ = (last_ << now) | part;
            filled_ += now;
            if (filled_ == 8) {
                bytes_.push_back(static_cast<char>(last_));
                last_ = 0;
                filled_ = 0;
            }
        }
    }
    void put_signed(std::int64_t value, int bits)
    {
        put(static_cast<std::uint64_t>(value) & ((std::uint64_t{1} << bits) - 1), bits);
    }
    // That many zeros, then a one.
    void put_unary(std::uint32_t zeros)
    {
        for (; zeros >= 32; zeros -= 32) {
            put(0, 32);
        }
        put(1, static_cast<int>(zeros) + 1);
    }
    void fill_byte()
    {
        if (filled_ != 0) {
            put(0, 8 - filled_);
        }
    }
    [[nodiscard]] std::string& bytes() noexcept { return bytes_; }

private:
    std::string bytes_;
    std::uint32_t last_ = 0;
    int filled_ = 0;
};

// The remainder of a division by a polynomial, the highest bit first.
std::uint32_t remainder(const std::string& bytes, std::uint32_t polynomial, int bits)
{
    std::uint32_t rest = 0;
    const std::uint32_t top = 1U << (bits - 1);
    const std::uint32_t mask = (top << 1) - 1U;
    for (const char byte : bytes) {
        rest ^= std::uint32_t{static_cast<std::uint8_t>(byte)} << (bits - 8);
        for (int n = 0; n < 8; ++n) {
            rest = ((rest & top) != 0 ? (rest << 1) ^ polynomial : rest << 1) & mask;
        }
    }
    return rest;
}

// What a predictor leaves of a sample, with small numbers of either sign small.
constexpr std::uint32_t folded(std::int64_t value) noexcept
{
    return static_cast<std::uint32_t>(value >= 0 ? 2 * value : -2 * value - 1);
}

constexpr int most_order = 4;
constexpr int most_splits = 6; // of the block, into 2^n parts with a parameter each

// One side of a block, as it is to be written.
struct Side {
    std::vector<std::int64_t> samples;
    int bits = 0;
    enum class Kind { constant, plain, predicted } kind = Kind::plain;
    int order = 0;
    std::vector<std::uint32_t> rest; // folded, after the first `order` samples
    int splits = 0;
    std::vector<int> parameters;
    std::uint64_t cost = 0; // in bits
};

struct Split {
    int splits = 0;
    std::vector<int> parameters;
    std::uint64_t cost = std::numeric_limits<std::uint64_t>::max();
};

// The parameters have 4 bits for 16-bit files and 5 for others; the highest is no parameter.
constexpr int parameter_bits(int bits) noexcept { return bits > 16 ? 5 : 4; }

Split best_split(const std::vector<std::uint32_t>& rest, int order, int width)
{
    const std::size_t frames = rest.size() + static_cast<std::size_t>(order);
    const int most = (1 << width) - 2;
    Split best;
    for (int splits = 0; splits <= most_splits; ++splits) {
        const std::size_t part = frames >> splits;
        if ((part << splits) != frames || part <= static_cast<std::size_t>(order)) {
            break;
        }
        Split now{.splits = splits, .parameters = {}, .cost = 0};
        std::size_t at = 0;
        for (std::size_t n = 0; n < (std::size_t{1} << splits); ++n) {
            const std::size_t count = part - (n == 0 ? static_cast<std::size_t>(order) : 0);
            const std::span<const std::uint32_t> values = std::span(rest).subspan(at, count);
            at += count;
            std::uint64_t sum = 0;
            for (const std::uint32_t value : values) {
                sum += value;
            }
            // Near the binary logarithm of the mean.
            const int guess = std::bit_width(sum / count);
            int parameter = 0;
            std::uint64_t least = std::numeric_limits<std::uint64_t>::max();
            for (int k = std::clamp(guess - 2, 0, most); k <= std::clamp(guess, 0, most); ++k) {
                std::uint64_t bits = count * static_cast<std::uint64_t>(k + 1);
                for (const std::uint32_t value : values) {
                    bits += value >> k;
                }
                if (bits < least) {
                    least = bits;
                    parameter = k;
                }
            }
            now.parameters.push_back(parameter);
            now.cost += least + static_cast<std::uint64_t>(width);
        }
        if (now.cost < best.cost) {
            best = std::move(now);
        }
    }
    return best;
}

Side worked_out(std::vector<std::int64_t> samples, int bits, int width)
{
    Side side{.samples = std::move(samples), .bits = bits, .rest = {}, .parameters = {}};
    const std::size_t frames = side.samples.size();
    if (std::ranges::all_of(side.samples,
                            [&](std::int64_t each) { return each == side.samples[0]; })) {
        side.kind = Side::Kind::constant;
        side.cost = static_cast<std::uint64_t>(bits);
        return side;
    }
    side.cost = frames * static_cast<std::uint64_t>(bits);
    // Each order's rest is the differences of that of the one before.
    std::vector<std::int64_t> differences = side.samples;
    for (int order = 0; order <= most_order && static_cast<std::size_t>(order) < frames; ++order) {
        if (order > 0) {
            for (std::size_t n = frames; n-- > static_cast<std::size_t>(order);) {
                differences[n] -= differences[n - 1];
            }
        }
        std::vector<std::uint32_t> rest;
        rest.reserve(frames);
        for (std::size_t n = static_cast<std::size_t>(order); n < frames; ++n) {
            rest.push_back(folded(differences[n]));
        }
        Split split = best_split(rest, order, width);
        const std::uint64_t cost = static_cast<std::uint64_t>(order) * static_cast<std::uint64_t>(bits)
                                   + 6 + split.cost;
        if (split.cost != std::numeric_limits<std::uint64_t>::max() && cost < side.cost) {
            side.kind = Side::Kind::predicted;
            side.cost = cost;
            side.order = order;
            side.rest = std::move(rest);
            side.splits = split.splits;
            side.parameters = std::move(split.parameters);
        }
    }
    return side;
}

void put_side(BitWriter& out, const Side& side, int width)
{
    switch (side.kind) {
    case Side::Kind::constant:
        out.put(0b00000000, 8);
        out.put_signed(side.samples[0], side.bits);
        return;
    case Side::Kind::plain:
        out.put(0b00000010, 8);
        for (const std::int64_t sample : side.samples) {
            out.put_signed(sample, side.bits);
        }
        return;
    case Side::Kind::predicted:
        break;
    }
    out.put(static_cast<std::uint64_t>(0b001000 | side.order) << 1, 8);
    for (int n = 0; n < side.order; ++n) {
        out.put_signed(side.samples[static_cast<std::size_t>(n)], side.bits);
    }
    out.put(width == 5 ? 1 : 0, 2);
    out.put(static_cast<std::uint64_t>(side.splits), 4);
    const std::size_t part = side.samples.size() >> side.splits;
    std::size_t at = 0;
    for (std::size_t n = 0; n < side.parameters.size(); ++n) {
        const int parameter = side.parameters[n];
        out.put(static_cast<std::uint64_t>(parameter), width);
        const std::size_t end = (n + 1) * part - static_cast<std::size_t>(side.order);
        for (; at < end; ++at) {
            out.put_unary(side.rest[at] >> parameter);
            out.put(side.rest[at], parameter);
        }
    }
}

// The format's numbers for the rates it knows; 0 has a reader look at the head.
int code_of_rate(std::uint32_t rate) noexcept
{
    switch (rate) {
    case 88'200:
        return 1;
    case 176'400:
        return 2;
    case 192'000:
        return 3;
    case 44'100:
        return 9;
    case 48'000:
        return 10;
    case 96'000:
        return 11;
    default:
        return 0;
    }
}

// As UTF-8 has it.
void put_number(BitWriter& out, std::uint32_t number)
{
    if (number < 0x80) {
        out.put(number, 8);
        return;
    }
    int more = 1;
    while (more < 5 && number >= (1U << (6 * more + 6 - more))) {
        ++more;
    }
    const std::uint32_t marks = (0xFF00U >> (more + 1)) & 0xFFU;
    out.put(marks | (number >> (6 * more)), 8);
    for (int n = more; n-- > 0;) {
        out.put(0x80U | ((number >> (6 * n)) & 0x3FU), 8);
    }
}

} // namespace

std::string head(std::uint32_t sample_rate, int bits, std::uint64_t frames)
{
    BitWriter out;
    out.bytes() = "fLaC";
    out.put(0x80, 8); // the one block of its kind and the last: what the stream is
    out.put(34, 24);
    out.put(block_frames, 16);
    out.put(block_frames, 16);
    out.put(0, 24); // the sizes of the frames: not known
    out.put(0, 24);
    out.put(sample_rate, 20);
    out.put(1, 3); // two sides
    out.put(static_cast<std::uint64_t>(bits - 1), 5);
    out.put(frames, 36);
    out.put(0, 64); // the sum of the samples: not known
    out.put(0, 64);
    return std::move(out.bytes());
}

std::string frame(std::span<const std::int32_t> left, std::span<const std::int32_t> right,
                  int bits, std::uint32_t sample_rate, std::uint32_t number)
{
    const std::size_t frames = left.size();
    const int width = parameter_bits(bits);
    const auto made = [&](auto&& sample, int its_bits) {
        std::vector<std::int64_t> samples(frames);
        for (std::size_t n = 0; n < frames; ++n) {
            samples[n] = sample(std::int64_t{left[n]}, std::int64_t{right[n]});
        }
        return worked_out(std::move(samples), its_bits, width);
    };
    const std::array sides{
        made([](std::int64_t l, std::int64_t) { return l; }, bits),
        made([](std::int64_t, std::int64_t r) { return r; }, bits),
        made([](std::int64_t l, std::int64_t r) { return (l + r) >> 1; }, bits),
        made([](std::int64_t l, std::int64_t r) { return l - r; }, bits + 1),
    };
    // Two of the four give both sides back; the format's number for each pair.
    struct Pair {
        std::uint32_t code;
        std::size_t first;
        std::size_t second;
    };
    constexpr std::array pairs{Pair{1, 0, 1}, Pair{8, 0, 3}, Pair{9, 3, 1}, Pair{10, 2, 3}};
    const Pair& best = *std::ranges::min_element(pairs, {}, [&sides](const Pair& pair) {
        return sides[pair.first].cost + sides[pair.second].cost;
    });

    BitWriter out;
    out.put(0xFFF8, 16);
    out.put(frames == block_frames ? 12 : 7, 4);
    out.put(static_cast<std::uint64_t>(code_of_rate(sample_rate)), 4);
    out.put(best.code, 4);
    out.put(bits == 16 ? 4 : 6, 3);
    out.put(0, 1);
    put_number(out, number);
    if (frames != block_frames) {
        out.put(frames - 1, 16);
    }
    out.put(remainder(out.bytes(), 0x07, 8), 8);
    put_side(out, sides[best.first], width);
    put_side(out, sides[best.second], width);
    out.fill_byte();
    out.put(remainder(out.bytes(), 0x8005, 16), 16);
    return std::move(out.bytes());
}

} // namespace evenflow::engine::flac
