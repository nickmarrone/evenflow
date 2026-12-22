// SPDX-License-Identifier: AGPL-3.0-or-later

// The Sandbox process hosting CLAP and VST3 plugins (ADR 0005, ADR 0014, PLG-11,
// PLG-24): audio and events cross to it and back within the block, and a Sandbox
// that stops answering never holds the caller past the wait it was given. The
// plugins record what they receive in the Sandbox process (TEST-5). What a
// plugin does is checked for both formats, through the same test.

#include "process_support.hpp"

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "common/plugin_spec.hpp"
#include "common/recorder_log.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <random>
#include <thread>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using namespace std::chrono_literals;

namespace {

// Generous, so a busy machine running the whole suite is never "late" here.
constexpr auto patient = 10s;

SandboxOptions sandbox_options()
{
    return SandboxOptions{.executable = EVENFLOW_SANDBOX};
}

PluginFormat engine_format(tp::Format format)
{
    return format == tp::Format::clap ? PluginFormat::clap : PluginFormat::vst3;
}

const char* format_name(tp::Format format)
{
    return format == tp::Format::clap ? "CLAP" : "VST3";
}

SandboxSlot load_plugin(Sandbox& sandbox, tp::Format format, tp::Kind kind,
                        std::uint32_t max_frames = 512)
{
    return sandbox.load(engine_format(format), tp::plugin_bundle(format, tp::spec_for(kind).slug),
                        tp::plugin_id(format, kind), 48000.0, max_frames);
}

SandboxSlot load_effect(Sandbox& sandbox, tp::Format format = tp::Format::clap,
                        std::uint32_t max_frames = 512)
{
    return load_plugin(sandbox, format, tp::Kind::recorder_effect, max_frames);
}

// The value a host gives parameter `id` of a test plugin for the plain value
// `plain`: a CLAP plugin's values are plain; a VST3 plugin's are normalised, or
// the step for a stepped parameter.
double engine_value(tp::Format format, std::uint32_t id, double plain)
{
    const tp::ParamSpec& spec = tp::param_spec(id);
    if (format == tp::Format::clap) {
        return plain;
    }
    const double normalized = tp::normalized_from_plain(spec, plain);
    return spec.steps > 0 ? std::round(normalized * spec.steps) : normalized;
}

// What the plugin records receiving for that value: VST3 sends it normalised.
double recorded_value(tp::Format format, std::uint32_t id, double plain)
{
    return format == tp::Format::clap ? plain
                                      : tp::normalized_from_plain(tp::param_spec(id), plain);
}

// Every kind of finite value that a gain of exactly 1 must pass unchanged, in a
// fixed random order: ordinary samples, signed zeros, the smallest and largest
// magnitudes and denormals. (One that is not finite is broken: SIG-5.)
std::vector<float> test_signal(std::size_t frames, std::uint32_t seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> sample(-2.0f, 2.0f);
    std::vector<float> signal(frames);
    for (float& value : signal) {
        value = sample(random);
    }
    const float special[] = {0.0f,
                             -0.0f,
                             std::numeric_limits<float>::denorm_min(),
                             -std::numeric_limits<float>::denorm_min(),
                             std::numeric_limits<float>::min(),
                             std::numeric_limits<float>::max(),
                             std::numeric_limits<float>::lowest(),
                             1.0f / 3.0f};
    for (std::size_t n = 0; n < std::size(special) && n * 7 < frames; ++n) {
        signal[n * 7] = special[n];
    }
    return signal;
}

bool same_bits(const float* a, const float* b, std::size_t frames)
{
    return std::memcmp(a, b, frames * sizeof(float)) == 0;
}

PluginEvent event(PluginEvent::Kind kind, std::uint32_t offset)
{
    PluginEvent result;
    result.kind = kind;
    result.offset = offset;
    return result;
}

} // namespace

