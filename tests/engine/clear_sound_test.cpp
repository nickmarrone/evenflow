// SPDX-License-Identifier: AGPL-3.0-or-later

// Clear sound (SIG-6): the effects of one track, Group, Return or Main are emptied, its
// clip plays on, and no other track changes.

#include "wav_writer.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

namespace {

enum class Where { track, group, send, main };

// Two Audio Tracks, one in a Group and with a Send to a Return, each with a clip of a tone.
struct Rig {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_audio_track("Tone");
    TrackId other = project.add_audio_track("Other");
    TrackId group{};
    TrackId other_group{};
    TrackId to{}; // the Return
    ClipId clip{};
    ClipId other_clip{};
    Engine engine;
    OfflineRenderer renderer{
        engine, {.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2}};

    Rig()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        clip = import(track, 200.0);
        other_clip = import(other, 330.0);
        group = project.group_tracks({track}, "Group");
        to = project.add_return("Return");
    }

    ClipId import(TrackId into, double hertz)
    {
        std::vector<float> tone(48000 * 12); // longer than any test
        for (std::size_t n = 0; n < tone.size(); ++n) {
            tone[n] = 0.1f * static_cast<float>(std::sin(2.0 * std::numbers::pi * hertz
                                                         * static_cast<double>(n) / 48000.0));
        }
        const ClipId id =
            project
                .import_audio_clip(into, 0,
                                   sources.write(std::to_string(static_cast<int>(hertz)) + ".wav",
                                                 float_wav_file(48000, {tone})))
                .id;
        return id;
    }

    TrackId at(Where where) const
    {
        switch (where) {
        case Where::track: return track;
        case Where::group: return group;
        case Where::send: return to;
        case Where::main: break;
        }
        return main_track;
    }

    void delay_at(Where where, double feedback)
    {
        const DeviceId delay =
            project.add_device(at(where), EffectDevice::of(EffectKind::delay));
        project.set_effect_setting(at(where), delay, DelaySetting::feedback, feedback);
        if (where == Where::send) {
            project.set_send_level(track, to, 0.0);
        }
    }

    std::vector<float> render(std::size_t frames) { return renderer.render(frames).at(0); }
};

float loudest(const std::vector<float>& heard)
{
    float most = 0.0f;
    for (const float sample : heard) {
        most = std::max(most, std::abs(sample));
    }
    return most;
}

} // namespace

TEST_CASE("Clear sound ends a runaway delay, on a track, a Group, a Return and Main",
          "[engine][SIG-6]")
{
    const Where where = GENERATE(Where::track, Where::group, Where::send, Where::main);
    CAPTURE(static_cast<int>(where));
    Rig rig;
    rig.delay_at(where, 110.0);
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    (void)rig.render(48000 * 5);
    REQUIRE(rig.engine.stop_track(rig.track));
    (void)rig.render(4800);
    REQUIRE(loudest(rig.render(48000)) > 0.1f);

    REQUIRE(rig.engine.clear_sound(rig.at(where)));
    (void)rig.render(960); // 20 ms
    CHECK(loudest(rig.render(48000 * 3)) == 0.0f);
    CHECK(rig.engine.transport().state().playing);
}

