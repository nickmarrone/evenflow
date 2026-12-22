// SPDX-License-Identifier: AGPL-3.0-or-later

// Chains that hold both effects that come with Evenflow, which run in the engine,
// and plugins, which run in their Sandboxes (TRK-1, PLG-11): whatever the mix, the
// sound goes through them in chain order. Chains of the former alone are in
// tests/engine/effect_playback_test.cpp.

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <string>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::same_bits;
using evenflow::test::TempFolder;
using evenflow::test::test_clip;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
constexpr std::size_t length = 8 * block;
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

// What a chain is written as here: a letter per device.
//   p  a plugin that lets the sound through as it is
//   o  the same, switched off
//   m  a plugin that is not installed
//   l  a utility that puts the left side on both
//   s  a utility that swaps the sides
//   d  a utility that turns the left side's phase round
void add_chain(Project& project, TrackId to, const std::string& chain)
{
    const PluginInfo plugin = found_plugin(tp::Kind::recorder_effect, tp::Format::clap);
    for (const char device : chain) {
        if (device == 'p' || device == 'o' || device == 'm') {
            (void)project.add_device(
                to, PluginDevice{.role = PluginRole::effect,
                                 .format = plugin.format,
                                 .plugin_id = device == 'm' ? "org.example.missing" : plugin.id,
                                 .name = plugin.name,
                                 .enabled = device != 'o'});
        } else {
            EffectDevice made = EffectDevice::of(EffectKind::utility);
            if (device == 'd') {
                made.values[UtilitySetting::phase_left] = 1.0;
            } else {
                made.values[UtilitySetting::sides] =
                    static_cast<double>(device == 'l' ? UtilitySides::left : UtilitySides::swapped);
            }
            (void)project.add_device(to, made);
        }
    }
}

RenderedChannels played(bool on_main, const std::string& chain)
{
    TempFolder sources;
    TempFolder folder;
    Project project(folder.path());
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = project.add_audio_track("Audio");
    const auto file = sources.write("clip.wav", float_wav_file(48000, test_clip(length)));
    const ClipId clip = project.import_audio_clip(track, 0, file).id;
    const TrackId at = on_main ? main_track : track;
    add_chain(project, at, chain);

    Engine engine;
    engine.plugins().set_hosting(
        PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                      .plugins = {found_plugin(tp::Kind::recorder_effect, tp::Format::clap)},
                      .wait = 10s,
                      .loading = PluginLoading::blocking,
                      .sandbox_mode = SandboxMode::shared});
    OfflineRenderer renderer(engine, stereo);
    engine.update(project);
    REQUIRE(engine.launch_clip(track, clip));
    return renderer.render(length);
}

} // namespace

TEST_CASE("Plugins and Evenflow's own effects in one chain play in its order",
          "[engine][FX-1][TRK-1][PLG-11][test_plugins][TEST-5]")
{
    const bool on_main = GENERATE(false, true);
    const std::string own = GENERATE("ls", "sl", "lds", "sdl");
    const RenderedChannels expected = played(on_main, own);

    // A plugin in every place, and in several.
    std::vector<std::string> chains;
    for (std::size_t n = 0; n <= own.size(); ++n) {
        for (const std::string plugins : {"p", "pp", "o", "op", "po"}) {
            chains.push_back(own.substr(0, n) + plugins + own.substr(n));
        }
    }
    std::string between = "p";
    for (const char device : own) {
        between += std::string{device} + "p";
    }
    chains.push_back(between);
    for (const std::string& chain : chains) {
        INFO(chain << " beside " << own);
        const RenderedChannels heard = played(on_main, chain);
        CHECK(same_bits(heard[0], expected[0]));
        CHECK(same_bits(heard[1], expected[1]));
    }
    CHECK(std::ranges::any_of(expected[0], [](float sample) { return sample != 0.0f; }));
}

TEST_CASE("A chain with a plugin that is not installed is silent whatever else it holds",
          "[engine][FX-1][PLG-50][test_plugins][TEST-5]")
{
    const bool on_main = GENERATE(false, true);
    const std::string chain = GENERATE("lm", "ml", "lpmsp", "pmls");
    INFO(chain << (on_main ? " on Main" : " on a track"));
    for (const std::vector<float>& side : played(on_main, chain)) {
        CHECK(std::ranges::all_of(side, [](float sample) { return sample == 0.0f; }));
    }
}
