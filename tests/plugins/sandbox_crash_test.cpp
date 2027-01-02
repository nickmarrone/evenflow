// SPDX-License-Identifier: AGPL-3.0-or-later

// A Sandbox that crashes or stops answering, and reloading its plugins (PLG-12):
// they are silent and listed as crashed, the rest plays on, and a reload gives
// them a fresh Sandbox and their state back. The Sandbox is the real program and
// the plugins the repo's own, one of which crashes when told to (TEST-5).

#include "../engine/wav_writer.hpp"
#include "../support/samples.hpp"
#include "../support/wait.hpp"
#include "playback_support.hpp"
#include "plugin_state_support.hpp"
#include "process_support.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::TempFolder;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::kill_process;
using evenflow::test::problems_of;
using evenflow::test::recorder_effect;
using evenflow::test::same_bits;
using evenflow::test::silent;
using evenflow::test::test_clip;
using evenflow::test::plugin_state::gain_of;
using evenflow::test::plugin_state::write_state_file;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

PluginHosting hosting(SandboxMode mode, std::chrono::nanoseconds wait = 10s,
                      PluginLoading loading = PluginLoading::blocking)
{
    return PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                         .plugins = {found_plugin(tp::Kind::recorder_effect),
                                     found_plugin(tp::Kind::latent_effect),
                                     found_plugin(tp::Kind::crash)},
                         .wait = wait,
                         .loading = loading,
                         .sandbox_mode = mode};
}

// Two Audio Tracks playing a clip of `seconds` once, hard left and hard right, and a MIDI
// Track; launches take effect at once.
struct Rig {
    tp::ScopedLog log; // before the Sandboxes start
    TempFolder files;
    Project project{files.path() / "Project", 1};
    Engine engine;
    TrackId left;
    TrackId right;
    TrackId notes;
    std::vector<std::pair<TrackId, ClipId>> clips;
    OfflineRenderer renderer;

