// SPDX-License-Identifier: AGPL-3.0-or-later

// How the engine spreads plugins over Sandbox processes (PLG-10): one Sandbox
// for all (Shared, the default), one for each vendor, or one for each plugin
// instance, and any single plugin set to run alone. How the block runs with
// several of them (PLG-11, PLG-12): each Sandbox is handed its plugins' audio
// within the block, a chain that spans Sandboxes still plays bit-exactly, and a
// Sandbox that dies silences only its own plugins. The test plugins' vendors
// are set on the PluginInfo each test builds: the engine groups by what the
// scan found, so no extra plugin binaries are needed (TEST-5).

#include "../engine/wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <signal.h>
#include <sys/wait.h>
#endif

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

// What the scan would have found for a test plugin (PLG-1), made by a vendor.
PluginInfo test_plugin(tp::Kind kind, tp::Format format, std::string vendor)
{
    const tp::PluginSpec spec = tp::spec_for(kind);
    PluginInfo info;
    info.format = format == tp::Format::clap ? PluginFormat::clap : PluginFormat::vst3;
    info.file = tp::plugin_bundle(format, spec.slug);
    info.id = tp::plugin_id(format, kind);
    info.name = std::string{spec.name};
    info.vendor = std::move(vendor);
    if (format == tp::Format::clap) {
        info.features = {spec.takes_audio_input ? "audio-effect" : "instrument"};
    } else {
        info.features = {spec.takes_audio_input ? "Fx" : "Instrument"};
    }
    return info;
}

// The three plugins of the tests: two effects, in the two formats, and an
// instrument, whose vendors the test names.
struct Plugins {
    PluginInfo effect_a;     // the CLAP recorder effect
    PluginInfo effect_b;     // the VST3 recorder effect
    PluginInfo instrument_c; // the CLAP recorder instrument
    PluginInfo crash;        // the CLAP crash instrument, of the vendor of A

    Plugins(std::string a, std::string b, std::string c)
        : effect_a(test_plugin(tp::Kind::recorder_effect, tp::Format::clap, std::move(a))),
          effect_b(test_plugin(tp::Kind::recorder_effect, tp::Format::vst3, std::move(b))),
          instrument_c(
              test_plugin(tp::Kind::recorder_instrument, tp::Format::clap, std::move(c))),
          crash(test_plugin(tp::Kind::crash, tp::Format::clap, effect_a.vendor))
    {
    }

    [[nodiscard]] std::vector<PluginInfo> all() const
    {
        return {effect_a, effect_b, instrument_c, crash};
    }
};

PluginKey key_of(const PluginInfo& plugin) { return PluginKey{plugin.format, plugin.id}; }

PluginHosting hosting(const Plugins& plugins, SandboxMode mode = SandboxMode::shared,
                      std::vector<PluginKey> alone = {},
                      std::optional<std::chrono::nanoseconds> wait = 10s)
{
    return PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                         .plugins = plugins.all(),
                         .wait = wait,
                         .loading = PluginLoading::blocking,
                         .sandbox_mode = mode,
                         .run_alone = std::move(alone)};
}

// Samples spread over the range, all exactly floats, different on each side.
std::vector<std::vector<float>> test_clip(std::size_t frames)
{
    std::vector<std::vector<float>> channels(2, std::vector<float>(frames));
    std::uint32_t seed = 777;
    for (std::size_t n = 0; n < frames; ++n) {
        for (auto& channel : channels) {
            seed = seed * 1664525u + 1013904223u;
            channel[n] = static_cast<float>(seed >> 8) / static_cast<float>(1u << 24) * 1.6f - 0.8f;
        }
    }
    return channels;
}