TEST_CASE("The recorder effect in a Sandbox passes audio through bit-exactly in the same block",
          "[engine][PLG-11][PLG-24][RT-1][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    CHECK(sandbox.running());
    CHECK(sandbox.process_id() != evenflow::engine::ipc::current_process_id());
    const SandboxSlot slot = load_effect(sandbox, format);

    const std::uint32_t sizes[] = {512, 1, 100, 512, 37, 256};
    std::uint32_t seed = 1;
    for (const std::uint32_t frames : sizes) {
        CAPTURE(frames);
        const std::vector<float> left = test_signal(frames, seed++);
        const std::vector<float> right = test_signal(frames, seed++);
        REQUIRE(sandbox.begin_block(frames));
        sandbox.add_to_block(slot, false);
        std::memcpy(sandbox.input(slot, 0), left.data(), frames * sizeof(float));
        std::memcpy(sandbox.input(slot, 1), right.data(), frames * sizeof(float));
        sandbox.submit();
        REQUIRE(sandbox.wait(patient));
        // The block's own output: nothing is delayed (no added latency).
        CHECK(same_bits(sandbox.output(slot, 0), left.data(), frames));
        CHECK(same_bits(sandbox.output(slot, 1), right.data(), frames));
    }

    // It ran in the Sandbox's process, activated as asked, one call a block.
    const auto events = tp::read_recorder_log(log.path());
    const auto opened = tp::events_of_kind(events, "open");
    REQUIRE(opened.size() == 1);
    CHECK(opened[0].integer("pid") == sandbox.process_id());
    CHECK(opened[0].text("format") == (format == tp::Format::clap ? "clap" : "vst3"));
    const auto activated = tp::events_of_kind(events, "activate");
    REQUIRE(activated.size() == 1);
    CHECK(activated[0].real("sample_rate") == 48000.0);
    CHECK(activated[0].integer("max_frames") == 512);
}

TEST_CASE("Events reach a plugin in a Sandbox at their sample offsets",
          "[engine][PLG-11][RT-1][PLG-20][PLG-23][PLG-24][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_effect(sandbox, format);

    constexpr std::uint32_t frames = 512;
    REQUIRE(sandbox.begin_block(frames));
    sandbox.add_to_block(slot, false);
    std::fill_n(sandbox.input(slot, 0), frames, 1.0f);
    std::fill_n(sandbox.input(slot, 1), frames, 1.0f);

    PluginEvent note_on = event(PluginEvent::Kind::note_on, 3);
    note_on.note_id = 7;
    note_on.port = 0;
    note_on.channel = 2;
    note_on.key = 60;
    note_on.value = 0.5;
    PluginEvent gain = event(PluginEvent::Kind::param_value, 100);
    gain.id = tp::param_gain;
    gain.value = engine_value(format, tp::param_gain, -6.0);
    PluginEvent mode = event(PluginEvent::Kind::param_value, 150);
    mode.id = tp::param_mode;
    mode.value = engine_value(format, tp::param_mode, 2.0);
    PluginEvent mod = event(PluginEvent::Kind::param_mod, 200);
    mod.id = tp::param_tone;
    mod.value = 0.25;
    PluginEvent midi = event(PluginEvent::Kind::midi, 300);
    midi.port = 0;
    midi.midi = {0x91, 64, 100};
    PluginEvent note_off = event(PluginEvent::Kind::note_off, 511);
    note_off.note_id = 7;
    note_off.key = 60;
    note_off.value = 0.25;
    for (const PluginEvent& each : {note_on, gain, mode, mod, midi, note_off}) {
        CHECK(sandbox.add_event(slot, each));
    }
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));

    // The CLAP plugin changes the gain on its own frame; the VST3 one at the
    // start of the block (its own choice: it still sees the offset).
    const float reduced = static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    const float before = format == tp::Format::clap ? 1.0f : reduced;
    for (std::size_t channel = 0; channel < 2; ++channel) {
        const float* out = sandbox.output(slot, channel);
        CHECK(out[0] == before);
        CHECK(out[99] == before);
        CHECK(out[100] == reduced);
        CHECK(out[511] == reduced);
    }

    const auto events = tp::read_recorder_log(log.path());
    const auto ons = tp::events_of_kind(events, "note_on");
    // VST3 has no MIDI events: the note on in the MIDI message arrives as a
    // note, with no note id.
    REQUIRE(ons.size() == (format == tp::Format::clap ? 1u : 2u));
    CHECK(ons[0].integer("offset") == 3);
    CHECK(ons[0].integer("note_id") == 7);
    CHECK(ons[0].integer("channel") == 2);
    CHECK(ons[0].integer("key") == 60);
    CHECK(ons[0].real("velocity") == 0.5);
    const auto values = tp::events_of_kind(events, "param_value");
    REQUIRE(values.size() == 2);
    CHECK(values[0].integer("offset") == 100);
    CHECK(values[0].integer("param") == tp::param_gain);
    CHECK(values[0].real("value") == recorded_value(format, tp::param_gain, -6.0));
    CHECK(values[1].integer("offset") == 150);
    CHECK(values[1].integer("param") == tp::param_mode);
    CHECK(values[1].real("value") == recorded_value(format, tp::param_mode, 2.0));
    if (format == tp::Format::clap) {
        const auto mods = tp::events_of_kind(events, "param_mod");
        REQUIRE(mods.size() == 1);
        CHECK(mods[0].integer("offset") == 200);
        CHECK(mods[0].real("amount") == 0.25);
        const auto midis = tp::events_of_kind(events, "midi");
        REQUIRE(midis.size() == 1);
        CHECK(midis[0].integer("offset") == 300);
        CHECK(midis[0].integer("status") == 0x91);
        CHECK(midis[0].integer("data1") == 64);
    } else {
        // VST3 has no modulation; that is left out (and never sent as a value).
        CHECK(tp::events_of_kind(events, "param_mod").empty());
        CHECK(ons[1].integer("offset") == 300);
        CHECK(ons[1].integer("note_id") == -1);
        CHECK(ons[1].integer("channel") == 1);
        CHECK(ons[1].integer("key") == 64);
        CHECK(ons[1].real("velocity") == static_cast<double>(100.0f / 127.0f));
    }
    const auto offs = tp::events_of_kind(events, "note_off");
    REQUIRE(offs.size() == 1);
    CHECK(offs[0].integer("offset") == 511);
}