    explicit Rig(PluginHosting hosted, std::size_t seconds = 1)
        : left(project.add_audio_track("Left")), right(project.add_audio_track("Right")),
          notes(project.add_midi_track("Notes")), renderer(hosting_with(std::move(hosted)), stereo)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto file = files.write("clip.wav", float_wav_file(48000, test_clip(seconds * 48000)));
        for (const TrackId track : {left, right}) {
            clips.emplace_back(track, project.import_audio_clip(track, 0, file).id);
        }
        project.set_track_pan(left, -1.0);
        project.set_track_pan(right, 1.0);
        engine.plugins().set_state_folders({files.path() / "Project" / "state"});
    }

    DeviceId add_effect(TrackId track, tp::Kind kind)
    {
        return project.add_plugin_effect(track, found_plugin(kind));
    }

    void play()
    {
        engine.update(project);
        for (const auto& [track, clip] : clips) {
            REQUIRE(engine.launch_clip(track, clip));
        }
    }

    RenderedChannels render(std::size_t frames) { return renderer.render(frames); }

    // Renders until a block is late, then takes it in: the crash is listed.
    void notice_crash()
    {
        (void)render(2 * block);
        REQUIRE(take_in_crash());
    }

    // The system may take a moment to end a process that crashed.
    bool take_in_crash()
    {
        const auto give_up = std::chrono::steady_clock::now() + 10s;
        while (!engine.poll_plugins()) {
            if (std::chrono::steady_clock::now() > give_up) {
                return false;
            }
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }

    // The process the last instance of the plugin opened in.
    [[nodiscard]] std::int64_t process_of(tp::Kind kind) const
    {
        std::int64_t process = 0;
        for (const tp::LoggedEvent& event :
             tp::events_of_kind(tp::read_recorder_log(log.path()), "open")) {
            if (event.text("plugin") == tp::spec_for(kind).clap_id) {
                process = event.integer("pid");
            }
        }
        REQUIRE(process != 0);
        return process;
    }

    // Writes the plugin's state where the Project keeps it, as a Save does.
    void save_state(DeviceId device)
    {
        const auto state = engine.plugins().state(device).state;
        REQUIRE(state);
        write_state_file(files.path() / "Project", device, *state);
    }

private:
    Engine& hosting_with(PluginHosting hosted)
    {
        engine.plugins().set_hosting(std::move(hosted));
        engine.transport().set_tempo(Tempo::from_hundredths_of_bpm(12'000));
        return engine;
    }
};

} // namespace

TEST_CASE("A plugin that crashes during playback goes silent, and a reload restores its state",
          "[engine][PLG-12][PRJ-13][TEST-5][test_plugins][acceptance][scenario-8]")
{
    constexpr std::size_t crash_frames = 6 * block;
    constexpr std::size_t after = 4 * block;
    Rig dry(hosting(SandboxMode::each_alone));
    dry.play();
    const RenderedChannels expected = dry.render(crash_frames + 2 * after);

    Rig rig(hosting(SandboxMode::each_alone, 250ms));
    const DeviceId effect = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    const DeviceId crash =
        rig.project.set_instrument(rig.notes, found_plugin(tp::Kind::crash));
    const ClipId clip = rig.project.create_midi_clip(rig.notes, 0).id;
    rig.project.add_midi_note(rig.project.clip_at(rig.notes, 0),
                              MidiNote{.pitch = static_cast<std::uint8_t>(tp::crash_note_key),
                                       .start = ticks_per_quarter_note / 16,
                                       .length = ticks_per_quarter_note,
                                       .velocity = 100});
    rig.play();
    REQUIRE(rig.engine.plugins().set_parameter(crash, tp::param_gain, -9.0));
    RenderedChannels played = rig.render(block);
    rig.save_state(crash);
    CHECK(rig.engine.plugins().crashed().empty());

    const auto play_on = [&](std::size_t frames) {
        const RenderedChannels more = rig.render(frames);
        for (std::size_t c = 0; c < played.size(); ++c) {
            played[c].insert(played[c].end(), more[c].begin(), more[c].end());
        }
    };
    REQUIRE(rig.engine.launch_clip(rig.notes, clip));
    play_on(crash_frames - block);
    REQUIRE(tp::events_of_kind(tp::read_recorder_log(rig.log.path()), "crash").size() == 1);

    // Shown as crashed, not as missing or loading.
    REQUIRE(rig.take_in_crash());
    CHECK(rig.engine.plugins().crashed() == std::vector{crash});
    CHECK(rig.engine.plugins().missing().empty());
    CHECK(rig.engine.plugins().loading_devices().empty());
    CHECK_FALSE(rig.engine.plugins().state(crash).state);
    CHECK_FALSE(rig.engine.poll_plugins()); // told once
    CHECK(rig.engine.plugins().sandbox_processes().size() == 1);
    (void)rig.engine.stop_track(rig.notes);
    play_on(after);

    // Reloaded into a fresh Sandbox, with its state.
    const std::int64_t before = rig.process_of(tp::Kind::crash);
    CHECK(rig.engine.plugins().reload({{.device = crash}}));
    (void)rig.engine.poll_plugins();
    CHECK(rig.engine.plugins().crashed().empty());
    CHECK(gain_of(rig.engine, crash) == -9.0);
    CHECK(rig.process_of(tp::Kind::crash) != before);
    CHECK(gain_of(rig.engine, effect) == 0.0);
    play_on(after);

    // The other tracks never noticed: what they play is right to the bit.
    CHECK(same_bits(played[0], expected[0]));
    CHECK(same_bits(played[1], expected[1]));
    const auto problems = problems_of(rig.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::sandbox_late);
}

TEST_CASE("Every plugin of a crashed Sandbox is crashed, and each is reloaded on its own",
          "[engine][PLG-10][PLG-12][TEST-5][test_plugins]")
{
    Rig rig(hosting(SandboxMode::shared, 250ms));
    const DeviceId one = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    const DeviceId two = rig.add_effect(rig.right, tp::Kind::recorder_effect);
    rig.play();
    const std::int64_t first = rig.process_of(tp::Kind::recorder_effect);
    kill_process(first);
    rig.notice_crash();
    CHECK(rig.engine.plugins().crashed() == std::vector{one, two});
    CHECK(rig.engine.plugins().sandbox_processes().empty());

    // An edit, or other settings, do not bring them back by themselves.
    rig.engine.update(rig.project);
    rig.engine.plugins().set_hosting(hosting(SandboxMode::shared));
    CHECK(rig.engine.plugins().crashed() == std::vector{one, two});

    CHECK(rig.engine.plugins().reload({{.device = one}}));
    (void)rig.engine.poll_plugins();
    CHECK(rig.engine.plugins().crashed() == std::vector{two});
    RenderedChannels played = rig.render(4 * block);
    CHECK_FALSE(silent(played[0]));
    CHECK(silent(played[1]));
    CHECK(rig.engine.plugins().reload({{.device = two}}));
    (void)rig.engine.poll_plugins();
    CHECK(rig.engine.plugins().crashed().empty());
    played = rig.render(4 * block);
    CHECK_FALSE(silent(played[0]));
    CHECK_FALSE(silent(played[1]));
    // They share one again.
    CHECK(rig.engine.plugins().sandbox_processes().size() == 1);

    // Nothing is reloaded that has not crashed.
    CHECK_FALSE(rig.engine.plugins().reload({{.device = one}, {.device = DeviceId{9999}}}));
}

TEST_CASE("Of plugins that play side by side only the one that crashes is named",
          "[engine][PLG-11][PLG-12][TEST-5][test_plugins]")
{
    const double mode = GENERATE(0.0, 1.0); // it gives up, or writes where it may not
    Rig rig(hosting(SandboxMode::shared, 250ms));
    std::vector<DeviceId> instruments;
    std::vector<std::pair<TrackId, ClipId>> clips;
    for (std::size_t n = 0; n < 6; ++n) {
        const TrackId track = n == 0 ? rig.notes : rig.project.add_midi_track("More");
        instruments.push_back(rig.project.set_instrument(track, found_plugin(tp::Kind::crash)));
        const ClipId clip = rig.project.create_midi_clip(track, 0).id;
        // Many voices, so that the others are still at it when one crashes.
        for (std::uint8_t pitch = 20; pitch < 100; ++pitch) {
            rig.project.add_midi_note(clip, MidiNote{.pitch = pitch,
                                                     .start = 0,
                                                     .length = ticks_per_quarter_note,
                                                     .velocity = 100});
        }
        if (n == 3) {
            rig.project.add_midi_note(
                clip, MidiNote{.pitch = static_cast<std::uint8_t>(tp::crash_note_key),
                               .start = ticks_per_quarter_note / 8,
                               .length = ticks_per_quarter_note / 8,
                               .velocity = 100});
        }
        clips.emplace_back(track, clip);
    }
    rig.play();
    REQUIRE(rig.engine.plugins().sandbox_processes().size() == 1);
    REQUIRE(rig.engine.plugins().set_parameter(instruments[3], tp::param_crash_mode, mode));
    (void)rig.render(block);
    CHECK(rig.engine.plugins().running_now().empty());
    for (const auto& [track, clip] : clips) {
        REQUIRE(rig.engine.launch_clip(track, clip));
    }
    (void)rig.render(12 * block);
    REQUIRE(tp::events_of_kind(tp::read_recorder_log(rig.log.path()), "crash").size() == 1);
    // It has written that it is about to crash. Until it has, the others may be at it too.
    (void)evenflow::test::wait_until(
        [&] { return rig.engine.plugins().running_now() == std::vector{instruments[3]}; });
    CHECK(rig.engine.plugins().running_now() == std::vector{instruments[3]});
    REQUIRE(rig.take_in_crash());
    CHECK(rig.engine.plugins().crashed().size() == instruments.size());
}

TEST_CASE("A reload and another hosting take effect at the engine's next poll",
          "[engine][PLG-12][PLG-13][test_plugins]")
{
    Rig rig(hosting(SandboxMode::shared));
    const DeviceId effect = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    rig.play();
    CHECK_FALSE(rig.engine.poll_plugins());

    kill_process(rig.process_of(tp::Kind::recorder_effect));
    rig.notice_crash();
    REQUIRE(rig.engine.plugins().crashed() == std::vector{effect});

    CHECK(rig.engine.plugins().reload({{.device = effect}}));
    CHECK(rig.engine.plugins().crashed() == std::vector{effect});
    CHECK(silent(rig.render(block)[0]));
    CHECK(rig.engine.poll_plugins());
    CHECK(rig.engine.plugins().crashed().empty());
    CHECK_FALSE(silent(rig.render(4 * block)[0]));
    CHECK_FALSE(rig.engine.poll_plugins()); // once

    // What plays stays when the plugin is no longer found, and a new device is missing.
    rig.engine.plugins().set_hosting(
        PluginHosting{.sandbox = EVENFLOW_SANDBOX, .plugins = {}, .wait = 10s,
                      .loading = PluginLoading::blocking});
    const DeviceId absent = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    rig.engine.update(rig.project);
    CHECK_FALSE(rig.engine.poll_plugins()); // the update took the hosting in too
    CHECK(rig.engine.plugins().missing() == std::vector{absent});
    rig.engine.plugins().set_hosting(hosting(SandboxMode::shared));
    CHECK(rig.engine.plugins().missing() == std::vector{absent});
    CHECK(rig.engine.poll_plugins());
    CHECK(rig.engine.plugins().missing().empty());
}

TEST_CASE("A plugin's state is given, or there is none, or it could not be read",
          "[engine][PRJ-13][test_plugins]")
{
    Rig rig(hosting(SandboxMode::shared));
    const DeviceId effect = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    rig.play();

    const evenflow::engine::PluginStateAnswer given = rig.engine.plugins().state(effect);
    CHECK(given.state.has_value());
    CHECK_FALSE(given.unreadable);

    const evenflow::engine::PluginStateAnswer none = rig.engine.plugins().state(DeviceId{9999});
    CHECK_FALSE(none.state.has_value());
    CHECK_FALSE(none.unreadable);

    // Its Sandbox ended and nobody has noticed yet.
    kill_process(rig.process_of(tp::Kind::recorder_effect));
    const evenflow::engine::PluginStateAnswer unread = rig.engine.plugins().state(effect);
    CHECK_FALSE(unread.state.has_value());
    CHECK(unread.unreadable);
}

TEST_CASE("A reload reads the state from the folders it is given", "[engine][PLG-12][test_plugins]")
{
    Rig rig(hosting(SandboxMode::shared, 250ms));
    const DeviceId effect = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    rig.play();
    REQUIRE(rig.engine.plugins().set_parameter(effect, tp::param_gain, -9.0));
    (void)rig.render(block);
    rig.save_state(effect);
    REQUIRE(rig.engine.plugins().set_parameter(effect, tp::param_gain, -3.0));
    (void)rig.render(block);
    const auto later = rig.engine.plugins().state(effect).state;
    REQUIRE(later);
    const auto copy = rig.files.path() / "copy";
    write_state_file(copy, effect, *later, false);

    const auto crash_and_reload = [&](std::vector<std::filesystem::path> folders) {
        kill_process(rig.process_of(tp::Kind::recorder_effect));
        rig.notice_crash();
        REQUIRE(rig.engine.plugins().reload({{.device = effect, .state_folders = std::move(folders)}}));
        (void)rig.engine.poll_plugins();
        return gain_of(rig.engine, effect);
    };
    CHECK(crash_and_reload({copy}) == -3.0);
    // Only for that reload: the next one is as the Project says again.
    CHECK(crash_and_reload({}) == -9.0);
}

TEST_CASE("A crashed plugin keeps its latency, so that the other tracks do not move",
          "[engine][PLG-12][LAT-2][test_plugins]")
{
    // The same twice, but for the crash.
    std::vector<RenderedChannels> after;
    for (const bool crash : {false, true}) {
        CAPTURE(crash);
        Rig rig(hosting(SandboxMode::each_alone, 250ms));
        const DeviceId latent = rig.add_effect(rig.left, tp::Kind::latent_effect);
        rig.play();
        REQUIRE(rig.engine.plugins().set_parameter(latent, tp::param_latency, 100.0));
        (void)rig.render(2 * block);
        (void)rig.engine.poll_plugins(); // compensates for it
        (void)rig.render(4 * block);
        if (crash) {
            kill_process(rig.process_of(tp::Kind::latent_effect));
            rig.notice_crash();
            CHECK(rig.engine.plugins().crashed() == std::vector{latent});
        } else {
            (void)rig.render(2 * block);
        }
        after.push_back(rig.render(8 * block));
    }
    CHECK_FALSE(silent(after[0][0]));
    CHECK(silent(after[1][0]));
    CHECK_FALSE(silent(after[0][1]));
    CHECK(same_bits(after[0][1], after[1][1]));
}

TEST_CASE("A Sandbox that ends while it loads a plugin leaves that one crashed too",
          "[engine][PLG-12][PLG-13][test_plugins]")
{
    struct SlowLoads {
        SlowLoads() { tp::set_environment(tp::load_delay_env, "500"); }
        ~SlowLoads() { tp::clear_environment(tp::load_delay_env); }
    };
    const SlowLoads slow;
    Rig rig(hosting(SandboxMode::shared));
    const DeviceId loaded = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    rig.engine.update(rig.project);
    const auto processes = rig.engine.plugins().sandbox_processes();
    REQUIRE(processes.size() == 1);

    rig.engine.plugins().set_hosting(hosting(SandboxMode::shared, 10s, PluginLoading::background));
    const DeviceId loading = rig.add_effect(rig.right, tp::Kind::recorder_effect);
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.plugins().loading_devices() == std::vector{loading});
    std::this_thread::sleep_for(50ms);
    kill_process(processes.front());
    REQUIRE(rig.engine.wait_for_plugin_loads(30s));
    CHECK(rig.engine.plugins().crashed() == std::vector{loaded, loading});
    CHECK(rig.engine.plugins().missing().empty());

    rig.engine.plugins().set_hosting(hosting(SandboxMode::shared));
    CHECK(rig.engine.plugins().reload({{.device = loaded}, {.device = loading}}));
    (void)rig.engine.poll_plugins();
    CHECK(rig.engine.plugins().crashed().empty());
    CHECK(gain_of(rig.engine, loading) == 0.0);
}