bool same_bits(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

bool silent(const std::vector<float>& samples)
{
    return std::all_of(samples.begin(), samples.end(), [](float s) { return s == 0.0f; });
}

// Audio Tracks playing one clip from their first Slot, with effects, and
// a MIDI Track with the instrument; launches take effect at once.
struct Session {
    tp::ScopedLog log; // before the Sandboxes start
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;
    std::filesystem::path file;

    explicit Session(std::size_t clip_frames = 8 * block)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        file = sources.write("clip.wav", float_wav_file(48000, test_clip(clip_frames)));
    }

    TrackId add_track()
    {
        tracks.push_back(project.add_audio_track("track " + std::to_string(tracks.size())));
        clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
        return tracks.back();
    }

    void launch_all()
    {
        for (std::size_t t = 0; t < tracks.size(); ++t) {
            REQUIRE(engine.launch_clip(tracks[t], clips[t]));
        }
    }

    // The processes the plugins' `open` events name, and which each plugin id
    // opened in, in the order the instances were opened.
    [[nodiscard]] std::vector<tp::LoggedEvent> opened() const
    {
        return tp::events_of_kind(tp::read_recorder_log(log.path()), "open");
    }
    [[nodiscard]] std::set<std::int64_t> opened_processes() const
    {
        std::set<std::int64_t> processes;
        for (const tp::LoggedEvent& event : opened()) {
            processes.insert(event.integer("pid"));
        }
        return processes;
    }
    // The processes the instances of the plugin of `kind` in `format` opened in,
    // in the order they were opened.
    [[nodiscard]] std::vector<std::int64_t> processes_of(tp::Kind kind, tp::Format format) const
    {
        std::vector<std::int64_t> processes;
        for (const tp::LoggedEvent& event : opened()) {
            if (event.text("plugin") == tp::spec_for(kind).clap_id
                && event.text("format") == (format == tp::Format::clap ? "clap" : "vst3")) {
                processes.push_back(event.integer("pid"));
            }
        }
        return processes;
    }
};

std::vector<Problem> problems_of(Engine& engine)
{
    std::vector<Problem> problems;
    while (const auto problem = engine.pop_problem()) {
        problems.push_back(*problem);
    }
    return problems;
}

void kill_process(std::int64_t id)
{
#ifdef _WIN32
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, static_cast<DWORD>(id));
    REQUIRE(process != nullptr);
    TerminateProcess(process, 9);
    WaitForSingleObject(process, 10'000);
    CloseHandle(process);
#else
    REQUIRE(::kill(static_cast<pid_t>(id), SIGKILL) == 0);
    // The signal only asks: until the end is reported it may still answer.
    // WNOWAIT leaves the report for the engine's own checks on its process.
    siginfo_t ended{};
    REQUIRE(::waitid(P_PID, static_cast<id_t>(id), &ended, WEXITED | WNOWAIT) == 0);
#endif
}

// Fills a Session with the plugins' instances: two of the CLAP effect (A) on
// two Audio Tracks, one of the VST3 effect (B), and the instrument (C) on a
// MIDI Track. Loaded when update() returns.
struct Rig {
    Plugins plugins;
    Session session;
    OfflineRenderer renderer;

    Rig(Plugins installed, PluginHosting hosted)
        : plugins(std::move(installed)), renderer(prepared(std::move(hosted)), stereo)
    {
    }

    void load()
    {
        const TrackId one = session.add_track();
        const TrackId two = session.add_track();
        const TrackId three = session.add_track();
        (void)session.project.add_plugin_effect(one, plugins.effect_a);
        (void)session.project.add_plugin_effect(two, plugins.effect_a);
        (void)session.project.add_plugin_effect(three, plugins.effect_b);
        const TrackId notes = session.project.add_midi_track("Notes");
        (void)session.project.set_instrument(notes, plugins.instrument_c);
        session.engine.update(session.project);
    }

private:
    Engine& prepared(PluginHosting hosted)
    {
        session.engine.set_plugin_hosting(std::move(hosted));
        return session.engine;
    }
};

} // namespace

