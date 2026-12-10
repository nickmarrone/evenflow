// SPDX-License-Identifier: AGPL-3.0-or-later

// The VST3 test plugins, loaded through the SDK's hosting classes and driven
// directly (TEST-5, PLG-23, PLG-24). Each test reads back what the plugin
// recorded.

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"
#include "host/vst3_host.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

using namespace evenflow::test_plugins;
using Catch::Approx;

namespace {

std::unique_ptr<Vst3Plugin> load_vst3(std::string_view slug)
{
    return std::make_unique<Vst3Plugin>(plugin_bundle(Format::vst3, slug));
}

// Normalised value that a parameter's plain value maps to.
double normalized(std::uint32_t id, double plain)
{
    return normalized_from_plain(param_spec(id), plain);
}

}  // namespace

TEST_CASE("Each VST3 test plugin loads and lists continuous and stepped parameters",
          "[test_plugins][vst3][TEST-5][PLG-20]")
{
    const auto slug = GENERATE(as<std::string>{}, "recorder-instrument", "recorder-effect", "crash");
    CAPTURE(slug);
    auto plugin = load_vst3(slug);

    const Kind kind = slug == "recorder-instrument" ? Kind::recorder_instrument
                      : slug == "recorder-effect"   ? Kind::recorder_effect
                                                    : Kind::crash;
    const PluginSpec spec = spec_for(kind);
    CHECK(plugin->class_name() == spec.name);
    CHECK(plugin->has_audio_input() == spec.takes_audio_input);
    CHECK(plugin->has_event_input());
    CHECK(plugin->sub_categories() == (spec.takes_audio_input ? "Fx" : "Instrument|Synth"));

    const auto params = plugin->params();
    REQUIRE(params.size() == spec.param_ids.size());
    bool saw_continuous = false;
    bool saw_stepped = false;
    for (const std::uint32_t id : spec.param_ids) {
        const auto found = std::find_if(params.begin(), params.end(),
                                        [id](const Vst3ParamInfo& info) { return info.id == id; });
        REQUIRE(found != params.end());
        const ParamSpec& wanted = param_spec(id);
        CHECK(found->title == wanted.name);
        CHECK(found->units == wanted.unit);
        CHECK(found->step_count == wanted.steps);
        CHECK(found->default_normalized == Approx(normalized(id, wanted.default_value)));
        CHECK(plugin->param_normalized(id) == Approx(normalized(id, wanted.default_value)));
        CHECK(plugin->to_plain(id, 1.0) == Approx(wanted.max));
        CHECK((found->flags & Steinberg::Vst::ParameterInfo::kCanAutomate) != 0);
        (wanted.steps > 0 ? saw_stepped : saw_continuous) = true;
    }
    CHECK(saw_continuous);
    CHECK(saw_stepped);
}

TEST_CASE("The VST3 recorder instrument records every note with its sample offset and note id",
          "[test_plugins][vst3][TEST-5][PLG-24]")
{
    const ScopedLog scoped;
    {
        auto plugin = load_vst3("recorder-instrument");
        plugin->start(48000.0, 256);
        plugin->process(128, {vst3_note_on(5, 7, 0, 60, 0.75f), vst3_note_on(5, 8, 2, 64, 0.5f),
                              vst3_note_off(100, 7, 0, 60, 0.25f)});
        plugin->process(128, {vst3_note_expression(3, 8, 1, 0.5),
                              vst3_poly_pressure(9, 8, 2, 64, 0.125f)});
    }

    const auto events = read_recorder_log(scoped.path());
    const auto ons = events_of_kind(events, "note_on");
    REQUIRE(ons.size() == 2);
    CHECK(ons[0].text("plugin") == "org.evenflow.test.recorder-instrument");
    CHECK(events.front().text("format") == "vst3");
    CHECK(ons[0].integer("block") == 0);
    CHECK(ons[0].integer("frames") == 128);
    CHECK(ons[0].integer("offset") == 5);
    CHECK(ons[0].integer("note_id") == 7);
    CHECK(ons[0].integer("key") == 60);
    CHECK(ons[0].integer("channel") == 0);
    CHECK(ons[0].real("velocity") == 0.75);
    CHECK(ons[1].integer("note_id") == 8);
    CHECK(ons[1].integer("channel") == 2);

    const auto offs = events_of_kind(events, "note_off");
    REQUIRE(offs.size() == 1);
    CHECK(offs[0].integer("offset") == 100);
    CHECK(offs[0].integer("note_id") == 7);
    CHECK(offs[0].real("velocity") == 0.25);

    const auto expressions = events_of_kind(events, "note_expr");
    REQUIRE(expressions.size() == 1);
    CHECK(expressions[0].integer("block") == 1);
    CHECK(expressions[0].integer("offset") == 3);
    CHECK(expressions[0].integer("note_id") == 8);
    CHECK(expressions[0].integer("expr") == 1);
    CHECK(expressions[0].real("value") == 0.5);

    const auto pressures = events_of_kind(events, "poly_pressure");
    REQUIRE(pressures.size() == 1);
    CHECK(pressures[0].integer("offset") == 9);
    CHECK(pressures[0].integer("key") == 64);
    CHECK(pressures[0].real("value") == 0.125);

    const auto activations = events_of_kind(events, "activate");
    REQUIRE(activations.size() == 1);
    CHECK(activations[0].real("sample_rate") == 48000.0);
    CHECK(activations[0].integer("max_frames") == 256);
}

