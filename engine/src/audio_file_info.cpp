// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/audio_file_info.hpp>

#include <evenflow/engine/sound_source.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <string_view>
#include <vector>

namespace evenflow::engine {
namespace {

using Bytes = std::vector<std::uint8_t>;

class Reader {
public:
    explicit Reader(const std::filesystem::path& file) : in_(file, std::ios::binary)
    {
        if (in_) {
            in_.seekg(0, std::ios::end);
            size_ = static_cast<std::uint64_t>(std::max<std::streamoff>(in_.tellg(), 0));
        }
    }
    [[nodiscard]] std::uint64_t size() const noexcept { return size_; }
    // As much as there is of it.
    [[nodiscard]] Bytes at(std::uint64_t from, std::size_t count)
    {
        if (from >= size_) {
            return {};
        }
        Bytes bytes(static_cast<std::size_t>(std::min<std::uint64_t>(count, size_ - from)));
        in_.clear();
        in_.seekg(static_cast<std::streamoff>(from));
        in_.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        bytes.resize(static_cast<std::size_t>(std::max<std::streamsize>(in_.gcount(), 0)));
        return bytes;
    }

private:
    std::ifstream in_;
    std::uint64_t size_ = 0;
};

std::uint64_t big(const Bytes& bytes, std::size_t at, std::size_t count)
{
    std::uint64_t value = 0;
    for (std::size_t n = 0; n < count; ++n) {
        value = value << 8 | bytes.at(at + n);
    }
    return value;
}

std::uint64_t little(const Bytes& bytes, std::size_t at, std::size_t count)
{
    std::uint64_t value = 0;
    for (std::size_t n = count; n > 0; --n) {
        value = value << 8 | bytes.at(at + n - 1);
    }
    return value;
}

bool has(const Bytes& bytes, std::size_t at, std::string_view tag)
{
    return at + tag.size() <= bytes.size()
           && std::memcmp(bytes.data() + at, tag.data(), tag.size()) == 0;
}

std::optional<AudioFileInfo> read_aiff(Reader& file)
{
    std::uint64_t at = 12;
    while (at + 8 <= file.size()) {
        const Bytes head = file.at(at, 8 + 18);
        const std::uint64_t length = big(head, 4, 4);
        if (has(head, 0, "COMM") && head.size() >= 26) {
            // The rate is an 80-bit number: its exponent, and 64 bits from the highest on.
            const auto exponent = static_cast<int>(big(head, 16, 2) & 0x7fffU);
            const double rate =
                std::ldexp(static_cast<double>(big(head, 18, 8)), exponent - 16383 - 63);
            if (!(rate >= 1.0 && rate < 4.0e9)) {
                return std::nullopt;
            }
            return AudioFileInfo{.kind = AudioFileKind::aiff,
                                 .sample_rate = static_cast<std::uint32_t>(std::lround(rate)),
                                 .channels = static_cast<std::uint32_t>(big(head, 8, 2)),
                                 .frames = big(head, 10, 4)};
        }
        at += 8 + length + length % 2;
    }
    return std::nullopt;
}

// How long the tag is that can stand before anything else.
std::uint64_t id3_length(const Bytes& head)
{
    if (!has(head, 0, "ID3") || head.size() < 10) {
        return 0;
    }
    std::uint64_t length = 0;
    for (std::size_t n = 6; n < 10; ++n) {
        length = length << 7 | (head[n] & 0x7fU);
    }
    return length + 10 + ((head[5] & 0x10U) != 0 ? 10 : 0);
}

std::optional<AudioFileInfo> read_flac(Reader& file)
{
    const std::uint64_t from = id3_length(file.at(0, 10));
    const Bytes head = file.at(from, 42);
    if (!has(head, 0, "fLaC") || head.size() < 42) {
        return std::nullopt;
    }
    const std::uint64_t packed = big(head, 18, 8);
    return AudioFileInfo{.kind = AudioFileKind::flac,
                         .sample_rate = static_cast<std::uint32_t>(packed >> 44),
                         .channels = static_cast<std::uint32_t>(packed >> 41 & 7U) + 1,
                         .frames = packed & 0xfffffffffULL};
}

std::optional<AudioFileInfo> read_vorbis(Reader& file)
{
    const Bytes head = file.at(0, 512);
    if (head.size() < 28) {
        return std::nullopt;
    }
    const std::size_t packet = 27 + std::size_t{head[26]};
    if (!has(head, packet, "\x01vorbis") || head.size() < packet + 16) {
        return std::nullopt;
    }
    AudioFileInfo info{.kind = AudioFileKind::ogg_vorbis,
                       .sample_rate = static_cast<std::uint32_t>(little(head, packet + 12, 4)),
                       .channels = head[packet + 11]};
    // The last page says how many frames there are up to its end. A page is 65 307 bytes at most.
    constexpr std::size_t far = 65'536;
    const Bytes end = file.at(file.size() > far ? file.size() - far : 0, far);
    for (std::size_t n = end.size() >= 14 ? end.size() - 14 + 1 : 0; n > 0; --n) {
        if (has(end, n - 1, "OggS")) {
            const std::uint64_t frames = little(end, n - 1 + 6, 8);
            if (frames != ~std::uint64_t{0}) {
                info.frames = frames;
                break;
            }
        }
    }
    return info;
}

struct Mp3Frame {
    bool version_1 = false;
    std::uint32_t kbits = 0;
    std::uint32_t rate = 0;
    std::uint32_t channels = 0;
    std::uint32_t frames = 0;
    std::uint32_t bytes = 0;
};
std::optional<Mp3Frame> mp3_frame(const Bytes& bytes, std::size_t at)
{
    if (at + 4 > bytes.size() || bytes[at] != 0xff || (bytes[at + 1] & 0xe0U) != 0xe0U) {
        return std::nullopt;
    }
    const unsigned version = bytes[at + 1] >> 3 & 3U; // 0: 2.5, 2: 2, 3: 1
    const unsigned layer = bytes[at + 1] >> 1 & 3U;   // 1: III
    const unsigned rate = bytes[at + 2] >> 4;
    const unsigned speed = bytes[at + 2] >> 2 & 3U;
    if (version == 1 || layer != 1 || rate == 0 || rate == 15 || speed == 3) {
        return std::nullopt;
    }
    constexpr std::array<std::uint32_t, 15> first{0,  32,  40,  48,  56,  64,  80, 96,
                                                  112, 128, 160, 192, 224, 256, 320};
    constexpr std::array<std::uint32_t, 15> later{0,  8,  16, 24,  32,  40,  48, 56,
                                                  64, 80, 96, 112, 128, 144, 160};
    constexpr std::array<std::uint32_t, 3> speeds{44'100, 48'000, 32'000};
    Mp3Frame frame;
    frame.version_1 = version == 3;
    frame.kbits = frame.version_1 ? first[rate] : later[rate];
    frame.rate = speeds[speed] / (version == 3 ? 1U : version == 2 ? 2U : 4U);
    frame.channels = bytes[at + 3] >> 6 == 3 ? 1 : 2;
    frame.frames = frame.version_1 ? 1152 : 576;
    frame.bytes = frame.frames / 8 * frame.kbits * 1000 / frame.rate + (bytes[at + 2] >> 1 & 1U);
    return frame;
}

std::optional<AudioFileInfo> read_mp3(Reader& file)
{
    const std::uint64_t from = id3_length(file.at(0, 10));
    const Bytes bytes = file.at(from, 16'384);
    for (std::size_t at = 0; at + 4 < bytes.size(); ++at) {
        const auto frame = mp3_frame(bytes, at);
        // Another has to follow, or this is but bytes that look like one.
        if (!frame || (at + frame->bytes + 4 <= bytes.size() && !mp3_frame(bytes, at + frame->bytes))) {
            continue;
        }
        AudioFileInfo info{.kind = AudioFileKind::mp3,
                           .sample_rate = frame->rate,
                           .channels = frame->channels};
        const std::size_t side = frame->version_1 ? (frame->channels == 1 ? 17U : 32U)
                                                  : (frame->channels == 1 ? 9U : 17U);
        const std::size_t tag = at + 4 + side;
        if ((has(bytes, tag, "Xing") || has(bytes, tag, "Info")) && tag + 12 <= bytes.size()
            && (bytes[tag + 7] & 1U) != 0) {
            info.frames = big(bytes, tag + 8, 4) * frame->frames;
        } else if (has(bytes, at + 36, "VBRI") && at + 54 <= bytes.size()) {
            info.frames = big(bytes, at + 50, 4) * frame->frames;
        } else {
            info.frames = (file.size() - from - at) * 8 / (std::uint64_t{frame->kbits} * 1000)
                              * frame->rate
                          + (file.size() - from - at) * 8 % (std::uint64_t{frame->kbits} * 1000)
                                * frame->rate / (std::uint64_t{frame->kbits} * 1000);
        }
        return info;
    }
    return std::nullopt;
}

std::optional<AudioFileInfo> read_info(const std::filesystem::path& path)
{
    Reader file(path);
    const auto kind = detect_audio_file_kind(file.at(0, 12));
    if (!kind) {
        return std::nullopt;
    }
    switch (*kind) {
    case AudioFileKind::wav: {
        const auto source = open_wav(path);
        return AudioFileInfo{.kind = *kind,
                             .sample_rate = source->sample_rate(),
                             .channels = static_cast<std::uint32_t>(source->channel_count()),
                             .frames = source->frames()};
    }
    case AudioFileKind::aiff: return read_aiff(file);
    case AudioFileKind::flac: return read_flac(file);
    case AudioFileKind::ogg_vorbis: return read_vorbis(file);
    case AudioFileKind::mp3: return read_mp3(file);
    }
    return std::nullopt;
}

} // namespace

std::optional<AudioFileInfo> read_audio_file_info(const std::filesystem::path& file) noexcept
{
    try {
        const auto info = read_info(file);
        return info && info->sample_rate > 0 && info->channels >= 1 && info->channels <= 2
                   ? info
                   : std::nullopt;
    } catch (const std::exception&) {
        return std::nullopt; // it cannot be read, or its head is damaged
    }
}

std::string quick_content_id(const std::filesystem::path& path) noexcept
{
    try {
        Reader file(path);
        if (file.size() == 0) {
            return {};
        }
        constexpr std::size_t part = 65'536;
        std::uint64_t hash = 0xcbf29ce484222325ULL; // FNV-1a
        const auto add = [&hash](const Bytes& bytes) {
            for (const std::uint8_t byte : bytes) {
                hash = (hash ^ byte) * 0x100000001b3ULL;
            }
        };
        const Bytes head = file.at(0, part);
        if (head.empty()) {
            return {};
        }
        add(head);
        if (file.size() > part) {
            add(file.at(std::max<std::uint64_t>(part, file.size() - part), part));
        }
        char text[40];
        (void)std::snprintf(text, sizeof text, "%llx-%016llx",
                            static_cast<unsigned long long>(file.size()),
                            static_cast<unsigned long long>(hash));
        return text;
    } catch (const std::exception&) {
        return {};
    }
}

} // namespace evenflow::engine