TEST_CASE("Each Sandbox mode runs the plugins in the expected number of Sandbox processes",
          "[engine][PLG-10][test_plugins][TEST-5]")
{
    struct Case {
        const char* what;
        // The vendors of the CLAP effect (twice), the VST3 effect, the instrument.
        const char* a;
        const char* b;
        const char* c;
        SandboxMode mode;
        int alone; // 0: none; 1: the CLAP effect; 2: the VST3 effect
        std::size_t processes;
    };
    const Case cases[] = {
        {"Shared: one for all", "Acme", "Bolt", "Acme", SandboxMode::shared, 0, 1},
        {"By vendor: one for each vendor", "Acme", "Bolt", "Acme", SandboxMode::by_vendor, 0, 2},
        {"By vendor: plugins with no vendor share one", "Acme", "", "", SandboxMode::by_vendor, 0,
         2},
        {"By vendor: one vendor is one", "Acme", "Acme", "Acme", SandboxMode::by_vendor, 0, 1},
        {"Each alone: one for each instance", "Acme", "Acme", "Acme", SandboxMode::each_alone, 0,
         4},
        {"Shared with a plugin run alone: one for each of its instances, and one for the rest",
         "Acme", "Acme", "Acme", SandboxMode::shared, 1, 3},
        {"Shared with a one-instance plugin run alone", "Acme", "Acme", "Acme",
         SandboxMode::shared, 2, 2},
        {"By vendor with a plugin run alone", "Acme", "Bolt", "Acme", SandboxMode::by_vendor, 2,
         2},
        {"Each alone with a plugin run alone is still one for each instance", "Acme", "Bolt",
         "Acme", SandboxMode::each_alone, 1, 4},
    };
    for (const Case& test : cases) {
        DYNAMIC_SECTION(test.what)
        {
            Plugins installed(test.a, test.b, test.c);
            std::vector<PluginKey> alone;
            if (test.alone == 1) {
                alone.push_back(key_of(installed.effect_a));
            } else if (test.alone == 2) {
                alone.push_back(key_of(installed.effect_b));
            }
            Rig rig(installed, hosting(installed, test.mode, alone));
            rig.load();
            CHECK(rig.session.engine.plugin_sandbox_processes().size() == test.processes);
            // The plugins say the same: the pids their `open` events name.
            CHECK(rig.session.opened().size() == 4);
            CHECK(rig.session.opened_processes().size() == test.processes);
            // And they are the processes the engine reports.
            const std::vector<std::int64_t> reported = rig.session.engine.plugin_sandbox_processes();
            CHECK(std::set<std::int64_t>(reported.begin(), reported.end())
                  == rig.session.opened_processes());
        }
    }
}

TEST_CASE("Plugins share a Sandbox exactly as their mode groups them",
          "[engine][PLG-10][test_plugins][TEST-5]")
{
    SECTION("by vendor, the two instances of one plugin and the other plugin of its vendor")
    {
        Plugins installed("Acme", "Bolt", "Acme");
        Rig rig(installed, hosting(installed, SandboxMode::by_vendor));
        rig.load();
        const auto a = rig.session.processes_of(tp::Kind::recorder_effect, tp::Format::clap);
        const auto b = rig.session.processes_of(tp::Kind::recorder_effect, tp::Format::vst3);
        const auto c = rig.session.processes_of(tp::Kind::recorder_instrument, tp::Format::clap);
        REQUIRE(a.size() == 2);
        REQUIRE(b.size() == 1);
        REQUIRE(c.size() == 1);
        CHECK(a[0] == a[1]);
        CHECK(a[0] == c[0]);
        CHECK(a[0] != b[0]);
    }
    SECTION("each alone, no two instances")
    {
        Plugins installed("Acme", "Acme", "Acme");
        Rig rig(installed, hosting(installed, SandboxMode::each_alone));
        rig.load();
        const auto a = rig.session.processes_of(tp::Kind::recorder_effect, tp::Format::clap);
        REQUIRE(a.size() == 2);
        CHECK(a[0] != a[1]);
    }
    SECTION("a plugin run alone leaves the others together")
    {
        Plugins installed("Acme", "Acme", "Acme");
        Rig rig(installed, hosting(installed, SandboxMode::shared, {key_of(installed.effect_a)}));
        rig.load();
        const auto a = rig.session.processes_of(tp::Kind::recorder_effect, tp::Format::clap);
        const auto b = rig.session.processes_of(tp::Kind::recorder_effect, tp::Format::vst3);
        const auto c = rig.session.processes_of(tp::Kind::recorder_instrument, tp::Format::clap);
        REQUIRE(a.size() == 2);
        CHECK(a[0] != a[1]);
        CHECK(b[0] == c[0]);
        CHECK(b[0] != a[0]);
        CHECK(b[0] != a[1]);
    }
}

