// SPDX-License-Identifier: AGPL-3.0-or-later

// Sidechains of the compressor, the filter and the gate (CMP-6, FLT-4, GAT-3, SIDE-1..4): through the
// Engine, on the same sample as the sound they act on. How the Project holds one is in
// sidechain_test.cpp; plugins that listen are in tests/plugins/plugin_sidechain_test.cpp.

#include "wav_writer.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using S = CompressorSetting;

namespace {

constexpr std::size_t block = 256;
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};
constexpr std::size_t second = 48000;
constexpr std::size_t kick_at = 1000; // not at a block's start
constexpr std::size_t look_ahead = 480; // 10 ms

using Samples = std::vector<float>;

Samples steady(float value, std::size_t from = 0)
{
    Samples samples(second, 0.0f);
    std::fill(samples.begin() + static_cast<std::ptrdiff_t>(from), samples.end(), value);
    return samples;
}
Samples sine(double hz, float amplitude)
{
    Samples samples(second);
    for (std::size_t n = 0; n < second; ++n) {
        samples[n] = amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * hz
                                                             * static_cast<double>(n) / 48000.0));
    }
    return samples;
}
float steepest(const Samples& samples)
{
    float most = 0.0f;
    for (std::size_t n = 1; n < samples.size(); ++n) {
        most = std::max(most, std::abs(samples[n] - samples[n - 1]));
    }
    return most;
}
float loudest(const Samples& samples, std::size_t from, std::size_t to)
{
    float most = 0.0f;
    for (std::size_t n = from; n < to; ++n) {
        most = std::max(most, std::abs(samples[n]));
    }
    return most;
}

// Bass and Kick, each playing a clip, both panned to the left so that this side is as
// the clips are. Kick is not heard. An effect on Bass listens to Kick.
struct Session {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    TrackId bass{};
    TrackId kick{};
    ClipId bass_clip{};
    ClipId kick_clip{};
    DeviceId device{};

    Session(const Samples& bass_sound, const Samples& kick_sound, EffectKind kind)
    {
        project.set_launch_quantization(LaunchQuantization::none());
        std::tie(bass, bass_clip) = add_track("Bass", bass_sound);
        std::tie(kick, kick_clip) = add_track("Kick", kick_sound);
        project.set_track_volume(kick, MixerStrip::min_volume_db);
        device = project.add_device(bass, EffectDevice::of(kind));
        listen({.source = kick});
    }
    std::pair<TrackId, ClipId> add_track(const std::string& name, const Samples& sound)
    {
        const TrackId track = project.add_audio_track(name);
        const auto file = sources.write(name + ".wav", float_wav_file(48000, {sound, sound}));
        project.set_track_pan(track, -1.0);
        return {track, project.import_audio_clip(track, 0, file).id};
    }
    void listen(const Sidechain& sidechain)
    {
        project.set_device(bass, device, &EffectDevice::sidechain, sidechain);
    }
    void set(std::size_t setting, double value)
    {
        project.set_effect_setting(bass, device, setting, value);
    }
    // A compressor that brings anything over -3 dBFS down to it at once.
    void limit()
    {
        set(S::threshold, -3.0);
        set(S::limit, 1.0);
        set(S::attack, 0.05);
    }
    void start()
    {
        engine.update(project);
        REQUIRE(engine.launch_clip(bass, bass_clip));
        REQUIRE(engine.launch_clip(kick, kick_clip));
    }
    // The left side of Bass from the start.
    Samples play(std::size_t frames)
    {
        OfflineRenderer renderer(engine, stereo);
        start();
        return renderer.render(frames)[0];
    }
    // The first frame that is quieter than the bass, which plays `level`.
    static std::size_t first_ducked(const Samples& heard, float level, std::size_t from = 0)
    {
        for (std::size_t n = from; n < heard.size(); ++n) {
            if (heard[n] < level - 1.0e-6f) {
                return n;
            }
        }
        return heard.size();
    }
};

} // namespace

TEST_CASE("A kick ducks a bass on the sample it is heard", "[engine][CMP-6][SIDE-1][SIDE-3]")
{
    SECTION("at once")
    {
        Session session(steady(0.5f), steady(1.0f, kick_at), EffectKind::compressor);
        session.limit();
        const Samples heard = session.play(4 * block + kick_at);
        CHECK(Session::first_ducked(heard, 0.5f) == kick_at);
        CHECK(heard.back() < 0.5f * 0.75f);
    }
    SECTION("when the kick is late, the bass waits for it")
    {
        Session session(steady(0.5f), steady(1.0f, kick_at), EffectKind::compressor);
        session.limit();
        const DeviceId late =
            session.project.add_device(session.kick, EffectDevice::of(EffectKind::compressor));
        session.project.set_effect_setting(session.kick, late, S::ratio, 1.0);
        session.project.set_effect_setting(session.kick, late, S::look_ahead,
                                           static_cast<double>(LookAheadChoice::count - 1));
        const Samples heard = session.play(4 * block + kick_at + look_ahead);
        CHECK(Session::first_ducked(heard, 0.5f, look_ahead) == kick_at + look_ahead);
    }
    SECTION("its own look-ahead hears the kick before the bass")
    {
        Session session(steady(0.5f), steady(1.0f, kick_at), EffectKind::compressor);
        session.limit();
        session.set(S::look_ahead, static_cast<double>(LookAheadChoice::count - 1));
        const Samples heard = session.play(4 * block + kick_at + look_ahead);
        // The bass is late by the look-ahead, and is ducked before the kick is.
        CHECK(Session::first_ducked(heard, 0.5f, look_ahead) < kick_at + look_ahead);
    }
}