TEST_CASE("Chained plugins in a Sandbox run one after the other in one round trip",
          "[engine][PLG-11][PLG-24][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot first = load_effect(sandbox, format);
    const SandboxSlot second = load_effect(sandbox, format);
    CHECK(first != second);

    constexpr std::uint32_t frames = 64;
    REQUIRE(sandbox.begin_block(frames));
    sandbox.add_to_block(first, false);
    std::fill_n(sandbox.input(first, 0), frames, 0.5f);
    std::fill_n(sandbox.input(first, 1), frames, -0.5f);
    PluginEvent gain = event(PluginEvent::Kind::param_value, 0);
    gain.id = tp::param_gain;
    gain.value = engine_value(format, tp::param_gain, 3.0);
    CHECK(sandbox.add_event(first, gain));
    sandbox.add_to_block(second, true);
    gain.value = engine_value(format, tp::param_gain, -6.0);
    CHECK(sandbox.add_event(second, gain));
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));

    const float up = 0.5f * static_cast<float>(std::pow(10.0, 3.0 / 20.0));
    const float down = up * static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    CHECK(sandbox.output(first, 0)[10] == up);
    CHECK(sandbox.output(second, 0)[10] == down);
    CHECK(sandbox.output(second, 1)[10] == -down);
}

TEST_CASE("A Sandbox says why it cannot load a plugin, and carries on",
          "[engine][PLG-11][PLG-24][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    Sandbox sandbox(sandbox_options());
    CHECK_THROWS_AS(sandbox.load(engine_format(format), tp::plugin_bundle(format, "no-such-plugin"),
                                 "org.example.none", 48000.0, 512),
                    SandboxError);
    CHECK_THROWS_AS(sandbox.load(engine_format(format),
                                 tp::plugin_bundle(format, "recorder-effect"),
                                 "org.example.none", 48000.0, 512),
                    SandboxError);
    // The other format's file is not one of this format's.
    const tp::Format other = format == tp::Format::clap ? tp::Format::vst3 : tp::Format::clap;
    CHECK_THROWS_AS(sandbox.load(engine_format(format),
                                 tp::plugin_bundle(other, "recorder-effect"),
                                 tp::plugin_id(format, tp::Kind::recorder_effect), 48000.0, 512),
                    SandboxError);
    // A plugin that is there still loads, and runs.
    const SandboxSlot slot = load_effect(sandbox, format);
    REQUIRE(sandbox.begin_block(8));
    sandbox.add_to_block(slot, false);
    std::fill_n(sandbox.input(slot, 0), 8, 0.25f);
    std::fill_n(sandbox.input(slot, 1), 8, 0.25f);
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));
    CHECK(sandbox.output(slot, 0)[7] == 0.25f);
}