TEST_CASE("A Sandbox with no plugin left ends, so the processes follow the mode",
          "[engine][PLG-10][test_plugins][TEST-5]")
{
    Plugins installed("Acme", "Bolt", "Acme");
    Rig rig(installed, hosting(installed, SandboxMode::by_vendor));
    rig.load();
    REQUIRE(rig.session.engine.plugin_sandbox_processes().size() == 2);

    // The only plugin of the second vendor goes.
    const TrackId third = rig.session.tracks[2];
    rig.session.project.remove_plugin_effect(third,
                                             rig.session.project.track(third).plugin_effects[0].id);
    rig.session.engine.update(rig.session.project);
    (void)rig.renderer.render(2 * block);
    rig.session.engine.reclaim();
    CHECK(rig.session.engine.plugin_sandbox_processes().size() == 1);
    const auto closed = tp::events_of_kind(tp::read_recorder_log(rig.session.log.path()), "close");
    CHECK(closed.size() == 1);
}

TEST_CASE("Changing the mode applies to plugins loaded from then on",
          "[engine][PLG-10][test_plugins][TEST-5]")
{
    Plugins installed("Acme", "Bolt", "Acme");
    Rig rig(installed, hosting(installed, SandboxMode::shared));
    const TrackId one = rig.session.add_track();
    (void)rig.session.project.add_plugin_effect(one, installed.effect_a);
    rig.session.engine.update(rig.session.project);
    REQUIRE(rig.session.engine.plugin_sandbox_processes().size() == 1);

    rig.session.engine.set_plugin_hosting(hosting(installed, SandboxMode::each_alone));
    // The instance that is loaded stays; the one that loads next gets a Sandbox of its own.
    CHECK(rig.session.engine.plugin_sandbox_processes().size() == 1);
    const TrackId two = rig.session.add_track();
    (void)rig.session.project.add_plugin_effect(two, installed.effect_a);
    rig.session.engine.update(rig.session.project);
    CHECK(rig.session.engine.plugin_sandbox_processes().size() == 2);
}

namespace {

std::vector<float> slice(const std::vector<float>& samples, std::size_t from, std::size_t to)
{
    return {samples.begin() + static_cast<std::ptrdiff_t>(from),
            samples.begin() + static_cast<std::ptrdiff_t>(to)};
}

// Audio Tracks, one for each list of effects, each playing the clip hard left
// (the first), hard right (the second), and so on in turn; `hosted` runs them.
struct Chains {
    Session session;
    std::vector<DeviceId> devices; // every effect, in the order added
    std::optional<OfflineRenderer> renderer;

