// SPDX-License-Identifier: AGPL-3.0-or-later

// The Sandbox process hosting CLAP plugins (ADR 0005, ADR 0014, PLG-11): audio
// and events cross to it and back within the block, and a Sandbox that stops
// answering never holds the caller past the wait it was given. The plugins
// record what they receive in the Sandbox process (TEST-5).

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "common/plugin_spec.hpp"
#include "common/recorder_log.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <random>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <signal.h>
#include <sys/wait.h>
#endif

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

std::filesystem::path plugin_file(std::string_view slug)
{
    return tp::plugin_bundle(tp::Format::clap, slug);
}

std::string clap_id(tp::Kind kind)
{
    return std::string{tp::spec_for(kind).clap_id};
}

SandboxSlot load_effect(Sandbox& sandbox, std::uint32_t max_frames = 512)
{
    return sandbox.load_clap(plugin_file("recorder-effect"), clap_id(tp::Kind::recorder_effect),
                             48000.0, max_frames);
}

// Every value a float can hold that a gain of exactly 1 must pass unchanged,
// in a fixed random order: ordinary samples, signed zeros, the smallest and
// largest magnitudes, denormals and infinities.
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
                             std::numeric_limits<float>::infinity(),
                             -std::numeric_limits<float>::infinity(),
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
          "[engine][PLG-11][RT-1][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    CHECK(sandbox.running());
    CHECK(sandbox.process_id() != evenflow::engine::ipc::current_process_id());
    const SandboxSlot slot = load_effect(sandbox);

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
    const auto activated = tp::events_of_kind(events, "activate");
    REQUIRE(activated.size() == 1);
    CHECK(activated[0].real("sample_rate") == 48000.0);
    CHECK(activated[0].integer("max_frames") == 512);
}

TEST_CASE("Events reach a plugin in a Sandbox at their sample offsets",
          "[engine][PLG-11][RT-1][PLG-23][PLG-24][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_effect(sandbox);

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
    gain.value = -6.0;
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
    for (const PluginEvent& each : {note_on, gain, mod, midi, note_off}) {
        CHECK(sandbox.add_event(slot, each));
    }
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));

    // The gain changes on its own frame.
    const float reduced = static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    for (std::size_t channel = 0; channel < 2; ++channel) {
        const float* out = sandbox.output(slot, channel);
        CHECK(out[0] == 1.0f);
        CHECK(out[99] == 1.0f);
        CHECK(out[100] == reduced);
        CHECK(out[511] == reduced);
    }

    const auto events = tp::read_recorder_log(log.path());
    const auto ons = tp::events_of_kind(events, "note_on");
    REQUIRE(ons.size() == 1);
    CHECK(ons[0].integer("offset") == 3);
    CHECK(ons[0].integer("note_id") == 7);
    CHECK(ons[0].integer("channel") == 2);
    CHECK(ons[0].integer("key") == 60);
    CHECK(ons[0].real("velocity") == 0.5);
    const auto values = tp::events_of_kind(events, "param_value");
    REQUIRE(values.size() == 1);
    CHECK(values[0].integer("offset") == 100);
    CHECK(values[0].integer("param") == tp::param_gain);
    CHECK(values[0].real("value") == -6.0);
    const auto mods = tp::events_of_kind(events, "param_mod");
    REQUIRE(mods.size() == 1);
    CHECK(mods[0].integer("offset") == 200);
    CHECK(mods[0].real("amount") == 0.25);
    const auto midis = tp::events_of_kind(events, "midi");
    REQUIRE(midis.size() == 1);
    CHECK(midis[0].integer("offset") == 300);
    CHECK(midis[0].integer("status") == 0x91);
    CHECK(midis[0].integer("data1") == 64);
    const auto offs = tp::events_of_kind(events, "note_off");
    REQUIRE(offs.size() == 1);
    CHECK(offs[0].integer("offset") == 511);
}

