// SPDX-License-Identifier: AGPL-3.0-or-later

// What is chosen in the browser is made ready beside the window, and heard (BRW-8, BRW-11).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/browser_preview.hpp>
#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

struct Rig {
    TempFolder folder;
    engine::Engine engine;
    engine::OfflineRenderer renderer{
        engine, {.sample_rate = 48'000.0, .max_block_frames = 128, .output_channels = 2}};
    BrowserPreview preview{engine, folder.path()};
    const engine::PreviewTime time{engine::Tempo::from_bpm(120.0), engine::TimeSignature{}};

    std::filesystem::path sound(const std::string& name, float level)
    {
        const auto file = folder.path() / name;
        engine::write_audio_file(
            file, engine::AudioData(48'000, {std::vector<float>(48'000, level)}));
        return file;
    }
    // Polls until the engine has a sound or a problem comes, and returns that.
    std::string wait()
    {
        const auto end = std::chrono::steady_clock::now() + 30s;
        while (std::chrono::steady_clock::now() < end) {
            std::string problem = preview.poll();
            if (!problem.empty() || engine.sound_preview().busy()) {
                return problem;
            }
            std::this_thread::sleep_for(1ms);
        }
        FAIL("nothing was made ready");
        return {};
    }
    float heard() { return renderer.render(1280)[0].back(); }
};

} // namespace

TEST_CASE("A sound that is chosen is heard, and of several the last", "[app][BRW-8]")
{
    Rig rig;
    rig.preview.set({.on = true, .in_time = false, .volume = 1.0});
    const auto one = rig.sound("One.wav", 0.25F);
    const auto two = rig.sound("Two.wav", 0.5F);
    rig.preview.play(one, rig.time);
    CHECK(rig.preview.busy());
    std::this_thread::sleep_for(100ms); // it is ready by now, and waits to be handed over
    CHECK(rig.preview.busy());
    CHECK(rig.wait().empty());
    CHECK(rig.heard() == 0.25F);
    for (int n = 0; n < 20; ++n) {
        rig.preview.play(one, rig.time);
    }
    rig.preview.play(two, rig.time);
    const auto end = std::chrono::steady_clock::now() + 30s;
    while (rig.heard() != 0.5F && std::chrono::steady_clock::now() < end) {
        CHECK(rig.preview.poll().empty());
        std::this_thread::sleep_for(1ms);
    }
    CHECK(rig.heard() == 0.5F);
    rig.preview.stop();
    (void)rig.heard();
    CHECK(rig.heard() == 0.0F);
    CHECK_FALSE(rig.preview.busy());

    rig.preview.play(rig.folder.path() / "Gone.wav", rig.time);
    CHECK(rig.wait().starts_with("\"Gone.wav\" cannot be heard"));
}

TEST_CASE("The preview's settings are kept, and switched off it is silent", "[app][BRW-8]")
{
    Rig rig;
    CHECK(rig.preview.settings() == BrowserPreview::Settings{});
    const BrowserPreview::Settings wanted{.on = false, .in_time = true, .volume = 0.3};
    CHECK(rig.preview.set(wanted).empty());
    rig.preview.play(rig.sound("One.wav", 0.25F), rig.time);
    CHECK_FALSE(rig.preview.busy());
    engine::Engine other;
    const BrowserPreview next{other, rig.folder.path()};
    CHECK(next.settings() == wanted);
    CHECK(other.sound_preview().volume() == 0.3);
}