TEST_CASE("A Sandbox lists a plugin's parameters with their ranges, values and flags",
          "[engine][PLG-20][PLG-24][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_effect(sandbox, format);
    const std::vector<PluginParameter> parameters = sandbox.parameters(slot);

    // Every parameter the plugin publishes, hidden and read-only ones too: it
    // is for the panel to leave those out.
    const tp::PluginSpec spec = tp::spec_for(tp::Kind::recorder_effect);
    REQUIRE(parameters.size() == spec.param_ids.size());
    for (std::size_t n = 0; n < parameters.size(); ++n) {
        const tp::ParamSpec& wanted = tp::param_spec(spec.param_ids[n]);
        const PluginParameter& got = parameters[n];
        CAPTURE(wanted.name);
        CHECK(got.id == wanted.id);
        CHECK(got.name == wanted.name);
        // A VST3 plugin's values are normalised, or steps from 0.
        CHECK(got.min == engine_value(format, wanted.id, wanted.min));
        CHECK(got.max == engine_value(format, wanted.id, wanted.max));
        CHECK(got.default_value == engine_value(format, wanted.id, wanted.default_value));
        CHECK(got.value == engine_value(format, wanted.id, wanted.default_value));
        CHECK(got.stepped == (wanted.steps > 0));
        CHECK(got.hidden == wanted.hidden);
        CHECK(got.read_only == wanted.read_only);
        // Only a CLAP parameter can say that it takes modulation (PLG-23).
        CHECK(got.modulatable == (format == tp::Format::clap && wanted.steps == 0));
        CHECK(got.per_note == got.modulatable);
    }
    CHECK(std::count_if(parameters.begin(), parameters.end(),
                        [](const PluginParameter& p) { return p.hidden; }) == 1);
    CHECK(std::count_if(parameters.begin(), parameters.end(),
                        [](const PluginParameter& p) { return p.read_only; }) == 1);

    // The value is the plugin's current one.
    REQUIRE(sandbox.begin_block(8));
    sandbox.add_to_block(slot, false);
    PluginEvent gain = event(PluginEvent::Kind::param_value, 0);
    gain.id = tp::param_gain;
    gain.value = engine_value(format, tp::param_gain, -24.0);
    REQUIRE(sandbox.add_event(slot, gain));
    PluginEvent mode = event(PluginEvent::Kind::param_value, 4);
    mode.id = tp::param_mode;
    mode.value = 3.0;
    REQUIRE(sandbox.add_event(slot, mode));
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));
    const auto changed = sandbox.parameters(slot);
    const auto value_of = [&](std::uint32_t id) {
        const auto found = std::find_if(changed.begin(), changed.end(),
                                        [id](const PluginParameter& p) { return p.id == id; });
        REQUIRE(found != changed.end());
        return *found;
    };
    CHECK(value_of(tp::param_gain).value == engine_value(format, tp::param_gain, -24.0));
    CHECK(value_of(tp::param_gain).default_value == engine_value(format, tp::param_gain, 0.0));
    CHECK(value_of(tp::param_mode).value == 3.0);

    // A slot with no plugin says so.
    sandbox.unload(slot);
    CHECK_THROWS_AS(sandbox.parameters(slot), SandboxError);
}

namespace {

// Sets the gain of the plugin in `slot` by running one block with the value.
void set_gain(Sandbox& sandbox, SandboxSlot slot, double value)
{
    REQUIRE(sandbox.begin_block(8));
    sandbox.add_to_block(slot, false);
    PluginEvent gain = event(PluginEvent::Kind::param_value, 0);
    gain.id = tp::param_gain;
    gain.value = value;
    REQUIRE(sandbox.add_event(slot, gain));
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));
}

double gain_of(Sandbox& sandbox, SandboxSlot slot)
{
    const auto parameters = sandbox.parameters(slot);
    const auto found = std::find_if(parameters.begin(), parameters.end(),
                                    [](const PluginParameter& p) { return p.id == tp::param_gain; });
    REQUIRE(found != parameters.end());
    return found->value;
}

using evenflow::test_plugins::ScopedEnvironment;

} // namespace

TEST_CASE("A Sandbox saves a plugin's state and loads it into another instance",
          "[engine][PLG-50][PLG-24][PRJ-13][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    // Values that a VST3 plugin's normalised form holds exactly.
    const double changed = engine_value(format, tp::param_gain, -24.0);
    const double unchanged = engine_value(format, tp::param_gain, 0.0);
    Sandbox sandbox(sandbox_options());
    const SandboxSlot first = load_effect(sandbox, format);
    set_gain(sandbox, first, changed);
    const std::optional<std::string> state = sandbox.save_state(first);
    REQUIRE(state.has_value());
    CHECK_FALSE(state->empty());

    const SandboxSlot second = load_effect(sandbox, format);
    CHECK(gain_of(sandbox, second) == unchanged);
    sandbox.load_state(second, *state);
    // The VST3 plugin's controller has it too: the value is listed from there.
    CHECK(gain_of(sandbox, second) == changed);
    // The first is as it was, and saving again gives the same bytes.
    CHECK(gain_of(sandbox, first) == changed);
    CHECK(sandbox.save_state(second) == state);

    // And the audio follows it.
    REQUIRE(sandbox.begin_block(8));
    sandbox.add_to_block(second, false);
    std::fill_n(sandbox.input(second, 0), 8, 1.0f);
    std::fill_n(sandbox.input(second, 1), 8, 1.0f);
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));
    CHECK(sandbox.output(second, 0)[7] == static_cast<float>(std::pow(10.0, -24.0 / 20.0)));
}

