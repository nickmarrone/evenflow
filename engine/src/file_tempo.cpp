// SPDX-License-Identifier: AGPL-3.0-or-later

// Tempo metadata (AUD-20), read from the published layouts of each format
// without decoding any audio:
//   WAV   RIFF chunks (id, 32-bit little-endian size, body, pad to even). The
//         "acid" chunk is 24 bytes: flags, root note (16 bits), 16 bits and a
//         32-bit float not used here, beat count, meter (denominator,
//         numerator, 16 bits each), tempo (float). Flag bit 0 marks a
//         one-shot, which has no tempo. An "id3 " chunk holds an ID3v2 tag.
//   AIFF  the same walk with big-endian sizes; an "ID3 " chunk holds a tag.
//   MP3   an ID3v2 tag at the start: a 10-byte header (identifier, version,
//         flags, 28-bit syncsafe size) and frames; the frame TBPM (TBP in
//         version 2.2) is text: an encoding byte, then the digits.
//   FLAC  after "fLaC", metadata blocks (type and last-block flag in a byte,
//         24-bit big-endian length); type 4 is a Vorbis comment block.
//   Ogg   pages ("OggS", a 27-byte header, a table of segment lengths, the
//         segments); the second packet of a Vorbis stream starts 0x03,
//         "vorbis" and holds the Vorbis comments.
//   Vorbis comments: a 32-bit length and vendor text, a count, then for each
//         a length and "KEY=value" text, all little-endian; keys compare
//         without regard to case.

#include <evenflow/engine/file_tempo.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/musical_time.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace evenflow::engine {
namespace {

// The most of a metadata block read into memory; pictures make some far
// larger, and a tempo is never in one.
constexpr std::uint64_t max_block = 4u * 1024u * 1024u;

class Source {
public:
    explicit Source(const std::filesystem::path& path) : in_(path, std::ios::binary)
    {
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        ok_ = in_.is_open() && !error;
        size_ = ok_ ? size : 0;
    }

    [[nodiscard]] bool ok() const noexcept { return ok_; }
    [[nodiscard]] std::uint64_t size() const noexcept { return size_; }

    // `count` bytes at `offset`, or false if the file does not hold them.
    bool read(std::uint64_t offset, void* out, std::size_t count)
    {
        if (!ok_ || offset > size_ || size_ - offset < count) {
            return false;
        }
        in_.clear();
        in_.seekg(static_cast<std::streamoff>(offset));
        in_.read(static_cast<char*>(out), static_cast<std::streamsize>(count));
        return static_cast<std::size_t>(in_.gcount()) == count;
    }

