// SPDX-License-Identifier: AGPL-3.0-or-later

// Reading WAV files: a RIFF container ("RIFF", size, "WAVE") holding chunks,
// each a four-character id, a 32-bit little-endian size and a body padded to
// an even length. The "fmt " chunk describes the samples; the "data" chunk
// holds them, frame after frame, channels interleaved, little-endian.

#include <evenflow/engine/audio_file.hpp>

#include "audio_file_internal.hpp"
#include "wav_head.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <span>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace evenflow::engine {
namespace {

using detail::fail;
using detail::tag_is;

std::uint32_t u16_at(const std::uint8_t* bytes) noexcept
{
    return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8);
}

std::uint32_t u32_at(const std::uint8_t* bytes) noexcept
{
    return u16_at(bytes) | (u16_at(bytes + 2) << 16);
}

enum class Encoding : std::uint8_t { integer, floating_point };

struct SampleFormat {
    Encoding encoding = Encoding::integer;
    std::uint32_t channels = 0;
    std::uint32_t sample_rate = 0;
    std::uint32_t container_bytes = 0; // bytes per sample
};

constexpr std::uint32_t format_pcm = 0x0001;
constexpr std::uint32_t format_float = 0x0003;
constexpr std::uint32_t format_extensible = 0xfffe;

// The sub-format GUID of the extensible layout is the format code followed by
// these fixed bytes.
constexpr std::array<std::uint8_t, 14> guid_tail{0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
                                                 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71};

SampleFormat parse_format(const std::filesystem::path& path, const std::vector<std::uint8_t>& body)
{
    if (body.size() < 16) {
        fail(path, "is damaged: its format chunk is too short.");
    }
    std::uint32_t code = u16_at(&body[0]);
    SampleFormat format;
    format.channels = u16_at(&body[2]);
    format.sample_rate = u32_at(&body[4]);
    const std::uint32_t block_align = u16_at(&body[12]);
    const std::uint32_t bits_per_sample = u16_at(&body[14]);

    if (code == format_extensible) {
        if (body.size() < 40 || u16_at(&body[16]) < 22
            || !std::equal(guid_tail.begin(), guid_tail.end(), body.begin() + 26)) {
            fail(path, "uses an encoding Evenflow cannot read.");
        }
        code = u16_at(&body[24]);
    }
    if (code == format_pcm) {
        format.encoding = Encoding::integer;
    } else if (code == format_float) {
        format.encoding = Encoding::floating_point;
    } else {
        fail(path, "uses a compressed encoding (format " + std::to_string(code)
                       + "), which Evenflow cannot read.");
    }

    if (format.channels == 0) {
        fail(path, "has no channels.");
    }
    if (format.channels > 2) {
        detail::fail_too_many_channels(path, format.channels);
    }
    if (format.sample_rate == 0) {
        fail(path, "is damaged: its sample rate is 0.");
    }
    // Samples are left-justified in containers of whole bytes; the container
    // size, not the number of bits in use, sets the scale.
    if (block_align == 0 || block_align % format.channels != 0) {
        fail(path, "is damaged: its frame size does not match its channels.");
    }
    format.container_bytes = block_align / format.channels;
    const bool supported =
        format.encoding == Encoding::integer
            ? format.container_bytes >= 1 && format.container_bytes <= 4
            : format.container_bytes == 4 || format.container_bytes == 8;
    if (!supported || bits_per_sample > format.container_bytes * 8 || bits_per_sample == 0) {
        fail(path, "uses " + std::to_string(bits_per_sample)
                       + "-bit samples, which Evenflow cannot read.");
    }
    return format;
}

// One sample from its little-endian bytes.
float decode(const std::uint8_t* bytes, const SampleFormat& format) noexcept
{
    if (format.encoding == Encoding::floating_point) {
        if (format.container_bytes == 4) {
            return detail::finite_sample(static_cast<double>(std::bit_cast<float>(u32_at(bytes))));
        }
        const std::uint64_t bits =
            std::uint64_t{u32_at(bytes)} | (std::uint64_t{u32_at(bytes + 4)} << 32);
        return detail::finite_sample(std::bit_cast<double>(bits));
    }
    switch (format.container_bytes) {
    case 1:
        // 8-bit samples are unsigned, centred on 128.
        return static_cast<float>(static_cast<int>(bytes[0]) - 128) / 128.0f;
    case 2:
        return static_cast<float>(static_cast<std::int16_t>(u16_at(bytes))) / 32768.0f;
    case 3: {
        // Sign-extend by placing the 24 bits at the top of 32.
        const auto value = static_cast<std::int32_t>((std::uint32_t{bytes[0]} << 8)
                                                     | (std::uint32_t{bytes[1]} << 16)
                                                     | (std::uint32_t{bytes[2]} << 24));
        return static_cast<float>(value / 256) / 8388608.0f;
    }
    default:
        return static_cast<float>(static_cast<double>(static_cast<std::int32_t>(u32_at(bytes)))
                                  / 2147483648.0);
    }
}

class WavReader {
public:
    explicit WavReader(const std::filesystem::path& path) : path_(path), in_(path, std::ios::binary)
    {
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        if (!in_ || error) {
            fail(path_, "could not be opened.");
        }
        file_size_ = size;
    }