TEST_CASE("A state larger than the control area crosses in pieces, whole",
          "[engine][PLG-50][PRJ-13][test_plugins][TEST-5]")
{
    const std::size_t padding = 3 * Sandbox::state_chunk + 123;
    const ScopedEnvironment environment(tp::state_padding_env, std::to_string(padding));
    Sandbox sandbox(sandbox_options());
    const SandboxSlot first = load_effect(sandbox);
    set_gain(sandbox, first, 6.5);
    const std::optional<std::string> state = sandbox.save_state(first);
    REQUIRE(state.has_value());
    REQUIRE(state->size() > padding);
    // The padding is the plugin's own pattern, so every piece came across in
    // its place.
    const std::size_t values = state->size() - padding;
    for (std::size_t n = 0; n < padding; ++n) {
        REQUIRE((*state)[values + n] == tp::state_padding_byte(n));
    }

    const SandboxSlot second = load_effect(sandbox);
    sandbox.load_state(second, *state);
    CHECK(gain_of(sandbox, second) == 6.5);

    // One byte wrong, in the last piece: the plugin refuses it, and the error
    // says so.
    std::string damaged = *state;
    damaged.back() = static_cast<char>(damaged.back() ^ 0x55);
    const SandboxSlot third = load_effect(sandbox);
    CHECK_THROWS_AS(sandbox.load_state(third, damaged), SandboxError);
    // The Sandbox serves the next request as ever.
    sandbox.load_state(third, *state);
    CHECK(gain_of(sandbox, third) == 6.5);
}

TEST_CASE("A Sandbox refuses state a plugin cannot read, and a slot with no plugin",
          "[engine][PLG-50][PLG-24][PRJ-13][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_effect(sandbox, format);
    CHECK_THROWS_AS(sandbox.load_state(slot, "xyz"), SandboxError);
    CHECK_THROWS_AS(sandbox.load_state(slot, ""), SandboxError);
    sandbox.unload(slot);
    CHECK_THROWS_AS(sandbox.save_state(slot), SandboxError);
    CHECK_THROWS_AS(sandbox.load_state(slot, "xyz"), SandboxError);
}

TEST_CASE("A plugin unloaded and loaded again, or activated again, starts afresh",
          "[engine][PLG-11][PLG-24][IO-5][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_effect(sandbox, format);
    const auto run_block = [&](SandboxSlot which, std::uint32_t frames) {
        REQUIRE(sandbox.begin_block(frames));
        sandbox.add_to_block(which, false);
        std::fill_n(sandbox.input(which, 0), frames, 0.5f);
        std::fill_n(sandbox.input(which, 1), frames, 0.5f);
        sandbox.submit();
        REQUIRE(sandbox.wait(patient));
        CHECK(sandbox.output(which, 1)[frames - 1] == 0.5f);
    };
    run_block(slot, 128);
    sandbox.activate(slot, 96000.0, 1024);
    run_block(slot, 1024);
    sandbox.unload(slot);
    const SandboxSlot again = load_effect(sandbox, format);
    run_block(again, 64);

    const auto events = tp::read_recorder_log(log.path());
    const auto activated = tp::events_of_kind(events, "activate");
    REQUIRE(activated.size() == 3);
    CHECK(activated[1].real("sample_rate") == 96000.0);
    CHECK(activated[1].integer("max_frames") == 1024);
    CHECK(tp::events_of_kind(events, "deactivate").size() == 2);
    CHECK(tp::events_of_kind(events, "close").size() == 1);
}

