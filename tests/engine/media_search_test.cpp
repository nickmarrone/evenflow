// SPDX-License-Identifier: AGPL-3.0-or-later

// Searching folders for media that went missing (AUD-50).

#include "wav_writer.hpp"

#include <evenflow/engine/media.hpp>
#include <evenflow/engine/media_search.hpp>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstdint>
#include <string>
#include <filesystem>
#include <system_error>
#include <vector>

using evenflow::engine::files_have_same_bytes;
using evenflow::engine::MediaSearchLimits;
using evenflow::engine::same_media_name;
using evenflow::engine::search_media;
using evenflow::test::Bytes;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;

namespace {

Bytes contents(std::uint8_t seed)
{
    return Bytes(64, seed);
}

fs::path put(const fs::path& file, const Bytes& bytes)
{
    fs::create_directories(file.parent_path());
    evenflow::test::write_file(file, bytes);
    return file;
}

} // namespace

TEST_CASE("Names compare without regard to the case of A to Z, the same on every platform",
          "[engine][AUD-50]")
{
    CHECK(same_media_name("media/Loop.WAV", "/elsewhere/loop.wav"));
    CHECK(same_media_name("kick.wav", "kick.wav"));
    CHECK_FALSE(same_media_name("kick.wav", "kick2.wav"));
    CHECK_FALSE(same_media_name("kick.wav", "kick.flac"));
    // Only the name counts, not the folders.
    CHECK(same_media_name("a/b/kick.wav", "c/kick.wav"));
    // Other letters are as they are: no folding beyond A to Z.
    CHECK_FALSE(same_media_name("\xC3\x89t\xC3\xA9.wav", "\xC3\xA9t\xC3\xA9.wav"));
}

TEST_CASE("A search finds the one file of that name", "[engine][AUD-50]")
{
    TempFolder root;
    const fs::path found = put(root.path() / "samples" / "kick.wav", contents(1));
    (void)put(root.path() / "samples" / "snare.wav", contents(2));
    const std::vector<fs::path> folders{root.path()};
    const std::vector<fs::path> wanted{"media/kick.wav"};

    const auto result = search_media(folders, wanted);

    REQUIRE(result.matches.size() == 1);
    REQUIRE(result.matches[0].size() == 1);
    CHECK(fs::equivalent(result.matches[0][0], found));
    CHECK_FALSE(result.cancelled);
    CHECK_FALSE(result.truncated);
    CHECK(result.folders_searched == 2);
}

TEST_CASE("A search goes through the subfolders, however deep, and answers for every missing "
          "file at once",
          "[engine][AUD-50]")
{
    TempFolder root;
    (void)put(root.path() / "a" / "b" / "c" / "deep.wav", contents(1));
    (void)put(root.path() / "top.wav", contents(2));
    const std::vector<fs::path> folders{root.path()};
    const std::vector<fs::path> wanted{"x/deep.wav", "/old/top.wav", "gone.wav"};

    const auto result = search_media(folders, wanted);

    REQUIRE(result.matches.size() == 3);
    CHECK(result.matches[0].size() == 1);
    CHECK(result.matches[1].size() == 1);
    CHECK(result.matches[2].empty()); // none: the clip stays offline
}

TEST_CASE("Several different files of the same name are all offered", "[engine][AUD-50]")
{
    TempFolder root;
    (void)put(root.path() / "one" / "kick.wav", contents(1));
    (void)put(root.path() / "two" / "kick.wav", contents(2));
    const std::vector<fs::path> folders{root.path()};
    const std::vector<fs::path> wanted{"kick.wav"};

    const auto result = search_media(folders, wanted);

    REQUIRE(result.matches[0].size() == 2);
    // In a fixed order, whatever order the disk lists them in.
    CHECK(result.matches[0][0] < result.matches[0][1]);
}

TEST_CASE("Names are found whatever their case", "[engine][AUD-50]")
{
    TempFolder root;
    (void)put(root.path() / "KICK.WAV", contents(1));
    const std::vector<fs::path> folders{root.path()};
    const std::vector<fs::path> wanted{"media/kick.wav"};

    const auto result = search_media(folders, wanted);

    CHECK(result.matches[0].size() == 1);
}

TEST_CASE("Files with identical bytes, and one file reached twice, are not a choice",
          "[engine][AUD-50]")
{
    TempFolder root;
    (void)put(root.path() / "one" / "kick.wav", contents(7));
    (void)put(root.path() / "two" / "kick.wav", contents(7));
    (void)put(root.path() / "three" / "Kick.wav", contents(7));
    const std::vector<fs::path> wanted{"kick.wav"};

    SECTION("the same bytes in three places")
    {
        const std::vector<fs::path> folders{root.path()};
        const auto result = search_media(folders, wanted);
        REQUIRE(result.matches[0].size() == 1);
        // The first in order.
        CHECK(result.matches[0][0].parent_path().filename() == "one");
    }
    SECTION("a folder chosen twice, and one chosen inside another")
    {
        TempFolder other;
        (void)put(other.path() / "x" / "kick.wav", contents(9));
        const std::vector<fs::path> folders{other.path(), other.path() / "x", other.path()};
        const auto result = search_media(folders, wanted);
        CHECK(result.matches[0].size() == 1);
    }
    SECTION("different bytes of the same size are two files")
    {
        (void)put(root.path() / "four" / "kick.wav", contents(8));
        const std::vector<fs::path> folders{root.path()};
        const auto result = search_media(folders, wanted);
        CHECK(result.matches[0].size() == 2);
    }
    SECTION("a hard link is one file")
    {
        TempFolder other;
        (void)put(other.path() / "a" / "kick.wav", contents(3));
        std::error_code error;
        fs::create_hard_link(other.path() / "a" / "kick.wav", other.path() / "kick.wav", error);
        if (error) {
            SUCCEED("this file system has no hard links");
            return;
        }
        const std::vector<fs::path> folders{other.path()};
        CHECK(search_media(folders, wanted).matches[0].size() == 1);
    }
}

