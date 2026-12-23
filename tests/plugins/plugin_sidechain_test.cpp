// SPDX-License-Identifier: AGPL-3.0-or-later

// Sidechains of plugins (SIDE-1 to SIDE-6, TEST-8): from the Sandbox, and through the
// Engine, on the same sample as the sound they act on. How the Project holds one is in
// tests/engine/sidechain_test.cpp.

#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::set_track_group;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::problems_of;
using evenflow::test::TempFolder;
using evenflow::test::test_clip;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
constexpr std::size_t latency = 256; // what the test plugins with a latency report
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

using Samples = std::vector<float>;

Samples constant(std::size_t frames, float value)
{
    return Samples(frames, value);
}

// Bass plays one clip and Kick another, both panned to the left, so that this side is as
// the clips are. Kick is not heard, unless a test turns it up. A plugin on Bass, or where
// a test puts it, takes away from its sound what it listens to.
struct Session {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    PluginInfo plugin;
    TrackId bass{};
    TrackId kick{};
    ClipId bass_clip{};
    ClipId kick_clip{};

    Session(const Samples& bass_sound, const Samples& kick_sound,
            tp::Format format = tp::Format::clap)
        : plugin(found_plugin(tp::Kind::sidechain, format))
    {
        project.set_launch_quantization(LaunchQuantization::none());
        engine.plugins().set_hosting(
            PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                          .plugins = {plugin, found_plugin(tp::Kind::latent_effect)},
                          .wait = 10s,
                          .loading = PluginLoading::blocking});
        std::tie(bass, bass_clip) = add_track("Bass", bass_sound);
        std::tie(kick, kick_clip) = add_track("Kick", kick_sound);
        project.set_track_volume(kick, MixerStrip::min_volume_db);
    }
    std::pair<TrackId, ClipId> add_track(const std::string& name, const Samples& sound)
    {
        const TrackId track = project.add_audio_track(name);
        const auto file = sources.write(name + ".wav", float_wav_file(48000, {sound, sound}));
        project.set_track_pan(track, -1.0);
        return {track, project.import_audio_clip(track, 0, file).id};
    }
    DeviceId listen_on(TrackId track, TrackId source, TapPoint tap = TapPoint::after_effects)
    {
        const DeviceId device = project.add_plugin_effect(track, plugin);
        listen(track, device, {.source = source, .tap = tap});
        return device;
    }
    void listen(TrackId track, DeviceId device, const Sidechain& sidechain)
    {
        project.set_device(track, device, &PluginDevice::sidechain, sidechain);
    }
    void make_late(TrackId track, std::size_t times = 1)
    {
        for (std::size_t n = 0; n < times; ++n) {
            (void)project.add_plugin_effect(track, found_plugin(tp::Kind::latent_effect));
        }
    }
    void start()
    {
        engine.update(project);
        REQUIRE(engine.launch_clip(bass, bass_clip));
        REQUIRE(engine.launch_clip(kick, kick_clip));
    }
    // The left side of both from the start.
    Samples play(std::size_t frames)
    {
        OfflineRenderer renderer(engine, stereo);
        start();
        return renderer.render(frames)[0];
    }
};

// Whether `late` is, `frames` later, `sound` with `by` times `side` taken away.
bool is_less(const Samples& late, const Samples& sound, const Samples& side, double by,
             std::size_t frames)
{
    for (std::size_t n = 0; n < late.size(); ++n) {
        const float wanted =
            n < frames ? 0.0f : sound[n - frames] - static_cast<float>(by) * side[n - frames];
        if (std::abs(late[n] - wanted) > 4.0e-6f) {
            return false;
        }
    }
    return true;
}

float steepest(const Samples& samples)
{
    float most = 0.0f;
    for (std::size_t n = 1; n < samples.size(); ++n) {
        most = std::max(most, std::abs(samples[n] - samples[n - 1]));
    }
    return most;
}

constexpr std::size_t length = 8 * block;
const std::vector<Samples> sounds = test_clip(length);

} // namespace

