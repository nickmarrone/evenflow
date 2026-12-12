// SPDX-License-Identifier: AGPL-3.0-or-later

// Plugins load off the audio thread and off the UI thread (PLG-13), and
// inserting, removing, reordering or switching off a device never interrupts
// audio (TRK-2); a switched-off device passes its input through unchanged, is
// given no block and stays loaded (TRK-3). The test plugins are the recorder
// effect and instrument; a slow load is the recorder's load delay
// (tests/test_plugins/common/recorder_log.hpp).

#include "../engine/wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

constexpr std::uint32_t block = 512;

// Sets an environment variable for the plugins the Sandbox starts, and clears
// it again.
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

PluginInfo test_plugin(tp::Kind kind)
{
    const tp::PluginSpec spec = tp::spec_for(kind);
    PluginInfo info;
    info.format = PluginFormat::clap;
    info.file = tp::plugin_bundle(tp::Format::clap, spec.slug);
    info.id = std::string{spec.clap_id};
    info.name = std::string{spec.name};
    info.features = {spec.takes_audio_input ? "audio-effect" : "instrument"};
    return info;
}
PluginInfo recorder_effect() { return test_plugin(tp::Kind::recorder_effect); }
PluginInfo recorder_instrument() { return test_plugin(tp::Kind::recorder_instrument); }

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

// A Project with Audio Tracks that each play the same clip, and an engine run
// block by block on this thread, as a device would run it.
struct Rig {
    tp::ScopedLog log; // before the Sandbox starts
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;
    std::vector<std::vector<float>> storage{2, std::vector<float>(block)};
    std::vector<float*> outputs{storage[0].data(), storage[1].data()};
    std::vector<float> left;
    std::vector<float> right;
    std::size_t blocks = 0;

    explicit Rig(std::size_t tracks_wanted = 1, std::vector<PluginInfo> installed = {})
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto file = sources.write("clip.wav", float_wav_file(48000, test_clip(900 * block)));
        for (std::size_t n = 0; n < tracks_wanted; ++n) {
            tracks.push_back(project.add_audio_track("track " + std::to_string(n)));
            clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
        }
        if (installed.empty()) {
            installed = {recorder_effect(), recorder_instrument()};
        }
        engine.set_plugin_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                .plugins = std::move(installed),
                                                .wait = 10s});
        engine.prepare(AudioFormat{.sample_rate = 48000.0,
                                   .max_block_frames = block,
                                   .output_channels = 2});
    }
    ~Rig() { engine.release(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void update() { engine.update(project); }
    void launch_all()
    {
        for (std::size_t n = 0; n < tracks.size(); ++n) {
            REQUIRE(engine.launch_clip(tracks[n], clips[n]));
        }
    }
    void run_block()
    {
        engine.process(AudioBlock{.inputs = {}, .outputs = outputs, .frames = block});
        left.insert(left.end(), storage[0].begin(), storage[0].end());
        right.insert(right.end(), storage[1].begin(), storage[1].end());
        ++blocks;
    }
    void run(std::size_t count)
    {
        for (std::size_t n = 0; n < count; ++n) {
            run_block();
        }
    }
    // Blocks as a device would run them, one every millisecond, with the UI's
    // timer handing the engine what finished loading, until nothing loads.
    // Returns how many blocks it ran; at most `limit`.
    std::size_t run_while_loading(std::size_t limit = 600)
    {
        std::size_t ran = 0;
        while (!engine.loading_plugins().empty() && ran < limit) {
            run_block();
            ++ran;
            (void)engine.poll_plugin_loads();
            std::this_thread::sleep_for(1ms);
        }
        return ran;
    }
    [[nodiscard]] std::vector<Problem> problems()
    {
        std::vector<Problem> result;
        while (const auto problem = engine.pop_problem()) {
            result.push_back(*problem);
        }
        return result;
    }
    // The `process` lines of the plugin instances, in the order they were
    // written; `instance` is the order the Sandbox made them in.
    [[nodiscard]] std::vector<std::int64_t> processed() const
    {
        std::vector<std::int64_t> instances;
        for (const tp::LoggedEvent& event :
             tp::events_of_kind(tp::read_recorder_log(log.path()), "process")) {
            instances.push_back(event.integer("instance"));
        }
        return instances;
    }
    [[nodiscard]] std::size_t count(const std::string& kind) const
    {
        return tp::events_of_kind(tp::read_recorder_log(log.path()), kind).size();
    }
};

bool same_bits(const std::vector<float>& a, const std::vector<float>& b, std::size_t from,
               std::size_t to)
{
    return a.size() >= to && b.size() >= to
           && std::memcmp(a.data() + from, b.data() + from, (to - from) * sizeof(float)) == 0;
}

bool silent(const std::vector<float>& samples, std::size_t from, std::size_t to)
{
    return std::all_of(samples.begin() + static_cast<std::ptrdiff_t>(from),
                       samples.begin() + static_cast<std::ptrdiff_t>(to),
                       [](float s) { return s == 0.0f; });
}

} // namespace

