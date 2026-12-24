// SPDX-License-Identifier: AGPL-3.0-or-later

#include "png_writer.hpp"

#include "../support/processes.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace evenflow::test::ui {

namespace {

using Bytes = std::vector<std::uint8_t>;

void append_big_endian(Bytes& to, std::uint32_t value)
{
    for (const unsigned int shift : {24U, 16U, 8U, 0U}) {
        to.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

std::uint32_t crc32(const std::uint8_t* from, std::size_t size)
{
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t n = 0; n < size; ++n) {
        crc ^= from[n];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1U) ^ ((crc & 1U) != 0 ? 0xedb88320U : 0U);
        }
    }
    return ~crc;
}

void append_chunk(Bytes& to, std::string_view type, const Bytes& data)
{
    append_big_endian(to, static_cast<std::uint32_t>(data.size()));
    const std::size_t checked = to.size();
    to.insert(to.end(), type.begin(), type.end());
    to.insert(to.end(), data.begin(), data.end());
    append_big_endian(to, crc32(to.data() + checked, to.size() - checked));
}

// A zlib stream of stored blocks.
Bytes stored(const Bytes& data)
{
    constexpr std::size_t largest = 65'535;
    Bytes stream{0x78, 0x01};
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (std::size_t at = 0; at < data.size(); at += largest) {
        const std::size_t size = std::min(largest, data.size() - at);
        stream.push_back(at + size == data.size() ? 1 : 0);
        const auto length = static_cast<std::uint16_t>(size);
        for (const unsigned int part : {static_cast<unsigned int>(length), ~unsigned{length}}) {
            stream.push_back(static_cast<std::uint8_t>(part));
            stream.push_back(static_cast<std::uint8_t>(part >> 8U));
        }
        for (std::size_t n = at; n < at + size; ++n) {
            stream.push_back(data[n]);
            a = (a + data[n]) % 65'521;
            b = (b + a) % 65'521;
        }
    }
    append_big_endian(stream, (b << 16U) | a);
    return stream;
}

} // namespace

void write_png(const std::filesystem::path& file, int width, int height, const Bytes& rgb)
{
    Bytes header;
    append_big_endian(header, static_cast<std::uint32_t>(width));
    append_big_endian(header, static_cast<std::uint32_t>(height));
    const Bytes format{8, 2, 0, 0, 0}; // 8-bit RGB
    header.insert(header.end(), format.begin(), format.end());
    const std::size_t row = static_cast<std::size_t>(width) * 3;
    Bytes rows;
    rows.reserve(rgb.size() + static_cast<std::size_t>(height));
    for (std::size_t y = 0; y < static_cast<std::size_t>(height); ++y) {
        rows.push_back(0); // no filter
        rows.insert(rows.end(), rgb.begin() + static_cast<std::ptrdiff_t>(y * row),
                    rgb.begin() + static_cast<std::ptrdiff_t>((y + 1) * row));
    }
    Bytes png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    append_chunk(png, "IHDR", header);
    append_chunk(png, "IDAT", stored(rows));
    append_chunk(png, "IEND", {});

    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path());
    }
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    if (!out) {
        throw support::HarnessError("cannot write " + file.string());
    }
}

} // namespace evenflow::test::ui