TEST_CASE("A crashed plugin reloads in the background while the rest plays",
          "[engine][PLG-12][PLG-13][test_plugins]")
{
    Rig rig(hosting(SandboxMode::shared, 250ms));
    const DeviceId effect = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    rig.play();
    kill_process(rig.process_of(tp::Kind::recorder_effect));
    rig.notice_crash();
    rig.engine.plugins().set_hosting(hosting(SandboxMode::shared, 10s, PluginLoading::background));
    REQUIRE(rig.engine.plugins().reload({{.device = effect}}));
    (void)rig.engine.poll_plugins();
    CHECK(rig.engine.plugins().loading_devices() == std::vector{effect});
    CHECK(rig.engine.plugins().crashed().empty());
    CHECK_FALSE(silent(rig.render(block)[1]));
    const auto give_up = std::chrono::steady_clock::now() + 30s;
    while (!rig.engine.plugins().loading_devices().empty() && std::chrono::steady_clock::now() < give_up) {
        (void)rig.engine.poll_plugins();
        std::this_thread::sleep_for(5ms);
    }
    CHECK(rig.engine.plugins().loading_devices().empty());
    CHECK_FALSE(silent(rig.render(4 * block)[0]));
}

TEST_CASE("A crashed plugin that leaves the Project is forgotten", "[engine][PLG-12][test_plugins]")
{
    Rig rig(hosting(SandboxMode::shared, 250ms));
    const DeviceId effect = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    rig.play();
    kill_process(rig.process_of(tp::Kind::recorder_effect));
    rig.notice_crash();
    rig.project.remove_device(rig.left, effect);
    rig.engine.update(rig.project);
    CHECK(rig.engine.plugins().crashed().empty());
    CHECK_FALSE(silent(rig.render(4 * block)[0]));
}