TEST_CASE("Chained plugins in a Sandbox run one after the other in one round trip",
          "[engine][PLG-11][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot first = load_effect(sandbox);
    const SandboxSlot second = load_effect(sandbox);
    CHECK(first != second);

    constexpr std::uint32_t frames = 64;
    REQUIRE(sandbox.begin_block(frames));
    sandbox.add_to_block(first, false);
    std::fill_n(sandbox.input(first, 0), frames, 0.5f);
    std::fill_n(sandbox.input(first, 1), frames, -0.5f);
    PluginEvent gain = event(PluginEvent::Kind::param_value, 0);
    gain.id = tp::param_gain;
    gain.value = 6.0;
    CHECK(sandbox.add_event(first, gain));
    sandbox.add_to_block(second, true);
    gain.value = -6.0;
    CHECK(sandbox.add_event(second, gain));
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));

    const float up = 0.5f * static_cast<float>(std::pow(10.0, 6.0 / 20.0));
    const float down = up * static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    CHECK(sandbox.output(first, 0)[10] == up);
    CHECK(sandbox.output(second, 0)[10] == down);
    CHECK(sandbox.output(second, 1)[10] == -down);
}

TEST_CASE("A Sandbox says why it cannot load a plugin, and carries on",
          "[engine][PLG-11][test_plugins][TEST-5]")
{
    Sandbox sandbox(sandbox_options());
    CHECK_THROWS_AS(sandbox.load_clap(plugin_file("no-such-plugin"), "org.example.none", 48000.0,
                                      512),
                    SandboxError);
    CHECK_THROWS_AS(sandbox.load_clap(plugin_file("recorder-effect"), "org.example.none", 48000.0,
                                      512),
                    SandboxError);
    // A plugin that is there still loads, and runs.
    const SandboxSlot slot = load_effect(sandbox);
    REQUIRE(sandbox.begin_block(8));
    sandbox.add_to_block(slot, false);
    std::fill_n(sandbox.input(slot, 0), 8, 0.25f);
    std::fill_n(sandbox.input(slot, 1), 8, 0.25f);
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));
    CHECK(sandbox.output(slot, 0)[7] == 0.25f);
}

TEST_CASE("A Sandbox lists a plugin's parameters with their ranges, values and flags",
          "[engine][PLG-20][test_plugins][TEST-5]")
{
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_effect(sandbox);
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
        CHECK(got.min == wanted.min);
        CHECK(got.max == wanted.max);
        CHECK(got.default_value == wanted.default_value);
        CHECK(got.value == wanted.default_value);
        CHECK(got.stepped == (wanted.steps > 0));
        CHECK(got.hidden == wanted.hidden);
        CHECK(got.read_only == wanted.read_only);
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
    gain.value = -12.0;
    REQUIRE(sandbox.add_event(slot, gain));
    sandbox.submit();
    REQUIRE(sandbox.wait(patient));
    const auto changed = sandbox.parameters(slot);
    const auto found = std::find_if(changed.begin(), changed.end(), [](const PluginParameter& p) {
        return p.id == tp::param_gain;
    });
    REQUIRE(found != changed.end());
    CHECK(found->value == -12.0);
    CHECK(found->default_value == 0.0);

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

// Sets an environment variable for the plugins the Sandbox starts, and clears it.
class ScopedEnvironment {
public:
    ScopedEnvironment(const char* name, const std::string& value) : name_(name)
    {
        tp::set_environment(name, value);
    }
    ~ScopedEnvironment() { tp::clear_environment(name_); }
    ScopedEnvironment(const ScopedEnvironment&) = delete;
    ScopedEnvironment& operator=(const ScopedEnvironment&) = delete;

private:
    const char* name_;
};

} // namespace

