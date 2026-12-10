// SPDX-License-Identifier: AGPL-3.0-or-later

// The CLAP test plugins, loaded through their entry point and driven directly
// (TEST-5, PLG-23, PLG-24). Each test reads back what the plugin recorded.

#include "common/plugin_spec.hpp"
#include "host/clap_host.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>

using namespace evenflow::test_plugins;
using Catch::Approx;

namespace {

std::unique_ptr<ClapPlugin> load_clap(std::string_view slug)
{
    return std::make_unique<ClapPlugin>(clap_binary(plugin_bundle(Format::clap, slug)));
}

const clap_param_info_t* find_param(const std::vector<clap_param_info_t>& params, clap_id id)
{
    const auto found = std::find_if(params.begin(), params.end(),
                                    [id](const clap_param_info_t& info) { return info.id == id; });
    return found == params.end() ? nullptr : &*found;
}

}  // namespace

TEST_CASE("Each CLAP test plugin loads and lists continuous and stepped parameters",
          "[test_plugins][clap][TEST-5][PLG-20]")
{
    const auto slug = GENERATE(as<std::string>{}, "recorder-instrument", "recorder-effect", "crash");
    CAPTURE(slug);
    auto plugin = load_clap(slug);

    const auto spec_slug = slug == "recorder-instrument" ? Kind::recorder_instrument
                           : slug == "recorder-effect"   ? Kind::recorder_effect
                                                         : Kind::crash;
    const PluginSpec spec = spec_for(spec_slug);
    CHECK(std::string{plugin->descriptor().id} == spec.clap_id);
    CHECK(plugin->has_audio_input() == spec.takes_audio_input);

    const auto params = plugin->params();
    REQUIRE(params.size() == spec.param_ids.size());
    bool saw_continuous = false;
    bool saw_stepped = false;
    for (const std::uint32_t id : spec.param_ids) {
        const clap_param_info_t* info = find_param(params, id);
        REQUIRE(info != nullptr);
        const ParamSpec& wanted = param_spec(id);
        CHECK(std::string{info->name} == wanted.name);
        CHECK(info->min_value == Approx(wanted.min));
        CHECK(info->max_value == Approx(wanted.max));
        CHECK(info->default_value == Approx(wanted.default_value));
        CHECK(plugin->param_value(id) == Approx(wanted.default_value));
        CHECK((info->flags & CLAP_PARAM_IS_AUTOMATABLE) != 0);
        const bool stepped = (info->flags & CLAP_PARAM_IS_STEPPED) != 0;
        CHECK(stepped == (wanted.steps > 0));
        (stepped ? saw_stepped : saw_continuous) = true;
        if (!stepped) {
            CHECK((info->flags & CLAP_PARAM_IS_MODULATABLE) != 0);
        }
    }
    CHECK(saw_continuous);
    CHECK(saw_stepped);
}

TEST_CASE("The CLAP recorder instrument records every note with its sample offset and note id",
          "[test_plugins][clap][TEST-5][PLG-24]")
{
    const ScopedLog scoped;
    {
        auto plugin = load_clap("recorder-instrument");
        plugin->start(48000.0, 256);
        plugin->process(128, {clap_note_on(5, 7, 60, 0.8), clap_note_on(5, 8, 64, 0.5, 2, 1),
                              clap_note_off(100, 7, 60, 0.25)});
        plugin->process(128, {clap_note_choke(0, 8, 64, 2, 1)});
    }

    const auto events = read_recorder_log(scoped.path());
    const auto ons = events_of_kind(events, "note_on");
    REQUIRE(ons.size() == 2);
    CHECK(ons[0].text("plugin") == "org.evenflow.test.recorder-instrument");
    CHECK(ons[0].integer("block") == 0);
    CHECK(ons[0].integer("frames") == 128);
    CHECK(ons[0].integer("offset") == 5);
    CHECK(ons[0].integer("note_id") == 7);
    CHECK(ons[0].integer("key") == 60);
    CHECK(ons[0].integer("channel") == 0);
    CHECK(ons[0].real("velocity") == 0.8);
    CHECK(ons[1].integer("offset") == 5);
    CHECK(ons[1].integer("note_id") == 8);
    CHECK(ons[1].integer("channel") == 2);
    CHECK(ons[1].integer("port") == 1);

    const auto offs = events_of_kind(events, "note_off");
    REQUIRE(offs.size() == 1);
    CHECK(offs[0].integer("offset") == 100);
    CHECK(offs[0].integer("note_id") == 7);
    CHECK(offs[0].real("velocity") == 0.25);

    const auto chokes = events_of_kind(events, "note_choke");
    REQUIRE(chokes.size() == 1);
    CHECK(chokes[0].integer("block") == 1);
    CHECK(chokes[0].integer("offset") == 0);
    CHECK(chokes[0].integer("note_id") == 8);

    const auto activations = events_of_kind(events, "activate");
    REQUIRE(activations.size() == 1);
    CHECK(activations[0].real("sample_rate") == 48000.0);
    CHECK(activations[0].integer("max_frames") == 256);
}

