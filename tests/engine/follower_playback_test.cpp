// SPDX-License-Identifier: AGPL-3.0-or-later

// The follower as it plays (FOL-1, FOL-6 to FOL-8): through the Engine, lined up with
// the sound it moves whatever the latency, and a block late where it closes a loop.
// Its settings and how it measures are in follower_test.cpp.

#include "../support/arrange.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::set_track_group;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using S = CompressorSetting;

namespace {

constexpr std::size_t block = 256;
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};
constexpr std::size_t second = 48000;
constexpr std::size_t kick_at = 1000; // not at a block's start
constexpr std::size_t look_ahead = 480; // the compressor's longest, 10 ms

using Samples = std::vector<float>;

Samples steady(float value, std::size_t from = 0)
{
    Samples samples(second, 0.0f);
    std::fill(samples.begin() + static_cast<std::ptrdiff_t>(from), samples.end(), value);
    return samples;
}

// The first frame from which the side is not silent.
std::size_t first_heard(const Samples& side)
{
    for (std::size_t n = 0; n < side.size(); ++n) {
        if (side[n] != 0.0f) {
            return n;
        }
    }
    return side.size();
}

// Tracks each playing a clip, launched at once: Kick, which starts at `kick_at`, on
// the right; and Bass, steady, on the left, its volume moved by a follower from
// silent to 0 dB, as loud as what it listens to. The follower is as quick as it
// can be.
struct Session {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    std::vector<std::pair<TrackId, ClipId>> playing;
    TrackId kick{};
    TrackId bass{};
    ModulatorId follower{};
    AmountId amount{};

    Session()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        kick = add_track("Kick", steady(1.0f, kick_at), 1.0);
        bass = add_track("Bass", steady(0.5f), -1.0);
        follower = project.add_follower(bass);
        listen(kick, TapPoint::before_effects);
        amount = project.add_offset(follower, TrackVolumeDestination{bass}, 1.0);
        project.set_amount_range(amount, MixerStrip::min_volume_db, 0.0);
    }
    TrackId add_track(const std::string& name, const Samples& sound, double pan)
    {
        const TrackId track = project.add_audio_track(name);
        const auto file = sources.write(name + ".wav", float_wav_file(48000, {sound, sound}));
        project.set_track_pan(track, pan);
        playing.emplace_back(track, project.import_audio_clip(track, 0, file).id);
        return track;
    }
    void change(auto&& how)
    {
        Modulator modulator = project.modulator(follower);
        Follower& settings = *modulator.follower();
        how(settings);
        project.set_modulator(modulator);
    }
    void listen(std::optional<TrackId> source, TapPoint tap)
    {
        change([&](Follower& settings) {
            settings.source = source;
            settings.tap = tap;
            settings.rise_s = 0.0;
            settings.fall_s = 0.0;
        });
    }
    // A compressor that changes nothing but is late by its longest look-ahead.
    DeviceId add_late(TrackId track)
    {
        const DeviceId late = project.add_device(track, EffectDevice::of(EffectKind::compressor));
        project.set_effect_setting(track, late, S::ratio, 1.0);
        project.set_effect_setting(track, late, S::look_ahead,
                                   static_cast<double>(LookAheadChoice::count - 1));
        return late;
    }
    RenderedChannels play(std::size_t frames)
    {
        engine.update(project);
        OfflineRenderer renderer(engine, stereo);
        for (const auto& [track, clip] : playing) {
            REQUIRE(engine.launch_clip(track, clip));
        }
        return renderer.render(frames);
    }
};

} // namespace

TEST_CASE("A follower on one track moves a parameter on another in time with the sound, "
          "with latency on either",
          "[engine][FOL-1][FOL-6][FOL-7]")
{
    Session session;
    std::size_t late = 0;
    SECTION("without latency") {}
    SECTION("late before the tap point")
    {
        (void)session.add_late(session.kick);
        session.listen(session.kick, TapPoint::after_effects);
        late = look_ahead;
    }
    SECTION("late after the tap point")
    {
        (void)session.add_late(session.kick);
        late = look_ahead;
    }
    SECTION("late where it moves")
    {
        (void)session.add_late(session.bass);
        late = look_ahead;
    }
    SECTION("after the strip, on the track it moves")
    {
        session.listen(session.bass, TapPoint::after_strip);
        session.project.set_amount_range(session.amount, -6.0, 0.0);
        // It hears itself, so it closes a loop; that is the other test.
        const RenderedChannels heard = session.play(4 * block);
        CHECK(first_heard(heard[0]) <= 16);
        return;
    }
    const RenderedChannels heard = session.play(kick_at + late + 4 * block);
    CHECK(first_heard(heard[1]) == kick_at + late);
    // It goes there in a straight line from one point to the next (TOOL-38).
    CHECK(first_heard(heard[0]) >= kick_at + late - 32);
    CHECK(first_heard(heard[0]) <= kick_at + late + 32);
    CHECK(heard[0].back() == 0.5f);
    CHECK(session.engine.amount_lateness(session.amount) == ModulationLateness{});
}

TEST_CASE("A follower's delay holds its output back", "[engine][FOL-6]")
{
    Session session;
    session.change([](Follower& settings) { settings.delay_s = 0.01; });
    const RenderedChannels heard = session.play(kick_at + 480 + 4 * block);
    CHECK(first_heard(heard[1]) == kick_at);
    // It is kept every 16 frames, and goes in a straight line in between (TOOL-38).
    CHECK(first_heard(heard[0]) >= kick_at + 480 - 32);
    CHECK(first_heard(heard[0]) <= kick_at + 480 + 32);
}

TEST_CASE("A follower whose sound is later than what it moves gets there as soon as it can, "
          "and says how late",
          "[engine][FOL-7]")
{
    Session session;
    (void)session.add_late(session.kick);
    session.listen(session.kick, TapPoint::after_effects);
    // Bass's compressor acts on its sound before the delay that lines it up with Kick.
    const DeviceId moved = session.project.add_device(
        session.bass, EffectDevice::of(EffectKind::compressor));
    const AmountId amount = session.project.add_offset(
        session.follower, EffectSettingDestination{moved, S::threshold}, 0.5);
    (void)session.play(block);
    CHECK(session.engine.amount_lateness(amount) == ModulationLateness{.frames = look_ahead});
    CHECK(session.engine.amount_lateness(session.amount) == ModulationLateness{});
}

TEST_CASE("One that drives something ahead of its tap point is one block late and shown so",
          "[engine][FOL-8][MOD-15]")
{
    // Kick and Bass go into a Group that the follower listens to: Bass is heard
    // before the Group, so its volume comes from the block before.
    Session session;
    const TrackId group = session.project.add_group("Both");
    set_track_group(session.project, session.kick, group);
    set_track_group(session.project, session.bass, group);
    session.listen(group, TapPoint::before_effects);
    const RenderedChannels heard = session.play(kick_at + 4 * block);
    CHECK(first_heard(heard[1]) == kick_at);
    // And up to two points later, as it measures what it has heard.
    CHECK(first_heard(heard[0]) >= kick_at + block);
    CHECK(first_heard(heard[0]) <= kick_at + block + 32);
    CHECK(session.engine.amount_lateness(session.amount)
          == ModulationLateness{.frames = 0, .block = true});
}
