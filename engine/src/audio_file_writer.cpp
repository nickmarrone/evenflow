// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/audio_file_writer.hpp>

#include "flac_writer.hpp"

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace evenflow::engine {
namespace {

class Bytes {
public:
    explicit Bytes(bool lowest_first) : lowest_first_(lowest_first) {}
    void tag(const char* four) { bytes_.append(four, 4); }
    void number(std::uint64_t value, int count)
    {
        for (int n = 0; n < count; ++n) {
            const int at = lowest_first_ ? n : count - 1 - n;
            bytes_.push_back(static_cast<char>((value >> (8 * at)) & 0xFFU));
        }
    }
    void zeros(std::size_t count) { bytes_.append(count, '\0'); }
    [[nodiscard]] std::string& all() noexcept { return bytes_; }

private:
    bool lowest_first_;
    std::string bytes_;
};

std::uint64_t frame_bytes(const AudioFileFormat& format) noexcept
{
    return static_cast<std::uint64_t>(format.bits / 8 * 2);
}

// The head of a WAV file, always as long: a chunk that readers skip keeps the room that the
// sizes of RF64 take.
std::string wav_head(std::uint32_t sample_rate, const AudioFileFormat& format,
                     std::uint64_t frames, std::uint64_t limit)
{
    constexpr std::uint32_t unknown = 0xFFFF'FFFF;
    constexpr std::uint64_t before_samples = 12 + 36 + 26 + 12 + 8;
    const std::uint64_t data = frames * frame_bytes(format);
    const std::uint64_t riff = before_samples - 8 + data;
    const bool large = riff > limit;
    Bytes out(true);
    out.tag(large ? "RF64" : "RIFF");
    out.number(large ? unknown : riff, 4);
    out.tag("WAVE");
    out.tag(large ? "ds64" : "JUNK");
    out.number(28, 4);
    if (large) {
        out.number(riff, 8);
        out.number(data, 8);
        out.number(frames, 8);
        out.number(0, 4); // no other sizes
    } else {
        out.zeros(28);
    }
    out.tag("fmt ");
    out.number(18, 4);
    out.number(format.floating() ? 3 : 1, 2);
    out.number(2, 2);
    out.number(sample_rate, 4);
    out.number(sample_rate * frame_bytes(format), 4);
    out.number(frame_bytes(format), 2);
    out.number(static_cast<std::uint64_t>(format.bits), 2);
    out.number(0, 2);
    out.tag("fact");
    out.number(4, 4);
    out.number(large ? unknown : frames, 4);
    out.tag("data");
    out.number(large ? unknown : data, 4);
    return std::move(out.all());
}

std::string aiff_head(std::uint32_t sample_rate, const AudioFileFormat& format,
                      std::uint64_t frames)
{
    const std::uint64_t data = frames * frame_bytes(format);
    // Only AIFF-C has floats.
    const bool compressed = format.floating();
    Bytes out(false);
    const auto common = [&] {
        out.tag("COMM");
        out.number(compressed ? 24 : 18, 4);
        out.number(2, 2);
        out.number(frames, 4);
        out.number(static_cast<std::uint64_t>(format.bits), 2);
        // The rate as an 80-bit float: an exponent, and 64 bits whose highest is set.
        const int width = std::bit_width(sample_rate);
        out.number(static_cast<std::uint64_t>(16383 + width - 1), 2);
        out.number(std::uint64_t{sample_rate} << (64 - width), 8);
        if (compressed) {
            out.tag("fl32");
            out.number(0, 2); // a name for it, empty
        }
    };
    out.tag("FORM");
    out.number((compressed ? 4 + 12 + 32 : 4 + 26) + 16 + data, 4);
    out.tag(compressed ? "AIFC" : "AIFF");
    if (compressed) {
        out.tag("FVER");
        out.number(4, 4);
        out.number(0xA2805140, 4);
    }
    common();
    out.tag("SSND");
    out.number(8 + data, 4);
    out.number(0, 8);
    return std::move(out.all());
}

} // namespace

AudioFileWriter::AudioFileWriter(std::filesystem::path file, std::uint32_t sample_rate,
                                 AudioFileFormat format, std::uint32_t number,
                                 std::uint64_t limit)
    : file_(std::move(file)), temporary_(temporary_name_for(file_)), sample_rate_(sample_rate),
      format_(format), limit_(limit), noise_(number)
{
    if (!format_.valid() || sample_rate == 0) {
        throw std::invalid_argument("AudioFileWriter: there is no such file");
    }
    out_.open(temporary_, std::ios::binary | std::ios::trunc);
    const std::string begin = head();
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

std::string AudioFileWriter::head() const
{
    switch (format_.kind) {
    case AudioFileKind::flac:
        return flac::head(sample_rate_, format_.bits, frames_);
    case AudioFileKind::aiff:
        return aiff_head(sample_rate_, format_, frames_);
    default:
        return wav_head(sample_rate_, format_, frames_, limit_);
    }
}

std::int32_t AudioFileWriter::whole(float sample) noexcept
{
    const double full = format_.bits == 16 ? 32768.0 : 8388608.0;
    double value = static_cast<double>(sample) * full;
    if (format_.dither) {
        // Two of one step each make the triangle. The generator is SplitMix64, the same on
        // every machine.
        for (int n = 0; n < 2; ++n) {
            noise_ += 0x9E3779B97F4A7C15U;
            std::uint64_t mixed = noise_;
            mixed = (mixed ^ (mixed >> 30)) * 0xBF58476D1CE4E5B9U;
            mixed = (mixed ^ (mixed >> 27)) * 0x94D049BB133111EBU;
            mixed ^= mixed >> 31;
            value += static_cast<double>(mixed >> 11) * 0x1p-53 - 0.5;
        }
    }
    return static_cast<std::int32_t>(std::clamp(std::floor(value + 0.5), -full, full - 1.0));
}

void AudioFileWriter::put(const std::string& bytes)
{
    out_.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!out_) {
        fail();
    }
}

void AudioFileWriter::put_flac_frame()
{
    put(flac::frame(waiting_[0], waiting_[1], format_.bits, sample_rate_, flac_frames_++));
    waiting_[0].clear();
    waiting_[1].clear();
}

void AudioFileWriter::write(std::span<const float> left, std::span<const float> right)
{
    const std::size_t frames = std::min(left.size(), right.size());
    // The heads are no longer than this.
    constexpr std::uint64_t room = 128;
    const std::uint64_t most = format_.kind == AudioFileKind::flac ? flac::most_frames
                               : format_.kind == AudioFileKind::aiff
                                   ? (limit_ - room) / frame_bytes(format_)
                                   : std::numeric_limits<std::uint64_t>::max();
    if (frames > most - std::min(most, frames_)) {
        throw std::runtime_error("\"" + utf8(file_.filename())
                                 + "\" would be longer than an AIFF file can be (4 GB).");
    }
    const bool lowest_first = format_.kind == AudioFileKind::wav;
    std::string bytes;
    if (format_.kind != AudioFileKind::flac) {
        bytes.reserve(frames * static_cast<std::size_t>(frame_bytes(format_)));
    }
    const int width = format_.bits / 8;
    for (std::size_t n = 0; n < frames; ++n) {
        for (const std::size_t side : {std::size_t{0}, std::size_t{1}}) {
            const float sample = side == 0 ? left[n] : right[n];
            peak_ = std::max(peak_, std::abs(sample));
            std::uint32_t bits = 0;
            if (format_.floating()) {
                bits = std::bit_cast<std::uint32_t>(sample);
            } else {
                clipped_ += std::abs(sample) > 1.0F ? 1U : 0U;
                const std::int32_t value = whole(sample);
                if (format_.kind == AudioFileKind::flac) {
                    waiting_[side].push_back(value);
                    continue;
                }
                bits = static_cast<std::uint32_t>(value);
            }
            for (int byte = 0; byte < width; ++byte) {
                const int at = lowest_first ? byte : width - 1 - byte;
                bytes.push_back(static_cast<char>((bits >> (8 * at)) & 0xFFU));
            }
        }
        if (waiting_[0].size() == flac::block_frames) {
            put_flac_frame();
        }
    }
    put(bytes);
    frames_ += frames;
}

void AudioFileWriter::complete()
{
    if (complete_) {
        return;
    }
    if (!waiting_[0].empty()) {
        put_flac_frame();
    }
    // Now it is known how long it is.
    out_.seekp(0);
    put(head());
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
