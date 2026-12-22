// SPDX-License-Identifier: AGPL-3.0-or-later

// Writing files so that a crash leaves the old or the new version (PRJ-10).
// A crash cannot be staged in a test, but the observer stops the write
// between its steps, and what is on the disk then is what a crash at that
// point would leave (the flushes are what carry it through a power cut).

#include "wav_writer.hpp"

#include <evenflow/engine/durable_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using evenflow::engine::copy_file_durably;
using evenflow::engine::DurableStep;
using evenflow::engine::flush_file;
using evenflow::engine::flush_folder;
using evenflow::engine::make_folders_durably;
using evenflow::engine::replace_file;
using evenflow::engine::temporary_name_for;
using evenflow::engine::write_file_durably;
using evenflow::test::Bytes;
using evenflow::test::read_file;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;

namespace {

using Steps = std::vector<std::pair<DurableStep, fs::path>>;

std::string text_of(const fs::path& file)
{
    const Bytes bytes = read_file(file);
    return {bytes.begin(), bytes.end()};
}

void write_text(const fs::path& file, std::string_view text)
{
    evenflow::test::write_file(file, Bytes(text.begin(), text.end()));
}

std::size_t entries_in(const fs::path& folder)
{
    std::size_t count = 0;
    for ([[maybe_unused]] const auto& entry : fs::directory_iterator(folder)) {
        ++count;
    }
    return count;
}

} // namespace

TEST_CASE("A durable write flushes the temporary, renames it, then flushes the folder",
          "[engine][PRJ-10]")
{
    TempFolder folder;
    const fs::path file = folder.path() / "song.json";
    const fs::path temporary = temporary_name_for(file);
    CHECK(temporary.parent_path() == folder.path());
    CHECK(temporary.filename() != file.filename());

    Steps steps;
    write_file_durably(file, "new\n",
                       [&](DurableStep step, const fs::path& path) { steps.emplace_back(step, path); });

    CHECK(text_of(file) == "new\n");
    CHECK(steps == Steps{{DurableStep::temporary_written, temporary},
                         {DurableStep::file_flushed, temporary},
                         {DurableStep::replaced, file},
                         {DurableStep::folder_flushed, folder.path()}});
    // Nothing is left under the temporary name.
    CHECK(entries_in(folder.path()) == 1);
}

TEST_CASE("A write stopped at any step leaves the old file or the new one, whole",
          "[engine][PRJ-10]")
{
    TempFolder folder;
    const fs::path file = folder.path() / "song.json";
    const std::string old_text = "the old document, longer than the new one\n";
    const std::string new_text = "the new one\n";
    write_text(file, old_text);

    std::size_t steps = 0;
    bool replaced = false;
    write_file_durably(file, new_text, [&](DurableStep step, const fs::path&) {
        ++steps;
        replaced = replaced || step == DurableStep::replaced;
        // A crash now leaves exactly this on the disk.
        CHECK(text_of(file) == (replaced ? new_text : old_text));
    });
    CHECK(steps == 4);
    CHECK(text_of(file) == new_text);
}

TEST_CASE("A temporary left behind by a crash is replaced by the next write", "[engine][PRJ-10]")
{
    TempFolder folder;
    const fs::path file = folder.path() / "song.json";
    write_text(file, "old\n");
    write_text(temporary_name_for(file), "half a docu");

    write_file_durably(file, "new\n");

    CHECK(text_of(file) == "new\n");
    CHECK_FALSE(fs::exists(temporary_name_for(file)));
}

TEST_CASE("A write that fails leaves the old file and no temporary", "[engine][PRJ-10]")
{
    TempFolder folder;
    const fs::path file = folder.path() / "song.json";
    write_text(file, "old\n");

    CHECK_THROWS_AS(write_file_durably(file, "new\n",
                                       [](DurableStep step, const fs::path&) {
                                           if (step == DurableStep::file_flushed) {
                                               throw std::runtime_error("stopped");
                                           }
                                       }),
                    std::runtime_error);
    CHECK(text_of(file) == "old\n");
    CHECK(entries_in(folder.path()) == 1);

    // A folder that does not exist cannot be written into.
    CHECK_THROWS_AS(write_file_durably(folder.path() / "nowhere" / "song.json", "new\n"),
                    fs::filesystem_error);
    CHECK(entries_in(folder.path()) == 1);
}

TEST_CASE("A durable copy reaches the disk before it takes the file's name", "[engine][PRJ-10]")
{
    TempFolder folder;
    const Bytes bytes{1, 2, 3, 0, 255};
    const fs::path from = folder.write("take.wav", bytes);
    const fs::path to = folder.path() / "copy.wav";

    Steps steps;
    copy_file_durably(from, to,
                      [&](DurableStep step, const fs::path& path) { steps.emplace_back(step, path); });

    CHECK(read_file(to) == bytes);
    CHECK(read_file(from) == bytes);
    CHECK(steps == Steps{{DurableStep::temporary_written, temporary_name_for(to)},
                         {DurableStep::file_flushed, temporary_name_for(to)},
                         {DurableStep::replaced, to},
                         {DurableStep::folder_flushed, folder.path()}});
    CHECK(entries_in(folder.path()) == 2);
}

TEST_CASE("Folders are made with the folder above each one flushed", "[engine][PRJ-10]")
{
    TempFolder parent;
    const fs::path a = parent.path() / "a";
    const fs::path b = a / "b";

    Steps steps;
    const auto observe = [&](DurableStep step, const fs::path& path) {
        steps.emplace_back(step, path);
    };
    make_folders_durably(b, observe);

    CHECK(fs::is_directory(b));
    CHECK(steps == Steps{{DurableStep::folder_made, a},
                         {DurableStep::folder_flushed, parent.path()},
                         {DurableStep::folder_made, b},
                         {DurableStep::folder_flushed, a}});

    // Folders that are already there are left alone.
    steps.clear();
    make_folders_durably(b, observe);
    CHECK(steps.empty());
}

TEST_CASE("Flushing and replacing work on plain files and folders", "[engine][PRJ-10]")
{
    TempFolder folder;
    const fs::path one = folder.write("one", Bytes{1});
    const fs::path two = folder.write("two", Bytes{2, 2});

    CHECK_NOTHROW(flush_file(one));
    CHECK_NOTHROW(flush_folder(folder.path()));
    CHECK_THROWS_AS(flush_file(folder.path() / "missing"), fs::filesystem_error);

    replace_file(two, one);
    CHECK(read_file(one) == Bytes{2, 2});
    CHECK_FALSE(fs::exists(two));
    CHECK_THROWS_AS(replace_file(two, one), fs::filesystem_error);
}

TEST_CASE("A file that is being read is replaced once it has been", "[engine][PRJ-10]")
{
    // Windows lets nobody replace it until then.
    TempFolder folder;
    const fs::path file = folder.path() / "state.bin";
    write_text(file, "old");
    std::ifstream reader(file, std::ios::binary);
    REQUIRE(reader.is_open());
    std::thread reading([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        reader.close();
    });
    std::string failed;
    try {
        write_file_durably(file, "new");
    } catch (const std::exception& error) {
        failed = error.what();
    }
    reading.join();
    CHECK(failed.empty());
    CHECK(text_of(file) == "new");
    CHECK(entries_in(folder.path()) == 1);
}