TEST_CASE("A plugin that puts out a broken signal is silenced and reset, and counted once",
          "[engine][SIG-5][PLG-24][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const double breaks = GENERATE(tp::break_once, tp::break_always);
    INFO(format_name(format) << (breaks == tp::break_once ? " once" : " always"));
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_plugin(sandbox, format, tp::Kind::latent_effect);
    const SandboxSlot after = load_effect(sandbox, format);
    const auto resets = [&] {
        return tp::events_of_kind(tp::read_recorder_log(log.path()), "reset").size();
    };
    const auto run_block = [&](std::optional<double> set_break, bool reset = false) {
        constexpr std::uint32_t frames = 64;
        REQUIRE(sandbox.begin_block(frames));
        sandbox.add_to_block(slot, false, reset);
        for (const std::size_t channel : {0u, 1u}) {
            std::fill_n(sandbox.input(slot, channel), frames, 0.5f);
        }
        if (set_break) {
            PluginEvent value = event(PluginEvent::Kind::param_value, 0);
            value.id = tp::param_break;
            value.value = engine_value(format, tp::param_break, *set_break);
            REQUIRE(sandbox.add_event(slot, value));
        }
        sandbox.add_to_block(after, true);
        sandbox.submit();
        REQUIRE(sandbox.wait(patient));
    };
    // Whether the block was all silence, also for the next plugin, which is in order.
    const auto silent = [&] {
        bool all = true;
        for (const SandboxSlot each : {slot, after}) {
            for (const std::size_t channel : {0u, 1u}) {
                const float* const out = sandbox.output(each, channel);
                all = all && std::all_of(out, out + 64, [](float x) { return x == 0.0f; });
            }
        }
        return all;
    };
    // As late as it is, it has put out what went in before by now.
    for (int n = 0; n < 6; ++n) {
        run_block(std::nullopt);
    }
    CHECK(sandbox.output(after, 1)[63] == 0.5f);
    CHECK(sandbox.times_broken(slot) == 0);
    CHECK(resets() == 0);

    run_block(breaks);
    CHECK(silent());
    CHECK(sandbox.times_broken(slot) == 1);
    CHECK(sandbox.times_broken(after) == 0);
    CHECK(resets() == 1);

    // Then it plays on from nothing, or is as broken as before: that is no news.
    for (int n = 0; n < 4; ++n) {
        run_block(std::nullopt);
        CHECK(silent());
    }
    run_block(std::nullopt);
    CHECK(sandbox.output(after, 1)[63] == (breaks == tp::break_once ? 0.5f : 0.0f));
    CHECK(sandbox.times_broken(slot) == 1);
    CHECK(resets() == (breaks == tp::break_once ? 1 : 6));

    // It breaks again after it played, and that is.
    run_block(0.0);
    for (int n = 0; n < 5; ++n) {
        run_block(std::nullopt);
    }
    CHECK_FALSE(silent());
    run_block(breaks);
    CHECK(silent());
    CHECK(sandbox.times_broken(slot) == 2);
    CHECK(sandbox.times_broken(after) == 0);

    // The engine may have it forget what it heard, too.
    run_block(0.0);
    for (int n = 0; n < 5; ++n) {
        run_block(std::nullopt);
    }
    CHECK_FALSE(silent());
    const std::size_t before = resets();
    run_block(std::nullopt, true);
    CHECK(silent());
    CHECK(resets() == before + 1);
    CHECK(sandbox.times_broken(slot) == 2);
}

TEST_CASE("A Sandbox tells the latency a plugin reports, with no request",
          "[engine][LAT-1][PLG-24][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    Sandbox sandbox(sandbox_options());
    const SandboxSlot plain = load_effect(sandbox, format);
    const SandboxSlot late = load_plugin(sandbox, format, tp::Kind::latent_effect);
    CHECK(sandbox.latency(plain) == 0);
    CHECK(sandbox.latency(late) == 256);

    // It is as late as it says.
    REQUIRE(sandbox.begin_block(512));
    sandbox.add_to_block(late, false);
    for (const std::size_t channel : {0u, 1u}) {
        std::fill_n(sandbox.input(late, channel), 512, 0.0f);
        sandbox.input(late, channel)[10] = 1.0f;
    }
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));
    for (std::size_t n = 0; n < 512; ++n) {
        REQUIRE(sandbox.output(late, 1)[n] == (n == 266 ? 1.0f : 0.0f));
    }

    sandbox.unload(late);
    CHECK(sandbox.latency(late) == 0);
}

