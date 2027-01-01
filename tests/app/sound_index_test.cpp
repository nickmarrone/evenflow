// SPDX-License-Identifier: AGPL-3.0-or-later

// What the browser knows: the list of sounds, the search and the tags (BRW-2 to BRW-5, BRW-11).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/browser_marks.hpp>
#include <evenflow/app/browser_search.hpp>
#include <evenflow/app/sound_index.hpp>

#include <evenflow/engine/audio_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::app;
using namespace std::chrono_literals;
using evenflow::test::TempFolder;
using State = SoundIndex::State;

namespace {

namespace fs = std::filesystem;

void write_sound(const fs::path& file, std::size_t frames)
{
    fs::create_directories(file.parent_path());
    evenflow::engine::write_audio_file(file, evenflow::engine::AudioData(48'000, {std::vector<float>(frames)}));
}

template <class Condition>
[[nodiscard]] bool wait(SoundIndex& index, Condition condition)
{
    const auto end = std::chrono::steady_clock::now() + 30s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > end) {
            return false;
        }
        std::this_thread::sleep_for(2ms);
        index.poll();
    }
    return true;
}

[[nodiscard]] bool wait_state(SoundIndex& index, std::size_t folder, State state)
{
    return wait(index, [&] { return index.folders()[folder].state == state; });
}

std::vector<std::string> names(const SoundIndex& index, std::size_t folder)
{
    std::vector<std::string> all;
    for (const SoundFile& file : *index.folders()[folder].files) {
        all.push_back(file.path.filename().string());
    }
    std::ranges::sort(all);
    return all;
}

} // namespace

