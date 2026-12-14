// SPDX-License-Identifier: AGPL-3.0-or-later

// Reading AIFF and AIFF-C files: a "FORM" container (size, then "AIFF" or
// "AIFC") of big-endian chunks, each a four-character id, a 32-bit size and a
// body padded to an even length. "COMM" describes the samples (channels,
// frames, bits per sample, and the sample rate as an 80-bit extended float;
// AIFF-C adds a compression type); "SSND" holds them, frame after frame,
// channels interleaved, big-endian two's complement.

#include "audio_file_internal.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evenflow::engine::detail {
namespace {

std::uint32_t be16(const std::uint8_t* b) noexcept
{
    return (std::uint32_t{b[0]} << 8) | b[1];
}

std::uint32_t be32(const std::uint8_t* b) noexcept
{
    return (be16(b) << 16) | be16(b + 2);
}

bool tag_is(const std::uint8_t* b, std::string_view tag) noexcept
{
    return std::equal(tag.begin(), tag.end(), b,
                      [](char c, std::uint8_t x) { return static_cast<std::uint8_t>(c) == x; });
}

// An 80-bit IEEE extended float: sign and 15-bit exponent, then a 64-bit
// mantissa with an explicit leading bit.
double extended_to_double(const std::uint8_t* b) noexcept
{
    const int exponent = static_cast<int>(be16(b) & 0x7fffu);
    const std::uint64_t mantissa = (std::uint64_t{be32(b + 2)} << 32) | be32(b + 6);
    if (exponent == 0 && mantissa == 0) {
        return 0.0;
    }
    if (exponent == 0x7fff) {
        return -1.0; // infinity or not a number: refused by the caller
    }
    const double value = std::ldexp(static_cast<double>(mantissa), exponent - 16383 - 63);
    return (b[0] & 0x80u) != 0 ? -value : value;
}

enum class Encoding : std::uint8_t { big_endian_integer, little_endian_integer, floating_point };

struct Format {
    Encoding encoding = Encoding::big_endian_integer;
    std::uint32_t channels = 0;
    std::uint64_t frames = 0;
    std::uint32_t bits = 0;
    std::uint32_t sample_rate = 0;
    std::uint32_t container_bytes = 0;
};

Format parse_comm(const std::filesystem::path& path, std::span<const std::uint8_t> body,
                  bool compressed_form)
{
    if (body.size() < 18) {
        fail(path, "is damaged: its format chunk is too short.");
    }
    Format format;
    format.channels = be16(&body[0]);
    format.frames = be32(&body[2]);
    format.bits = be16(&body[6]);
    const double rate = extended_to_double(&body[8]);

    bool floating = false;
    if (compressed_form) {
        if (body.size() < 22) {
            fail(path, "is damaged: its format chunk is too short.");
        }
        if (tag_is(&body[18], "NONE")) {
            // plain big-endian integers
        } else if (tag_is(&body[18], "sowt")) {
            format.encoding = Encoding::little_endian_integer;
        } else if (tag_is(&body[18], "fl32") || tag_is(&body[18], "FL32")
                   || tag_is(&body[18], "fl64") || tag_is(&body[18], "FL64")) {
            floating = true;
            format.encoding = Encoding::floating_point;
        } else {
            fail(path, "uses a compressed encoding, which Evenflow cannot read.");
        }
    }

    if (format.channels == 0) {
        fail(path, "has no channels.");
    }
    if (format.channels > 2) {
        fail_too_many_channels(path, format.channels);
    }
    if (!(rate >= 1.0 && rate <= 4294967295.0)) {
        fail(path, "is damaged: its sample rate is not valid.");
    }
    format.sample_rate = static_cast<std::uint32_t>(std::lround(rate));
    format.container_bytes = (format.bits + 7) / 8;
    const bool supported = floating ? (format.bits == 32 || format.bits == 64)
                                    : (format.bits >= 1 && format.bits <= 32);
    if (!supported) {
        fail(path, "uses " + std::to_string(format.bits)
                       + "-bit samples, which Evenflow cannot read.");
    }
    return format;
}

// One sample from its bytes.
float decode(const std::uint8_t* b, const Format& format) noexcept
{
    if (format.encoding == Encoding::floating_point) {
        if (format.container_bytes == 4) {
            return finite_sample(static_cast<double>(std::bit_cast<float>(be32(b))));
        }
        const std::uint64_t bits = (std::uint64_t{be32(b)} << 32) | be32(b + 4);
        return finite_sample(std::bit_cast<double>(bits));
    }
    // Samples are left-justified in containers of whole bytes: gather them
    // into the top of 32 bits, then scale by the container, not the bit depth.
    std::uint32_t top = 0;
    for (std::uint32_t i = 0; i < format.container_bytes; ++i) {
        const std::uint32_t byte = format.encoding == Encoding::big_endian_integer
                                       ? b[i]
                                       : b[format.container_bytes - 1 - i];
        top |= byte << (24 - 8 * i);
    }
    return static_cast<float>(static_cast<double>(static_cast<std::int32_t>(top))
                              / 2147483648.0);
}

} // namespace

AudioData read_aiff(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
{
    if (bytes.size() < 12 || !tag_is(&bytes[0], "FORM")
        || !(tag_is(&bytes[8], "AIFF") || tag_is(&bytes[8], "AIFC"))) {
        fail(path, "is not an AIFF file.");
    }
    const bool compressed_form = tag_is(&bytes[8], "AIFC");

    bool have_format = false;
    Format format;
    std::size_t at = 12;
    while (at + 8 <= bytes.size()) {
        const std::uint64_t size = be32(&bytes[at + 4]);
        const std::size_t body = at + 8;
        const std::size_t available = bytes.size() - body;
        const auto length = static_cast<std::size_t>(std::min<std::uint64_t>(size, available));
        if (tag_is(&bytes[at], "COMM")) {
            format = parse_comm(path, bytes.subspan(body, length), compressed_form);
            have_format = true;
        } else if (tag_is(&bytes[at], "SSND")) {
            if (!have_format) {
                fail(path, "is damaged: its samples come before their format.");
            }
            if (length < 8) {
                fail(path, "is damaged: its sound chunk is too short.");
            }
            const std::uint64_t offset = be32(&bytes[body]);
            if (offset > length - 8) {
                fail(path, "is damaged: its sound chunk is cut short.");
            }
            const auto skip = 8 + static_cast<std::size_t>(offset);
            const auto samples = bytes.subspan(body + skip, length - skip);
            const std::uint32_t frame_bytes = format.container_bytes * format.channels;
            // A file cut short keeps the whole frames it has.
            const auto frames = static_cast<std::size_t>(
                std::min<std::uint64_t>(format.frames, samples.size() / frame_bytes));
            std::vector<std::vector<float>> channels;
            try {
                channels.assign(format.channels, std::vector<float>(frames));
            } catch (const std::bad_alloc&) {
                fail(path, "is too long to load into memory.");
            }
            const std::uint8_t* sample = samples.data();
            for (std::size_t n = 0; n < frames; ++n) {
                for (auto& channel : channels) {
                    channel[n] = decode(sample, format);
                    sample += format.container_bytes;
                }
            }
            return AudioData(format.sample_rate, std::move(channels));
        }
        const std::uint64_t next = std::uint64_t{body} + size + (size & 1u);
        if (next > bytes.size()) {
            break;
        }
        at = static_cast<std::size_t>(next);
    }
    fail(path, have_format ? "has no samples." : "is damaged: it has no format chunk.");
}

} // namespace evenflow::engine::detail
