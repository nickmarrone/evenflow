// SPDX-License-Identifier: AGPL-3.0-or-later

#include "wav_writer.hpp"

#include <evenflow/engine/media.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

using evenflow::engine::copy_into_project;
using evenflow::engine::reference_in_place;
using evenflow::test::Bytes;
using evenflow::test::read_file;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;

namespace {

std::vector<std::string> names_in(const fs::path& folder)
{
    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(folder)) {
        names.push_back(entry.path().filename().string());
    }
    std::ranges::sort(names);
    return names;
}

} // namespace

TEST_CASE("Importing copies a file into the Project's media folder", "[engine][AUD-2][PRJ-4]")
{
    TempFolder sources;
    TempFolder project;
    const Bytes bytes{1, 2, 3, 4, 5};
    const auto original = sources.write("loop.wav", bytes);

    const fs::path stored = copy_into_project(original, project.path());

    // Referenced relative to the Project folder (PRJ-4).
    CHECK(stored == fs::path("media") / "loop.wav");
    CHECK(read_file(project.path() / stored) == bytes);
    // The original is untouched, and nothing is written beside it.
    CHECK(read_file(original) == bytes);
    CHECK(names_in(sources.path()) == std::vector<std::string>{"loop.wav"});
    CHECK(names_in(project.path() / "media") == std::vector<std::string>{"loop.wav"});
}

TEST_CASE("The same file imported twice is stored once", "[engine][AUD-2]")
{
    TempFolder sources;
    TempFolder project;
    const auto original = sources.write("loop.wav", Bytes{9, 8, 7});

    const fs::path first = copy_into_project(original, project.path());
    const fs::path second = copy_into_project(original, project.path());
    // Importing the stored copy itself changes nothing either.
    const fs::path third = copy_into_project(project.path() / first, project.path());

    CHECK(second == first);
    CHECK(third == first);
    CHECK(names_in(project.path() / "media") == std::vector<std::string>{"loop.wav"});
}

TEST_CASE("A different file with a name already stored gets a new name", "[engine][AUD-2]")
{
    TempFolder project;
    TempFolder take_1;
    TempFolder take_2;
    TempFolder take_3;
    const auto a = take_1.write("loop.wav", Bytes{1});
    const auto b = take_2.write("loop.wav", Bytes{2});
    const auto c = take_3.write("loop.wav", Bytes{3, 3});

    CHECK(copy_into_project(a, project.path()) == fs::path("media") / "loop.wav");
    CHECK(copy_into_project(b, project.path()) == fs::path("media") / "loop-2.wav");
    CHECK(copy_into_project(c, project.path()) == fs::path("media") / "loop-3.wav");
    // Each is still recognised when imported again.
    CHECK(copy_into_project(b, project.path()) == fs::path("media") / "loop-2.wav");

    CHECK(read_file(project.path() / "media" / "loop-3.wav") == Bytes{3, 3});
    CHECK(names_in(project.path() / "media")
          == std::vector<std::string>{"loop-2.wav", "loop-3.wav", "loop.wav"});
}

TEST_CASE("A file that cannot be read is not imported", "[engine][AUD-2]")
{
    TempFolder project;
    CHECK_THROWS(copy_into_project(project.path() / "missing.wav", project.path()));
    // No media file, partial or whole, is left behind.
    if (fs::exists(project.path() / "media")) {
        CHECK(names_in(project.path() / "media").empty());
    }
}

TEST_CASE("The same bytes under another name are stored once", "[engine][AUD-2]")
{
    TempFolder sources;
    TempFolder project;
    const Bytes bytes{4, 5, 6, 7};
    const auto a = sources.write("kick.wav", bytes);
    const auto b = sources.write("kick copy.wav", bytes);

    const fs::path first = copy_into_project(a, project.path());
    const fs::path second = copy_into_project(b, project.path());

    CHECK(second == first);
    CHECK(names_in(project.path() / "media") == std::vector<std::string>{"kick.wav"});
}

TEST_CASE("A copy still being written is not taken for the same file", "[engine][AUD-2]")
{
    TempFolder sources;
    TempFolder project;
    const Bytes bytes{8, 9, 10};
    // A half-written copy has a name starting with a dot until it is renamed.
    fs::create_directories(project.path() / "media");
    const auto partial = project.path() / "media" / ".snare.wav.part";
    {
        TempFolder scratch;
        fs::copy_file(scratch.write("snare.wav", bytes), partial);
    }
    const auto original = sources.write("snare.wav", bytes);

    const fs::path stored = copy_into_project(original, project.path());

    CHECK(stored == fs::path("media") / "snare.wav");
    CHECK(read_file(project.path() / stored) == bytes);
}

TEST_CASE("A file referenced in place is named by its absolute path and never copied",
          "[engine][AUD-2][PRJ-4]")
{
    TempFolder sources;
    TempFolder project;
    const auto original = sources.write("loop.wav", Bytes{1, 2});

    const fs::path reference = reference_in_place(original);

    CHECK(reference.is_absolute());
    CHECK(fs::equivalent(reference, original));
    CHECK_FALSE(fs::exists(project.path() / "media"));
    CHECK_THROWS(reference_in_place(sources.path() / "missing.wav"));
    // A path through another folder is stored as the plain path to the file.
    fs::create_directories(sources.path() / "sub");
    CHECK(reference_in_place(sources.path() / "sub" / ".." / "loop.wav") == reference);
    CHECK(reference == fs::absolute(original).lexically_normal());
}
