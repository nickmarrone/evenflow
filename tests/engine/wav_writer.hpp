// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Test helpers that build WAV files byte by byte from the format's published
// layout (a RIFF header, a "fmt " chunk and a "data" chunk), independently of
// the engine's reader, and a temporary folder to keep them in.

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace evenflow::test {

using Bytes = std::vector<std::uint8_t>;

inline void append_u16(Bytes& bytes, std::uint32_t value)
{
    bytes.push_back(static_cast<std::uint8_t>(value & 0xffu));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
}

inline void append_u32(Bytes& bytes, std::uint32_t value)
{
    append_u16(bytes, value & 0xffffu);
    append_u16(bytes, value >> 16);
}

inline void append_tag(Bytes& bytes, std::string_view tag)
{
    for (const char c : tag) {
        bytes.push_back(static_cast<std::uint8_t>(c));
    }
}

// Little-endian sample bytes.
inline void append_i16(Bytes& bytes, std::int16_t value)
{
    append_u16(bytes, static_cast<std::uint16_t>(value));
}

inline void append_i24(Bytes& bytes, std::int32_t value)
{
    const auto bits = static_cast<std::uint32_t>(value);
    bytes.push_back(static_cast<std::uint8_t>(bits & 0xffu));
    bytes.push_back(static_cast<std::uint8_t>((bits >> 8) & 0xffu));
    bytes.push_back(static_cast<std::uint8_t>((bits >> 16) & 0xffu));
}

inline void append_i32(Bytes& bytes, std::int32_t value)
{
    append_u32(bytes, static_cast<std::uint32_t>(value));
}

inline void append_f32(Bytes& bytes, float value)
{
    append_u32(bytes, std::bit_cast<std::uint32_t>(value));
}

inline void append_f64(Bytes& bytes, double value)
{
    const auto bits = std::bit_cast<std::uint64_t>(value);
    append_u32(bytes, static_cast<std::uint32_t>(bits & 0xffffffffu));
    append_u32(bytes, static_cast<std::uint32_t>(bits >> 32));
}

// A chunk: four-character id, 32-bit size, the body, and a pad byte if the
// body's length is odd.
inline void append_chunk(Bytes& bytes, std::string_view id, const Bytes& body)
{
    append_tag(bytes, id);
    append_u32(bytes, static_cast<std::uint32_t>(body.size()));
    bytes.insert(bytes.end(), body.begin(), body.end());
    if (body.size() % 2 != 0) {
        bytes.push_back(0);
    }
}

inline constexpr std::uint32_t wave_format_pcm = 1;
inline constexpr std::uint32_t wave_format_float = 3;
inline constexpr std::uint32_t wave_format_adpcm = 2;
inline constexpr std::uint32_t wave_format_extensible = 0xfffe;

struct WavFormat {
    std::uint32_t format_tag = wave_format_pcm;
    std::uint32_t channels = 2;
    std::uint32_t sample_rate = 48000;
    std::uint32_t bits_per_sample = 16; // the container size
    // For WAVE_FORMAT_EXTENSIBLE only.
    std::uint32_t valid_bits = 0; // 0: same as bits_per_sample
    std::uint32_t sub_format = wave_format_pcm;
};

// The body of a "fmt " chunk.
inline Bytes fmt_body(const WavFormat& format)
{
    const std::uint32_t block_align = format.channels * (format.bits_per_sample / 8);
    Bytes body;
    append_u16(body, format.format_tag);
    append_u16(body, format.channels);
    append_u32(body, format.sample_rate);
    append_u32(body, format.sample_rate * block_align);
    append_u16(body, block_align);
    append_u16(body, format.bits_per_sample);
    if (format.format_tag == wave_format_extensible) {
        append_u16(body, 22); // size of the extension
        append_u16(body, format.valid_bits != 0 ? format.valid_bits : format.bits_per_sample);
        append_u32(body, format.channels == 1 ? 0x4u : 0x3u); // channel mask
        // The sub-format GUID: the format code, then a fixed tail.
        append_u16(body, format.sub_format);
        constexpr std::array<std::uint8_t, 14> tail{0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
                                                    0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71};
        body.insert(body.end(), tail.begin(), tail.end());
    }
    return body;
}

// A complete file: RIFF header, then the chunks given, in order.
inline Bytes riff_wave(std::initializer_list<std::pair<std::string_view, Bytes>> chunks)
{
    Bytes body;
    append_tag(body, "WAVE");
    for (const auto& [id, chunk_body] : chunks) {
        append_chunk(body, id, chunk_body);
    }
    Bytes bytes;
    append_tag(bytes, "RIFF");
    append_u32(bytes, static_cast<std::uint32_t>(body.size()));
    bytes.insert(bytes.end(), body.begin(), body.end());
    return bytes;
}

// The usual layout: "fmt " then "data".
inline Bytes wav_file(const WavFormat& format, const Bytes& data)
{
    return riff_wave({{"fmt ", fmt_body(format)}, {"data", data}});
}

// A 32-bit float WAV file holding `channels` (one or two, equally long), whose
// samples any reader must return exactly.
inline Bytes float_wav_file(std::uint32_t sample_rate, const std::vector<std::vector<float>>& channels)
{
    Bytes data;
    const std::size_t frames = channels.empty() ? 0 : channels.front().size();
    for (std::size_t n = 0; n < frames; ++n) {
        for (const auto& channel : channels) {
            append_f32(data, channel[n]);
        }
    }
    return wav_file(WavFormat{.format_tag = wave_format_float,
                              .channels = static_cast<std::uint32_t>(channels.size()),
                              .sample_rate = sample_rate,
                              .bits_per_sample = 32},
                    data);
}

inline void write_file(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    if (!out) {
        throw std::runtime_error("could not write " + path.string());
    }
}

inline Bytes read_file(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// A new, empty folder under the system's temporary directory, removed with
// everything in it when this goes out of scope.
class TempFolder {
public:
    TempFolder()
    {
        std::random_device random;
        const auto base = std::filesystem::temp_directory_path();
        for (int attempt = 0; attempt < 100; ++attempt) {
            auto candidate = base / ("evenflow-test-" + std::to_string(random()));
            if (std::filesystem::create_directory(candidate)) {
                path_ = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("could not make a temporary folder");
    }
    ~TempFolder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    TempFolder(TempFolder&&) = delete;
    TempFolder& operator=(TempFolder&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    // Writes `bytes` to a file of that name in the folder and returns its path.
    std::filesystem::path write(const std::string& name, std::span<const std::uint8_t> bytes) const
    {
        auto file = path_ / name;
        write_file(file, bytes);
        return file;
    }

private:
    std::filesystem::path path_;
};

} // namespace evenflow::test