TEST_CASE("A plugin that changes its latency is activated again, and misses nothing meanwhile",
          "[engine][LAT-2][PLG-24][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_plugin(sandbox, format, tp::Kind::latent_effect);

    // One block after the other, each with a note and a new gain, through the
    // moment the plugin is activated again.
    const auto run_block = [&](std::int32_t note, std::optional<double> latency) {
        REQUIRE(sandbox.begin_block(64));
        sandbox.add_to_block(slot, false);
        for (const std::size_t channel : {0u, 1u}) {
            std::fill_n(sandbox.input(slot, channel), 64, 1.0f);
        }
        PluginEvent on = event(PluginEvent::Kind::note_on, 3);
        on.note_id = note;
        on.port = 0;
        on.channel = 0;
        on.key = 60;
        on.value = 1.0;
        REQUIRE(sandbox.add_event(slot, on));
        PluginEvent value = event(PluginEvent::Kind::param_value, 5);
        value.id = tp::param_gain;
        value.value = engine_value(format, tp::param_gain, note % 2 == 0 ? -24.0 : 0.0);
        REQUIRE(sandbox.add_event(slot, value));
        if (latency) {
            value.id = tp::param_latency;
            value.value = engine_value(format, tp::param_latency, *latency);
            REQUIRE(sandbox.add_event(slot, value));
        }
        sandbox.submit();
        REQUIRE(sandbox.wait(patient));
    };
    std::int32_t notes = 0;
    run_block(notes++, 100.0);
    const auto deadline = std::chrono::steady_clock::now() + patient;
    while (sandbox.latency(slot) != 100 && std::chrono::steady_clock::now() < deadline) {
        run_block(notes++, std::nullopt);
        // Still far faster than a device asks for blocks of 64 frames. With no
        // pause at all, a slow computer gets through more notes while the plugin is
        // away than the Sandbox keeps for it (Sandbox::event_capacity).
        std::this_thread::sleep_for(100us);
    }
    CHECK(sandbox.latency(slot) == 100);
    for (int n = 0; n < 5; ++n) {
        run_block(notes++, std::nullopt);
    }
    // The last gain is the one it plays with.
    const float expected = (notes - 1) % 2 == 0 ? static_cast<float>(std::pow(10.0, -24.0 / 20.0)) : 1.0f;
    run_block(notes + 1, std::nullopt); // the same gain again
    run_block(notes + 1, std::nullopt);
    run_block(notes + 1, std::nullopt);
    CHECK(sandbox.output(slot, 0)[63] == expected);

    const auto heard = tp::events_of_kind(tp::read_recorder_log(log.path()), "note_on");
    REQUIRE(heard.size() == static_cast<std::size_t>(notes) + 3);
    for (std::int32_t n = 0; n < notes; ++n) {
        REQUIRE(heard[static_cast<std::size_t>(n)].integer("note_id") == n);
    }
    CHECK(tp::events_of_kind(tp::read_recorder_log(log.path()), "activate").size() == 2);
}

TEST_CASE("A state that changes a plugin's latency has done so once it is loaded",
          "[engine][LAT-2][PRJ-13][PLG-24][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    Sandbox sandbox(sandbox_options());
    const SandboxSlot first = load_plugin(sandbox, format, tp::Kind::latent_effect);
    REQUIRE(sandbox.begin_block(8));
    sandbox.add_to_block(first, false);
    PluginEvent value = event(PluginEvent::Kind::param_value, 0);
    value.id = tp::param_latency;
    value.value = engine_value(format, tp::param_latency, 1000.0);
    REQUIRE(sandbox.add_event(first, value));
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));
    const std::optional<std::string> state = sandbox.save_state(first);
    REQUIRE(state.has_value());

    const SandboxSlot second = load_plugin(sandbox, format, tp::Kind::latent_effect);
    CHECK(sandbox.latency(second) == 256);
    sandbox.load_state(second, *state);
    CHECK(sandbox.latency(second) == 1000);
    // A new rate or block size keeps it.
    sandbox.activate(second, 96000.0, 256);
    CHECK(sandbox.latency(second) == 1000);
}

TEST_CASE("A Sandbox whose plugin crashes never holds the caller past its wait",
          "[engine][PLG-11][PLG-12][PLG-24][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO(format_name(format));
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot crash = load_plugin(sandbox, format, tp::Kind::crash);

    REQUIRE(sandbox.begin_block(64));
    sandbox.add_to_block(crash, false);
    PluginEvent command = event(PluginEvent::Kind::param_value, 10);
    command.id = tp::param_crash;
    command.value = engine_value(format, tp::param_crash, 1.0);
    CHECK(sandbox.add_event(crash, command));
    sandbox.submit();
    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE(sandbox.wait(200ms));
    CHECK(std::chrono::steady_clock::now() - start < 5s);

    // From now on it refuses blocks at once: nothing more to wait for.
    const auto refused = std::chrono::steady_clock::now();
    for (int n = 0; n < 100; ++n) {
        CHECK_FALSE(sandbox.begin_block(64));
    }
    CHECK(std::chrono::steady_clock::now() - refused < 1s);

    const auto deadline = std::chrono::steady_clock::now() + patient;
    while (sandbox.running() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(10ms);
    }
    CHECK_FALSE(sandbox.running());
    CHECK(tp::events_of_kind(tp::read_recorder_log(log.path()), "crash").size() == 1);
}

