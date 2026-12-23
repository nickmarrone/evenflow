// SPDX-License-Identifier: AGPL-3.0-or-later

// A plugin's audio outputs after its first, as inputs of Audio Tracks (PLG-60,
// TEST-8): from the Sandbox, by name and only those that are wanted, and through the
// Engine, in time with each other. How the Project holds such an input is in
// tests/engine/track_input_test.cpp.

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::problems_of;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
constexpr std::size_t latency = 256; // what the latent effect reports
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

// Notes plays a long note on the plugin with three outputs; Low and High each take one
// of its further ones. All are panned to the left, so that what they play is as it was.
struct Session {
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    PluginInfo plugin;
    TrackId notes{};
    TrackId low{};
    TrackId high{};
    DeviceId device{};

    explicit Session(tp::Format format) : plugin(found_plugin(tp::Kind::several_outputs, format))
    {
        project.set_launch_quantization(LaunchQuantization::none());
        engine.plugins().set_hosting(
            PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                          .plugins = {plugin, found_plugin(tp::Kind::latent_effect)},
                          .wait = 10s,
                          .loading = PluginLoading::blocking});
        notes = project.add_midi_track("Notes");
        device = project.set_instrument(notes, plugin);
        (void)project.create_midi_clip(notes, 0);
        project.add_midi_note(project.clip_at(notes, 0),
                              MidiNote{.pitch = 60,
                                       .start = 0,
                                       .length = ticks_per_quarter_note,
                                       .velocity = 100});
        low = project.add_audio_track("Low");
        high = project.add_audio_track("High");
        for (const TrackId track : {notes, low, high}) {
            project.set_track_pan(track, -1.0);
        }
        project.set_track_input(low, notes, PluginOutput{.device = device, .number = 1});
        project.set_track_input(high, notes, PluginOutput{.device = device, .number = 2});
    }
    void make_late(TrackId track, std::size_t times)
    {
        for (std::size_t n = 0; n < times; ++n) {
            (void)project.add_plugin_effect(track, found_plugin(tp::Kind::latent_effect));
        }
    }
    void start()
    {
        engine.update(project);
        const Slot& slot = project.track(notes).slots.front();
        REQUIRE(engine.launch_clip(notes, slot.midi_clip->id));
    }
};

bool same_sound(const std::vector<float>& late, const std::vector<float>& samples,
                std::size_t frames, float gain)
{
    for (std::size_t n = 0; n < late.size(); ++n) {
        if (std::abs(late[n] - (n < frames ? 0.0f : gain * samples[n - frames])) > 2.0e-6f) {
            return false;
        }
    }
    return true;
}

float loudest(const std::vector<float>& samples)
{
    float most = 0.0f;
    for (const float sample : samples) {
        most = std::max(most, std::abs(sample));
    }
    return most;
}

float steepest(const std::vector<float>& samples)
{
    float most = 0.0f;
    for (std::size_t n = 1; n < samples.size(); ++n) {
        most = std::max(most, std::abs(samples[n] - samples[n - 1]));
    }
    return most;
}

} // namespace

TEST_CASE("A Sandbox gives a plugin's further outputs by name, where they are wanted",
          "[engine][PLG-60][PLG-24][RT-1][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(format == tp::Format::clap);
    Sandbox sandbox(SandboxOptions{.executable = EVENFLOW_SANDBOX});
    const auto load = [&](tp::Kind kind) {
        return sandbox.load(
            format == tp::Format::clap ? PluginFormat::clap : PluginFormat::vst3,
            tp::plugin_bundle(format, tp::spec_for(kind).slug), tp::plugin_id(format, kind),
            48000.0, block);
    };
    const SandboxSlot effect = load(tp::Kind::recorder_effect);
    const SandboxSlot slot = load(tp::Kind::several_outputs);
    CHECK(sandbox.outputs(effect).empty());
    CHECK(sandbox.outputs(slot) == std::vector<std::string>{"Low", "High"});

    PluginEvent note;
    note.kind = PluginEvent::Kind::note_on;
    note.key = 60;
    note.value = 1.0;
    const auto play = [&](std::uint32_t wanted) {
        REQUIRE(sandbox.begin_block(block));
        sandbox.add_to_block(slot, false);
        const std::optional<std::uint32_t> place = sandbox.want_outputs(wanted);
        if (note.kind == PluginEvent::Kind::note_on) {
            REQUIRE(sandbox.add_event(slot, note));
            note.kind = PluginEvent::Kind::param_value; // once
        }
        sandbox.submit();
        REQUIRE(sandbox.wait(10s));
        REQUIRE(place);
        return *place;
    };
    const auto is_share = [&](std::uint32_t place, std::size_t channel, std::size_t of,
                              float share) {
        const float* const first = sandbox.output(slot, of);
        const float* const further = sandbox.further_output(place, channel);
        const bool sounds = std::any_of(first, first + block, [](float x) { return x != 0.0f; });
        bool same = true;
        for (std::size_t n = 0; n < block; ++n) {
            same = same && further[n] == share * first[n];
        }
        return sounds && same;
    };
    const std::uint32_t both = play(0b11);
    CHECK(is_share(both, 0, 0, 0.5f));
    CHECK(is_share(both, 1, 1, 0.5f));
    // One with a single channel is on both sides.
    CHECK(is_share(both + 1, 0, 0, 0.25f));
    CHECK(is_share(both + 1, 1, 0, 0.25f));
    // Only the second, and one that the plugin does not have.
    const std::uint32_t second = play(0b110);
    CHECK(is_share(second, 0, 0, 0.25f));
    CHECK(is_share(second + 1, 0, 0, 0.0f));
}