TEST_CASE("One Device is cleared alone, and the others keep what sounds in them",
          "[engine][UI-104][SIG-6]")
{
    const Where where = GENERATE(Where::track, Where::main);
    const bool clears_both = GENERATE(false, true);
    CAPTURE(static_cast<int>(where), clears_both);
    Rig rig;
    const TrackId on = rig.at(where);
    DeviceId delays[2]{};
    for (std::size_t n = 0; n < 2; ++n) {
        delays[n] = rig.project.add_device(on, EffectDevice::of(EffectKind::delay));
        rig.project.set_effect_setting(on, delays[n], DelaySetting::feedback, 100.0);
    }
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    (void)rig.render(48000 * 3);
    REQUIRE(rig.engine.stop_track(rig.track));
    (void)rig.render(4800);
    REQUIRE(loudest(rig.render(48000)) > 0.05f);

    // The second hears nothing new once the first is empty, but holds what it has.
    REQUIRE(rig.engine.clear_sound(on, delays[0]));
    (void)rig.render(960);
    CHECK(loudest(rig.render(48000 * 2)) > 0.05f);
    if (clears_both) {
        REQUIRE(rig.engine.clear_sound(on, delays[1]));
        (void)rig.render(960);
        CHECK(loudest(rig.render(48000 * 2)) == 0.0f);
    }
    // One that is not there changes nothing.
    REQUIRE(rig.engine.clear_sound(on, DeviceId{999}));
    (void)rig.render(960);
    CHECK((loudest(rig.render(48000)) == 0.0f) == clears_both);
}

TEST_CASE("Clear sound works while the transport is stopped", "[engine][SIG-6]")
{
    Rig rig;
    rig.delay_at(Where::track, 110.0);
    rig.engine.update(rig.project);
    REQUIRE(rig.engine.launch_clip(rig.track, rig.clip));
    (void)rig.render(48000 * 3);
    REQUIRE(rig.engine.transport().stop());
    (void)rig.render(4800);
    REQUIRE(loudest(rig.render(48000)) > 0.01f);
    REQUIRE(rig.engine.clear_sound(rig.track));
    (void)rig.render(960);
    CHECK(loudest(rig.render(48000 * 2)) == 0.0f);
}

TEST_CASE("The clip plays on while the sound of its track is cleared", "[engine][SIG-6]")
{
    Rig rig;
    Rig twin; // the same, never cleared
    for (Rig* const each : {&rig, &twin}) {
        // Without feedback nothing is left of before the clearing once the delay has passed.
        each->delay_at(Where::track, 0.0);
        each->engine.update(each->project);
        REQUIRE(each->engine.launch_clip(each->track, each->clip));
        (void)each->render(48000 * 2);
    }
    REQUIRE(rig.engine.clear_sound(rig.track));
    const std::vector<float> heard = rig.render(4800);
    (void)twin.render(4800);
    // It is gone for no longer than 20 ms, and goes without a click: a tone of 200 Hz at
    // the level it has here moves by less than this from sample to sample.
    std::size_t gap = 0;
    std::size_t longest = 0;
    float step = 0.0f;
    for (std::size_t n = 1; n < heard.size(); ++n) {
        gap = std::abs(heard[n]) < 1.0e-5f ? gap + 1 : 0;
        longest = std::max(longest, gap);
        step = std::max(step, std::abs(heard[n] - heard[n - 1]));
    }
    CHECK(longest < 960);
    CHECK(step < 0.006f);
    CHECK(rig.engine.playback(rig.track).clip == rig.clip);
    // Where it is in the clip has not changed.
    (void)rig.render(48000 * 3);
    (void)twin.render(48000 * 3);
    CHECK(rig.render(4800) == twin.render(4800));
}

TEST_CASE("Clear sound changes no other track", "[engine][SIG-6]")
{
    Rig rig;
    Rig twin;
    for (Rig* const each : {&rig, &twin}) {
        each->delay_at(Where::track, 100.0);
        const DeviceId reverb =
            each->project.add_device(each->other, EffectDevice::of(EffectKind::reverb));
        (void)reverb;
        // Only the other one is heard.
        each->project.set_track_mute(each->track, true);
        each->engine.update(each->project);
        REQUIRE(each->engine.launch_clip(each->track, each->clip));
        REQUIRE(each->engine.launch_clip(each->other, each->other_clip));
        (void)each->render(48000);
    }
    REQUIRE(rig.engine.clear_sound(rig.track));
    const std::vector<float> heard = rig.render(48000 * 2);
    CHECK(loudest(heard) > 0.05f);
    CHECK(heard == twin.render(48000 * 2));
}