TEST_CASE("A compressor's sidechain mix, cuts and gain decide what it hears",
          "[engine][CMP-6][SIDE-3]")
{
    SECTION("none of the source")
    {
        Session session(steady(0.5f), steady(1.0f, kick_at), EffectKind::compressor);
        session.limit();
        session.set(S::sidechain_mix, 0.0);
        CHECK(Session::first_ducked(session.play(4 * block + kick_at), 0.5f) == 4 * block + kick_at);
    }
    SECTION("half of the source, half of its own")
    {
        // 0.5 x 1.0 + 0.5 x 0.5 is -2.5 dBFS: over the threshold.
        Session session(steady(0.5f), steady(1.0f, kick_at), EffectKind::compressor);
        session.limit();
        session.set(S::sidechain_mix, 50.0);
        CHECK(Session::first_ducked(session.play(4 * block + kick_at), 0.5f) == kick_at);
    }
    SECTION("a quieter source")
    {
        Session session(steady(0.5f), steady(1.0f, kick_at), EffectKind::compressor);
        session.limit();
        session.listen({.source = session.kick, .gain_db = -12.0});
        CHECK(Session::first_ducked(session.play(4 * block + kick_at), 0.5f) == 4 * block + kick_at);
    }
    SECTION("a low cut takes away a kick that does not move")
    {
        Session session(steady(0.5f), steady(1.0f, kick_at), EffectKind::compressor);
        session.limit();
        session.set(S::sidechain_low_cut, 1.0);
        session.set(S::sidechain_low_cut_frequency, 100.0);
        const Samples heard = session.play(second / 2);
        CHECK(Session::first_ducked(heard, 0.5f) == kick_at);
        // Once the cut has taken it away and the release has let go.
        CHECK(heard.back() > 0.5f - 1.0e-4f);
    }
    SECTION("a high cut takes away a high kick")
    {
        Session session(steady(0.5f), sine(12000.0, 1.0f), EffectKind::compressor);
        session.limit();
        const std::size_t frames = 8 * block;
        CHECK(Session::first_ducked(session.play(frames), 0.5f) < frames);
        Session cut(steady(0.5f), sine(12000.0, 1.0f), EffectKind::compressor);
        cut.limit();
        cut.set(S::sidechain_high_cut, 1.0);
        cut.set(S::sidechain_high_cut_frequency, 1000.0);
        CHECK(Session::first_ducked(cut.play(frames), 0.5f) == frames);
    }
}

TEST_CASE("A filter's envelope follows its sidechain", "[engine][FLT-4][SIDE-1][SIDE-3]")
{
    Session session(sine(4000.0, 0.5f), steady(1.0f, second / 4), EffectKind::filter);
    session.set(FilterSetting::frequency, 200.0);
    session.set(FilterSetting::envelope, 8.0);
    const Samples heard = session.play(second / 2);
    // Closed while the kick is silent, open while it plays.
    CHECK(loudest(heard, second / 8, second / 4) < 0.01f);
    CHECK(loudest(heard, 3 * second / 8, second / 2) > 0.4f);

    Session own(sine(4000.0, 0.5f), steady(1.0f, second / 4), EffectKind::filter);
    own.set(FilterSetting::frequency, 500.0);
    own.set(FilterSetting::envelope, 8.0);
    own.set(FilterSetting::sidechain_mix, 0.0);
    // Its own input, at half of full scale, opens it by 4 octaves, to 8 kHz, all along.
    CHECK(loudest(own.play(second / 4), second / 8, second / 4) > 0.4f);
}