TEST_CASE("A Sandbox gives a plugin its sidechain, where it has an input for one",
          "[engine][SIDE-1][PLG-24][RT-1][test_plugins][TEST-5][TEST-8]")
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
    const SandboxSlot slot = load(tp::Kind::sidechain);
    CHECK_FALSE(sandbox.takes_sidechain(effect));
    REQUIRE(sandbox.takes_sidechain(slot));
    REQUIRE(sandbox.latency(slot) == latency);

    const std::vector<std::vector<float>> sound = test_clip(2 * block);
    // Plays two blocks from silence, the sound in the first, and gives what comes out.
    const auto play = [&](bool given) {
        std::vector<std::vector<float>> out(2);
        for (std::size_t from = 0; from < 2 * block; from += block) {
            REQUIRE(sandbox.begin_block(block));
            sandbox.add_to_block(slot, false, from == 0);
            for (std::size_t c = 0; c < 2; ++c) {
                std::copy_n(sound[c].begin(), block, sandbox.input(slot, c));
            }
            if (given) {
                const std::array<float*, 2> side = sandbox.give_sidechain(slot);
                std::copy_n(sound[0].begin() + block, block, side[0]);
                std::copy_n(sound[1].begin() + block, block, side[1]);
            }
            sandbox.submit();
            REQUIRE(sandbox.wait(10s));
            for (std::size_t c = 0; c < 2; ++c) {
                out[c].insert(out[c].end(), sandbox.output(slot, c),
                              sandbox.output(slot, c) + block);
            }
        }
        return out;
    };
    // What it makes of the sound, with `side` of the sidechain taken away from it.
    const auto is = [&](const std::vector<std::vector<float>>& out, float side) {
        for (std::size_t c = 0; c < 2; ++c) {
            for (std::size_t n = 0; n < block; ++n) {
                if (out[c][n + latency] != sound[c][n] - side * sound[c][n + block]) {
                    return false;
                }
            }
        }
        return true;
    };
    // A CLAP plugin takes it whenever it comes. One of VST3 has to be told that there is
    // one, and until then hears none.
    CHECK(is(play(true), format == tp::Format::clap ? 1.0f : 0.0f));
    sandbox.activate(slot, 48000.0, block, true);
    CHECK(is(play(true), 1.0f));
    CHECK(is(play(false), 0.0f));
    sandbox.activate(slot, 48000.0, block);
    CHECK(is(play(false), 0.0f));
    const SandboxSlot told = sandbox.load(
        format == tp::Format::clap ? PluginFormat::clap : PluginFormat::vst3,
        tp::plugin_bundle(format, "sidechain"), tp::plugin_id(format, tp::Kind::sidechain),
        48000.0, block, true);
    CHECK(sandbox.takes_sidechain(told));
}

TEST_CASE("A plugin hears its sidechain on the sample it acts on, however late either track is",
          "[engine][SIDE-1][SIDE-5][LAT-4][TEST-8][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    CAPTURE(format == tp::Format::clap);
    Session session(sounds[0], sounds[1], format);
    std::size_t late = latency;
    const auto listen = [&] { return session.listen_on(session.bass, session.kick); };
    SECTION("neither")
    {
        (void)listen();
    }
    SECTION("the source")
    {
        session.make_late(session.kick, 3);
        (void)listen();
        late += 3 * latency;
    }
    SECTION("the track it is on, before and after it")
    {
        session.make_late(session.bass, 2);
        (void)listen();
        session.make_late(session.bass);
        late += 3 * latency;
    }
    SECTION("both")
    {
        session.make_late(session.bass);
        (void)listen();
        session.make_late(session.kick, 2);
        late += 2 * latency;
    }
    SECTION("both, with a plugin that is off before it")
    {
        session.make_late(session.bass);
        Project& project = session.project;
        const DeviceId off = 
            std::get<PluginDevice>(project.track(session.bass).devices.front()).id;
        project.set_device(session.bass, off, &PluginDevice::enabled, false);
        (void)listen();
        session.make_late(session.kick, 2);
        late += 3 * latency; // as if it were on
    }
    SECTION("Main")
    {
        session.make_late(main_track, 2);
        (void)listen();
        late += 2 * latency;
    }
    const Samples heard = session.play(length);
    CHECK(session.engine.compensated_latency() == late);
    CHECK(is_less(heard, sounds[0], sounds[1], 1.0, late));
    CHECK(problems_of(session.engine).empty());
}

