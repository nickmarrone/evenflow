// SPDX-License-Identifier: AGPL-3.0-or-later

// Plugin parameters as Destinations (PLG-20, PLG-23, MOD-13): what the recorder
// effect is sent while an LFO moves its parameters. It records every event in
// the Sandbox process (TEST-5).

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"
#include "plugin_state_support.hpp"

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
        engine.plugins().set_hosting(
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
    CHECK(session.engine.modulated(PluginParameterDestination{session.device, tp::param_tone}).value_or(-1.0)
          == Approx(0.5 + 0.25 * sine(100.0, 4 * block - 1)));
    CHECK_FALSE(session.engine.modulated(PluginParameterDestination{session.device, tp::param_gain}));
}

TEST_CASE("A value set while a parameter is modulated moves it at once, and stays in its range",
          "[engine][PLG-20][PLG-23][MOD-2][test_plugins][TEST-5]")
{
    Session session(100.0);
    (void)session.map(tp::param_tone, 0.25);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);
    REQUIRE(session.engine.plugins().set_parameter(session.device, tp::param_tone, 0.9));
    REQUIRE(session.engine.plugins().parameter(session.device, tp::param_tone));
    CHECK(session.engine.plugins().parameter(session.device, tp::param_tone)->value == 0.9);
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
    REQUIRE(session.engine.plugins().set_parameter(session.device, tp::param_gain, -6.0));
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
    CHECK_FALSE(session.engine.modulated(PluginParameterDestination{session.device, tp::param_tone}));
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

TEST_CASE("An LFO on a VST3 parameter reaches the plugin as points that follow it",
          "[engine][PLG-20][PLG-23][MOD-2][MOD-13][test_plugins][TEST-5]")
{
    Session session(100.0, tp::Format::vst3);
    (void)session.map(tp::param_tone, 0.25);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(4 * block);

    const auto sent = session.events("param_value");
    REQUIRE(sent.size() >= 4 * block / PluginParameters::point_spacing);
    std::size_t before = 0;
    for (const auto& event : sent) {
        CHECK(event.integer("param") == tp::param_tone);
        CHECK(event.real("value") == Approx(0.5 + 0.25 * sine(100.0, frame_of(event))));
        CHECK(frame_of(event) - before <= PluginParameters::point_spacing);
        before = frame_of(event);
    }
    // To the last frame: after its last point a block's value stands still.
    CHECK(before == 4 * block - 1);
    CHECK(session.events("param_mod").empty());
}

TEST_CASE("A parameter that moves in steps is sent steps, each close after the one before it",
          "[engine][PLG-23][MOD-8][test_plugins][TEST-5]")
{
    // It takes no modulation events in either format.
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    Session session(50.0, format);
    session.project.set_amount_range(session.map(tp::param_mode, 0.25), 0.0, 3.0);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(4 * block);

    const double step = format == tp::Format::vst3 ? 1.0 / 3.0 : 1.0;
    const auto sent = session.events("param_value");
    REQUIRE(sent.size() > 4);
    CHECK(session.events("param_mod").empty());
    std::vector<int> seen;
    for (std::size_t n = 0; n < sent.size(); ++n) {
        const double value = sent[n].real("value") / step;
        CHECK(value == Approx(std::round(value)).margin(1e-9));
        seen.push_back(static_cast<int>(std::lround(value)));
        if (n > 0 && seen[n] != seen[n - 1]) {
            // VST3 draws a line between two points, which is to be no longer.
            CHECK(frame_of(sent[n]) - frame_of(sent[n - 1]) <= PluginParameters::point_spacing);
        }
    }
    CHECK(*std::ranges::min_element(seen) == 0);
    CHECK(*std::ranges::max_element(seen) == 3);
    CHECK(sent.size() < 4 * block / PluginParameters::point_spacing); // only where it changes
}