TEST_CASE("A Sandbox saves a plugin's state and loads it into another instance",
          "[engine][PLG-50][PRJ-13][test_plugins][TEST-5]")
{
    Sandbox sandbox(sandbox_options());
    const SandboxSlot first = load_effect(sandbox);
    set_gain(sandbox, first, -12.0);
    const std::optional<std::string> state = sandbox.save_state(first);
    REQUIRE(state.has_value());
    CHECK_FALSE(state->empty());

    const SandboxSlot second = load_effect(sandbox);
    CHECK(gain_of(sandbox, second) == 0.0);
    sandbox.load_state(second, *state);
    CHECK(gain_of(sandbox, second) == -12.0);
    // The first is as it was, and saving again gives the same bytes.
    CHECK(gain_of(sandbox, first) == -12.0);
    CHECK(sandbox.save_state(second) == state);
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
          "[engine][PLG-50][PRJ-13][test_plugins][TEST-5]")
{
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_effect(sandbox);
    CHECK_THROWS_AS(sandbox.load_state(slot, "xyz"), SandboxError);
    CHECK_THROWS_AS(sandbox.load_state(slot, ""), SandboxError);
    sandbox.unload(slot);
    CHECK_THROWS_AS(sandbox.save_state(slot), SandboxError);
    CHECK_THROWS_AS(sandbox.load_state(slot, "xyz"), SandboxError);
}

TEST_CASE("A plugin unloaded and loaded again, or activated again, starts afresh",
          "[engine][PLG-11][IO-5][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot slot = load_effect(sandbox);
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
    const SandboxSlot again = load_effect(sandbox);
    run_block(again, 64);

    const auto events = tp::read_recorder_log(log.path());
    const auto activated = tp::events_of_kind(events, "activate");
    REQUIRE(activated.size() == 3);
    CHECK(activated[1].real("sample_rate") == 96000.0);
    CHECK(activated[1].integer("max_frames") == 1024);
    CHECK(tp::events_of_kind(events, "deactivate").size() == 2);
    CHECK(tp::events_of_kind(events, "close").size() == 1);
}

TEST_CASE("A Sandbox whose plugin crashes never holds the caller past its wait",
          "[engine][PLG-11][PLG-12][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Sandbox sandbox(sandbox_options());
    const SandboxSlot crash =
        sandbox.load_clap(plugin_file("crash"), clap_id(tp::Kind::crash), 48000.0, 512);

    REQUIRE(sandbox.begin_block(64));
    sandbox.add_to_block(crash, false);
    PluginEvent command = event(PluginEvent::Kind::param_value, 10);
    command.id = tp::param_crash;
    command.value = 1.0;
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
    const auto pid = static_cast<pid_t>(sandbox.process_id());

    // Stopped, it cannot answer. The signal only asks: until the stop is
    // reported, the Sandbox may still be running and answer in time. WNOWAIT
    // leaves the report for the Sandbox's own checks on its process.
    REQUIRE(::kill(pid, SIGSTOP) == 0);
    siginfo_t stopped{};
    REQUIRE(::waitid(P_PID, static_cast<id_t>(pid), &stopped, WSTOPPED | WNOWAIT) == 0);
    REQUIRE(sandbox.begin_block(32));
    sandbox.add_to_block(slot, false);
    std::fill_n(sandbox.input(slot, 0), 32, 0.75f);
    std::fill_n(sandbox.input(slot, 1), 32, 0.75f);
    sandbox.submit();
    CHECK_FALSE(sandbox.wait(50ms));
    CHECK_FALSE(sandbox.begin_block(32));

    // Going again, it finishes the late block, and the next one plays.
    REQUIRE(::kill(pid, SIGCONT) == 0);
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
    // Every plugin takes this long to load, in the Sandbox that inherits it.
    tp::set_environment(tp::load_delay_env, "300");
    Sandbox sandbox(sandbox_options());
    tp::clear_environment(tp::load_delay_env);
    const SandboxSlot running = load_effect(sandbox);
    const SandboxSlot leaving = load_effect(sandbox);

    SandboxSlot loaded{};
    std::thread loader([&] { loaded = load_effect(sandbox); });
    // Give the loader time to be inside the Sandbox's init call.
    std::this_thread::sleep_for(100ms);

    // The audio thread's blocks go through while the load is in progress.
    const std::vector<float> signal = test_signal(512, 5);
    const auto before = std::chrono::steady_clock::now();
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
    CHECK(std::chrono::steady_clock::now() - before < 200ms);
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