    AudioData read()
    {
        std::array<std::uint8_t, 12> header{};
        if (!read_exactly(header.data(), header.size()) || !(tag_is(&header[0], "RIFF") || tag_is(&header[0], "RF64"))
            || !tag_is(&header[8], "WAVE")) {
            fail(path_, "is not a WAV file.");
        }

        std::vector<std::uint8_t> format_body;
        bool have_format = false;
        SampleFormat format;
        // In an RF64 file (EBU Tech 3306) the sizes that 32 bits do not hold are in a chunk of
        // their own, and the others are all ones.
        std::uint64_t large_data = 0xFFFF'FFFF;
        for (;;) {
            std::array<std::uint8_t, 8> chunk{};
            if (!read_exactly(chunk.data(), chunk.size())) {
                fail(path_,
                     have_format ? "has no samples." : "is damaged: it has no format chunk.");
            }
            const std::uint32_t size = u32_at(&chunk[4]);
            if (tag_is(&chunk[0], "fmt ")) {
                // Only the first 40 bytes mean anything to us.
                format_body.resize(std::min<std::uint32_t>(size, 40));
                if (!read_exactly(format_body.data(), format_body.size())) {
                    fail(path_, "is damaged: its format chunk is cut short.");
                }
                skip(std::uint64_t{size} - format_body.size() + (size & 1u));
                format = parse_format(path_, format_body);
                have_format = true;
            } else if (tag_is(&chunk[0], "ds64") && tag_is(&header[0], "RF64") && size >= 16) {
                std::array<std::uint8_t, 16> sizes{};
                if (!read_exactly(sizes.data(), sizes.size())) {
                    fail(path_, "is damaged: its sizes are cut short.");
                }
                large_data = std::uint64_t{u32_at(&sizes[8])}
                             | (std::uint64_t{u32_at(&sizes[12])} << 32);
                skip(std::uint64_t{size} - sizes.size() + (size & 1u));
            } else if (tag_is(&chunk[0], "data")) {
                if (!have_format) {
                    fail(path_, "is damaged: its samples come before their format.");
                }
                return read_samples(format, size == 0xFFFF'FFFF ? large_data : size);
            } else {
                skip(std::uint64_t{size} + (size & 1u));
            }
        }
    }

private:
    bool read_exactly(std::uint8_t* bytes, std::size_t count)
    {
        in_.read(reinterpret_cast<char*>(bytes), static_cast<std::streamsize>(count));
        const auto got = static_cast<std::size_t>(in_.gcount());
        position_ += got;
        return got == count;
    }

    void skip(std::uint64_t count)
    {
        in_.seekg(static_cast<std::streamoff>(count), std::ios::cur);
        position_ += count;
    }

    AudioData read_samples(const SampleFormat& format, std::uint64_t declared_size)
    {
        // A file cut short (an interrupted recording) keeps its whole frames.
        const std::uint64_t remaining = file_size_ > position_ ? file_size_ - position_ : 0;
        const std::uint64_t bytes = std::min<std::uint64_t>(declared_size, remaining);
        const std::uint32_t frame_bytes = format.container_bytes * format.channels;
        const auto frames = static_cast<std::size_t>(bytes / frame_bytes);

        std::vector<std::vector<float>> channels;
        try {
            channels.assign(format.channels, std::vector<float>(frames));
        } catch (const std::bad_alloc&) {
            fail(path_, "is too long to load into memory.");
        }

        constexpr std::size_t frames_per_read = 4096;
        std::vector<std::uint8_t> buffer(frames_per_read * frame_bytes);
        for (std::size_t done = 0; done < frames;) {
            const std::size_t count = std::min(frames_per_read, frames - done);
            if (!read_exactly(buffer.data(), count * frame_bytes)) {
                fail(path_, "could not be read to the end.");
            }
            const std::uint8_t* sample = buffer.data();
            for (std::size_t n = 0; n < count; ++n) {
                for (auto& channel : channels) {
                    channel[done + n] = decode(sample, format);
                    sample += format.container_bytes;
                }
            }
            done += count;
        }
        return AudioData(format.sample_rate, std::move(channels));
    }

    const std::filesystem::path& path_;
    std::ifstream in_;
    std::uint64_t file_size_ = 0;
    std::uint64_t position_ = 0;
};

} // namespace

AudioData read_audio_file(const std::filesystem::path& path)
{
    std::array<std::uint8_t, 12> head{};
    std::size_t got = 0;
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            fail(path, "could not be opened.");
        }
        in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
        got = static_cast<std::size_t>(in.gcount());
    }
    const auto kind = detect_audio_file_kind(std::span(head).first(got));
    if (!kind) {
        fail(path, "is not an audio file Evenflow can read (WAV, AIFF, FLAC, Ogg Vorbis or MP3).");
    }
    if (*kind == AudioFileKind::wav) {
        return WavReader(path).read();
    }
    return detail::decode_bytes(path, *kind, detail::read_whole_file(path));
}

void write_audio_file(const std::filesystem::path& path, const AudioData& audio)
{
    const auto channels = static_cast<std::uint32_t>(audio.channel_count());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const std::string head =
        wav_head({.sample_rate = audio.sample_rate(), .channels = channels}, audio.frames(),
                 0xFFFF'FFFFULL);
    out.write(head.data(), static_cast<std::streamsize>(head.size()));
    constexpr std::size_t at_once = 65'536;
    std::vector<char> bytes;
    for (std::size_t done = 0; done < audio.frames() && out;) {
        const std::size_t count = std::min(at_once, audio.frames() - done);
        bytes.clear();
        for (std::size_t n = done; n < done + count; ++n) {
            for (std::uint32_t channel = 0; channel < channels; ++channel) {
                const auto bits = std::bit_cast<std::uint32_t>(audio.channel(channel)[n]);
                for (int shift = 0; shift < 32; shift += 8) {
                    bytes.push_back(static_cast<char>(bits >> shift & 0xFFU));
                }
            }
        }
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        done += count;
    }
    out.close();
    if (!out) {
        std::error_code trouble;
        std::filesystem::remove(path, trouble);
        throw std::runtime_error("The file \"" + utf8(path.filename())
                                 + "\" could not be written.");
    }
}

} // namespace evenflow::engine