TEST_CASE("The value the user set is held while points move a parameter, and comes back after",
          "[engine][PLG-20][PLG-23][MOD-2][MOD-12][test_plugins][TEST-5]")
{
    Session session(100.0, tp::Format::vst3);
    const AmountId amount = session.map(tp::param_tone, 0.25);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);
    REQUIRE(session.engine.plugins().set_parameter(session.device, tp::param_tone, 0.625));
    (void)renderer.render(2 * block);

    // Not sent by itself: the points are around it from then on.
    for (const auto& event : session.events("param_value")) {
        const double base = frame_of(event) < 2 * block ? 0.5 : 0.625;
        CHECK(event.real("value") == Approx(base + 0.25 * sine(100.0, frame_of(event))));
    }
    // What the plugin has is not what the user set, but that is what is shown.
    const auto shown = session.engine.plugins().parameters(session.device);
    const auto tone = std::ranges::find(shown, tp::param_tone, &PluginParameter::id);
    REQUIRE(tone != shown.end());
    CHECK(tone->value == 0.625);

    session.project.remove_amount(amount);
    session.engine.update(session.project);
    (void)renderer.render(4 * block);
    const auto sent = session.events("param_value");
    CHECK(sent.back().real("value") == 0.625);
    CHECK(frame_of(sent.back()) < 8 * block);
    const auto after = std::ranges::count_if(
        sent, [](const auto& event) { return frame_of(event) >= 4 * block; });
    CHECK(after > 2); // it fades rather than jumps
}

TEST_CASE("The value the user set is what is saved of a parameter that points move",
          "[engine][PRJ-13][PLG-23][PLG-50][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    // As the engine has it: VST3's own values go from 0 to 1.
    const double gain = format == tp::Format::vst3 ? 0.25 : -18.0;
    const TempFolder folder;
    const DeviceId device = [&] {
        Session session(100.0, format);
        session.project.set_amount_range(session.map(tp::param_mode, 0.25), 3.0, 3.0);
        session.project.set_amount_range(session.map(tp::param_tone, 0.25), 0.9, 0.9);
        OfflineRenderer renderer(session.engine, stereo);
        session.engine.update(session.project);
        REQUIRE(session.engine.plugins().set_parameter(session.device, tp::param_mode, 1.0));
        REQUIRE(session.engine.plugins().set_parameter(session.device, tp::param_tone, 0.25));
        REQUIRE(session.engine.plugins().set_parameter(session.device, tp::param_gain, gain));
        (void)renderer.render(2 * block);
        const auto state = session.engine.plugins().state(session.device).state;
        REQUIRE(state);
        evenflow::test::plugin_state::write_state_file(folder.path(), session.device, *state);
        return session.device;
    }();

    Session session(100.0, format);
    REQUIRE(session.device == device);
    session.engine.plugins().set_state_folders({folder.path() / "state"});
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    CHECK(session.engine.plugins().state_refused().empty());
    const auto check_values = [&] {
        for (const PluginParameter& each : session.engine.plugins().parameters(device)) {
            if (each.id == tp::param_mode) {
                CHECK(each.value == 1.0);
            } else if (each.id == tp::param_tone) {
                CHECK(each.value == Approx(0.25));
            } else if (each.id == tp::param_gain) {
                CHECK(each.value == Approx(gain));
            }
        }
    };
    check_values();
    (void)renderer.render(block);
    check_values();
    // The plugin has them too.
    const auto sent = session.events("param_value");
    CHECK(std::ranges::any_of(sent, [&](const auto& event) {
        return event.integer("param") == tp::param_mode
               && std::abs(event.real("value") - (format == tp::Format::vst3 ? 1.0 / 3.0 : 1.0))
                      < 1e-9;
    }));
}

TEST_CASE("A state file whose values are cut short is refused, and the plugin has its defaults",
          "[engine][PRJ-13][PLG-50][test_plugins]")
{
    const TempFolder folder;
    Session session(100.0, tp::Format::vst3);
    (void)session.map(tp::param_tone, 0.25);
    std::string state;
    {
        OfflineRenderer renderer(session.engine, stereo);
        session.engine.update(session.project);
        (void)renderer.render(block);
        state = session.engine.plugins().state(session.device).state.value_or("");
    }
    // The mark is 16 bytes, the count 4, and the one value 12.
    REQUIRE(state.size() > 32);
    const std::size_t length = GENERATE(std::size_t{16}, std::size_t{19}, std::size_t{31});
    evenflow::test::plugin_state::write_state_file(folder.path(), session.device,
                                                   state.substr(0, length));
    Session other(100.0, tp::Format::vst3);
    other.engine.plugins().set_state_folders({folder.path() / "state"});
    OfflineRenderer renderer(other.engine, stereo);
    other.engine.update(other.project);
    CHECK(other.engine.plugins().state_refused() == std::vector<DeviceId>{other.device});
    CHECK_FALSE(other.engine.plugins().missing().size() > 0);
    CHECK(other.engine.plugins().parameter(other.device, tp::param_tone)->value == 0.5);
}

