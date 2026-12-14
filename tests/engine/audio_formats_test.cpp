// SPDX-License-Identifier: AGPL-3.0-or-later

// Reading AIFF, FLAC, Ogg Vorbis and MP3 files (AUD-1). The AIFF files are
// built byte by byte here from the format's published layout; the compressed
// files are 0.1 second tones committed under tests/fixtures (encoded once with
// FFmpeg: a 440 Hz sine, 22050 Hz; FLAC and MP3 mono at amplitude 0.5, Ogg
// Vorbis stereo with the right channel at half the left's level).

#include "wav_writer.hpp"

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/audio_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

using evenflow::engine::AudioData;
using evenflow::engine::AudioFileError;
using evenflow::engine::AudioFileKind;
using evenflow::engine::detect_audio_file_kind;
using evenflow::engine::read_audio_file;
using evenflow::test::append_tag;
using evenflow::test::Bytes;
using evenflow::test::read_file;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;

namespace {

const std::filesystem::path fixtures{EVENFLOW_TEST_FIXTURES};

void be16(Bytes& bytes, std::uint32_t v)
{
    bytes.push_back(static_cast<std::uint8_t>((v >> 8) & 0xffu));
    bytes.push_back(static_cast<std::uint8_t>(v & 0xffu));
}

void be32(Bytes& bytes, std::uint32_t v)
{
    be16(bytes, v >> 16);
    be16(bytes, v & 0xffffu);
}

// A sample rate as an 80-bit extended float (whole rates only).
void extended(Bytes& bytes, std::uint32_t rate)
{
    int exponent = 31;
    std::uint32_t mantissa = rate;
    while ((mantissa & 0x80000000u) == 0) {
        mantissa <<= 1;
        --exponent;
    }
    be16(bytes, static_cast<std::uint32_t>(16383 + exponent));
    be32(bytes, mantissa);
    be32(bytes, 0);
}

void chunk(Bytes& out, std::string_view id, const Bytes& body)
{
    append_tag(out, id);
    be32(out, static_cast<std::uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    if (body.size() % 2 != 0) {
        out.push_back(0);
    }
}

struct Aiff {
    std::uint32_t channels = 2;
    std::uint32_t sample_rate = 44100;
    std::uint32_t bits = 16;
    std::string compression{}; // empty: plain AIFF; else AIFF-C with this type
    Bytes samples{};         // as they are stored
    std::uint32_t frames = 0;
};

Bytes aiff_file(const Aiff& a)
{
    Bytes comm;
    be16(comm, a.channels);
    be32(comm, a.frames);
    be16(comm, a.bits);
    extended(comm, a.sample_rate);
    if (!a.compression.empty()) {
        append_tag(comm, a.compression);
        comm.push_back(0); // an empty pascal string, padded to even length
        comm.push_back(0);
    }
    Bytes ssnd;
    be32(ssnd, 0); // offset
    be32(ssnd, 0); // block size
    ssnd.insert(ssnd.end(), a.samples.begin(), a.samples.end());

    Bytes body;
    append_tag(body, a.compression.empty() ? "AIFF" : "AIFC");
    chunk(body, "COMM", comm);
    chunk(body, "SSND", ssnd);
    Bytes file;
    append_tag(file, "FORM");
    be32(file, static_cast<std::uint32_t>(body.size()));
    file.insert(file.end(), body.begin(), body.end());
    return file;
}

std::vector<float> channel_of(const AudioData& audio, std::size_t index)
{
    const auto span = audio.channel(index);
    return {span.begin(), span.end()};
}

double rms(const std::vector<float>& samples, std::size_t from, std::size_t to)
{
    double sum = 0.0;
    for (std::size_t n = from; n < to; ++n) {
        sum += static_cast<double>(samples[n]) * static_cast<double>(samples[n]);
    }
    return std::sqrt(sum / static_cast<double>(to - from));
}

// The tone the fixtures hold, as 16-bit integers scaled to -1..1.
float fixture_sample(std::size_t n)
{
    const double value = 0.5 * std::sin(2.0 * std::numbers::pi * 440.0 * static_cast<double>(n) / 22050.0);
    return static_cast<float>(static_cast<double>(static_cast<std::int16_t>(value * 32767.0)) / 32768.0);
}

constexpr double tone_rms = 0.5 / 1.41421356237;

} // namespace

TEST_CASE("AIFF samples are big-endian and scaled to -1..1", "[engine][AUD-1]")
{
    TempFolder folder;
    SECTION("16-bit stereo")
    {
        Aiff a{.channels = 2, .sample_rate = 44100, .bits = 16, .frames = 3};
        for (const int v : {0, 16384, -32768, 32767, 8192, -8192}) {
            be16(a.samples, static_cast<std::uint32_t>(v) & 0xffffu);
        }
        const AudioData audio = read_audio_file(folder.write("a.aiff", aiff_file(a)));
        CHECK(audio.sample_rate() == 44100);
        REQUIRE(audio.channel_count() == 2);
        CHECK(channel_of(audio, 0) == std::vector<float>{0.0f, -1.0f, 0.25f});
        CHECK(channel_of(audio, 1) == std::vector<float>{0.5f, 32767.0f / 32768.0f, -0.25f});
    }
    SECTION("8-bit samples are signed")
    {
        Aiff a{.channels = 1, .sample_rate = 8000, .bits = 8, .frames = 3};
        a.samples = {0x00, 0x40, 0x80};
        const AudioData audio = read_audio_file(folder.write("a.aif", aiff_file(a)));
        CHECK(audio.sample_rate() == 8000);
        CHECK(channel_of(audio, 0) == std::vector<float>{0.0f, 0.5f, -1.0f});
    }
    SECTION("24-bit")
    {
        Aiff a{.channels = 1, .sample_rate = 96000, .bits = 24, .frames = 2};
        a.samples = {0x40, 0x00, 0x00, 0xc0, 0x00, 0x00};
        const AudioData audio = read_audio_file(folder.write("a.aiff", aiff_file(a)));
        CHECK(audio.sample_rate() == 96000);
        CHECK(channel_of(audio, 0) == std::vector<float>{0.5f, -0.5f});
    }
    SECTION("32-bit")
    {
        Aiff a{.channels = 1, .sample_rate = 48000, .bits = 32, .frames = 1};
        a.samples = {0x20, 0x00, 0x00, 0x00};
        CHECK(channel_of(read_audio_file(folder.write("a.aiff", aiff_file(a))), 0)
              == std::vector<float>{0.25f});
    }
    SECTION("AIFF-C little-endian (sowt) and plain (NONE)")
    {
        Aiff a{.channels = 1, .sample_rate = 44100, .bits = 16, .compression = "sowt", .frames = 2};
        a.samples = {0x00, 0x40, 0x00, 0xc0}; // 0x4000 and 0xc000, little-endian
        CHECK(channel_of(read_audio_file(folder.write("a.aifc", aiff_file(a))), 0)
              == std::vector<float>{0.5f, -0.5f});
        a.compression = "NONE";
        a.samples = {0x40, 0x00, 0xc0, 0x00};
        CHECK(channel_of(read_audio_file(folder.write("b.aifc", aiff_file(a))), 0)
              == std::vector<float>{0.5f, -0.5f});
    }
    SECTION("AIFF-C floating point")
    {
        Aiff a{.channels = 1, .sample_rate = 44100, .bits = 32, .compression = "fl32", .frames = 2};
        be32(a.samples, std::bit_cast<std::uint32_t>(0.75f));
        be32(a.samples, std::bit_cast<std::uint32_t>(2.0f)); // beyond full scale, kept
        CHECK(channel_of(read_audio_file(folder.write("a.aifc", aiff_file(a))), 0)
              == std::vector<float>{0.75f, 2.0f});
    }
    SECTION("AIFF-C floating point that is no number, infinite or too large to hold is silent")
    {
        Aiff a{.channels = 1, .sample_rate = 44100, .bits = 32, .compression = "fl32", .frames = 3};
        be32(a.samples, std::bit_cast<std::uint32_t>(std::numeric_limits<float>::quiet_NaN()));
        be32(a.samples, std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity()));
        be32(a.samples, std::bit_cast<std::uint32_t>(0.75f));
        CHECK(channel_of(read_audio_file(folder.write("a.aifc", aiff_file(a))), 0)
              == std::vector<float>{0.0f, 0.0f, 0.75f});
        a.bits = 64;
        a.compression = "fl64";
        a.samples.clear();
        for (const double value : {std::numeric_limits<double>::quiet_NaN(), -1e39, 0.75}) {
            const auto bits = std::bit_cast<std::uint64_t>(value);
            be32(a.samples, static_cast<std::uint32_t>(bits >> 32));
            be32(a.samples, static_cast<std::uint32_t>(bits & 0xffffffffu));
        }
        CHECK(channel_of(read_audio_file(folder.write("b.aifc", aiff_file(a))), 0)
              == std::vector<float>{0.0f, 0.0f, 0.75f});
    }
}

