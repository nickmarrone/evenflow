// SPDX-License-Identifier: AGPL-3.0-or-later

// What the head of an audio file tells, for the lists of the browser (BRW-2).

#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/audio_file_info.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace evenflow::engine;

namespace {

const std::filesystem::path fixtures{EVENFLOW_TEST_FIXTURES};

void write_text(const std::filesystem::path& file, const std::string& text)
{
    std::ofstream(file, std::ios::binary) << text;
}

} // namespace

TEST_CASE("The head of a file tells what all of it is", "[engine][BRW-2]")
{
    for (const char* name : {"tone.flac", "tone.ogg", "tone.mp3"}) {
        INFO(name);
        const auto info = read_audio_file_info(fixtures / name);
        const AudioData whole = read_audio_file(fixtures / name);
        REQUIRE(info);
        CHECK(info->sample_rate == whole.sample_rate());
        CHECK(info->channels == whole.channel_count());
        // An MP3 has its encoder's silence around it.
        const auto frames = static_cast<double>(whole.frames());
        CHECK(static_cast<double>(info->frames) >= frames);
        CHECK(static_cast<double>(info->frames) <= frames + (info->kind == AudioFileKind::mp3 ? 3000 : 0));
    }
    const evenflow::test::TempFolder folder;
    const AudioData sound(48'000, {std::vector<float>(1'234), std::vector<float>(1'234)});
    write_audio_file(folder.path() / "two.wav", sound);
    const auto info = read_audio_file_info(folder.path() / "two.wav");
    REQUIRE(info);
    CHECK(*info == AudioFileInfo{AudioFileKind::wav, 48'000, 2, 1'234});

    // An AIFF of 44.1 kHz, whose rate is a number of 80 bits.
    std::string aiff("FORM\0\0\0\x1e"
                     "AIFFCOMM\0\0\0\x12\0\x01\0\0\0\x64\0\x10\x40\x0e\xac\x44\0\0\0\0\0\0",
                     38);
    write_text(folder.path() / "one.aif", aiff);
    CHECK(read_audio_file_info(folder.path() / "one.aif")
          == AudioFileInfo{AudioFileKind::aiff, 44'100, 1, 100});
}

TEST_CASE("A file that is damaged or none of ours tells nothing", "[engine][BRW-2]")
{
    const evenflow::test::TempFolder folder;
    const auto file = folder.path() / "some";
    CHECK_FALSE(read_audio_file_info(file));
    CHECK(quick_content_id(file).empty());
    for (const std::string& text :
         {std::string(), std::string("RIFF"), std::string("RIFF\0\0\0\0WAVE", 12),
          std::string("fLaC and no more"), std::string("OggS\0\0\0\0\0\0\0\0\0\0", 14),
          std::string("ID3\x04\0\0\x7f\x7f\x7f\x7f and it ends", 22), std::string("\xff\xfb\x90\x00", 4),
          std::string("FORM\0\0\0\0AIFFCOMM\xff\xff\xff\xff", 20), std::string(5'000, '\xff')}) {
        write_text(file, text);
        CHECK_FALSE(read_audio_file_info(file));
    }
}

TEST_CASE("Files are told apart by what is in them, wherever they are", "[engine][BRW-5]")
{
    const evenflow::test::TempFolder folder;
    std::string text(300'000, 'a');
    write_text(folder.path() / "one", text);
    write_text(folder.path() / "same", text);
    text.back() = 'b';
    write_text(folder.path() / "end", text);
    text.back() = 'a';
    text.front() = 'b';
    write_text(folder.path() / "beginning", text);
    const std::string one = quick_content_id(folder.path() / "one");
    CHECK_FALSE(one.empty());
    CHECK(quick_content_id(folder.path() / "same") == one);
    CHECK(quick_content_id(folder.path() / "end") != one);
    CHECK(quick_content_id(folder.path() / "beginning") != one);
}