TEST_CASE("A VST3 recorder records every point of a parameter change, with its offset",
          "[test_plugins][vst3][TEST-5][PLG-23]")
{
    const auto slug = GENERATE(as<std::string>{}, "recorder-instrument", "recorder-effect");
    CAPTURE(slug);
    const ScopedLog scoped;
    {
        auto plugin = load_vst3(slug);
        plugin->start();
        plugin->process(128, {},
                        {{param_tone, 0, 0.0},
                         {param_tone, 32, 0.25},
                         {param_tone, 64, 0.5},
                         {param_tone, 96, 0.75},
                         {param_mode, 10, normalized(param_mode, 2.0)}});
    }

    const auto values = events_of_kind(read_recorder_log(scoped.path()), "param_value");
    REQUIRE(values.size() == 5);
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(values[i].integer("param") == param_tone);
        CHECK(values[i].integer("offset") == static_cast<std::int64_t>(32 * i));
        CHECK(values[i].real("value") == Approx(0.25 * static_cast<double>(i)));
        CHECK(values[i].integer("block") == 0);
    }
    CHECK(values[4].integer("param") == param_mode);
    CHECK(values[4].integer("offset") == 10);
    CHECK(values[4].real("value") == Approx(2.0 / 3.0));
}

TEST_CASE("A VST3 plugin records no modulation events, because the format has none",
          "[test_plugins][vst3][TEST-5]")
{
    const ScopedLog scoped;
    {
        auto plugin = load_vst3("recorder-instrument");
        plugin->start();
        plugin->process(32, {vst3_note_on(0, 1, 0, 60, 1.0f)}, {{param_gain, 0, 0.5}});
    }
    CHECK(events_of_kind(read_recorder_log(scoped.path()), "param_mod").empty());
}

TEST_CASE("The VST3 recorder effect records notes too, and applies its gain",
          "[test_plugins][vst3][TEST-5][PLG-23][PLG-24]")
{
    const ScopedLog scoped;
    auto plugin = load_vst3("recorder-effect");
    plugin->start(48000.0, 64);
    REQUIRE(plugin->has_audio_input());
    for (std::size_t channel = 0; channel < 2; ++channel) {
        std::fill(plugin->input(channel).begin(), plugin->input(channel).end(), 1.0f);
    }
    plugin->process(64, {vst3_note_on(3, 1, 0, 72, 1.0f)},
                    {{param_gain, 16, normalized(param_gain, -6.0)}});

    const float quieter = static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    for (std::size_t channel = 0; channel < 2; ++channel) {
        CHECK(plugin->output(channel)[0] == Approx(quieter));
        CHECK(plugin->output(channel)[63] == Approx(quieter));
    }
    plugin.reset();

    const auto ons = events_of_kind(read_recorder_log(scoped.path()), "note_on");
    REQUIRE(ons.size() == 1);
    CHECK(ons[0].integer("offset") == 3);
    CHECK(ons[0].integer("key") == 72);
}

TEST_CASE("The VST3 recorder instrument makes sound after a note", "[test_plugins][vst3][TEST-5]")
{
    auto plugin = load_vst3("recorder-instrument");
    plugin->start(48000.0, 256);
    plugin->process(256);
    CHECK(std::all_of(plugin->output(0).begin(), plugin->output(0).end(),
                      [](float s) { return s == 0.0f; }));
    plugin->process(256, {vst3_note_on(0, 1, 0, 69, 1.0f)});
    CHECK(std::any_of(plugin->output(0).begin(), plugin->output(0).end(),
                      [](float s) { return std::abs(s) > 0.01f; }));
}

TEST_CASE("A VST3 plugin's state carries its parameters to a new instance",
          "[test_plugins][vst3][TEST-5][PLG-50]")
{
    auto first = load_vst3("recorder-instrument");
    first->start();
    first->process(16, {}, {{param_tone, 0, 0.8}});
    const auto state = first->get_state();
    CHECK_FALSE(state.empty());

    auto second = load_vst3("recorder-instrument");
    second->set_state(state);
    CHECK(second->param_normalized(param_tone) == Approx(0.8));
    CHECK(second->param_normalized(param_mode) == Approx(0.0));
}
