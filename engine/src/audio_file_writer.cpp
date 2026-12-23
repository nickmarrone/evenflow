// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/audio_file_writer.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace evenflow::engine {
namespace {

constexpr std::uint32_t header_bytes = 58;
constexpr std::uint32_t frame_bytes = 8;
static_assert(AudioFileWriter::most_frames
              <= (std::numeric_limits<std::uint32_t>::max() - header_bytes) / frame_bytes);

// Little-endian, on any machine.
class Bytes {
public:
    void tag(const char* four) { bytes_.append(four, 4); }
    void number(std::uint32_t value, int bytes)
    {
        for (int n = 0; n < bytes; ++n) {
            bytes_.push_back(static_cast<char>((value >> (8 * n)) & 0xFFU));
        }
    }
    [[nodiscard]] const std::string& all() const noexcept { return bytes_; }

private:
    std::string bytes_;
};

std::string header(std::uint32_t sample_rate, std::uint32_t frames)
{
    const std::uint32_t data = frames * frame_bytes;
    Bytes bytes;
    bytes.tag("RIFF");
    bytes.number(header_bytes - 8 + data, 4);
    bytes.tag("WAVE");
    bytes.tag("fmt ");
    bytes.number(18, 4);
    bytes.number(3, 2); // floating point
    bytes.number(2, 2);
    bytes.number(sample_rate, 4);
    bytes.number(sample_rate * frame_bytes, 4);
    bytes.number(frame_bytes, 2);
    bytes.number(32, 2);
    bytes.number(0, 2);
    bytes.tag("fact");
    bytes.number(4, 4);
    bytes.number(frames, 4);
    bytes.tag("data");
    bytes.number(data, 4);
    return bytes.all();
}

} // namespace

AudioFileWriter::AudioFileWriter(std::filesystem::path file, std::uint32_t sample_rate)
    : file_(std::move(file)), temporary_(temporary_name_for(file_)), sample_rate_(sample_rate)
{
    out_.open(temporary_, std::ios::binary | std::ios::trunc);
    const std::string begin = header(sample_rate, 0);
    out_.write(begin.data(), static_cast<std::streamsize>(begin.size()));
    if (!out_) {
        out_.close();
        std::error_code ignored;
        std::filesystem::remove(temporary_, ignored);
        fail();
    }
}

AudioFileWriter::~AudioFileWriter()
{
    if (!finished_) {
        out_.close();
        std::error_code ignored;
        std::filesystem::remove(temporary_, ignored);
    }
}

void AudioFileWriter::fail() const
{
    throw std::runtime_error("\"" + utf8(file_.filename())
                             + "\" could not be written: the folder may not be writable, or the "
                               "disk may be full.");
}

void AudioFileWriter::write(std::span<const float> left, std::span<const float> right)
{
    const std::size_t frames = std::min(left.size(), right.size());
    if (frames > most_frames - frames_) {
        throw std::runtime_error("\"" + utf8(file_.filename())
                                 + "\" would be longer than a WAV file can be (4 GB).");
    }
    std::string bytes(frames * frame_bytes, '\0');
    char* to = bytes.data();
    for (std::size_t n = 0; n < frames; ++n) {
        for (const float sample : {left[n], right[n]}) {
            const auto bits = std::bit_cast<std::uint32_t>(sample);
            for (int byte = 0; byte < 4; ++byte) {
                *to++ = static_cast<char>((bits >> (8 * byte)) & 0xFFU);
            }
        }
    }
    out_.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!out_) {
        fail();
    }
    frames_ += frames;
}

void AudioFileWriter::complete()
{
    if (complete_) {
        return;
    }
    // Now it is known how long it is.
    const std::string begin = header(sample_rate_, static_cast<std::uint32_t>(frames_));
    out_.seekp(0);
    out_.write(begin.data(), static_cast<std::streamsize>(begin.size()));
    out_.close();
    if (!out_) {
        fail();
    }
    try {
        flush_file(temporary_);
    } catch (const std::filesystem::filesystem_error&) {
        fail();
    }
    complete_ = true;
}

void AudioFileWriter::finish()
{
    complete();
    try {
        replace_file(temporary_, file_);
    } catch (const std::filesystem::filesystem_error&) {
        fail();
    }
    finished_ = true;
    try {
        flush_folder(file_.parent_path());
    } catch (const std::filesystem::filesystem_error&) {
        // It is there; only a loss of power right now could take it away again.
    }
}

} // namespace evenflow::engine
