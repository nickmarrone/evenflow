// SPDX-License-Identifier: AGPL-3.0-or-later

#include "wav_writer.hpp"

#include <evenflow/engine/audio_data.hpp>
#include <evenflow/engine/audio_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdint>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <vector>

using evenflow::engine::AudioData;
using evenflow::engine::AudioFileError;
using evenflow::engine::read_audio_file;
using evenflow::test::append_f32;
using evenflow::test::append_f64;
using evenflow::test::append_i16;
using evenflow::test::append_i24;
using evenflow::test::append_i32;
using evenflow::test::append_tag;
using evenflow::test::Bytes;
using evenflow::test::fmt_body;
using evenflow::test::riff_wave;
using evenflow::test::TempFolder;
using evenflow::test::wav_file;
using evenflow::test::WavFormat;
using Catch::Matchers::ContainsSubstring;

namespace {

std::vector<float> samples(const AudioData& audio, std::size_t channel)
{
    const auto span = audio.channel(channel);
    return {span.begin(), span.end()};
}

} // namespace

TEST_CASE("Audio data holds one or two equally long channels", "[engine][AUD-1][GRID-20]")
{
    const AudioData stereo(44100, {{0.5f, -0.5f, 0.25f}, {1.0f, 0.0f, -1.0f}});
    CHECK(stereo.sample_rate() == 44100);
    CHECK(stereo.channel_count() == 2);
    CHECK(stereo.frames() == 3);
    CHECK(samples(stereo, 1) == std::vector<float>{1.0f, 0.0f, -1.0f});

    CHECK_THROWS_AS(AudioData(44100, {}), std::invalid_argument);
    CHECK_THROWS_AS(AudioData(44100, {{0.0f}, {0.0f}, {0.0f}}), std::invalid_argument);
    CHECK_THROWS_AS(AudioData(44100, {{0.0f, 1.0f}, {0.0f}}), std::invalid_argument);
    CHECK_THROWS_AS(AudioData(0, {{0.0f}}), std::invalid_argument);
}

TEST_CASE("16-bit WAV samples are scaled to -1..1", "[engine][AUD-1]")
{
    TempFolder folder;
    Bytes data;
    for (const std::int16_t value :
         std::initializer_list<std::int16_t>{-32768, 32767, 0, 16384, -16384, 1}) {
        append_i16(data, value);
    }
    const auto file = folder.write("a.wav", wav_file(WavFormat{.channels = 2}, data));

    const AudioData audio = read_audio_file(file);

    CHECK(audio.sample_rate() == 48000);
    REQUIRE(audio.channel_count() == 2);
    REQUIRE(audio.frames() == 3);
    CHECK(samples(audio, 0) == std::vector<float>{-1.0f, 0.0f, -0.5f});
    CHECK(samples(audio, 1) == std::vector<float>{32767.0f / 32768.0f, 0.5f, 1.0f / 32768.0f});
}

TEST_CASE("8-bit WAV samples are unsigned around 128", "[engine][AUD-1]")
{
    TempFolder folder;
    const Bytes data{0, 128, 255, 64};
    const auto file = folder.write(
        "a.wav", wav_file(WavFormat{.channels = 1, .sample_rate = 8000, .bits_per_sample = 8}, data));

    const AudioData audio = read_audio_file(file);

    CHECK(audio.sample_rate() == 8000);
    REQUIRE(audio.channel_count() == 1);
    CHECK(samples(audio, 0) == std::vector<float>{-1.0f, 0.0f, 127.0f / 128.0f, -0.5f});
}

TEST_CASE("24-bit and 32-bit WAV samples are scaled to -1..1", "[engine][AUD-1]")
{
    TempFolder folder;
    SECTION("24-bit")
    {
        Bytes data;
        for (const std::int32_t value : {-8388608, 4194304, 1, 8388607}) {
            append_i24(data, value);
        }
        const auto file = folder.write(
            "a.wav", wav_file(WavFormat{.channels = 1, .bits_per_sample = 24}, data));
        const AudioData audio = read_audio_file(file);
        CHECK(samples(audio, 0)
              == std::vector<float>{-1.0f, 0.5f, 1.0f / 8388608.0f, 8388607.0f / 8388608.0f});
    }
    SECTION("32-bit")
    {
        Bytes data;
        for (const std::int32_t value : {std::numeric_limits<std::int32_t>::min(), 1 << 30, -(1 << 29)}) {
            append_i32(data, value);
        }
        const auto file = folder.write(
            "a.wav", wav_file(WavFormat{.channels = 1, .bits_per_sample = 32}, data));
        const AudioData audio = read_audio_file(file);
        CHECK(samples(audio, 0) == std::vector<float>{-1.0f, 0.5f, -0.25f});
    }
}

