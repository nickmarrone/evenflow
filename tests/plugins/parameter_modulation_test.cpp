// SPDX-License-Identifier: AGPL-3.0-or-later

// Plugin parameters as Destinations (PLG-20, PLG-23, MOD-13): what the recorder
// effect is sent while an LFO moves its parameters. It records every event in
// the Sandbox process (TEST-5).

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/plugin_parameters.hpp>
#include <evenflow/engine/plugin_scan.hpp>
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
#include <numbers>
#include <string>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
constexpr double sample_rate = 48000.0;
const AudioFormat stereo{
    .sample_rate = sample_rate, .max_block_frames = block, .output_channels = 2};

// An Audio Track with the recorder effect, and an LFO.
struct Session {
    tp::ScopedLog log;
    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId track = project.add_audio_track("Bass");
    DeviceId device;
    ModulatorId lfo;
    Engine engine;

    explicit Session(double rate_hz, tp::Format format = tp::Format::clap)
        : device(project.add_plugin_effect(track,
                                           found_plugin(tp::Kind::recorder_effect, format))),
          lfo(project.add_lfo(track))
    {
        project.set_lfo_rate(lfo, rate_hz);
        engine.set_plugin_hosting(
            PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                          .plugins = {found_plugin(tp::Kind::recorder_effect, tp::Format::clap),
                                      found_plugin(tp::Kind::recorder_effect, tp::Format::vst3)},
                          .wait = 10s,
                          .loading = PluginLoading::blocking});
    }

    AmountId map(std::uint32_t parameter, double strength)
    {
        return project.add_offset(lfo, PluginParameterDestination{device, parameter}, strength);
    }

    [[nodiscard]] std::vector<tp::LoggedEvent> events(const std::string& kind) const
    {
        return tp::events_of_kind(tp::read_recorder_log(log.path()), kind);
    }
};

std::size_t frame_of(const tp::LoggedEvent& event)
{
    return static_cast<std::size_t>(event.integer("block")) * block
           + static_cast<std::size_t>(event.integer("offset"));
}

double sine(double rate_hz, std::size_t frame)
{
    return std::sin(2.0 * std::numbers::pi * rate_hz * static_cast<double>(frame) / sample_rate);
}

} // namespace

TEST_CASE("An LFO on a CLAP parameter reaches the plugin as modulation at its frames",
          "[engine][PLG-20][PLG-23][MOD-2][MOD-13][test_plugins][TEST-5]")
{
    Session session(100.0);
    (void)session.map(tp::param_tone, 0.25);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(4 * block);

    // From 0 to 1 in all, so a quarter of it either way.
    const auto sent = session.events("param_mod");
    REQUIRE(sent.size() >= 4 * block / PluginParameters::point_spacing - 1);
    std::size_t before = 0;
    for (const auto& event : sent) {
        CHECK(event.integer("param") == tp::param_tone);
        CHECK(event.real("amount") == Approx(0.25 * sine(100.0, frame_of(event))).margin(1e-9));
        CHECK(frame_of(event) - before <= PluginParameters::point_spacing);
        before = frame_of(event);
    }
    CHECK(4 * block - before <= PluginParameters::point_spacing);
    // Its value stays its own.
    CHECK(session.events("param_value").empty());
    CHECK(session.engine.modulated_parameter(session.device, tp::param_tone).value_or(-1.0)
          == Approx(0.5 + 0.25 * sine(100.0, 4 * block - 1)));
    CHECK_FALSE(session.engine.modulated_parameter(session.device, tp::param_gain));
}

TEST_CASE("A value set while a parameter is modulated moves it at once, and stays in its range",
          "[engine][PLG-20][PLG-23][MOD-2][test_plugins][TEST-5]")
{
    Session session(100.0);
    (void)session.map(tp::param_tone, 0.25);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);
    REQUIRE(session.engine.set_plugin_parameter(session.device, tp::param_tone, 0.9));
    REQUIRE(session.engine.plugin_parameter(session.device, tp::param_tone));
    CHECK(session.engine.plugin_parameter(session.device, tp::param_tone)->value == 0.9);
    (void)renderer.render(2 * block);

    const auto values = session.events("param_value");
    REQUIRE(values.size() == 1);
    CHECK(frame_of(values[0]) == 2 * block);
    CHECK(values[0].real("value") == 0.9);
    std::size_t clamped = 0;
    for (const auto& event : session.events("param_mod")) {
        const double base = frame_of(event) < 2 * block ? 0.5 : 0.9;
        const double asked = base + 0.25 * sine(100.0, frame_of(event));
        clamped += asked > 1.0 ? 1U : 0U;
        CHECK(base + event.real("amount") == Approx(std::clamp(asked, 0.0, 1.0)).margin(1e-9));
    }
    CHECK(clamped > 0);
}