TEST_CASE("Three tracks play the three outputs of a plugin in time with each other",
          "[engine][PLG-60][LAT-4][TEST-8][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(format == tp::Format::clap);
    constexpr std::size_t frames = 16 * block;
    // `heard` by number of the output; -1 for all of them.
    const auto play = [&](int heard, bool late) {
        Session session(format);
        if (late) {
            // After the plugin in its own chain: that is not on the other two's way.
            session.make_late(session.notes, 3);
            session.make_late(session.high, 1);
        }
        const TrackId tracks[] = {session.notes, session.low, session.high};
        for (int n = 0; n < 3; ++n) {
            // Muted, the plugin's own track still lets the others take their outputs.
            session.project.set_track_mute(tracks[n], heard >= 0 && heard != n);
        }
        OfflineRenderer renderer(session.engine, stereo);
        session.start();
        CHECK(session.engine.plugins().outputs(session.device)
              == std::vector<std::string>{"Low", "High"});
        const RenderedChannels sound = renderer.render(frames);
        CHECK(problems_of(session.engine).empty());
        return sound[0];
    };
    const std::vector<float> first = play(0, false);
    REQUIRE(loudest(first) > 0.01f);
    CHECK(same_sound(play(1, false), first, 0, 0.5f));
    CHECK(same_sound(play(2, false), first, 0, 0.25f));
    CHECK(same_sound(play(-1, false), first, 0, 1.75f));
    CHECK(same_sound(play(0, true), first, 3 * latency, 1.0f));
    CHECK(same_sound(play(1, true), first, 3 * latency, 0.5f));
    CHECK(same_sound(play(2, true), first, 3 * latency, 0.25f));
    CHECK(same_sound(play(-1, true), first, 3 * latency, 1.75f));
}

TEST_CASE("Another choice of a plugin's output while it plays is smooth",
          "[engine][PLG-60][RT-2][test_plugins][TEST-5]")
{
    Session session(tp::Format::clap);
    Project& project = session.project;
    project.set_track_mute(session.notes, true);
    project.set_track_mute(session.high, true);
    OfflineRenderer renderer(session.engine, stereo);
    session.start();
    const std::vector<float> before = renderer.render(4 * block)[0];
    const float level = loudest(before);
    const float steep = steepest(before);
    REQUIRE(level > 0.01f);
    float share = 0.0f;
    SECTION("another one")
    {
        project.set_track_input(session.low, session.notes, {session.device, 2});
        share = 0.5f;
    }
    SECTION("none") { project.set_track_input(session.low, std::nullopt); }
    SECTION("one that it does not have")
    {
        project.set_track_input(session.low, session.notes, {session.device, 3});
    }
    session.engine.update(project);
    std::vector<float> sound = renderer.render(8 * block)[0];
    sound.insert(sound.begin(), before.back());
    CHECK(steepest(sound) < 1.5f * steep);
    sound.erase(sound.begin(), sound.begin() + 4 * block);
    CHECK(std::abs(loudest(sound) - share * level) < 0.02f * level);
    CHECK(problems_of(session.engine).empty());
}

TEST_CASE("A further output that is not finite stops the plugin's sound on every track",
          "[engine][PLG-60][SIG-5][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(format == tp::Format::clap);
    Session session(format);
    OfflineRenderer renderer(session.engine, stereo);
    session.start();
    REQUIRE(loudest(renderer.render(2 * block)[0]) > 0.01f);
    REQUIRE(session.engine.plugins().set_parameter(session.device, tp::param_break,
                                                   tp::break_always));
    (void)renderer.render(4 * block);
    CHECK(loudest(renderer.render(4 * block)[0]) == 0.0f);
    CHECK(problems_of(session.engine).size() == 1);
}