TEST_CASE("Floating-point WAV samples are kept as they are, even above full scale",
          "[engine][AUD-1][SIG-2]")
{
    TempFolder folder;
    SECTION("32-bit float")
    {
        Bytes data;
        for (const float value : {0.1f, -2.5f, 1.0e-30f, 3.0f}) {
            append_f32(data, value);
        }
        const auto file = folder.write(
            "a.wav", wav_file(WavFormat{.format_tag = evenflow::test::wave_format_float,
                                        .channels = 2,
                                        .bits_per_sample = 32},
                              data));
        const AudioData audio = read_audio_file(file);
        CHECK(samples(audio, 0) == std::vector<float>{0.1f, 1.0e-30f});
        CHECK(samples(audio, 1) == std::vector<float>{-2.5f, 3.0f});
    }
    SECTION("64-bit float")
    {
        Bytes data;
        for (const double value : {0.25, -4.0, 0.1}) {
            append_f64(data, value);
        }
        const auto file = folder.write(
            "a.wav", wav_file(WavFormat{.format_tag = evenflow::test::wave_format_float,
                                        .channels = 1,
                                        .bits_per_sample = 64},
                              data));
        const AudioData audio = read_audio_file(file);
        CHECK(samples(audio, 0) == std::vector<float>{0.25f, -4.0f, 0.1f});
    }
}

TEST_CASE("WAV samples that are no number, infinite or too large to hold are silent",
          "[engine][AUD-1][SIG-5]")
{
    TempFolder folder;
    const auto read = [&](std::uint32_t bits, const Bytes& data) {
        const WavFormat format{.format_tag = evenflow::test::wave_format_float,
                               .channels = 1,
                               .bits_per_sample = bits};
        return samples(read_audio_file(folder.write("a.wav", wav_file(format, data))), 0);
    };
    using Float = std::numeric_limits<float>;
    using Double = std::numeric_limits<double>;
    Bytes narrow;
    for (const float value : {0.5f, Float::quiet_NaN(), Float::infinity(), -Float::infinity(),
                              Float::max(), -0.5f}) {
        append_f32(narrow, value);
    }
    CHECK(read(32, narrow) == std::vector<float>{0.5f, 0.0f, 0.0f, 0.0f, Float::max(), -0.5f});
    Bytes wide;
    for (const double value :
         {0.5, Double::quiet_NaN(), -Double::infinity(), 1e39, Double::lowest(), -0.5}) {
        append_f64(wide, value);
    }
    CHECK(read(64, wide) == std::vector<float>{0.5f, 0.0f, 0.0f, 0.0f, 0.0f, -0.5f});
}

TEST_CASE("Extensible WAV files are read by their sub-format", "[engine][AUD-1]")
{
    TempFolder folder;
    SECTION("24 valid bits in 32-bit containers")
    {
        Bytes data;
        // Samples are left-justified in their containers.
        for (const std::int32_t value : {1 << 30, -(1 << 30)}) {
            append_i32(data, value);
        }
        const auto file = folder.write(
            "a.wav", wav_file(WavFormat{.format_tag = evenflow::test::wave_format_extensible,
                                        .channels = 1,
                                        .bits_per_sample = 32,
                                        .valid_bits = 24},
                              data));
        CHECK(samples(read_audio_file(file), 0) == std::vector<float>{0.5f, -0.5f});
    }
    SECTION("float")
    {
        Bytes data;
        append_f32(data, -0.75f);
        append_f32(data, 0.125f);
        const auto file = folder.write(
            "a.wav", wav_file(WavFormat{.format_tag = evenflow::test::wave_format_extensible,
                                        .channels = 2,
                                        .bits_per_sample = 32,
                                        .sub_format = evenflow::test::wave_format_float},
                              data));
        const AudioData audio = read_audio_file(file);
        CHECK(samples(audio, 0) == std::vector<float>{-0.75f});
        CHECK(samples(audio, 1) == std::vector<float>{0.125f});
    }
}

TEST_CASE("WAV files at any sample rate are read at that rate", "[engine][AUD-1]")
{
    const std::uint32_t rate = GENERATE(8000u, 22050u, 44100u, 96000u, 192000u, 384000u);
    TempFolder folder;
    Bytes data;
    append_i16(data, 0);
    const auto file =
        folder.write("a.wav", wav_file(WavFormat{.channels = 1, .sample_rate = rate}, data));
    CHECK(read_audio_file(file).sample_rate() == rate);
}

TEST_CASE("Chunks other than fmt and data are skipped, padding included", "[engine][AUD-1]")
{
    TempFolder folder;
    Bytes data;
    append_i16(data, 16384);
    append_i16(data, -16384);
    const Bytes odd_chunk{1, 2, 3}; // odd length: followed by a pad byte
    const auto file = folder.write(
        "a.wav", riff_wave({{"JUNK", odd_chunk},
                            {"fmt ", fmt_body(WavFormat{.channels = 1})},
                            {"LIST", Bytes(10, 0x55)},
                            {"data", data},
                            {"cue ", odd_chunk}}));

    CHECK(samples(read_audio_file(file), 0) == std::vector<float>{0.5f, -0.5f});
}

