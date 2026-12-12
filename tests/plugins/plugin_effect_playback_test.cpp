// SPDX-License-Identifier: AGPL-3.0-or-later

// A CLAP effect on an Audio Track, run by the engine in the shared Sandbox
// (ADR 0005, PLG-11): the track's audio passes through it within the block,
// and a Sandbox that misses its deadline never stalls the audio thread. The
// recorder effect records what it gets in the Sandbox process (TEST-5).

#include "../engine/wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/launch_quantization.hpp>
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
#include <cstring>
#include <optional>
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

// What the scan would have found for the recorder effect (PLG-1).
PluginInfo recorder_effect(tp::Format format = tp::Format::clap)
{
    const tp::PluginSpec spec = tp::spec_for(tp::Kind::recorder_effect);
    PluginInfo info;
    info.format = format == tp::Format::clap ? PluginFormat::clap : PluginFormat::vst3;
    info.file = tp::plugin_bundle(format, spec.slug);
    info.id = tp::plugin_id(format, tp::Kind::recorder_effect);
    info.name = std::string{spec.name};
    // The scan's words: CLAP's features, or VST3's subcategories.
    info.features = format == tp::Format::clap
                        ? std::vector<std::string>{"audio-effect", "utility", "stereo"}
                        : std::vector<std::string>{"Fx", "Tools"};
    return info;
}

// Hosting with the recorder effect installed, waiting `wait` at most per block.
PluginHosting hosting(std::optional<std::chrono::nanoseconds> wait = 10s)
{
    return PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                         .plugins = {recorder_effect(), recorder_effect(tp::Format::vst3)},
                         .wait = wait,
                         .loading = PluginLoading::blocking};
}

// Samples spread over the range, all exactly floats, different on each side.
std::vector<std::vector<float>> test_clip(std::size_t frames)
{
    std::vector<std::vector<float>> channels(2, std::vector<float>(frames));
    std::uint32_t seed = 4242;
    for (std::size_t n = 0; n < frames; ++n) {
        for (auto& channel : channels) {
            seed = seed * 1664525u + 1013904223u;
            channel[n] = static_cast<float>(seed >> 8) / static_cast<float>(1u << 24) * 1.6f - 0.8f;
        }
    }
    return channels;
}

// Audio Tracks each playing the same clip from their first Slot; launches
// take effect at once.
struct Session {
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
};