TEST_CASE("An AIFF file cut short keeps its whole frames", "[engine][AUD-1]")
{
    TempFolder folder;
    // Four frames declared, three and a half stored.
    Aiff a{.channels = 1, .sample_rate = 44100, .bits = 16, .frames = 4};
    be16(a.samples, 0x4000);
    be16(a.samples, 0x2000);
    be16(a.samples, 0x1000);
    a.samples.push_back(0x08);
    const AudioData audio = read_audio_file(folder.write("cut.aiff", aiff_file(a)));
    CHECK(channel_of(audio, 0) == std::vector<float>{0.5f, 0.25f, 0.125f});
}

TEST_CASE("AIFF files that cannot be read are refused with a message", "[engine][AUD-1]")
{
    TempFolder folder;
    SECTION("more than two channels")
    {
        Aiff a{.channels = 6, .bits = 16, .frames = 1};
        a.samples = Bytes(12, 0);
        CHECK_THROWS_WITH(read_audio_file(folder.write("surround.aiff", aiff_file(a))),
                          ContainsSubstring("6 channels") && ContainsSubstring("surround.aiff"));
    }
    SECTION("a compressed AIFF-C encoding")
    {
        Aiff a{.channels = 1, .bits = 16, .compression = "ulaw", .frames = 1};
        a.samples = Bytes(2, 0);
        CHECK_THROWS_WITH(read_audio_file(folder.write("a.aifc", aiff_file(a))),
                          ContainsSubstring("compressed"));
    }
    SECTION("no sound chunk")
    {
        Aiff a{.channels = 1, .bits = 16, .frames = 0};
        Bytes bytes = aiff_file(a);
        bytes.resize(bytes.size() - 16); // drop the SSND chunk
        bytes[7] = static_cast<std::uint8_t>(bytes.size() - 8);
        CHECK_THROWS_AS(read_audio_file(folder.write("a.aiff", bytes)), AudioFileError);
    }
    SECTION("a header cut short")
    {
        Bytes bytes = aiff_file(Aiff{.channels = 1, .bits = 16});
        bytes.resize(20);
        CHECK_THROWS_AS(read_audio_file(folder.write("a.aiff", bytes)), AudioFileError);
    }
}