    bool read(std::uint64_t offset, std::vector<std::uint8_t>& out, std::uint64_t count)
    {
        if (count > max_block) {
            return false;
        }
        out.resize(static_cast<std::size_t>(count));
        return read(offset, out.data(), out.size());
    }

private:
    std::ifstream in_;
    std::uint64_t size_ = 0;
    bool ok_ = false;
};

std::uint32_t le16(const std::uint8_t* b) noexcept
{
    return std::uint32_t{b[0]} | (std::uint32_t{b[1]} << 8);
}
std::uint32_t le32(const std::uint8_t* b) noexcept
{
    return le16(b) | (le16(b + 2) << 16);
}
std::uint32_t be32(const std::uint8_t* b) noexcept
{
    return (std::uint32_t{b[0]} << 24) | (std::uint32_t{b[1]} << 16) | (std::uint32_t{b[2]} << 8)
           | std::uint32_t{b[3]};
}
std::uint32_t syncsafe(const std::uint8_t* b) noexcept
{
    return ((std::uint32_t{b[0]} & 0x7fu) << 21) | ((std::uint32_t{b[1]} & 0x7fu) << 14)
           | ((std::uint32_t{b[2]} & 0x7fu) << 7) | (std::uint32_t{b[3]} & 0x7fu);
}

bool tag_is(const std::uint8_t* b, std::string_view tag) noexcept
{
    return std::equal(tag.begin(), tag.end(), b,
                      [](char c, std::uint8_t byte) { return static_cast<std::uint8_t>(c) == byte; });
}

// The number at the start of `text` (digits, optionally a '.' or ',' and more
// digits), after any characters that are not printable ASCII (byte order
// marks, the zero bytes of UTF-16) and spaces are dropped. Parsed by hand so
// that the locale never matters.
std::optional<double> parse_number(std::span<const std::uint8_t> text)
{
    std::string clean;
    for (const std::uint8_t c : text) {
        if (c > 0x20 && c < 0x7f) {
            clean.push_back(static_cast<char>(c));
        }
    }
    double whole = 0.0;
    double scale = 0.1;
    bool digits = false;
    bool fraction = false;
    for (const char c : clean) {
        if (c >= '0' && c <= '9') {
            digits = true;
            if (fraction) {
                whole += (c - '0') * scale;
                scale /= 10.0;
            } else {
                whole = whole * 10.0 + (c - '0');
            }
        } else if ((c == '.' || c == ',') && !fraction && digits) {
            fraction = true;
        } else {
            break;
        }
    }
    if (!digits) {
        return std::nullopt;
    }
    return whole;
}

bool plausible(double bpm) noexcept
{
    return bpm >= Tempo::min_hundredths_of_bpm / 100.0 && bpm <= Tempo::max_hundredths_of_bpm / 100.0;
}

void keep_bpm(FileTempo& found, std::optional<double> bpm)
{
    if (!found.bpm && bpm && plausible(*bpm)) {
        found.bpm = bpm;
    }
}

// An ID3v2 tag of `length` bytes at `offset`: its BPM frame.
std::optional<double> id3_tempo(Source& source, std::uint64_t offset, std::uint64_t length)
{
    std::array<std::uint8_t, 10> header{};
    if (length < header.size() || !source.read(offset, header.data(), header.size())
        || !tag_is(header.data(), "ID3")) {
        return std::nullopt;
    }
    const std::uint32_t major = header[3];
    if (major < 2 || major > 4) {
        return std::nullopt;
    }
    std::uint64_t at = offset + header.size();
    const std::uint64_t end =
        std::min<std::uint64_t>(offset + header.size() + syncsafe(&header[6]), offset + length);
    if ((header[5] & 0x40u) != 0) { // an extended header, which is skipped
        std::array<std::uint8_t, 4> size{};
        if (major == 2 || !source.read(at, size.data(), size.size())) {
            return std::nullopt;
        }
        at += major == 4 ? syncsafe(size.data()) : std::uint64_t{be32(size.data())} + 4;
    }
    const std::size_t frame_header = major == 2 ? 6 : 10;
    const std::string_view wanted = major == 2 ? "TBP" : "TBPM";
    while (at + frame_header <= end) {
        std::array<std::uint8_t, 10> frame{};
        if (!source.read(at, frame.data(), frame_header) || frame[0] == 0) {
            return std::nullopt; // padding, or the end of the file
        }
        std::uint64_t size = 0;
        if (major == 2) {
            size = (std::uint64_t{frame[3]} << 16) | (std::uint64_t{frame[4]} << 8) | frame[5];
        } else if (major == 3) {
            size = be32(&frame[4]);
        } else {
            size = syncsafe(&frame[4]);
        }
        at += frame_header;
        if (size > end - at) {
            return std::nullopt;
        }
        if (tag_is(frame.data(), wanted)) {
            std::vector<std::uint8_t> body;
            if (size < 2 || !source.read(at, body, std::min<std::uint64_t>(size, 64))) {
                return std::nullopt;
            }
            return parse_number(std::span(body).subspan(1)); // after the encoding byte
        }
        at += size;
    }
    return std::nullopt;
}

// Vorbis comments in `bytes`: the BPM comment.
std::optional<double> vorbis_tempo(std::span<const std::uint8_t> bytes)
{
    std::size_t at = 0;
    const auto u32 = [&](std::uint32_t& out) {
        if (bytes.size() - at < 4) {
            return false;
        }
        out = le32(bytes.data() + at);
        at += 4;
        return true;
    };
    std::uint32_t vendor = 0;
    std::uint32_t count = 0;
    if (!u32(vendor) || bytes.size() - at < vendor) {
        return std::nullopt;
    }
    at += vendor;
    if (!u32(count)) {
        return std::nullopt;
    }
    for (std::uint32_t n = 0; n < count; ++n) {
        std::uint32_t length = 0;
        if (!u32(length) || bytes.size() - at < length) {
            return std::nullopt;
        }
        const std::string_view comment(reinterpret_cast<const char*>(bytes.data() + at), length);
        at += length;
        constexpr std::string_view key = "BPM=";
        if (comment.size() > key.size()
            && std::equal(key.begin(), key.end(), comment.begin(), [](char a, char b) {
                   const auto upper = [](char c) { return c >= 'a' && c <= 'z' ? c - 32 : c; };
                   return upper(a) == upper(b);
               })) {
            const auto value = comment.substr(key.size());
            return parse_number(std::span(reinterpret_cast<const std::uint8_t*>(value.data()),
                                          value.size()));
        }
    }
    return std::nullopt;
}

// Walks the chunks of a RIFF or IFF file after its 12-byte header.
template <typename OnChunk>
void walk_chunks(Source& source, bool big_endian, OnChunk&& on_chunk)
{
    std::uint64_t at = 12;
    std::array<std::uint8_t, 8> header{};
    while (source.read(at, header.data(), header.size())) {
        const std::uint64_t size = big_endian ? be32(&header[4]) : le32(&header[4]);
        const std::uint64_t body = at + 8;
        if (size > source.size() - body) {
            return; // cut short
        }
        if (!on_chunk(std::string_view(reinterpret_cast<const char*>(header.data()), 4), body, size)) {
            return;
        }
        at = body + size + (size & 1u);
    }
}

FileTempo wav_tempo(Source& source)
{
    FileTempo found;
    walk_chunks(source, false, [&](std::string_view id, std::uint64_t body, std::uint64_t size) {
        if (id == "acid" && size >= 24) {
            std::array<std::uint8_t, 24> acid{};
            if (source.read(body, acid.data(), acid.size()) && (le32(&acid[0]) & 1u) == 0) {
                const auto tempo = std::bit_cast<float>(le32(&acid[20]));
                const auto beats = le32(&acid[12]);
                keep_bpm(found, static_cast<double>(tempo));
                if (!found.beats && beats > 0) {
                    found.beats = static_cast<double>(beats);
                }
            }
        } else if (id == "id3 " || id == "ID3 ") {
            keep_bpm(found, id3_tempo(source, body, size));
        }
        return true;
    });
    return found;
}

FileTempo aiff_tempo(Source& source)
{
    FileTempo found;
    walk_chunks(source, true, [&](std::string_view id, std::uint64_t body, std::uint64_t size) {
        if (id == "ID3 " || id == "id3 ") {
            keep_bpm(found, id3_tempo(source, body, size));
        }
        return true;
    });
    return found;
}

std::optional<double> flac_tempo(Source& source)
{
    std::uint64_t at = 4;
    for (;;) {
        std::array<std::uint8_t, 4> header{};
        if (!source.read(at, header.data(), header.size())) {
            return std::nullopt;
        }
        const std::uint64_t size = (std::uint64_t{header[1]} << 16) | (std::uint64_t{header[2]} << 8)
                                   | header[3];
        at += header.size();
        if (size > source.size() - at) {
            return std::nullopt;
        }
        if ((header[0] & 0x7fu) == 4) {
            std::vector<std::uint8_t> body;
            return source.read(at, body, size) ? vorbis_tempo(body) : std::nullopt;
        }
        if ((header[0] & 0x80u) != 0) {
            return std::nullopt;
        }
        at += size;
    }
}

std::optional<double> ogg_tempo(Source& source)
{
    // Packets of the stream are made of the pages' segments; the second is
    // the comment header.
    std::vector<std::uint8_t> packet;
    int finished = 0;
    std::uint64_t at = 0;
    for (int pages = 0; pages < 64; ++pages) {
        std::array<std::uint8_t, 27> header{};
        if (!source.read(at, header.data(), header.size()) || !tag_is(header.data(), "OggS")) {
            return std::nullopt;
        }
        std::vector<std::uint8_t> lacing(header[26]);
        if (!source.read(at + header.size(), lacing.data(), lacing.size())) {
            return std::nullopt;
        }
        at += header.size() + lacing.size();
        for (const std::uint8_t length : lacing) {
            if (finished == 1) {
                const std::size_t old = packet.size();
                if (old + length > max_block) {
                    return std::nullopt;
                }
                packet.resize(old + length);
                if (!source.read(at, packet.data() + old, length)) {
                    return std::nullopt;
                }
            }
            at += length;
            if (length < 255) {
                ++finished;
                if (finished == 2) {
                    if (packet.size() < 7 || packet[0] != 3 || !tag_is(packet.data() + 1, "vorbis")) {
                        return std::nullopt;
                    }
                    return vorbis_tempo(std::span(packet).subspan(7));
                }
            }
        }
    }
    return std::nullopt;
}

FileTempo read_tempo(const std::filesystem::path& file)
{
    Source source(file);
    std::array<std::uint8_t, 12> head{};
    if (!source.ok() || !source.read(0, head.data(), head.size())) {
        return {};
    }
    FileTempo found;
    switch (detect_audio_file_kind(head).value_or(AudioFileKind::wav)) {
    case AudioFileKind::wav:
        return tag_is(head.data(), "RIFF") ? wav_tempo(source) : FileTempo{};
    case AudioFileKind::aiff:
        return aiff_tempo(source);
    case AudioFileKind::flac:
        keep_bpm(found, flac_tempo(source));
        break;
    case AudioFileKind::ogg_vorbis:
        keep_bpm(found, ogg_tempo(source));
        break;
    case AudioFileKind::mp3:
        keep_bpm(found, id3_tempo(source, 0, source.size()));
        break;
    }
    return found;
}

} // namespace

FileTempo read_file_tempo(const std::filesystem::path& file) noexcept
{
    try {
        return read_tempo(file);
    } catch (...) {
        return {};
    }
}

} // namespace evenflow::engine