bool same_bits(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

bool silent(const std::vector<float>& samples)
{
    return std::all_of(samples.begin(), samples.end(), [](float s) { return s == 0.0f; });
}

std::vector<Problem> problems_of(Engine& engine)
{
    std::vector<Problem> problems;
    while (const auto problem = engine.pop_problem()) {
        problems.push_back(*problem);
    }
    return problems;
}

// The Sandbox's process, as the plugin in it recorded.
std::int64_t sandbox_process(const std::filesystem::path& log)
{
    const auto opened = tp::events_of_kind(tp::read_recorder_log(log), "open");
    REQUIRE_FALSE(opened.empty());
    return opened.back().integer("pid");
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

} // namespace

TEST_CASE("A plugin effect on an Audio Track processes its audio bit-exactly within the block",
          "[engine][PLG-11][PLG-4][RT-1][TRK-1][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const bool vst3 = format == tp::Format::vst3;
    CAPTURE(vst3);
    constexpr std::size_t frames = 6 * block;
    const tp::ScopedLog log;

    // The same clip, played without the effect and through it.
    Session plain;
    (void)plain.add_track();
    plain.engine.update(plain.project);
    plain.launch_all();
    const RenderedChannels dry = render_offline(plain.engine, stereo, frames);

    Session effected;
    const TrackId track = effected.add_track();
    const DeviceId device = effected.project.add_plugin_effect(track, recorder_effect(format));
    effected.engine.set_plugin_hosting(hosting());
    RenderedChannels wet;
    {
        OfflineRenderer renderer(effected.engine, stereo);
        effected.engine.update(effected.project);
        effected.launch_all();
        wet = renderer.render(frames);
    }

    REQUIRE_FALSE(silent(dry[0]));
    // Unchanged to the bit, and not a sample late (PLG-11).
    CHECK(same_bits(wet[0], dry[0]));
    CHECK(same_bits(wet[1], dry[1]));
    CHECK(problems_of(effected.engine).empty());

    // It ran in the Sandbox, activated for the device, every block.
    const auto events = tp::read_recorder_log(log.path());
    const auto opened = tp::events_of_kind(events, "open");
    REQUIRE(opened.size() == 1);
    CHECK(opened[0].text("format") == (vst3 ? "vst3" : "clap"));
    CHECK(opened[0].integer("pid") != ipc::current_process_id());
    const auto activated = tp::events_of_kind(events, "activate");
    REQUIRE(activated.size() == 1);
    CHECK(activated[0].real("sample_rate") == 48000.0);
    CHECK(activated[0].integer("max_frames") == static_cast<std::int64_t>(block));
    (void)device;
}

TEST_CASE("Two tracks' effects in one Sandbox keep their own audio",
          "[engine][PLG-11][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 4 * block;
    const tp::ScopedLog log;

    Session plain;
    (void)plain.add_track();
    plain.project.set_track_pan(plain.add_track(), -1.0);
    plain.engine.update(plain.project);
    plain.launch_all();
    const RenderedChannels dry = render_offline(plain.engine, stereo, frames);

    Session effected;
    const TrackId first = effected.add_track();
    const TrackId second = effected.add_track();
    effected.project.set_track_pan(second, -1.0);
    (void)effected.project.add_plugin_effect(first, recorder_effect());
    (void)effected.project.add_plugin_effect(second, recorder_effect());
    (void)effected.project.add_plugin_effect(second, recorder_effect());
    effected.engine.set_plugin_hosting(hosting());
    RenderedChannels wet;
    {
        OfflineRenderer renderer(effected.engine, stereo);
        effected.engine.update(effected.project);
        effected.launch_all();
        wet = renderer.render(frames);
    }
    CHECK(same_bits(wet[0], dry[0]));
    CHECK(same_bits(wet[1], dry[1]));
    // Three instances, one Sandbox.
    const auto events = tp::read_recorder_log(log.path());
    const auto opened = tp::events_of_kind(events, "open");
    REQUIRE(opened.size() == 3);
    CHECK(opened[0].integer("pid") == opened[2].integer("pid"));
}

TEST_CASE("An edit keeps a plugin effect's instance playing",
          "[engine][PLG-11][RT-2][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Session session;
    const TrackId track = session.add_track();
    (void)session.project.add_plugin_effect(track, recorder_effect());
    session.engine.set_plugin_hosting(hosting());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    (void)renderer.render(2 * block);

    session.project.set_track_volume(track, -6.0);
    (void)session.project.add_audio_track("another");
    session.engine.update(session.project);
    (void)renderer.render(2 * block);
    session.engine.reclaim();

    // Still the one instance, never activated again.
    const auto events = tp::read_recorder_log(log.path());
    CHECK(tp::events_of_kind(events, "open").size() == 1);
    CHECK(tp::events_of_kind(events, "activate").size() == 1);
    CHECK(tp::events_of_kind(events, "close").empty());

    // Removing it unloads it once the graphs that played it are done.
    session.project.remove_plugin_effect(track, session.project.track(track).plugin_effects[0].id);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);
    session.engine.reclaim();
    CHECK(tp::events_of_kind(tp::read_recorder_log(log.path()), "close").size() == 1);
}

TEST_CASE("The engine lists a plugin's parameters and sends a changed value as a parameter event",
          "[engine][PLG-20][RT-1][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 4 * block;
    const tp::ScopedLog log;

    Session plain;
    (void)plain.add_track();
    plain.engine.update(plain.project);
    plain.launch_all();
    const RenderedChannels dry = render_offline(plain.engine, stereo, frames);
    REQUIRE_FALSE(silent(dry[0]));

    Session session;
    const TrackId track = session.add_track();
    const DeviceId device = session.project.add_plugin_effect(track, recorder_effect());
    session.engine.set_plugin_hosting(hosting());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    RenderedChannels wet = renderer.render(2 * block);

    // Every published parameter comes back, with its current value.
    const std::vector<PluginParameter> listed = session.engine.plugin_parameters(device);
    REQUIRE(listed.size() == tp::spec_for(tp::Kind::recorder_effect).param_ids.size());
    const auto gain = std::find_if(listed.begin(), listed.end(), [](const PluginParameter& p) {
        return p.id == tp::param_gain;
    });
    REQUIRE(gain != listed.end());
    CHECK(gain->name == "Gain");
    CHECK(gain->value == 0.0);
    // A device that is not in the Project has none to list or set.
    const DeviceId stranger{static_cast<std::uint64_t>(device) + 1000};
    CHECK(session.engine.plugin_parameters(stranger).empty());
    CHECK_FALSE(session.engine.set_plugin_parameter(stranger, tp::param_gain, -6.0));
    // Nor is a value that is not a number sent.
    CHECK_FALSE(session.engine.set_plugin_parameter(device, tp::param_gain, std::nan("")));

    // The change reaches the plugin as a parameter event, and takes effect
    // from the next block on.
    CHECK(session.engine.set_plugin_parameter(device, tp::param_gain, -6.0));
    const RenderedChannels rest = renderer.render(2 * block);
    for (std::size_t c = 0; c < 2; ++c) {
        wet[c].insert(wet[c].end(), rest[c].begin(), rest[c].end());
    }
    CHECK(same_bits({wet[0].begin(), wet[0].begin() + 2 * block},
                    {dry[0].begin(), dry[0].begin() + 2 * block}));
    const auto reduced = static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    for (std::size_t n = 2 * block; n < frames; ++n) {
        REQUIRE(wet[0][n] == Catch::Approx(dry[0][n] * reduced).margin(1e-6));
    }

    const auto events = tp::read_recorder_log(log.path());
    const auto values = tp::events_of_kind(events, "param_value");
    REQUIRE(values.size() == 1);
    CHECK(values[0].integer("param") == tp::param_gain);
    CHECK(values[0].real("value") == -6.0);
    CHECK(values[0].integer("offset") == 0);
    // And the plugin now says so.
    const auto after = session.engine.plugin_parameters(device);
    const auto changed = std::find_if(after.begin(), after.end(), [](const PluginParameter& p) {
        return p.id == tp::param_gain;
    });
    REQUIRE(changed != after.end());
    CHECK(changed->value == -6.0);
    CHECK(problems_of(session.engine).empty());
}