TEST_CASE("FLAC files are decoded exactly", "[engine][AUD-1]")
{
    const AudioData audio = read_audio_file(fixtures / "tone.flac");
    CHECK(audio.sample_rate() == 22050);
    REQUIRE(audio.channel_count() == 1);
    REQUIRE(audio.frames() == 2205);
    const auto samples = channel_of(audio, 0);
    for (std::size_t n = 0; n < samples.size(); ++n) {
        REQUIRE(samples[n] == Catch::Approx(fixture_sample(n)).margin(1.0e-4));
    }
}

TEST_CASE("Ogg Vorbis files are decoded to their channels and rate", "[engine][AUD-1]")
{
    const AudioData audio = read_audio_file(fixtures / "tone.ogg");
    CHECK(audio.sample_rate() == 22050);
    REQUIRE(audio.channel_count() == 2);
    REQUIRE(audio.frames() > 1500);
    REQUIRE(audio.frames() < 3500);
    const auto left = channel_of(audio, 0);
    const auto right = channel_of(audio, 1);
    // Lossy: judge the level of the middle, clear of the start and end.
    const std::size_t from = 600;
    const std::size_t to = 1600;
    CHECK(rms(left, from, to) == Catch::Approx(tone_rms).epsilon(0.15));
    CHECK(rms(right, from, to) == Catch::Approx(tone_rms / 2.0).epsilon(0.15));
}