TEST_CASE("Inserting a slow-loading plugin into a playing chain interrupts nothing",
          "[engine][PLG-13][RT-2][TRK-2][test_plugins][TEST-5]")
{
    const ScopedEnvironment delay(tp::load_delay_env, "400");
    const ScopedEnvironment process_lines(tp::recorder_log_process_env, "1");

    // Two tracks, each with an effect; the first gets another while it plays.
    std::vector<float> played_left;
    std::vector<float> played_right;
    std::size_t blocks_while_loading = 0;
    {
        Rig rig(2);
        (void)rig.project.add_plugin_effect(rig.tracks[0], recorder_effect());
        (void)rig.project.add_plugin_effect(rig.tracks[1], recorder_effect());
        rig.update();
        REQUIRE(rig.engine.wait_for_plugin_loads(10s));
        rig.launch_all();
        rig.run(20);

        const DeviceId inserted =
            rig.project.add_plugin_effect(rig.tracks[0], recorder_effect());
        rig.update();
        // update() came back before the load was done: nothing, here or on the
        // audio thread, waited for it.
        CHECK_FALSE(rig.engine.poll_plugin_loads());
        // Another edit while it loads compiles again: still loading, not missing,
        // so its place still passes the sound through.
        (void)rig.project.add_audio_track("idle");
        rig.update();
        CHECK(rig.engine.loading_plugins() == std::vector<DeviceId>{inserted});
        CHECK(rig.engine.missing_plugins().empty());
        CHECK(rig.engine.plugin_parameters(inserted).empty());

        // Audio goes on, block after block, while the Sandbox loads it.
        blocks_while_loading = rig.run_while_loading();
        REQUIRE(rig.engine.loading_plugins().empty());
        rig.run(30);
        CHECK(rig.engine.missing_plugins().empty());
        CHECK_FALSE(rig.engine.plugin_parameters(inserted).empty());

        CHECK(rig.problems().empty()); // no late Sandbox, no missing plugin
        // Three instances, none loaded or activated twice, none unloaded.
        CHECK(rig.count("open") == 3);
        CHECK(rig.count("activate") == 3);
        CHECK(rig.count("close") == 0);
        // The new one ran, but only after the load: the others ran every block.
        const std::vector<std::int64_t> ran = rig.processed();
        CHECK(std::ranges::count(ran, 2) == 30);
        CHECK(std::ranges::count(ran, 0) == static_cast<std::ptrdiff_t>(rig.blocks));
        played_left = rig.left;
        played_right = rig.right;
    }
    CHECK(blocks_while_loading >= 10);

    // The same session, never edited, plays the same samples: while it loads
    // the new device passes its input through, and once ready it passes it
    // through at 0 dB, so every sample is the same.
    Rig reference(2);
    (void)reference.project.add_plugin_effect(reference.tracks[0], recorder_effect());
    (void)reference.project.add_plugin_effect(reference.tracks[1], recorder_effect());
    reference.update();
    REQUIRE(reference.engine.wait_for_plugin_loads(10s));
    reference.launch_all();
    reference.run(played_left.size() / block);
    REQUIRE(reference.left.size() == played_left.size());
    CHECK(same_bits(played_left, reference.left, 0, played_left.size()));
    CHECK(same_bits(played_right, reference.right, 0, played_right.size()));
    CHECK_FALSE(silent(played_left, 0, played_left.size()));
}

TEST_CASE("A plugin that will not load is loading, then missing; one not installed is missing at once",
          "[engine][PLG-13][PLG-50][test_plugins]")
{
    Rig rig(1);
    // The scan found a plugin of this id in the file, but the file has no such one.
    PluginInfo broken = recorder_effect();
    broken.id = "org.example.broken";
    PluginInfo uninstalled = recorder_effect();
    uninstalled.id = "org.example.not-installed";
    rig.engine.set_plugin_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                .plugins = {recorder_effect(), broken},
                                                .wait = 10s});
    const DeviceId failing = rig.project.add_plugin_effect(rig.tracks[0], broken);
    const DeviceId absent = rig.project.add_plugin_effect(rig.tracks[0], uninstalled);
    rig.update();
    CHECK(rig.engine.missing_plugins() == std::vector<DeviceId>{absent});

    REQUIRE(rig.engine.wait_for_plugin_loads(10s));
    CHECK(rig.engine.loading_plugins().empty());
    CHECK(rig.engine.missing_plugins() == std::vector<DeviceId>{failing, absent});
    rig.launch_all();
    rig.run(2);
    // Each is posted as missing once (PLG-50), and the track plays silence.
    std::size_t reported = 0;
    for (const Problem& problem : rig.problems()) {
        reported += problem.kind == ProblemKind::missing_plugin ? 1 : 0;
    }
    CHECK(reported == 2);
    CHECK(silent(rig.left, 0, rig.left.size()));
}