TEST_CASE("A Range mapping holds a parameter where it says, whatever its value is set to",
          "[engine][PLG-23][MOD-3][MOD-5][test_plugins][TEST-5]")
{
    Session session(100.0);
    session.project.set_amount_range(session.map(tp::param_gain, 0.25), -20.0, -10.0);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(block);
    REQUIRE(session.engine.set_plugin_parameter(session.device, tp::param_gain, -6.0));
    (void)renderer.render(block);

    const auto sent = session.events("param_mod");
    REQUIRE(sent.size() > block / PluginParameters::point_spacing);
    for (const auto& event : sent) {
        const double value = frame_of(event) < block ? 0.0 : -6.0;
        CHECK(value + event.real("amount")
              == Approx(-15.0 + 5.0 * sine(100.0, frame_of(event))).margin(1e-9));
    }
}

TEST_CASE("Modulation that does not move is sent once, and again when the plugin starts anew",
          "[engine][PLG-23][MOD-3][test_plugins][TEST-5]")
{
    Session session(100.0);
    session.project.set_amount_range(session.map(tp::param_gain, 0.25), -15.0, -15.0);
    {
        OfflineRenderer renderer(session.engine, stereo);
        session.engine.update(session.project);
        (void)renderer.render(3 * block);
        // An edit elsewhere changes nothing for the plugin.
        (void)session.project.add_audio_track("Drums");
        session.engine.update(session.project);
        (void)renderer.render(3 * block);
    }
    auto sent = session.events("param_mod");
    REQUIRE(sent.size() == 1);
    CHECK(frame_of(sent[0]) == 0);
    CHECK(sent[0].real("amount") == Approx(-15.0));

    OfflineRenderer slower(session.engine, {.sample_rate = 44100.0,
                                            .max_block_frames = block,
                                            .output_channels = 2});
    (void)slower.render(block);
    sent = session.events("param_mod");
    REQUIRE(sent.size() == 2);
    CHECK(sent[1].real("amount") == Approx(-15.0));
}

TEST_CASE("A removed Amount lets go of a parameter without a jump, and leaves its value alone",
          "[engine][PLG-23][MOD-12][RT-2][test_plugins][TEST-5]")
{
    Session session(20.0);
    const AmountId amount = session.map(tp::param_tone, 0.25);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(block); // about the top of the sine
    const double top = session.events("param_mod").back().real("amount");
    REQUIRE(top > 0.2);
    session.project.remove_amount(amount);
    session.engine.update(session.project);
    (void)renderer.render(8 * block);

    const auto sent = session.events("param_mod");
    CHECK(sent.back().real("amount") == 0.0);
    CHECK(frame_of(sent.back()) < 8 * block);
    const auto after = std::find_if(sent.begin(), sent.end(), [](const auto& event) {
        return frame_of(event) >= block;
    });
    REQUIRE(after != sent.end());
    CHECK(std::distance(after, sent.end()) > 2);
    CHECK(after->real("amount") > 0.5 * top);
    CHECK(session.events("param_value").empty());
    CHECK_FALSE(session.engine.modulated_parameter(session.device, tp::param_tone));
}

TEST_CASE("An edit goes on with a parameter's modulation where it was",
          "[engine][PLG-23][MOD-13][RT-2][test_plugins][TEST-5]")
{
    Session session(100.0);
    (void)session.map(tp::param_tone, 0.25);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);
    (void)session.project.add_audio_track("Drums");
    session.engine.update(session.project);
    (void)renderer.render(2 * block);

    for (const auto& event : session.events("param_mod")) {
        CHECK(event.real("amount") == Approx(0.25 * sine(100.0, frame_of(event))).margin(1e-9));
    }
}

TEST_CASE("A switched-off effect is sent no modulation, and is where it should be once it is on",
          "[engine][PLG-23][TRK-3][test_plugins][TEST-5]")
{
    Session session(100.0);
    (void)session.map(tp::param_tone, 0.25);
    session.project.set_device(session.track, session.device, &PluginDevice::enabled, false);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);
    CHECK(session.events("param_mod").empty());

    session.project.set_device(session.track, session.device, &PluginDevice::enabled, true);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);
    const auto sent = session.events("param_mod");
    REQUIRE_FALSE(sent.empty());
    for (const auto& event : sent) {
        // Its own blocks are counted from when it was switched on.
        CHECK(event.real("amount")
              == Approx(0.25 * sine(100.0, 2 * block + frame_of(event))).margin(1e-9));
    }
}

TEST_CASE("An Amount on a parameter that takes no modulation does nothing",
          "[engine][PLG-20][PLG-23][test_plugins][TEST-5]")
{
    Session session(100.0, GENERATE(tp::Format::clap, tp::Format::vst3));
    (void)session.map(tp::param_mode, 0.25);
    (void)session.map(12345, 0.25);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);

    CHECK(session.events("param_mod").empty());
    CHECK(session.events("param_value").empty());
    CHECK_FALSE(session.engine.modulated_parameter(session.device, tp::param_mode));
    CHECK_FALSE(session.engine.plugin_parameter(session.device, 12345));
    CHECK_FALSE(session.engine.set_plugin_parameter(session.device, 12345, 1.0));
}
