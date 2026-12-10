// SPDX-License-Identifier: AGPL-3.0-or-later

// Decoding FLAC (dr_flac), MP3 (dr_mp3) and Ogg Vorbis (stb_vorbis) from a
// file held in memory (AUD-1, ADR 0012), and telling the formats apart.

#include "audio_file_internal.hpp"

#include <dr_flac.h>
#include <dr_mp3.h>
// Declarations only; the implementation is compiled in the decoders target.
#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace evenflow::engine::detail {
namespace {

constexpr std::size_t frames_per_read = 4096;

// Collects interleaved float frames into channels.
class ChannelSink {
public:
    ChannelSink(const std::filesystem::path& path, std::uint32_t channels)
        : path_(path), channels_(channels)
    {
    }

    void append_interleaved(const float* frames, std::size_t count)
    {
        try {
            for (std::size_t c = 0; c < channels_.size(); ++c) {
                auto& channel = channels_[c];
                channel.reserve(channel.size() + count);
                for (std::size_t n = 0; n < count; ++n) {
                    channel.push_back(frames[n * channels_.size() + c]);
                }
            }
        } catch (const std::bad_alloc&) {
            fail(path_, "is too long to load into memory.");
        }
    }

    void append_planar(const float* const* planes, std::size_t count)
    {
        try {
            for (std::size_t c = 0; c < channels_.size(); ++c) {
                channels_[c].insert(channels_[c].end(), planes[c], planes[c] + count);
            }
        } catch (const std::bad_alloc&) {
            fail(path_, "is too long to load into memory.");
        }
    }

    [[nodiscard]] std::vector<std::vector<float>> take() { return std::move(channels_); }

private:
    const std::filesystem::path& path_;
    std::vector<std::vector<float>> channels_;
};

void check_stream(const std::filesystem::path& path, std::uint32_t channels,
                  std::uint32_t sample_rate)
{
    if (channels == 0) {
        fail(path, "has no channels.");
    }
    if (channels > 2) {
        fail_too_many_channels(path, channels);
    }
    if (sample_rate == 0) {
        fail(path, "is damaged: its sample rate is 0.");
    }
}

struct FlacCloser {
    void operator()(drflac* flac) const noexcept { drflac_close(flac); }
};

struct Mp3Closer {
    void operator()(drmp3* mp3) const noexcept
    {
        drmp3_uninit(mp3);
        delete mp3;
    }
};

struct VorbisCloser {
    void operator()(stb_vorbis* vorbis) const noexcept { stb_vorbis_close(vorbis); }
};

} // namespace