TEST_CASE("A link to a folder is not followed, so a loop of them cannot trap the search",
          "[engine][AUD-50]")
{
    TempFolder root;
    (void)put(root.path() / "music" / "kick.wav", contents(1));
    std::error_code error;
    fs::create_directory_symlink(root.path(), root.path() / "music" / "back", error);
    fs::create_directory_symlink(root.path() / "music", root.path() / "again", error);
    if (error) {
        SKIP("this platform cannot make a link to a folder here");
    }
    const std::vector<fs::path> folders{root.path()};
    const std::vector<fs::path> wanted{"kick.wav"};

    const auto result = search_media(folders, wanted);

    REQUIRE(result.matches[0].size() == 1);
    CHECK(result.folders_skipped >= 2);
    CHECK(result.folders_searched == 2);
    CHECK_FALSE(result.truncated);
}

TEST_CASE("A chosen folder that is itself a link is searched", "[engine][AUD-50]")
{
    TempFolder root;
    TempFolder real;
    (void)put(real.path() / "kick.wav", contents(1));
    std::error_code error;
    fs::create_directory_symlink(real.path(), root.path() / "link", error);
    if (error) {
        SKIP("this platform cannot make a link to a folder here");
    }
    const std::vector<fs::path> folders{root.path() / "link"};
    const std::vector<fs::path> wanted{"kick.wav"};

    CHECK(search_media(folders, wanted).matches[0].size() == 1);
}

TEST_CASE("A link to a file is a file", "[engine][AUD-50]")
{
    TempFolder root;
    TempFolder real;
    (void)put(real.path() / "kick.wav", contents(1));
    std::error_code error;
    fs::create_symlink(real.path() / "kick.wav", root.path() / "kick.wav", error);
    if (error) {
        SKIP("this platform cannot make a link to a file here");
    }
    const std::vector<fs::path> folders{root.path()};
    const std::vector<fs::path> wanted{"kick.wav"};

    CHECK(search_media(folders, wanted).matches[0].size() == 1);
}

TEST_CASE("A folder that cannot be read is skipped", "[engine][AUD-50]")
{
    TempFolder root;
    (void)put(root.path() / "open" / "kick.wav", contents(1));
    (void)put(root.path() / "closed" / "kick.wav", contents(2));
    fs::permissions(root.path() / "closed", fs::perms::none);
    std::error_code error;
    // Where the permission is not enforced (running as the super-user, or a
    // file system without it) there is nothing to test.
    const bool enforced = fs::directory_iterator(root.path() / "closed", error) == fs::directory_iterator()
                          && error;
    const std::vector<fs::path> folders{root.path(), root.path() / "not-there"};
    const std::vector<fs::path> wanted{"kick.wav"};

    const auto result = search_media(folders, wanted);

    fs::permissions(root.path() / "closed", fs::perms::owner_all);
    CHECK(result.matches[0].size() >= 1);
    CHECK(result.folders_skipped >= 1); // the folder that is not there, at least
    if (enforced) {
        CHECK(result.matches[0].size() == 1);
        CHECK(result.folders_skipped == 2);
    }
}

TEST_CASE("A search can be cancelled", "[engine][AUD-50]")
{
    TempFolder root;
    (void)put(root.path() / "kick.wav", contents(1));
    const std::vector<fs::path> folders{root.path()};
    const std::vector<fs::path> wanted{"kick.wav"};
    std::atomic<bool> cancel{true};

    const auto result = search_media(folders, wanted, &cancel);

    CHECK(result.cancelled);
    CHECK(result.matches.size() == 1);
    CHECK(result.matches[0].empty());
}

TEST_CASE("Comparing two files can be cancelled", "[engine][AUD-50]")
{
    TempFolder root;
    const fs::path a = put(root.path() / "a.wav", contents(1));
    const fs::path b = put(root.path() / "b.wav", contents(1));
    std::atomic<bool> cancel{false};
    CHECK(files_have_same_bytes(a, b, &cancel));
    cancel = true;
    CHECK_FALSE(files_have_same_bytes(a, b, &cancel));
}

TEST_CASE("A search is bounded in depth, folders and matches", "[engine][AUD-50]")
{
    TempFolder root;
    (void)put(root.path() / "a" / "b" / "c" / "kick.wav", contents(1));
    const std::vector<fs::path> folders{root.path()};
    const std::vector<fs::path> wanted{"kick.wav"};

    SECTION("depth")
    {
        const auto result = search_media(folders, wanted, nullptr, {.max_depth = 2});
        CHECK(result.matches[0].empty());
        CHECK(result.truncated);
        CHECK(search_media(folders, wanted, nullptr, {.max_depth = 3}).matches[0].size() == 1);
    }
    SECTION("folders")
    {
        const auto result = search_media(folders, wanted, nullptr, {.max_folders = 2});
        CHECK(result.matches[0].empty());
        CHECK(result.truncated);
        CHECK(result.folders_searched == 2);
    }
    SECTION("matches")
    {
        for (std::uint8_t n = 0; n < 6; ++n) {
            (void)put(root.path() / ("d" + std::to_string(n)) / "kick.wav", contents(n + 10));
        }
        const auto result = search_media(folders, wanted, nullptr, {.max_matches = 3});
        CHECK(result.matches[0].size() == 3);
        CHECK(result.truncated);
    }
}
