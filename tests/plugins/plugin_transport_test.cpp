// SPDX-License-Identifier: AGPL-3.0-or-later

// What plugins are told of the transport (PLG-73, TEST-17): the place of the sound they get,
// also behind plugins with latency, and what changes in the middle of a block.

#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using Catch::Approx;
using evenflow::test::copy_to_timeline;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

constexpr std::int64_t rate = 48'000;
constexpr std::size_t block = 512;
// Two of the latent effect, which reports 256.
constexpr std::int64_t latency = 512;
constexpr Tick quarter = ticks_per_quarter_note;

// What a plugin should be told of the sound that would be heard `frame` frames after the
// start, were there no latency.
struct Expected {
    bool playing = true;
    double tempo = 120.0;
    double beats = 0.0;
    double bar_start = 0.0;
    int numerator = 4;
};

// An Audio Track with a sound on the Timeline, and a plugin that writes down what it is told,
// two that delay, and another that writes.
struct Rig {
    explicit Rig(tp::Format format)
    {
        const std::vector<float> steady(static_cast<std::size_t>(8 * rate), 0.25F);
        const auto file = sources.write("steady.wav", float_wav_file(48'000, {steady}));
        clip = project.import_audio_clip(track, 0, file).id;
        copy_to_timeline(project, clip, track, 0);
        const PluginInfo recorder = found_plugin(tp::Kind::recorder_effect, format);
        const PluginInfo latent = found_plugin(tp::Kind::latent_effect);
        engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                   .plugins = {recorder, latent},
                                                   .wait = 10s,
                                                   .loading = PluginLoading::blocking});
        (void)project.add_plugin_effect(track, recorder);
        (void)project.add_plugin_effect(track, latent);
        (void)project.add_plugin_effect(track, latent);
        (void)project.add_plugin_effect(track, recorder);
    }

    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_audio_track("Audio");
    ClipId clip{};
    Engine engine;
};

// Checks all that the two recorders wrote down, and returns on which frames of the sound the
// second was told something in the middle of a block.
std::vector<std::int64_t> check(const std::filesystem::path& log,
                                const std::function<Expected(std::int64_t)>& expected)
{
    const std::string recorder{tp::spec_for(tp::Kind::recorder_effect).clap_id}; // in both
    // The frames each has had before the block it is in, by instance.
    struct Heard {
        std::int64_t block = -1;
        std::int64_t before = 0;
        std::int64_t frames = 0;
    };
    std::map<std::int64_t, Heard> heard;
    std::vector<std::int64_t> inside;
    for (const tp::LoggedEvent& event : tp::events_of_kind(tp::read_recorder_log(log), "transport")) {
        if (event.text("plugin") != recorder) {
            continue;
        }
        const std::int64_t instance = event.integer("instance");
        Heard& own = heard[instance];
        if (event.integer("block") != own.block) {
            CHECK(event.integer("block") == own.block + 1); // it is told in every block
            CHECK(event.integer("offset") == 0);
            own.before += own.frames;
            own.block = event.integer("block");
            own.frames = event.integer("frames");
        }
        const bool behind = instance != heard.begin()->first;
        const std::int64_t frame =
            own.before + event.integer("offset") - (behind ? latency : 0);
        if (behind && event.integer("offset") != 0) {
            inside.push_back(frame);
        }
        CAPTURE(instance, frame);
        const Expected right = expected(frame);
        CHECK(event.integer("playing") == (right.playing ? 1 : 0));
        CHECK(event.integer("numerator") == right.numerator);
        CHECK(event.integer("denominator") == 4);
        CHECK(event.real("tempo") == right.tempo);
        CHECK(event.real("beats") == Approx(right.beats).margin(1.0e-5));
        CHECK(event.real("bar_start") == Approx(right.bar_start).margin(1.0e-5));
        CHECK(event.real("seconds") == Approx(right.beats * 60.0 / right.tempo).margin(5.0e-5));
    }
    REQUIRE(heard.size() == 2);
    CHECK(heard.begin()->second.block > 100);
    return inside;
}

} // namespace

TEST_CASE("Plugins are told the place of their sound, behind latency and as a Scene changes it",
          "[engine][PLG-73][TEST-17][test_plugins]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const tp::ScopedLog log;
    const tp::ScopedEnvironment told(tp::recorder_log_transport_env, "1");
    {
        Rig rig(format);
        rig.project.set_scene_tempo(0, Tempo::from_bpm(90.0));
        rig.project.set_scene_time_signature(0, TimeSignature{.numerator = 3, .denominator = 4});
        rig.engine.update(rig.project);
        OfflineRenderer renderer(rig.engine, {.sample_rate = static_cast<double>(rate),
                                              .max_block_frames = block,
                                              .output_channels = 2});
        REQUIRE(rig.engine.transport().play());
        (void)renderer.render(10 * block);
        REQUIRE(rig.engine.launch_scene(rig.project.scenes()[0].id)); // on the second bar
        (void)renderer.render(static_cast<std::size_t>(5 * rate));
    }
    const auto inside = check(log.path(), [](std::int64_t frame) {
        constexpr std::int64_t change = 2 * rate;
        const auto at = static_cast<double>(frame);
        if (frame < 0) {
            return Expected{.playing = false};
        }
        if (frame < change) {
            return Expected{.beats = at / 24'000.0};
        }
        const double beats = 4.0 + (at - static_cast<double>(change)) / 32'000.0;
        return Expected{.tempo = 90.0,
                        .beats = beats,
                        .bar_start = 4.0 + 3.0 * std::floor((beats - 4.0) / 3.0),
                        .numerator = 3};
    });
    if (format == tp::Format::clap) {
        // On its sample.
        CHECK(std::ranges::find(inside, 2 * rate) != inside.end());
    } else {
        CHECK(inside.empty());
    }
}

TEST_CASE("Plugins are told of the loop range, and where they are as it goes round",
          "[engine][PLG-73][TEST-17][TR-19][test_plugins]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const tp::ScopedLog log;
    const tp::ScopedEnvironment told(tp::recorder_log_transport_env, "1");
    {
        Rig rig(format);
        rig.project.set_loop_range({.start = quarter, .end = 3 * quarter});
        rig.project.set_loops(true);
        rig.engine.update(rig.project);
        OfflineRenderer renderer(rig.engine, {.sample_rate = static_cast<double>(rate),
                                              .max_block_frames = block,
                                              .output_channels = 2});
        REQUIRE(rig.engine.transport().play());
        (void)renderer.render(static_cast<std::size_t>(4 * rate));
    }
    const auto inside = check(log.path(), [](std::int64_t frame) {
        if (frame < 0) {
            return Expected{.playing = false};
        }
        const double beats = static_cast<double>(frame) / 24'000.0;
        return Expected{.beats = beats < 3.0 ? beats : 1.0 + std::fmod(beats - 3.0, 2.0)};
    });
    if (format == tp::Format::clap) {
        CHECK(std::ranges::find(inside, 3 * rate / 2) != inside.end());
        CHECK(std::ranges::find(inside, 5 * rate / 2) != inside.end());
    }
    for (const tp::LoggedEvent& event :
         tp::events_of_kind(tp::read_recorder_log(log.path()), "transport")) {
        if (event.integer("playing") == 1) {
            CHECK(event.integer("loops") == 1);
            CHECK(event.real("loop_start") == 1.0);
            CHECK(event.real("loop_end") == 3.0);
        }
    }
}