AudioData decode_flac(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
{
    const std::unique_ptr<drflac, FlacCloser> flac(
        drflac_open_memory(bytes.data(), bytes.size(), nullptr));
    if (!flac) {
        fail(path, "is not a FLAC file Evenflow can read.");
    }
    check_stream(path, flac->channels, flac->sampleRate);

    ChannelSink sink(path, flac->channels);
    std::vector<float> block(frames_per_read * flac->channels);
    for (;;) {
        const drflac_uint64 got = drflac_read_pcm_frames_f32(flac.get(), frames_per_read, block.data());
        if (got == 0) {
            break;
        }
        sink.append_interleaved(block.data(), static_cast<std::size_t>(got));
    }
    return AudioData(flac->sampleRate, sink.take());
}

AudioData decode_mp3(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
{
    auto storage = std::make_unique<drmp3>();
    if (drmp3_init_memory(storage.get(), bytes.data(), bytes.size(), nullptr) != DRMP3_TRUE) {
        fail(path, "is not an MP3 file Evenflow can read.");
    }
    // From here the decoder has to be uninitialised before it is freed.
    const std::unique_ptr<drmp3, Mp3Closer> mp3(storage.release());
    check_stream(path, mp3->channels, mp3->sampleRate);

    ChannelSink sink(path, mp3->channels);
    std::vector<float> block(frames_per_read * mp3->channels);
    for (;;) {
        const drmp3_uint64 got = drmp3_read_pcm_frames_f32(mp3.get(), frames_per_read, block.data());
        if (got == 0) {
            break;
        }
        sink.append_interleaved(block.data(), static_cast<std::size_t>(got));
    }
    return AudioData(mp3->sampleRate, sink.take());
}

AudioData decode_ogg_vorbis(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
{
    int error = 0;
    const std::unique_ptr<stb_vorbis, VorbisCloser> vorbis(stb_vorbis_open_memory(
        bytes.data(), static_cast<int>(std::min<std::size_t>(bytes.size(), 0x7fffffff)), &error,
        nullptr));
    if (!vorbis) {
        fail(path, "is not an Ogg Vorbis file Evenflow can read.");
    }
    const stb_vorbis_info info = stb_vorbis_get_info(vorbis.get());
    check_stream(path, static_cast<std::uint32_t>(info.channels), info.sample_rate);

    ChannelSink sink(path, static_cast<std::uint32_t>(info.channels));
    std::array<std::vector<float>, 2> planes;
    std::array<float*, 2> pointers{};
    for (int c = 0; c < info.channels; ++c) {
        planes[static_cast<std::size_t>(c)].resize(frames_per_read);
        pointers[static_cast<std::size_t>(c)] = planes[static_cast<std::size_t>(c)].data();
    }
    for (;;) {
        const int got = stb_vorbis_get_samples_float(vorbis.get(), info.channels, pointers.data(),
                                                     static_cast<int>(frames_per_read));
        if (got <= 0) {
            break;
        }
        const std::array<const float*, 2> read{pointers[0], pointers[1]};
        sink.append_planar(read.data(), static_cast<std::size_t>(got));
    }
    return AudioData(info.sample_rate, sink.take());
}

AudioData decode_bytes(const std::filesystem::path& path, AudioFileKind kind,
                       std::span<const std::uint8_t> bytes)
{
    switch (kind) {
    case AudioFileKind::aiff:
        return read_aiff(path, bytes);
    case AudioFileKind::flac:
        return decode_flac(path, bytes);
    case AudioFileKind::ogg_vorbis:
        return decode_ogg_vorbis(path, bytes);
    case AudioFileKind::mp3:
        return decode_mp3(path, bytes);
    case AudioFileKind::wav:
        break;
    }
    fail(path, "cannot be read from memory.");
}

std::vector<std::uint8_t> read_whole_file(const std::filesystem::path& path)
{
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    std::ifstream in(path, std::ios::binary);
    if (!in || error) {
        fail(path, "could not be opened.");
    }
    std::vector<std::uint8_t> bytes;
    try {
        bytes.resize(static_cast<std::size_t>(size));
    } catch (const std::bad_alloc&) {
        fail(path, "is too long to load into memory.");
    }
    in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (static_cast<std::size_t>(in.gcount()) != bytes.size()) {
        fail(path, "could not be read to the end.");
    }
    return bytes;
}

} // namespace evenflow::engine::detail

namespace evenflow::engine {

std::optional<AudioFileKind> detect_audio_file_kind(std::span<const std::uint8_t> head) noexcept
{
    const auto starts = [&head](std::string_view tag, std::size_t at = 0) {
        return head.size() >= at + tag.size()
               && std::equal(tag.begin(), tag.end(), head.begin() + static_cast<std::ptrdiff_t>(at),
                             [](char c, std::uint8_t b) {
                                 return static_cast<std::uint8_t>(c) == b;
                             });
    };
    if (starts("RIFF") && starts("WAVE", 8)) {
        return AudioFileKind::wav;
    }
    if (starts("FORM") && (starts("AIFF", 8) || starts("AIFC", 8))) {
        return AudioFileKind::aiff;
    }
    if (starts("fLaC")) {
        return AudioFileKind::flac;
    }
    if (starts("OggS")) {
        return AudioFileKind::ogg_vorbis;
    }
    // MP3: an ID3 tag, or the frame sync (eleven set bits) with a valid
    // version and layer.
    if (starts("ID3")) {
        return AudioFileKind::mp3;
    }
    if (head.size() >= 2 && head[0] == 0xff && (head[1] & 0xe0u) == 0xe0u
        && ((head[1] >> 3) & 0x3u) != 0x1u && ((head[1] >> 1) & 0x3u) != 0x0u) {
        return AudioFileKind::mp3;
    }
    return std::nullopt;
}

} // namespace evenflow::engine