TEST_CASE("A CLAP recorder records parameter values and modulation with their offsets",
          "[test_plugins][clap][TEST-5][PLG-23]")
{
    const auto slug = GENERATE(as<std::string>{}, "recorder-instrument", "recorder-effect");
    CAPTURE(slug);
    const ScopedLog scoped;
    {
        auto plugin = load_clap(slug);
        plugin->start();
        plugin->process(
            64, {clap_param_value(0, param_gain, -6.0), clap_param_mod(10, param_tone, 0.25),
                 clap_param_mod(11, param_tone, -0.5, 42, 60, 3, 0),
                 clap_param_value(33, param_mode, 2.0)});
        CHECK(plugin->param_value(param_gain) == Approx(-6.0));
        CHECK(plugin->param_value(param_mode) == Approx(2.0));
    }

    const auto events = read_recorder_log(scoped.path());
    const auto values = events_of_kind(events, "param_value");
    REQUIRE(values.size() == 2);
    CHECK(values[0].integer("param") == param_gain);
    CHECK(values[0].integer("offset") == 0);
    CHECK(values[0].real("value") == -6.0);
    CHECK(values[0].integer("note_id") == -1);
    CHECK(values[1].integer("param") == param_mode);
    CHECK(values[1].integer("offset") == 33);
    CHECK(values[1].real("value") == 2.0);

    const auto mods = events_of_kind(events, "param_mod");
    REQUIRE(mods.size() == 2);
    CHECK(mods[0].integer("param") == param_tone);
    CHECK(mods[0].integer("offset") == 10);
    CHECK(mods[0].real("amount") == 0.25);
    CHECK(mods[0].integer("note_id") == -1);
    CHECK(mods[1].integer("offset") == 11);
    CHECK(mods[1].real("amount") == -0.5);
    CHECK(mods[1].integer("note_id") == 42);
    CHECK(mods[1].integer("key") == 60);
    CHECK(mods[1].integer("channel") == 3);
}

TEST_CASE("The CLAP recorder effect records notes too, and applies its gain at the event offset",
          "[test_plugins][clap][TEST-5][PLG-23][PLG-24]")
{
    const ScopedLog scoped;
    auto plugin = load_clap("recorder-effect");
    plugin->start(48000.0, 64);
    REQUIRE(plugin->has_audio_input());
    for (std::size_t channel = 0; channel < 2; ++channel) {
        std::fill(plugin->input(channel).begin(), plugin->input(channel).end(), 1.0f);
    }
    plugin->process(64, {clap_note_on(3, 1, 72, 1.0), clap_param_value(16, param_gain, -6.0)});

    const float quieter = static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    for (std::size_t channel = 0; channel < 2; ++channel) {
        const auto& out = plugin->output(channel);
        CHECK(out[0] == Approx(1.0f));
        CHECK(out[15] == Approx(1.0f));
        CHECK(out[16] == Approx(quieter));
        CHECK(out[63] == Approx(quieter));
    }
    plugin.reset();

    const auto events = read_recorder_log(scoped.path());
    const auto ons = events_of_kind(events, "note_on");
    REQUIRE(ons.size() == 1);
    CHECK(ons[0].integer("offset") == 3);
    CHECK(ons[0].integer("note_id") == 1);
    CHECK(ons[0].integer("key") == 72);
}

TEST_CASE("The CLAP recorder instrument starts a note at its sample offset",
          "[test_plugins][clap][TEST-5][PLG-24]")
{
    auto plugin = load_clap("recorder-instrument");
    plugin->start(48000.0, 256);
    plugin->process(256, {clap_note_on(100, 1, 69, 1.0)});
    const auto& left = plugin->output(0);
    CHECK(std::all_of(left.begin(), left.begin() + 100, [](float s) { return s == 0.0f; }));
    CHECK(std::any_of(left.begin() + 100, left.end(), [](float s) { return std::abs(s) > 0.01f; }));
}

TEST_CASE("A CLAP parameter flush records events outside any block",
          "[test_plugins][clap][TEST-5][PLG-23]")
{
    const ScopedLog scoped;
    {
        auto plugin = load_clap("recorder-instrument");
        plugin->flush({clap_param_value(0, param_tone, 0.75), clap_param_mod(0, param_tone, 0.1)});
        CHECK(plugin->param_value(param_tone) == Approx(0.75));
    }
    const auto events = read_recorder_log(scoped.path());
    const auto values = events_of_kind(events, "param_value");
    REQUIRE(values.size() == 1);
    CHECK(values[0].integer("block") == -1);
    CHECK(values[0].real("value") == 0.75);
    CHECK(events_of_kind(events, "param_mod").size() == 1);
}

TEST_CASE("A CLAP recorder records raw MIDI", "[test_plugins][clap][TEST-5][PLG-24]")
{
    const ScopedLog scoped;
    {
        auto plugin = load_clap("recorder-instrument");
        plugin->start();
        plugin->process(32, {clap_midi(9, 0x90, 60, 100)});
    }
    const auto midi = events_of_kind(read_recorder_log(scoped.path()), "midi");
    REQUIRE(midi.size() == 1);
    CHECK(midi[0].integer("offset") == 9);
    CHECK(midi[0].integer("status") == 0x90);
    CHECK(midi[0].integer("data1") == 60);
    CHECK(midi[0].integer("data2") == 100);
}