TEST_CASE("Only a Sandbox late for much longer than on time has failed", "[engine][PLG-12]")
{
    Sandbox sandbox(SandboxOptions{.executable = EVENFLOW_SANDBOX});
    constexpr double second = 1.0;
    for (int n = 0; n < 4; ++n) {
        sandbox.count_block(true, second);
    }
    CHECK_FALSE(sandbox.failed());
    // What it is on time for counts against it, but is never saved up.
    for (int n = 0; n < 100; ++n) {
        sandbox.count_block(false, second);
    }
    for (int n = 0; n < 4; ++n) {
        sandbox.count_block(true, second);
    }
    sandbox.count_block(false, second);
    sandbox.count_block(true, second);
    CHECK_FALSE(sandbox.failed());
    sandbox.count_block(true, second);
    CHECK(sandbox.failed());
    CHECK(sandbox.running());
    // For good: what it does after that does not count.
    for (int n = 0; n < 100; ++n) {
        sandbox.count_block(false, second);
    }
    CHECK(sandbox.failed());
    sandbox.end();
    CHECK_FALSE(sandbox.running());
}

#ifndef _WIN32
TEST_CASE("A Sandbox that stops answering is ended, and its plugins are crashed",
          "[engine][PLG-12][test_plugins]")
{
    Rig rig(hosting(SandboxMode::shared, 20ms), 8);
    const DeviceId effect = rig.add_effect(rig.left, tp::Kind::recorder_effect);
    rig.play();
    evenflow::test::stop_process(rig.process_of(tp::Kind::recorder_effect));
    // Not at once: it may catch up.
    (void)rig.render(48000);
    CHECK_FALSE(rig.engine.poll_plugins());
    CHECK(rig.engine.plugins().crashed().empty());
    const RenderedChannels late = rig.render(5 * 48000);
    CHECK_FALSE(silent(late[1]));
    const auto start = std::chrono::steady_clock::now();
    CHECK(rig.engine.poll_plugins());
    CHECK(rig.engine.plugins().crashed() == std::vector{effect});
    // It is not asked to unload anything, which it would not answer.
    CHECK(std::chrono::steady_clock::now() - start < 5s);
    CHECK(rig.engine.plugins().sandbox_processes().empty());
    rig.engine.plugins().set_hosting(hosting(SandboxMode::shared));
    CHECK(rig.engine.plugins().reload({{.device = effect}}));
    (void)rig.engine.poll_plugins();
    CHECK_FALSE(silent(rig.render(4 * block)[0]));
}
#endif