TEST_CASE("A sidechain is taken before the effects, after them or after the strip, with a gain",
          "[engine][SIDE-2][SIDE-3][TRK-24][test_plugins][TEST-5]")
{
    Session session(sounds[0], sounds[1]);
    session.project.set_track_volume(session.kick, -12.0);
    const DeviceId half = session.project.add_plugin_effect(session.kick, session.plugin);
    Sidechain sidechain{.source = session.kick};
    double by = 1.0;
    std::size_t late = 2 * latency;
    SECTION("before")
    {
        sidechain.tap = TapPoint::before_effects;
        late = latency; // the source's effect adds nothing
    }
    SECTION("after")
    {
        sidechain.tap = TapPoint::after_effects;
        by = db_to_gain(-6.0);
    }
    SECTION("after the strip")
    {
        sidechain.tap = TapPoint::after_strip;
        by = db_to_gain(-18.0);
    }
    SECTION("louder")
    {
        sidechain.tap = TapPoint::after_strip;
        sidechain.gain_db = 18.0;
    }
    SECTION("not at all")
    {
        sidechain.gain_db = MixerStrip::min_volume_db;
        by = 0.0;
    }
    const DeviceId device = session.project.add_plugin_effect(session.bass, session.plugin);
    session.listen(session.bass, device, sidechain);
    session.project.set_track_output(session.kick, AudioOutput::sends_only());
    OfflineRenderer renderer(session.engine, stereo);
    session.start();
    REQUIRE(session.engine.plugins().set_parameter(half, tp::param_gain, -6.0));
    CHECK(is_less(renderer.render(length)[0], sounds[0], sounds[1], by, late));
}

TEST_CASE("A plugin on Main listens to a track", "[engine][SIDE-1][SIDE-5][FX-8][TEST-8][TEST-5]")
{
    Session session(sounds[0], sounds[1]);
    session.make_late(session.kick);
    (void)session.listen_on(main_track, session.kick);
    CHECK(is_less(session.play(length), sounds[0], sounds[1], 1.0, 2 * latency));
}

TEST_CASE("Solo leaves a sidechain as it is, and mute only one taken before the strip",
          "[engine][MIX-12][SIDE-1][MIX-5][test_plugins][TEST-5]")
{
    Session session(sounds[0], sounds[1]);
    Project& project = session.project;
    project.set_track_volume(session.kick, 0.0);
    const TapPoint tap =
        GENERATE(TapPoint::before_effects, TapPoint::after_effects, TapPoint::after_strip);
    CAPTURE(static_cast<int>(tap));
    double by = 1.0;
    TrackId source = session.kick;
    SECTION("its track soloed")
    {
        project.set_track_solo(session.bass, true);
    }
    SECTION("its track soloed, with a Group as the source")
    {
        source = project.add_group("Drums");
        project.set_track_pan(source, -1.0);
        set_track_group(project, session.kick, source);
        project.set_track_solo(session.bass, true);
    }
    SECTION("the source muted")
    {
        project.set_track_mute(session.kick, true);
        by = tap == TapPoint::after_strip ? 0.0 : 1.0;
    }
    (void)session.listen_on(session.bass, source, tap);
    CHECK(is_less(session.play(length), sounds[0], sounds[1], by, latency));
}

TEST_CASE("Soloing the source of a sidechain does not let what listens to it be heard",
          "[engine][MIX-12][MIX-5][test_plugins][TEST-5]")
{
    Session session(sounds[0], sounds[1]);
    session.project.set_track_volume(session.kick, 0.0);
    (void)session.listen_on(session.bass, session.kick);
    session.project.set_track_solo(session.kick, true);
    CHECK(is_less(session.play(length), sounds[1], sounds[1], 0.0, latency));
}

TEST_CASE("A sidechain that closes a loop is one block late, and says so",
          "[engine][SIDE-5][test_plugins][TEST-5]")
{
    Session session(sounds[0], sounds[1]);
    const DeviceId other = session.listen_on(session.kick, session.kick, TapPoint::before_effects);
    const DeviceId device = session.listen_on(session.bass, session.bass);
    session.listen(session.bass, device, {.source = session.bass, .gain_db = -6.0});
    const Samples heard = session.play(length);
    CHECK(session.engine.sidechain_is_late(device));
    // What goes into its own chain is there before that plays.
    CHECK_FALSE(session.engine.sidechain_is_late(other));
    const auto gain = static_cast<float>(db_to_gain(-6.0));
    bool as_expected = true;
    for (std::size_t n = latency; n < length; ++n) {
        const float before = n < latency + block ? 0.0f : heard[n - latency - block];
        as_expected = as_expected
                      && std::abs(heard[n] - (sounds[0][n - latency] - gain * before)) < 1.0e-5f;
    }
    CHECK(as_expected);
}

