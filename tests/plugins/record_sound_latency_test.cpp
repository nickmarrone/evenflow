// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording what comes in beside plugins with latency: all that is heard is late by theirs,
// and what is played to it too (REC-12).

#include "../support/samples.hpp"
#include "clip_session.hpp"
#include "playback_support.hpp"
#include "common/plugin_spec.hpp"
#include "../app/recording_bench.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <cmath>

using namespace evenflow::test;
namespace tp = evenflow::test_plugins;

TEST_CASE("What is played to a click lies on its beats beside plugins with latency",
          "[app][REC-12][TEST-18][test_plugins]")
{
    const std::uint32_t buffer = GENERATE(16u, 441u, 4096u);
    CAPTURE(buffer);
    const PluginInfo latent = found_plugin(tp::Kind::latent_effect, tp::Format::clap);
    Bench bench(buffer, {.input = 2'500, .output = 3'100}, 0, [&](Bench& of) {
        of.engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                      .plugins = {latent},
                                                      .wait = std::chrono::seconds(10),
                                                      .loading = PluginLoading::blocking});
        const TrackId late = of.project().add_audio_track("Late");
        for (int n = 0; n < 8; ++n) { // 2048 samples in all
            (void)of.project().add_plugin_effect(late, latent);
        }
    });
    bench.clicks(beat, 6);
    const TrackId track = bench.armed("Voice", "Mic");
    REQUIRE(bench.engine.compensated_latency() >= 2'048);
    bench.start();
    bench.run(3 * second);
    REQUIRE(bench.stop().written);
    REQUIRE(bench.clips(track).size() == 1);
    const TimelineClip& clip = bench.clips(track).front();
    const auto found = clicks_in(audio(clip).audio->channel(0));
    REQUIRE(found.size() >= 4);
    for (std::size_t n = 0; n < found.size(); ++n) {
        const double at = frame_at(clip, beat + static_cast<Tick>(n) * beat);
        CHECK(std::abs(at - static_cast<double>(found[n])) <= 1.0);
    }
}