TEST_CASE("A WAV file cut short keeps the whole frames it has", "[engine][AUD-1]")
{
    TempFolder folder;
    Bytes data;
    for (const std::int16_t value :
         std::initializer_list<std::int16_t>{100, 200, 300, 400, 500, 600}) {
        append_i16(data, value);
    }
    Bytes bytes = wav_file(WavFormat{.channels = 2}, data);
    // Drop the last sample and a half: the data chunk now claims more than
    // the file holds, and the last frame is incomplete.
    bytes.resize(bytes.size() - 3);
    const auto file = folder.write("a.wav", bytes);

    const AudioData audio = read_audio_file(file);
    CHECK(audio.frames() == 2);
    CHECK(samples(audio, 1) == std::vector<float>{200.0f / 32768.0f, 400.0f / 32768.0f});
}

TEST_CASE("A WAV file with no samples reads as empty audio", "[engine][AUD-1]")
{
    TempFolder folder;
    const auto file = folder.write("a.wav", wav_file(WavFormat{}, Bytes{}));
    const AudioData audio = read_audio_file(file);
    CHECK(audio.frames() == 0);
    CHECK(audio.channel_count() == 2);
}

TEST_CASE("Files with more than two channels are refused with a message", "[engine][AUD-1]")
{
    TempFolder folder;
    const auto file = folder.write(
        "surround.wav", wav_file(WavFormat{.channels = 6}, Bytes(6 * 2 * 4, 0)));
    CHECK_THROWS_WITH(read_audio_file(file), ContainsSubstring("6 channels")
                                                 && ContainsSubstring("surround.wav"));
}

TEST_CASE("Files that are not readable WAV files are refused with a message", "[engine][AUD-1]")
{
    TempFolder folder;
    Bytes data;
    append_i16(data, 0);

    SECTION("missing")
    {
        CHECK_THROWS_AS(read_audio_file(folder.path() / "nothing.wav"), AudioFileError);
    }
    SECTION("not audio")
    {
        Bytes text;
        append_tag(text, "This is not a sound file at all.");
        const auto file = folder.write("notes.txt", text);
        CHECK_THROWS_WITH(read_audio_file(file), ContainsSubstring("notes.txt")
                                                     && ContainsSubstring("not an audio file"));
    }
    SECTION("a compressed encoding")
    {
        const auto file = folder.write(
            "adpcm.wav",
            wav_file(WavFormat{.format_tag = evenflow::test::wave_format_adpcm, .channels = 1,
                               .bits_per_sample = 4},
                     data));
        CHECK_THROWS_WITH(read_audio_file(file), ContainsSubstring("encoding"));
    }
    SECTION("an unusual sample size")
    {
        const auto file = folder.write(
            "a.wav", wav_file(WavFormat{.format_tag = evenflow::test::wave_format_float,
                                        .channels = 1,
                                        .bits_per_sample = 16},
                              data));
        CHECK_THROWS_AS(read_audio_file(file), AudioFileError);
    }
    SECTION("no format chunk before the samples")
    {
        const auto file = folder.write("a.wav", riff_wave({{"data", data}}));
        CHECK_THROWS_AS(read_audio_file(file), AudioFileError);
    }
    SECTION("no samples chunk")
    {
        const auto file = folder.write("a.wav", riff_wave({{"fmt ", fmt_body(WavFormat{})}}));
        CHECK_THROWS_AS(read_audio_file(file), AudioFileError);
    }
    SECTION("a header cut short")
    {
        Bytes bytes = wav_file(WavFormat{}, data);
        bytes.resize(20);
        const auto file = folder.write("a.wav", bytes);
        CHECK_THROWS_AS(read_audio_file(file), AudioFileError);
    }
    SECTION("a sample rate of zero")
    {
        const auto file =
            folder.write("a.wav", wav_file(WavFormat{.channels = 1, .sample_rate = 0}, data));
        CHECK_THROWS_AS(read_audio_file(file), AudioFileError);
    }
    SECTION("no channels")
    {
        Bytes fmt = fmt_body(WavFormat{.channels = 1});
        fmt[2] = 0; // the channel count
        const auto file = folder.write("a.wav", riff_wave({{"fmt ", fmt}, {"data", data}}));
        CHECK_THROWS_AS(read_audio_file(file), AudioFileError);
    }
}

TEST_CASE("The audio file error is a runtime error", "[engine][AUD-1]")
{
    // So callers that only know std::runtime_error still show the message.
    STATIC_REQUIRE(std::is_base_of_v<std::runtime_error, AudioFileError>);
}