#ifndef _WIN32
TEST_CASE("A Sandbox that was late takes blocks again once it has caught up",
          "[engine][PLG-11][test_plugins][TEST-5]")
{
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_effect(sandbox);

    // Stopped, it cannot answer.
    evenflow::test::stop_process(sandbox.process_id());
    REQUIRE(sandbox.begin_block(32));
    sandbox.add_to_block(slot, false);
    std::fill_n(sandbox.input(slot, 0), 32, 0.75f);
    std::fill_n(sandbox.input(slot, 1), 32, 0.75f);
    sandbox.submit();
    CHECK_FALSE(sandbox.wait(50ms));
    CHECK_FALSE(sandbox.begin_block(32));

    // Going again, it finishes the late block, and the next one plays.
    evenflow::test::resume_process(sandbox.process_id());
    const auto deadline = std::chrono::steady_clock::now() + patient;
    bool ready = false;
    while (!ready && std::chrono::steady_clock::now() < deadline) {
        ready = sandbox.begin_block(32);
        if (!ready) {
            std::this_thread::sleep_for(1ms);
        }
    }
    REQUIRE(ready);
    sandbox.add_to_block(slot, false);
    std::fill_n(sandbox.input(slot, 0), 32, -0.125f);
    std::fill_n(sandbox.input(slot, 1), 32, -0.125f);
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));
    CHECK(sandbox.output(slot, 0)[31] == -0.125f);
}
#endif

TEST_CASE("A Sandbox that cannot be started says so", "[engine][PLG-11]")
{
    CHECK_THROWS_AS(Sandbox(SandboxOptions{.executable = "/no/such/evenflow-sandbox"}),
                    SandboxError);
}

TEST_CASE("A slow load on one thread blocks neither the audio thread's blocks nor another thread's unload",
          "[engine][PLG-13][RT-1][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    // Every plugin takes this long to load, in the Sandbox that inherits it:
    // long enough that a busy machine still runs the blocks within one load.
    tp::set_environment(tp::load_delay_env, "1500");
    Sandbox sandbox(sandbox_options());
    tp::clear_environment(tp::load_delay_env);
    const SandboxSlot running = load_effect(sandbox);
    const SandboxSlot leaving = load_effect(sandbox);

    SandboxSlot loaded{};
    std::atomic<bool> load_done = false;
    std::jthread loader([&] {
        loaded = load_effect(sandbox);
        load_done = true;
    });
    // The plugin logs its opening before its slow init: from then on the loader
    // holds the Sandbox's control area until the load is done.
    const auto waiting = std::chrono::steady_clock::now();
    while (tp::events_of_kind(tp::read_recorder_log(log.path()), "open").size() < 3) {
        REQUIRE(std::chrono::steady_clock::now() - waiting < patient);
        std::this_thread::sleep_for(5ms);
    }

    // The audio thread's blocks go through while the load is in progress.
    const std::vector<float> signal = test_signal(512, 5);
    std::size_t blocks = 0;
    for (; blocks < 20; ++blocks) {
        REQUIRE(sandbox.begin_block(512));
        sandbox.add_to_block(running, false);
        std::copy(signal.begin(), signal.end(), sandbox.input(running, 0));
        std::copy(signal.begin(), signal.end(), sandbox.input(running, 1));
        sandbox.submit();
        REQUIRE(sandbox.wait(patient));
        CHECK(same_bits(sandbox.output(running, 0), signal.data(), 512));
    }
    // And an unload from this thread does not wait for the load.
    sandbox.unload(leaving);
    CHECK_FALSE(load_done);
    loader.join();

    // The unload was done once the load was.
    const auto events = tp::read_recorder_log(log.path());
    CHECK(tp::events_of_kind(events, "open").size() == 3);
    CHECK(tp::events_of_kind(events, "close").size() == 1);
    // Its slot is free again for the next load.
    const SandboxSlot reused = load_effect(sandbox);
    CHECK(reused == leaving);
    (void)loaded;
}