    Chains(const std::vector<std::vector<PluginInfo>>& chains, PluginHosting hosted)
    {
        session.engine.set_plugin_hosting(std::move(hosted));
        session.engine.transport().set_tempo(Tempo::from_hundredths_of_bpm(12'000));
        renderer.emplace(session.engine, stereo);
        for (std::size_t n = 0; n < chains.size(); ++n) {
            const TrackId track = session.add_track();
            session.project.set_track_pan(track, n % 2 == 0 ? -1.0 : 1.0);
            for (const PluginInfo& effect : chains[n]) {
                devices.push_back(session.project.add_plugin_effect(track, effect));
            }
        }
        session.engine.update(session.project);
        session.launch_all();
    }

    RenderedChannels render(std::size_t frames) { return renderer->render(frames); }
};

void append(RenderedChannels& all, const RenderedChannels& more)
{
    for (std::size_t c = 0; c < 2; ++c) {
        all[c].insert(all[c].end(), more[c].begin(), more[c].end());
    }
}

// What the tracks play with no plugins at all.
RenderedChannels dry_chains(std::size_t tracks, std::size_t frames)
{
    const Plugins none("", "", "");
    Chains dry(std::vector<std::vector<PluginInfo>>(tracks), hosting(none));
    return dry.render(frames);
}

} // namespace

TEST_CASE("A chain of plugins spanning Sandboxes processes bit-exactly within the block",
          "[engine][PLG-10][PLG-11][RT-1][TRK-1][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 6 * block;
    const Plugins installed("Acme", "Bolt", "Acme");
    const PluginInfo& a = installed.effect_a;
    const PluginInfo& b = installed.effect_b;
    struct Case {
        const char* what;
        std::vector<std::vector<PluginInfo>> chains;
        std::size_t processes;
    };
    const std::vector<Case> cases{
        {"two effects of two vendors", {{a, b}, {b, a}}, 2},
        {"a Sandbox is back in the chain after another's", {{a, b, a}, {b}}, 2},
        {"two plugins in a Sandbox then another", {{a, a, b}, {a}}, 2},
    };
    for (const Case& test : cases) {
        DYNAMIC_SECTION(test.what)
        {
            const RenderedChannels dry = dry_chains(test.chains.size(), frames);
            REQUIRE_FALSE(silent(dry[0]));
            REQUIRE_FALSE(silent(dry[1]));

            Chains played(test.chains, hosting(installed, SandboxMode::by_vendor));
            const RenderedChannels wet = played.render(frames);
            CHECK(played.session.engine.plugin_sandbox_processes().size() == test.processes);
            // Unchanged to the bit, and not a sample late (PLG-11).
            CHECK(same_bits(wet[0], dry[0]));
            CHECK(same_bits(wet[1], dry[1]));
            CHECK(problems_of(played.session.engine).empty());
        }
    }
}

TEST_CASE("A parameter reaches a plugin in any Sandbox of a chain that spans them",
          "[engine][PLG-10][PLG-20][RT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 6 * block;
    const Plugins installed("Acme", "Bolt", "Acme");
    const std::vector<std::vector<PluginInfo>> chains{{installed.effect_a, installed.effect_b}};
    const RenderedChannels dry = dry_chains(1, frames);

    Chains played(chains, hosting(installed, SandboxMode::each_alone));
    REQUIRE(played.session.engine.plugin_sandbox_processes().size() == 2);
    RenderedChannels wet = played.render(2 * block);
    // The last plugin of the chain, in the second Sandbox, takes a value (VST3
    // values are normalised: -6 dB of the gain's -60 to 12 is 0.75)...
    REQUIRE(played.session.engine.set_plugin_parameter(played.devices[1], tp::param_gain, 0.75));
    append(wet, played.render(2 * block));
    // ...and then the first, in the first Sandbox.
    REQUIRE(played.session.engine.set_plugin_parameter(played.devices[0], tp::param_gain, -6.0));
    append(wet, played.render(2 * block));

    CHECK(same_bits(slice(wet[0], 0, 2 * block), slice(dry[0], 0, 2 * block)));
    const auto reduced = static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    for (std::size_t n = 2 * block; n < 4 * block; ++n) {
        REQUIRE(wet[0][n] == Catch::Approx(dry[0][n] * reduced).margin(1e-6));
    }
    for (std::size_t n = 4 * block; n < frames; ++n) {
        REQUIRE(wet[0][n] == Catch::Approx(dry[0][n] * reduced * reduced).margin(1e-6));
    }
    CHECK(problems_of(played.session.engine).empty());
}

TEST_CASE("An Instrument and an effect of another vendor sound as they do in one Sandbox",
          "[engine][PLG-10][PLG-11][PLG-24][RT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 6 * block;
    const Plugins installed("Acme", "Bolt", "Acme");
    std::vector<RenderedChannels> heard;
    for (const SandboxMode mode : {SandboxMode::shared, SandboxMode::by_vendor}) {
        Session session;
        session.engine.set_plugin_hosting(hosting(installed, mode));
        OfflineRenderer renderer(session.engine, stereo);
        const TrackId notes = session.project.add_midi_track("Notes");
        (void)session.project.set_instrument(notes, installed.instrument_c);
        (void)session.project.add_plugin_effect(notes, installed.effect_b);
        const ClipId clip = session.project.create_midi_clip(notes, 0).id;
        session.project.add_midi_note(notes, 0,
                                      MidiNote{.pitch = 69, .start = 0,
                                               .length = 4 * ticks_per_quarter_note,
                                               .velocity = 100});
        session.project.set_launch_quantization(LaunchQuantization::none());
        session.engine.update(session.project);
        CHECK(session.engine.plugin_sandbox_processes().size()
              == (mode == SandboxMode::shared ? 1u : 2u));
        REQUIRE(session.engine.launch_clip(notes, clip));
        heard.push_back(renderer.render(frames));
        CHECK(problems_of(session.engine).empty());
    }
    REQUIRE_FALSE(silent(heard[0][0]));
    CHECK(same_bits(heard[0][0], heard[1][0]));
    CHECK(same_bits(heard[0][1], heard[1][1]));
}

TEST_CASE("A Sandbox that dies silences only its own plugins",
          "[engine][PLG-10][PLG-12][RT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t before = 2 * block;
    constexpr std::size_t after = 4 * block;
    const Plugins installed("Acme", "Bolt", "Acme");
    const std::vector<std::vector<PluginInfo>> chains{{installed.effect_a}, {installed.effect_b}};
    const RenderedChannels dry = dry_chains(2, before + after);
    const SandboxMode mode = GENERATE(SandboxMode::by_vendor, SandboxMode::each_alone);
    CAPTURE(static_cast<int>(mode));

    Chains played(chains, hosting(installed, mode));
    REQUIRE(played.session.engine.plugin_sandbox_processes().size() == 2);
    RenderedChannels wet = played.render(before);
    CHECK(same_bits(wet[0], slice(dry[0], 0, before)));
    CHECK(same_bits(wet[1], slice(dry[1], 0, before)));

    // A shorter wait from now on; then the left track's Sandbox dies. The dead
    // one is waited for first and uses the block's whole deadline, so the
    // other must be done by then: room for a slow debug build on a busy
    // machine. Once late, the dead one is not waited for again.
    played.session.engine.set_plugin_hosting(hosting(installed, mode, {}, 500ms));
    kill_process(played.session.processes_of(tp::Kind::recorder_effect, tp::Format::clap).at(0));
    const auto start = std::chrono::steady_clock::now();
    append(wet, played.render(after));
    CHECK(std::chrono::steady_clock::now() - start < 2s);

    // The right track, in the other Sandbox, plays on to the bit; the left is silent.
    CHECK(silent(slice(wet[0], before, before + after)));
    CHECK(same_bits(slice(wet[1], before, before + after), slice(dry[1], before, before + after)));
    // Reported once, not once a block.
    const auto problems = problems_of(played.session.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::sandbox_late);
}

TEST_CASE("In one Sandbox, the plugins of every track are silenced when it dies",
          "[engine][PLG-10][PLG-12][test_plugins][TEST-5]")
{
    const Plugins installed("Acme", "Bolt", "Acme");
    const std::vector<std::vector<PluginInfo>> chains{{installed.effect_a}, {installed.effect_b}};
    Chains played(chains, hosting(installed, SandboxMode::shared));
    REQUIRE(played.session.engine.plugin_sandbox_processes().size() == 1);
    const RenderedChannels wet = played.render(2 * block);
    REQUIRE_FALSE(silent(wet[0]));
    REQUIRE_FALSE(silent(wet[1]));
    played.session.engine.set_plugin_hosting(hosting(installed, SandboxMode::shared, {}, 30ms));
    kill_process(played.session.processes_of(tp::Kind::recorder_effect, tp::Format::clap).at(0));
    const RenderedChannels late = played.render(2 * block);
    CHECK(silent(late[0]));
    CHECK(silent(late[1]));
}

TEST_CASE("A plugin that crashes leaves the plugins in other Sandboxes playing",
          "[engine][PLG-10][PLG-12][RT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 6 * block;
    const Plugins installed("Acme", "Bolt", "Acme");
    const std::vector<std::vector<PluginInfo>> chains{{installed.effect_a}, {installed.effect_b}};
    const RenderedChannels dry = dry_chains(2, frames);

    Chains played(chains, hosting(installed, SandboxMode::each_alone, {}, 250ms));
    // A MIDI Track whose Instrument crashes on its note.
    const TrackId notes = played.session.project.add_midi_track("Crash");
    (void)played.session.project.set_instrument(notes, installed.crash);
    const ClipId clip = played.session.project.create_midi_clip(notes, 0).id;
    played.session.project.add_midi_note(
        notes, 0,
        MidiNote{.pitch = static_cast<std::uint8_t>(tp::crash_note_key),
                 .start = ticks_per_quarter_note / 16, .length = ticks_per_quarter_note, .velocity = 100});
    played.session.engine.update(played.session.project);
    REQUIRE(played.session.engine.plugin_sandbox_processes().size() == 3);
    REQUIRE(played.session.engine.launch_clip(notes, clip));
    const RenderedChannels wet = played.render(frames);

    // The Instrument's Sandbox crashed...
    CHECK(tp::events_of_kind(tp::read_recorder_log(played.session.log.path()), "crash").size()
          == 1);
    const auto problems = problems_of(played.session.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::sandbox_late);
    // ...and both effects played the whole time, to the bit.
    CHECK(same_bits(wet[0], dry[0]));
    CHECK(same_bits(wet[1], dry[1]));
}

TEST_CASE("Several late Sandboxes cost one deadline in a block, not one each",
          "[engine][PLG-10][PLG-12][RT-1][test_plugins][TEST-5]")
{
    const Plugins installed("Acme", "Bolt", "Acme");
    const std::vector<std::vector<PluginInfo>> chains{{installed.effect_a}, {installed.effect_b}};
    Chains played(chains, hosting(installed, SandboxMode::each_alone));
    (void)played.render(block);
    played.session.engine.set_plugin_hosting(
        hosting(installed, SandboxMode::each_alone, {}, 300ms));
    kill_process(played.session.processes_of(tp::Kind::recorder_effect, tp::Format::clap).at(0));
    kill_process(played.session.processes_of(tp::Kind::recorder_effect, tp::Format::vst3).at(0));
    const auto start = std::chrono::steady_clock::now();
    const RenderedChannels late = played.render(block);
    const auto took = std::chrono::steady_clock::now() - start;
    // Both are waited for against the same 300 ms, not 300 ms each.
    CHECK(took < 550ms);
    CHECK(silent(late[0]));
    CHECK(silent(late[1]));
    // Both are reported.
    CHECK(problems_of(played.session.engine).size() == 2);
}

TEST_CASE("A Sandbox late in one round leaves no fresh deadline for the next",
          "[engine][PLG-10][PLG-11][PLG-12][RT-1][test_plugins][TEST-5]")
{
    // Each instance alone: the first chain's B, and the second chain's A then
    // its B, in three Sandboxes. Both B Sandboxes are killed: the first is
    // waited for in round 0 and the second in round 1, against the one deadline.
    const Plugins installed("Acme", "Bolt", "Acme");
    const std::vector<std::vector<PluginInfo>> chains{
        {installed.effect_b}, {installed.effect_a, installed.effect_b}};
    Chains played(chains, hosting(installed, SandboxMode::each_alone));
    (void)played.render(block);
    REQUIRE(played.session.engine.plugin_sandbox_processes().size() == 3);
    played.session.engine.set_plugin_hosting(
        hosting(installed, SandboxMode::each_alone, {}, 300ms));
    const auto killed = played.session.processes_of(tp::Kind::recorder_effect, tp::Format::vst3);
    REQUIRE(killed.size() == 2);
    for (const std::int64_t process : killed) {
        kill_process(process);
    }
    const auto start = std::chrono::steady_clock::now();
    const RenderedChannels late = played.render(block);
    const auto took = std::chrono::steady_clock::now() - start;
    CHECK(took < 550ms);
    CHECK(silent(late[0]));
    CHECK(silent(late[1]));
    CHECK(problems_of(played.session.engine).size() == 2);
}