TEST_CASE("MP3 files are decoded to their channels and rate", "[engine][AUD-1]")
{
    const AudioData audio = read_audio_file(fixtures / "tone.mp3");
    CHECK(audio.sample_rate() == 22050);
    REQUIRE(audio.channel_count() == 1);
    REQUIRE(audio.frames() > 1500);
    REQUIRE(audio.frames() < 4500);
    CHECK(rms(channel_of(audio, 0), 700, 1700) == Catch::Approx(tone_rms).epsilon(0.15));
}

TEST_CASE("The format is found from the contents, not the name", "[engine][AUD-1]")
{
    TempFolder folder;
    const auto flac = read_file(fixtures / "tone.flac");
    const auto mp3 = read_file(fixtures / "tone.mp3");
    const auto ogg = read_file(fixtures / "tone.ogg");

    CHECK(detect_audio_file_kind(flac) == AudioFileKind::flac);
    CHECK(detect_audio_file_kind(mp3) == AudioFileKind::mp3);
    CHECK(detect_audio_file_kind(ogg) == AudioFileKind::ogg_vorbis);
    CHECK(detect_audio_file_kind(aiff_file(Aiff{.frames = 0})) == AudioFileKind::aiff);

    // An MP3 called ".wav" still plays.
    const AudioData audio = read_audio_file(folder.write("looks-like.wav", mp3));
    CHECK(audio.sample_rate() == 22050);
    // A FLAC without an extension.
    CHECK(read_audio_file(folder.write("noextension", flac)).frames() == 2205);
}

TEST_CASE("Damaged compressed files are refused with a message", "[engine][AUD-1]")
{
    TempFolder folder;
    const auto flac = read_file(fixtures / "tone.flac");
    const auto ogg = read_file(fixtures / "tone.ogg");
    const auto mp3 = read_file(fixtures / "tone.mp3");

    SECTION("a FLAC header and nothing else")
    {
        Bytes bytes;
        append_tag(bytes, "fLaC");
        CHECK_THROWS_WITH(read_audio_file(folder.write("a.flac", bytes)),
                          ContainsSubstring("a.flac"));
    }
    SECTION("an Ogg page and nothing else")
    {
        const Bytes bytes(ogg.begin(), ogg.begin() + 20);
        CHECK_THROWS_AS(read_audio_file(folder.write("a.ogg", bytes)), AudioFileError);
    }
    SECTION("an MP3 frame sync followed by junk")
    {
        const Bytes bytes(64, 0xff);
        CHECK_THROWS_AS(read_audio_file(folder.write("a.mp3", bytes)), AudioFileError);
    }
    SECTION("a FLAC cut short never crashes")
    {
        const Bytes bytes(flac.begin(), flac.begin() + 200);
        try {
            const AudioData audio = read_audio_file(folder.write("cut.flac", bytes));
            CHECK(audio.frames() <= 2205);
        } catch (const AudioFileError&) {
            SUCCEED("refused");
        }
    }
    SECTION("an MP3 cut short keeps what it has")
    {
        const Bytes bytes(mp3.begin(), mp3.begin() + static_cast<std::ptrdiff_t>(mp3.size() / 2));
        try {
            const AudioData audio = read_audio_file(folder.write("cut.mp3", bytes));
            CHECK(audio.frames() < 4500);
        } catch (const AudioFileError&) {
            SUCCEED("refused");
        }
    }
    SECTION("the old refusal for files that are no audio")
    {
        Bytes text;
        append_tag(text, "This is not a sound file at all.");
        CHECK_THROWS_WITH(read_audio_file(folder.write("notes.txt", text)),
                          ContainsSubstring("notes.txt") && ContainsSubstring("not an audio file"));
    }
}
