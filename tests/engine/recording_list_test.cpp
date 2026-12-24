// SPDX-License-Identifier: AGPL-3.0-or-later

// What is known of recordings that no saved document names yet (REC-34, PRJ-50).

#include "wav_writer.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/recording_list.hpp>
#include <evenflow/engine/sound_recorder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;

namespace {

fs::path record(const fs::path& folder, std::uint32_t channels, std::size_t frames)
{
    FileSystemDisk disk;
    const fs::path file = folder / "media" / "Voice 1.wav";
    SoundRecorder recorder(disk, 44'100);
    const auto sound = recorder.begin(file, channels);
    REQUIRE(sound != nullptr);
    std::vector<float> level(frames, 0.25F);
    recorder.write(*sound, level.data(), level.data(), frames);
    recorder.end(*sound);
    while (!sound->finished()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return file;
}

} // namespace

TEST_CASE("The list of recordings is written, read and removed", "[engine][REC-34][PRJ-50]")
{
    TempFolder folder;
    CHECK(read_recording_list(folder.path()).empty());
    const std::vector<ListedRecording> all{
        {.file = fs::path("media") / "Voice 1.wav",
         .track = "Voice \"loud\"",
         .at = 4 * ticks_per_quarter_note,
         .frame = 1'234,
         .tempo = Tempo::from_bpm(97.31)},
        {.file = fs::path("media") / "Bass 2.wav", .track = "Bass"}};
    write_recording_list(folder.path(), all);
    CHECK(read_recording_list(folder.path()) == all);
    write_recording_list(folder.path(), {});
    CHECK_FALSE(fs::exists(recording_list_path(folder.path())));
    CHECK_NOTHROW(write_recording_list(folder.path(), {}));

    // Whatever stands there, only files of the media folder are taken from it.
    fs::create_directories(folder.path() / "autosave");
    const auto put = [&](const std::string& text) {
        std::ofstream(recording_list_path(folder.path()), std::ios::binary) << text;
        return read_recording_list(folder.path()).size();
    };
    CHECK(put("[{\"file\": \"../x.wav\", \"track\": \"A\"}, {\"file\": \"media/../../x.wav\", "
              "\"track\": \"A\"}, {\"file\": \"media/..\", \"track\": \"A\"}, 5, {}]")
          == 0);
    CHECK(put("[{\"file\": \"media/x.wav\", \"track\": \"A\", \"at\": -3, \"tempo\": 1e999}]") == 1);
    CHECK(put("[{\"file\": \"med") == 0);
}

TEST_CASE("A recording whose head was not finished is read as far as it goes",
          "[engine][PRJ-50]")
{
    TempFolder folder;
    const std::uint32_t channels = 2;
    const fs::path file = record(folder.path(), channels, 44'100);
    CHECK(mend_recording(file) == Catch::Approx(1.0));
    CHECK(read_audio_file(file).frames() == 44'100);

    // More came, half a frame of it, and the head was not written again.
    {
        std::ofstream more(file, std::ios::binary | std::ios::app);
        const std::vector<char> bytes(22'050 * 8 + 3, '\0');
        more.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    CHECK(read_audio_file(file).frames() == 44'100);
    CHECK(mend_recording(file) == Catch::Approx(1.5));
    CHECK(read_audio_file(file).frames() == 66'150);
    // The head says more than there is.
    fs::resize_file(file, fs::file_size(file) - 44'100 * 8);
    CHECK(mend_recording(file) == Catch::Approx(0.5).margin(0.001));
    CHECK(read_audio_file(file).frames() == Catch::Approx(22'050).margin(1));

    // What is no recording of ours is left alone.
    const fs::path other = folder.path() / "other.wav";
    evenflow::test::write_file(
        other, evenflow::test::float_wav_file(48'000, {std::vector<float>(100, 0.5F)}));
    const auto before = evenflow::test::read_file(other);
    CHECK_FALSE(mend_recording(other).has_value());
    CHECK(evenflow::test::read_file(other) == before);
    CHECK_FALSE(mend_recording(folder.path() / "none.wav").has_value());
}