TEST_CASE("A switched-off effect passes its input through bit-exactly, gets no block, and stays loaded",
          "[engine][TRK-3][TRK-2][test_plugins][TEST-5]")
{
    const ScopedEnvironment process_lines(tp::recorder_log_process_env, "1");
    constexpr std::size_t segment = 10;

    // What the track plays without the plugin, and through it at -12 dB.
    Rig dry(1);
    dry.update();
    dry.launch_all();
    dry.run(3 * segment);

    Rig wet(1);
    {
        const DeviceId device = wet.project.add_plugin_effect(wet.tracks[0], recorder_effect());
        wet.engine.set_plugin_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                    .plugins = {recorder_effect()},
                                                    .wait = 10s,
                                                    .loading = PluginLoading::blocking});
        wet.update();
        REQUIRE(wet.engine.set_plugin_parameter(device, tp::param_gain, -12.0));
        wet.launch_all();
        wet.run(3 * segment);
    }
    REQUIRE_FALSE(same_bits(dry.left, wet.left, 0, 3 * segment * block));

    Rig rig(1);
    const DeviceId device = rig.project.add_plugin_effect(rig.tracks[0], recorder_effect());
    rig.engine.set_plugin_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                .plugins = {recorder_effect()},
                                                .wait = 10s,
                                                .loading = PluginLoading::blocking});
    rig.update();
    REQUIRE(rig.engine.set_plugin_parameter(device, tp::param_gain, -12.0));
    rig.launch_all();
    rig.run(segment); // on
    CHECK(std::ranges::count(rig.processed(), 0) == static_cast<std::ptrdiff_t>(segment));

    rig.project.set_plugin_enabled(rig.tracks[0], device, false);
    rig.update();
    rig.run(segment); // off
    // No block went to it while it was off, and it is still loaded.
    CHECK(std::ranges::count(rig.processed(), 0) == static_cast<std::ptrdiff_t>(segment));
    CHECK(rig.count("open") == 1);
    CHECK(rig.count("close") == 0);
    CHECK(rig.engine.missing_plugins().empty());
    CHECK_FALSE(rig.engine.plugin_parameters(device).empty()); // still answers

    rig.project.set_plugin_enabled(rig.tracks[0], device, true);
    rig.update();
    rig.run(segment); // on again, without loading or activating again
    CHECK(std::ranges::count(rig.processed(), 0) == static_cast<std::ptrdiff_t>(2 * segment));
    CHECK(rig.count("open") == 1);
    CHECK(rig.count("activate") == 1);

    // On: what the plugin makes. Off: the track's own audio, to the bit. On
    // again: what the plugin makes, with the setting it still holds.
    const std::size_t a = segment * block;
    CHECK(same_bits(rig.left, wet.left, 0, a));
    CHECK(same_bits(rig.left, dry.left, a, 2 * a));
    CHECK(same_bits(rig.right, dry.right, a, 2 * a));
    CHECK(same_bits(rig.left, wet.left, 2 * a, 3 * a));
    CHECK(same_bits(rig.right, wet.right, 2 * a, 3 * a));
    CHECK(rig.problems().empty());
}

TEST_CASE("A switched-off Instrument plays nothing and is not given notes or blocks, and stays loaded",
          "[engine][TRK-3][test_plugins][TEST-5]")
{
    const ScopedEnvironment process_lines(tp::recorder_log_process_env, "1");
    constexpr std::size_t segment = 10;

    Rig rig(0);
    const TrackId midi = rig.project.add_midi_track("Notes");
    const DeviceId instrument = rig.project.set_instrument(midi, recorder_instrument());
    (void)rig.project.create_midi_clip(midi, 0);
    rig.project.add_midi_note(midi, 0, MidiNote{.pitch = 69,
                                                .start = 0,
                                                .length = 64 * ticks_per_quarter_note,
                                                .velocity = 100});
    const ClipId clip = rig.project.track(midi).slots.at(0).midi_clip->id;
    rig.engine.set_plugin_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                .plugins = {recorder_instrument()},
                                                .wait = 10s,
                                                .loading = PluginLoading::blocking});
    rig.update();
    REQUIRE(rig.engine.launch_clip(midi, clip));
    rig.run(segment);
    const std::size_t a = segment * block;
    REQUIRE_FALSE(silent(rig.left, 0, a));

    rig.project.set_plugin_enabled(midi, instrument, false);
    rig.update();
    rig.run(segment);
    // Silence: it has no audio input to pass through. And no CPU: no block.
    CHECK(silent(rig.left, a, 2 * a));
    CHECK(silent(rig.right, a, 2 * a));
    CHECK(std::ranges::count(rig.processed(), 0) == static_cast<std::ptrdiff_t>(segment));
    CHECK(rig.count("close") == 0);

    rig.project.set_plugin_enabled(midi, instrument, true);
    rig.update();
    rig.run(segment);
    CHECK_FALSE(silent(rig.left, 2 * a, 3 * a));
    CHECK(rig.count("open") == 1);
    CHECK(rig.count("activate") == 1);
    CHECK(rig.problems().empty());
}