TEST_CASE("Several changes before a block reach the plugin as its latest value, once",
          "[engine][PLG-20][RT-1][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Session session;
    const TrackId track = session.add_track();
    const DeviceId device = session.project.add_plugin_effect(track, recorder_effect());
    session.engine.set_plugin_hosting(hosting());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    (void)renderer.render(block);

    for (const double value : {-3.0, -6.0, -9.0}) {
        CHECK(session.engine.set_plugin_parameter(device, tp::param_gain, value));
    }
    CHECK(session.engine.set_plugin_parameter(device, tp::param_tone, 0.75));
    (void)renderer.render(block);
    (void)renderer.render(block);

    const auto values = tp::events_of_kind(tp::read_recorder_log(log.path()), "param_value");
    REQUIRE(values.size() == 2);
    CHECK(values[0].integer("param") == tp::param_gain);
    CHECK(values[0].real("value") == -9.0);
    CHECK(values[1].integer("param") == tp::param_tone);
    CHECK(values[1].real("value") == 0.75);
}

TEST_CASE("A value set while its plugin's chain is silent reaches the plugin once the chain plays",
          "[engine][PLG-20][RT-1][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Session session;
    const TrackId held = session.add_track();
    const TrackId playing = session.add_track();
    const DeviceId device = session.project.add_plugin_effect(held, recorder_effect());
    PluginInfo absent = recorder_effect();
    absent.id = "evenflow.test.not-installed";
    absent.name = "Not installed";
    const DeviceId missing = session.project.add_plugin_effect(held, absent);
    // Another track keeps the Sandbox running every block.
    (void)session.project.add_plugin_effect(playing, recorder_effect());
    session.engine.set_plugin_hosting(hosting());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    (void)renderer.render(block);

    // The chain with a missing plugin plays silence, so the value waits.
    REQUIRE(session.engine.set_plugin_parameter(device, tp::param_gain, -6.0));
    (void)renderer.render(2 * block);
    CHECK(tp::events_of_kind(tp::read_recorder_log(log.path()), "param_value").empty());

    // Without the missing plugin the chain plays, and the value goes with it.
    session.project.remove_plugin_effect(held, missing);
    session.engine.update(session.project);
    (void)renderer.render(2 * block);
    session.engine.reclaim();
    const auto values = tp::events_of_kind(tp::read_recorder_log(log.path()), "param_value");
    REQUIRE(values.size() == 1);
    CHECK(values[0].integer("param") == tp::param_gain);
    CHECK(values[0].real("value") == -6.0);
}

TEST_CASE("A value set for a switched-off effect waits for it, and the chain sounds as its last effect",
          "[engine][PLG-20][TRK-3][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 5 * block;
    const tp::ScopedLog log;

    Session plain;
    (void)plain.add_track();
    plain.engine.update(plain.project);
    plain.launch_all();
    const RenderedChannels dry = render_offline(plain.engine, stereo, frames);
    REQUIRE_FALSE(silent(dry[0]));

    Session session;
    const TrackId track = session.add_track();
    (void)session.project.add_plugin_effect(track, recorder_effect());
    const DeviceId last = session.project.add_plugin_effect(track, recorder_effect());
    session.engine.set_plugin_hosting(hosting());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    RenderedChannels wet = renderer.render(block);
    const auto append = [&wet](const RenderedChannels& more) {
        for (std::size_t c = 0; c < 2; ++c) {
            wet[c].insert(wet[c].end(), more[c].begin(), more[c].end());
        }
    };

    // Off, it takes no block, so the value waits.
    session.project.set_plugin_enabled(track, last, false);
    session.engine.update(session.project);
    REQUIRE(session.engine.set_plugin_parameter(last, tp::param_gain, -6.0));
    append(renderer.render(2 * block));
    CHECK(tp::events_of_kind(tp::read_recorder_log(log.path()), "param_value").empty());
    CHECK(same_bits({wet[0].begin(), wet[0].end()}, {dry[0].begin(), dry[0].begin() + 3 * block}));

    // On again, it gets the value with its first block, and the chain's sound
    // is its output.
    session.project.set_plugin_enabled(track, last, true);
    session.engine.update(session.project);
    append(renderer.render(2 * block));
    const auto values = tp::events_of_kind(tp::read_recorder_log(log.path()), "param_value");
    REQUIRE(values.size() == 1);
    CHECK(values[0].real("value") == -6.0);
    const auto reduced = static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    for (std::size_t n = 3 * block; n < frames; ++n) {
        REQUIRE(wet[0][n] == Catch::Approx(dry[0][n] * reduced).margin(1e-6));
    }
    CHECK(problems_of(session.engine).empty());
}