TEST_CASE("Two plugins that listen to each other's tracks: only one hears the other late",
          "[engine][SIDE-5][test_plugins][TEST-5]")
{
    Session session(sounds[0], sounds[1]);
    const DeviceId on_bass = session.listen_on(session.bass, session.kick);
    const DeviceId on_kick = session.listen_on(session.kick, session.bass);
    (void)session.play(length);
    CHECK(session.engine.sidechain_is_late(on_bass) != session.engine.sidechain_is_late(on_kick));
}

TEST_CASE("Listening plays a plugin's sidechain in place of its output, without a click",
          "[engine][SIDE-4][RT-1][test_plugins][TEST-5]")
{
    const std::size_t second = 48000;
    SECTION("on its sample, and through what comes after it")
    {
        Session session(sounds[0], sounds[1]);
        const DeviceId device = session.listen_on(session.bass, session.kick);
        session.make_late(session.bass);
        session.engine.listen_to_sidechain(device);
        CHECK(session.engine.sidechain_listened_to() == device);
        CHECK(is_less(session.play(length), sounds[1], sounds[1], 0.0, 2 * latency));
    }
    SECTION("from one to another and back")
    {
        Session session(constant(second, 0.5f), constant(second, 0.2f));
        const DeviceId device = session.listen_on(session.bass, session.kick);
        OfflineRenderer renderer(session.engine, stereo);
        session.start();
        (void)renderer.render(4 * block);
        Samples heard;
        const auto render = [&] {
            const Samples more = renderer.render(4 * block)[0];
            heard.insert(heard.end(), more.begin(), more.end());
            return heard.back();
        };
        CHECK(std::abs(render() - 0.3f) < 1.0e-5f);
        session.engine.listen_to_sidechain(device);
        CHECK(std::abs(render() - 0.2f) < 1.0e-5f);
        session.engine.update(session.project);
        CHECK(std::abs(render() - 0.2f) < 1.0e-5f);
        session.engine.listen_to_sidechain({});
        CHECK(std::abs(render() - 0.3f) < 1.0e-5f);
        CHECK(steepest(heard) < 0.01f);
    }
}

TEST_CASE("The source, tap and gain of a sidechain change while it plays, without a click",
          "[engine][SIDE-2][SIDE-3][SIDE-6][RT-2][test_plugins][TEST-5]")
{
    const std::size_t second = 48000;
    Session session(constant(second, 0.5f), constant(second, 0.2f));
    Project& project = session.project;
    const DeviceId device = project.add_plugin_effect(session.bass, session.plugin);
    OfflineRenderer renderer(session.engine, stereo);
    session.start();
    (void)renderer.render(4 * block);
    Samples heard;
    const auto plays = [&](double wanted) {
        const Samples more = renderer.render(6 * block)[0];
        heard.insert(heard.end(), more.begin(), more.end());
        CHECK(std::abs(heard.back() - static_cast<float>(wanted)) < 1.0e-5f);
    };
    plays(0.5);
    session.listen(session.bass, device, {.source = session.kick});
    session.engine.update(project);
    plays(0.3);
    session.listen(session.bass, device, {.source = session.kick, .gain_db = -6.0});
    session.engine.update_mixer(project);
    plays(0.5 - 0.2 * db_to_gain(-6.0));
    session.listen(session.bass, device,
                   {.source = session.kick, .tap = TapPoint::after_strip, .gain_db = -6.0});
    session.engine.update(project);
    plays(0.5);
    session.listen(session.bass, device, {.source = session.kick});
    session.engine.update(project);
    plays(0.3);
    project.remove_track(session.kick);
    session.engine.update(project);
    plays(0.5);
    CHECK(steepest(heard) < 0.01f);
    CHECK(problems_of(session.engine).empty());
}