TEST_CASE("Notes for a switched-off Instrument go to no other device",
          "[engine][TRK-3][test_plugins][TEST-5]")
{
    Rig rig(0);
    const TrackId midi = rig.project.add_midi_track("Notes");
    const DeviceId instrument = rig.project.set_instrument(midi, recorder_instrument());
    (void)rig.project.add_plugin_effect(midi, recorder_effect());
    rig.project.set_plugin_enabled(midi, instrument, false);
    (void)rig.project.create_midi_clip(midi, 0);
    rig.project.add_midi_note(midi, 0, MidiNote{.pitch = 69,
                                                .start = 0,
                                                .length = ticks_per_quarter_note / 16,
                                                .velocity = 100});
    const ClipId clip = rig.project.track(midi).slots.at(0).midi_clip->id;
    rig.engine.set_plugin_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                .plugins = {recorder_instrument(), recorder_effect()},
                                                .wait = 10s,
                                                .loading = PluginLoading::blocking});
    rig.update();
    REQUIRE(rig.engine.launch_clip(midi, clip));
    rig.run(10);

    // The effect after it runs, on silence, but the notes were the Instrument's.
    CHECK(silent(rig.left, 0, rig.left.size()));
    CHECK(rig.count("note_on") == 0);
    CHECK(rig.count("note_off") == 0);
    CHECK(rig.problems().empty());
}

TEST_CASE("Inserting, reordering, switching off and removing devices keep the audio of the rest bit-exact",
          "[engine][TRK-2][TRK-3][PLG-13][RT-2][test_plugins][TEST-5]")
{
    const ScopedEnvironment delay(tp::load_delay_env, "120");
    const ScopedEnvironment process_lines(tp::recorder_log_process_env, "1");
    constexpr std::size_t step = 6;

    Rig rig(2);
    const DeviceId first = rig.project.add_plugin_effect(rig.tracks[0], recorder_effect());
    (void)rig.project.add_plugin_effect(rig.tracks[1], recorder_effect());
    rig.update();
    REQUIRE(rig.engine.wait_for_plugin_loads(10s));
    rig.launch_all();
    rig.run(step);

    // Insert: the new device passes the audio through while it loads.
    const DeviceId second = rig.project.add_plugin_effect(rig.tracks[0], recorder_effect());
    rig.update();
    CHECK(rig.run_while_loading() > 0);
    rig.run(step);

    // Reorder: the new device now runs first, and the instances are the same.
    rig.project.move_plugin_effect(rig.tracks[0], second, 0);
    rig.update();
    const std::size_t seen = rig.processed().size();
    rig.run(1);
    {
        const std::vector<std::int64_t> ran = rig.processed();
        // In that block, the chain of the first track ran in its new order.
        std::vector<std::int64_t> chain;
        for (std::size_t n = seen; n < ran.size(); ++n) {
            if (ran[n] == 0 || ran[n] == 2) {
                chain.push_back(ran[n]);
            }
        }
        CHECK(chain == std::vector<std::int64_t>{2, 0});
    }
    rig.run(step);

    // Switch off, on, then remove.
    rig.project.set_plugin_enabled(rig.tracks[0], first, false);
    rig.update();
    rig.run(step);
    rig.project.set_plugin_enabled(rig.tracks[0], first, true);
    rig.update();
    rig.run(step);
    rig.project.remove_plugin_effect(rig.tracks[0], second);
    rig.update();
    rig.run(step);
    rig.engine.reclaim();
    CHECK(rig.problems().empty());
    CHECK(rig.count("open") == 3);

    // Every device passes the audio at 0 dB, so each edit leaves every sample
    // of both tracks as the unedited session plays it.
    Rig reference(2);
    (void)reference.project.add_plugin_effect(reference.tracks[0], recorder_effect());
    (void)reference.project.add_plugin_effect(reference.tracks[1], recorder_effect());
    reference.update();
    REQUIRE(reference.engine.wait_for_plugin_loads(10s));
    reference.launch_all();
    reference.run(rig.blocks);
    CHECK(same_bits(rig.left, reference.left, 0, rig.left.size()));
    CHECK(same_bits(rig.right, reference.right, 0, rig.right.size()));
    CHECK_FALSE(silent(rig.left, 0, rig.left.size()));
}