TEST_CASE("The folders that the user adds are listed, and nothing else", "[app][BRW-2][BRW-4]")
{
    const TempFolder place;
    const fs::path sounds = place.path() / "Sounds";
    write_sound(sounds / "Kick.wav", 24'000);
    write_sound(sounds / "Loops" / "Break.WAV", 48'000);
    write_sound(sounds / ".hidden" / "No.wav", 100);
    write_sound(place.path() / "Outside.wav", 100);
    std::ofstream(sounds / "Notes.txt") << "text";
    std::ofstream(sounds / "Broken.wav") << "not a sound";
    std::ofstream(sounds / "Tune.mid") << "MThd";

    SoundIndex index(place.path() / "cache");
    index.set_folders({sounds, sounds});
    REQUIRE(index.folders().size() == 1);
    REQUIRE(wait_state(index, 0, State::ready));
    CHECK(names(index, 0) == std::vector<std::string>{"Break.WAV", "Kick.wav", "Tune.mid"});
    const auto& files = *index.folders()[0].files;
    const auto kick = std::ranges::find(files, sounds / "Kick.wav", &SoundFile::path);
    REQUIRE(kick != files.end());
    CHECK(kick->seconds == 0.5);
    CHECK(kick->sample_rate == 48'000);
    CHECK(kick->channels == 1);
    CHECK_FALSE(kick->content.empty());
    CHECK(sound_files_from_text(to_text(files)) == files);
    CHECK(sound_files_from_text("something else").empty());

    // What changes is seen, and what does not is not read again.
    write_sound(sounds / "Loops" / "New.wav", 4'800);
    fs::remove(sounds / "Kick.wav");
    index.look_again();
    REQUIRE(wait(index, [&] {
        return names(index, 0) == std::vector<std::string>{"Break.WAV", "New.wav", "Tune.mid"};
    }));
    REQUIRE(wait_state(index, 0, State::ready));
    const std::uint64_t version = index.version();
    index.pause = 0ms;
    index.poll();
    for (int n = 0; n < 50; ++n) {
        std::this_thread::sleep_for(2ms);
        index.poll();
    }
    CHECK(index.version() == version);
}

TEST_CASE("The list is there at the next start, also of a drive that is missing", "[app][BRW-4]")
{
    const TempFolder place;
    const fs::path sounds = place.path() / "Drive";
    write_sound(sounds / "Kick.wav", 24'000);
    {
        SoundIndex index(place.path() / "cache");
        index.set_folders({sounds});
        REQUIRE(wait_state(index, 0, State::ready));
    }
    fs::rename(sounds, place.path() / "Away");
    SoundIndex index(place.path() / "cache");
    index.set_folders({sounds});
    REQUIRE(wait_state(index, 0, State::missing));
    CHECK(names(index, 0) == std::vector<std::string>{"Kick.wav"});

    fs::rename(place.path() / "Away", sounds);
    index.look_again();
    REQUIRE(wait_state(index, 0, State::ready));
    CHECK(names(index, 0) == std::vector<std::string>{"Kick.wav"});
}

TEST_CASE("A folder that does not answer holds nothing up", "[app][BRW-11][acceptance]")
{
    const TempFolder place;
    write_sound(place.path() / "Stuck" / "Far.wav", 100);
    write_sound(place.path() / "Quick" / "Near.wav", 100);
    // The thread may outlive the index, so it holds what it waits for.
    const auto answers = std::make_shared<std::atomic<bool>>(false);
    const auto over = std::make_shared<std::atomic<bool>>(false);
    {
        SoundIndex index({});
        index.patience = 50ms;
        index.on_read = [answers, over](const fs::path& folder) {
            while (folder.filename() == "Stuck" && !*answers) {
                std::this_thread::sleep_for(1ms);
            }
            *over = folder.filename() == "Stuck";
        };
        index.set_folders({place.path() / "Stuck", place.path() / "Quick"});
        REQUIRE(wait_state(index, 1, State::ready));
        CHECK(names(index, 1) == std::vector<std::string>{"Near.wav"});
        REQUIRE(wait_state(index, 0, State::silent));
        CHECK(names(index, 0).empty());

        SECTION("and is there once it does")
        {
            *answers = true;
            REQUIRE(wait_state(index, 0, State::ready));
            CHECK(names(index, 0) == std::vector<std::string>{"Far.wav"});
        }
        SECTION("nor when the app is closed") {}
    }
    *answers = true;
    while (!*over) { // before its folder is taken away
        std::this_thread::sleep_for(1ms);
    }
}

TEST_CASE("The search finds parts of all that is known, the best first", "[app][BRW-3]")
{
    BrowserSearch search;
    search.add("Big Kick", "Drums/808 punchy");
    search.add("Snare", "Drums/Kick and Snare");
    search.add("Kick 01", "Drums/909");
    search.add("Caf\u00c9 \u017bagiel", "Field");
    using Found = std::vector<std::size_t>;
    CHECK(search.find("kick") == Found{2, 0, 1});
    CHECK(search.find("  KICK drums ") == Found{0, 1, 2});
    CHECK(search.find("80 pun") == Found{0});
    CHECK(search.find("cafe") == Found{3});
    CHECK(search.find("caf\u00e9 zag") == Found{3});
    CHECK(search.find("kick zz").empty());
    CHECK(search.find(" ") == Found{0, 1, 2, 3});
}

TEST_CASE("100 000 files are searched within 100 ms", "[app][BRW-3][acceptance][serial]")
{
    BrowserSearch search;
    for (int n = 0; n < 100'000; ++n) {
        const std::string number = std::to_string(n);
        search.add("Sample " + number + (n % 7 == 0 ? " Kick" : " Texture") + " 120 bpm.wav",
                   "/home/somebody/Music/Samples/Library " + std::to_string(n % 90)
                       + "/Drums and more/" + number + " warm long");
    }
    for (const char* query : {"", "s", "kick", "warm library 12 kick", "nothing has this"}) {
        INFO(query);
        // The best of three, as something else may run beside it.
        auto best = std::chrono::steady_clock::duration::max();
        for (int n = 0; n < 3; ++n) {
            const auto from = std::chrono::steady_clock::now();
            const auto found = search.find(query);
            best = std::min(best, std::chrono::steady_clock::now() - from);
            CHECK(found.empty() == (std::string(query) == "nothing has this"));
        }
        CHECK(best < 100ms);
    }
}

TEST_CASE("Tags and favourites are kept, and go with a file that is moved", "[app][BRW-5]")
{
    const TempFolder place;
    const fs::path sounds = place.path() / "Sounds";
    const fs::path kept = place.path() / "settings" / "tags";
    write_sound(sounds / "Kick.wav", 24'000);
    write_sound(sounds / "Snare.wav", 12'000);
    SoundIndex index({});
    index.set_folders({sounds});
    REQUIRE(wait_state(index, 0, State::ready));
    const std::string kick = index.folders()[0].files->at(0).content;
    const auto time = fs::last_write_time(sounds / "Kick.wav");
    {
        BrowserMarks marks(kept);
        CHECK(marks.set_tags(kick, {" warm ", "deep", "", "warm", "a\ttab"}).empty());
        CHECK(marks.set_favourite(kick, true).empty());
        CHECK(marks.set_favourite("device:Delay", true).empty());
        CHECK(marks.set_favourite("device:Reverb", true).empty());
        CHECK(marks.set_favourite("device:Reverb", false).empty());
        CHECK_FALSE(marks.set_favourite("", true).empty());
    }
    CHECK((fs::last_write_time(sounds / "Kick.wav") == time)); // libc++ cannot print them

    fs::create_directories(sounds / "Other");
    fs::rename(sounds / "Kick.wav", sounds / "Other" / "Boom.wav");
    index.look_again();
    REQUIRE(wait(index, [&] {
        return names(index, 0) == std::vector<std::string>{"Boom.wav", "Snare.wav"};
    }));
    const BrowserMarks marks(kept);
    for (const SoundFile& file : *index.folders()[0].files) {
        CHECK(marks.of(file.content).favourite == (file.path.filename() == "Boom.wav"));
    }
    CHECK(marks.of(kick).tags == std::vector<std::string>{"a\ttab", "deep", "warm"});
    CHECK(marks.of("device:Delay").favourite);
    CHECK_FALSE(marks.of("device:Reverb").favourite);
    CHECK(marks.tags() == std::vector<std::string>{"a\ttab", "deep", "warm"});
}