TEST_CASE("An Amount on a parameter that is hidden, read-only or not there does nothing",
          "[engine][PLG-20][PLG-23][test_plugins][TEST-5]")
{
    Session session(100.0, GENERATE(tp::Format::clap, tp::Format::vst3));
    (void)session.map(tp::param_hidden, 0.25);
    (void)session.map(tp::param_meter, 0.25);
    (void)session.map(12345, 0.25);
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);

    CHECK(session.events("param_mod").empty());
    CHECK(session.events("param_value").empty());
    CHECK_FALSE(session.engine.modulated(PluginParameterDestination{session.device, tp::param_hidden}));
    CHECK_FALSE(session.engine.plugins().parameter(session.device, 12345));
    CHECK_FALSE(session.engine.plugins().set_parameter(session.device, 12345, 1.0));
}

TEST_CASE("A Lane reaches a plugin's parameter with its jumps on their frames, and leaves its "
          "value and its state alone",
          "[engine][AUT-5][AUT-6][PLG-23][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(static_cast<int>(format));
    Session session(1.0, format);
    // 3.36 ticks to a frame: frame 100, up to 1'000, there down, and still from 1'500.
    session.project.set_automation(PluginParameterDestination{session.device, tp::param_tone},
                                   {{.tick = 336, .value = 0.25},
                                    {.tick = 3'360, .value = 0.75},
                                    {.tick = 3'360, .value = 0.125},
                                    {.tick = 5'040, .value = 0.5}});
    const auto expected = [](std::size_t frame) {
        const auto n = static_cast<double>(frame);
        return frame < 100     ? 0.25
               : frame < 1'000 ? 0.25 + 0.5 * (n - 100.0) / 900.0
               : frame < 1'500 ? 0.125 + 0.375 * (n - 1'000.0) / 500.0
                               : 0.5;
    };
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    REQUIRE(session.engine.transport().play());
    (void)renderer.render(4 * block);

    const bool as_values = format == tp::Format::vst3;
    const auto sent = session.events(as_values ? "param_value" : "param_mod");
    CHECK(session.events(as_values ? "param_mod" : "param_value").empty());
    std::vector<std::size_t> frames;
    for (const auto& event : sent) {
        const std::size_t frame = frame_of(event);
        CAPTURE(frame);
        frames.push_back(frame);
        CHECK((as_values ? event.real("value") : 0.5 + event.real("amount"))
              == Approx(expected(frame)).margin(1e-6));
    }
    CHECK(std::ranges::find(frames, 1'000U) != frames.end());
    CHECK(std::ranges::find(frames, 999U) != frames.end());
    // Its value, as Evenflow has it.
    REQUIRE(session.engine.plugins().parameter(session.device, tp::param_tone));
    CHECK(session.engine.plugins().parameter(session.device, tp::param_tone)->value == 0.5);
}

TEST_CASE("Clip Automation alone reaches a plugin's parameter, and lets go at the clip's end",
          "[engine][CLA-1][CLA-4][PLG-23][test_plugins][TEST-5]")
{
    Session session(1.0);
    TempFolder sources;
    const auto file = sources.write(
        "short.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(1'000, 0.1F)}));
    const ClipId clip = session.project.import_audio_clip(session.track, 0, file, true).id;
    session.project.set_clip_stretch(clip, false);
    session.project.set_launch_quantization(LaunchQuantization::none());
    session.project.set_clip_automation(clip,
                                        PluginParameterDestination{session.device, tp::param_tone},
                                        {{.tick = 0, .value = 0.75}});
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    REQUIRE(session.engine.transport().play());
    (void)renderer.render(block);
    REQUIRE(session.engine.launch_clip(session.track, clip));
    (void)renderer.render(4 * block);
    const auto sent = session.events("param_mod");
    REQUIRE(sent.size() >= 2);
    const auto& there = sent[sent.size() - 2];
    const auto& gone = sent.back();
    CHECK(frame_of(there) == block);
    CHECK(there.real("amount") == Approx(0.25));
    CHECK(frame_of(gone) == block + 1'000);
    CHECK(gone.real("amount") == Approx(0.0).margin(1.0e-9));
}