TEST_CASE("A plugin effect that is not installed plays silence and is reported",
          "[engine][PLG-11][PLG-50][test_plugins][TEST-5]")
{
    Session session;
    const TrackId missing = session.add_track();
    (void)session.add_track();
    session.project.set_track_pan(missing, 1.0);
    session.project.set_track_pan(session.tracks[1], -1.0);
    const DeviceId device = session.project.add_plugin_effect(missing, recorder_effect());
    // The scan found nothing.
    session.engine.set_plugin_hosting(
        PluginHosting{.sandbox = EVENFLOW_SANDBOX, .plugins = {}, .wait = 10s,
                      .loading = PluginLoading::blocking});
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    const RenderedChannels out = renderer.render(4 * block);

    // Hard right is the missing one's side, hard left the other's.
    CHECK(silent(out[1]));
    CHECK_FALSE(silent(out[0]));
    const auto problems = problems_of(session.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::missing_plugin);
    CHECK(problems[0].subject == static_cast<std::uint32_t>(device));
}

TEST_CASE("A plugin is found by its id in its own format only",
          "[engine][PLG-1][PLG-4][PLG-11][test_plugins][TEST-5]")
{
    // Both formats of the recorder effect are installed; the Project asks for
    // one format under the other's id.
    const tp::Format asked = GENERATE(tp::Format::clap, tp::Format::vst3);
    const tp::Format other = asked == tp::Format::clap ? tp::Format::vst3 : tp::Format::clap;
    CAPTURE(asked == tp::Format::vst3);
    PluginInfo crossed = recorder_effect(asked);
    crossed.id = recorder_effect(other).id;

    Session session;
    const TrackId missing = session.add_track();
    (void)session.add_track();
    session.project.set_track_pan(missing, 1.0);
    session.project.set_track_pan(session.tracks[1], -1.0);
    const DeviceId device = session.project.add_plugin_effect(missing, crossed);
    session.engine.set_plugin_hosting(hosting());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    const RenderedChannels out = renderer.render(4 * block);

    CHECK(silent(out[1]));
    CHECK_FALSE(silent(out[0]));
    const auto problems = problems_of(session.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::missing_plugin);
    CHECK(problems[0].subject == static_cast<std::uint32_t>(device));
}

TEST_CASE("A Sandbox that misses its deadline never stalls the audio thread",
          "[engine][PLG-11][PLG-12][RT-1][test_plugins][TEST-5]")
{
    const tp::ScopedLog log;
    Session session;
    const TrackId with_effect = session.add_track();
    const TrackId without = session.add_track();
    session.project.set_track_pan(with_effect, 1.0);
    session.project.set_track_pan(without, -1.0);
    (void)session.project.add_plugin_effect(with_effect, recorder_effect());
    session.engine.set_plugin_hosting(hosting());
    OfflineRenderer renderer(session.engine, stereo);
    session.engine.update(session.project);
    session.launch_all();
    const RenderedChannels before = renderer.render(2 * block);
    CHECK_FALSE(silent(before[1]));

    // A short wait from now on; then the Sandbox dies.
    session.engine.set_plugin_hosting(hosting(30ms));
    kill_process(sandbox_process(log.path()));

    const auto start = std::chrono::steady_clock::now();
    const RenderedChannels late = renderer.render(block);
    CHECK(std::chrono::steady_clock::now() - start < 2s);
    // The track whose effect is lost plays silence; the other plays on.
    CHECK(silent(late[1]));
    CHECK_FALSE(silent(late[0]));
    const auto problems = problems_of(session.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::sandbox_late);

    // It is not waited for again: many blocks take no time at all.
    const auto then = std::chrono::steady_clock::now();
    const RenderedChannels after = renderer.render(4 * block);
    CHECK(std::chrono::steady_clock::now() - then < 1s);
    CHECK(silent(after[1]));
    CHECK_FALSE(silent(after[0]));
    // Reported once, not once a block.
    CHECK(problems_of(session.engine).empty());
}