TEST_CASE("A gate opens with the first sample of the kick it listens to", "[engine][GAT-3][SIDE-1]")
{
    Session session(steady(0.5f), steady(1.0f, kick_at), EffectKind::gate);
    session.set(GateSetting::threshold, -6.0);
    session.set(GateSetting::attack, 0.02);
    const Samples heard = session.play(4 * block + kick_at);
    const auto first = std::ranges::find_if(heard, [](float sample) { return sample != 0.0f; });
    CHECK(static_cast<std::size_t>(first - heard.begin()) == kick_at);
    CHECK(std::abs(heard.back() - 0.5f) < 0.001f);

    // Its own sound, which is above the threshold too, does not count until the mix says so.
    Session own(steady(0.8f), steady(0.0f), EffectKind::gate);
    own.set(GateSetting::threshold, -6.0);
    CHECK(own.play(4 * block).back() == 0.0f);
    Session mixed(steady(0.8f), steady(0.0f), EffectKind::gate);
    mixed.set(GateSetting::threshold, -6.0);
    mixed.set(GateSetting::sidechain_mix, 0.0);
    CHECK(mixed.play(4 * block).back() > 0.7f);
}

TEST_CASE("Whether a gate is open is a gate for CV, one block late", "[engine][GAT-3][TOOL-47]")
{
    // The bass is below what its own effect would change.
    Session session(steady(0.5f), steady(0.0f), EffectKind::compressor);
    session.limit();
    // A kick of 600 frames, on a track of its own with a gate that hears it.
    Samples hit(second, 0.0f);
    std::fill_n(hit.begin() + kick_at, 600, 1.0f);
    const auto [drum, clip] = session.add_track("Drum", hit);
    session.project.set_track_volume(drum, MixerStrip::min_volume_db);
    const DeviceId gate = session.project.add_device(drum, EffectDevice::of(EffectKind::gate));
    session.project.set_effect_setting(drum, gate, GateSetting::hold, 0.0);
    session.listen({});
    const ModulationSource open = OpenGateSource{gate};
    REQUIRE(session.project.has(open));
    CHECK_FALSE(session.project.has(OpenGateSource{session.project.add_device(
        drum, EffectDevice::of(EffectKind::compressor))}));
    // It pans the bass from the left to the right.
    (void)session.project.add_offset(open, TrackPanDestination{session.bass}, 1.0);

    OfflineRenderer renderer(session.engine, stereo);
    session.start();
    REQUIRE(session.engine.launch_clip(drum, clip));
    const auto heard = renderer.render(12 * block);
    const Samples& left = heard[0];
    CHECK(Session::first_ducked(left, 0.5f) == kick_at + block);
    CHECK(left[kick_at + block + 300] < 0.01f);
    CHECK(left[kick_at + block + 599] < 0.01f);
    CHECK(left[kick_at + block + 660] > 0.45f);

    // It is there again from the file, and gone with its device.
    CHECK(read_project_document(project_document(session.project), session.folder.path()).amounts()
          == session.project.amounts());
    session.project.remove_device(drum, gate);
    CHECK(session.project.amounts().empty());
}

TEST_CASE("Listening plays what an effect hears in place of its output, without a click",
          "[engine][SIDE-4][CMP-6][RT-1]")
{
    SECTION("from one to another and back")
    {
        const Samples kick = sine(100.0, 0.25f);
        Session session(steady(0.5f), kick, EffectKind::compressor);
        session.limit();
        OfflineRenderer renderer(session.engine, stereo);
        session.start();
        Samples heard;
        const auto render = [&](std::size_t frames) {
            const Samples more = renderer.render(frames)[0];
            heard.insert(heard.end(), more.begin(), more.end());
        };
        render(8 * block);
        CHECK(std::abs(heard.back() - 0.5f) < 1.0e-5f);
        session.engine.listen_to_sidechain(session.device);
        CHECK(session.engine.sidechain_listened_to() == session.device);
        render(16 * block);
        for (std::size_t n = heard.size() - block; n < heard.size(); ++n) {
            CHECK(std::abs(heard[n] - kick[n]) < 1.0e-5f);
        }
        session.engine.listen_to_sidechain({});
        render(16 * block);
        CHECK(std::abs(heard.back() - 0.5f) < 1.0e-5f);
        CHECK(steepest(heard) < 0.01f);
    }
    SECTION("after its cuts")
    {
        Session session(steady(0.5f), steady(0.5f), EffectKind::compressor);
        session.set(S::sidechain_low_cut, 1.0);
        session.engine.listen_to_sidechain(session.device);
        const Samples heard = session.play(second / 4);
        CHECK(std::abs(heard.back()) < 1.0e-3f);
    }
    SECTION("on the sample it acts on, when it has a look-ahead")
    {
        Session session(steady(0.5f), steady(0.5f, kick_at), EffectKind::compressor);
        session.set(S::look_ahead, static_cast<double>(LookAheadChoice::count - 1));
        session.engine.listen_to_sidechain(session.device);
        const Samples heard = session.play(4 * block + kick_at + look_ahead);
        CHECK(std::abs(heard[kick_at + look_ahead - 1]) < 1.0e-6f);
        CHECK(std::abs(heard[kick_at + look_ahead] - 0.5f) < 1.0e-6f);
    }
}
