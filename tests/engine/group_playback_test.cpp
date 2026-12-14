// SPDX-License-Identifier: AGPL-3.0-or-later

// Groups as the engine plays them (GRP-1, GRP-3): what is in one is summed into
// it and goes through its strip, however deep, and an edit that moves a track
// from one to another is not heard as a click. How the Project holds them is in
// group_test.cpp; their effects are in tests/plugins/group_effects_playback_test.cpp.

#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};
constexpr double inf = std::numeric_limits<double>::infinity();
// Long enough for any ramp or fade to have finished.
constexpr std::size_t settled_after = 2880; // 60 ms

using Channels = std::vector<std::vector<float>>;

const double centre = pan_gains(0.0).left;

// A Project whose Audio Tracks each have one clip in their first Slot, and an
// engine playing it. Launches take effect at once.
struct Mix {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    std::map<TrackId, Channels> clips;
    std::map<TrackId, ClipId> ids;

    Mix() { project.set_launch_quantization(LaunchQuantization::none()); }

    TrackId track(const Channels& clip, std::optional<TrackId> group = {})
    {
        const std::string name = "clip" + std::to_string(clips.size());
        const TrackId id = project.add_audio_track(name);
        const auto file = sources.write(name + ".wav", float_wav_file(48000, clip));
        ids[id] = project.import_audio_clip(id, 0, file).id;
        project.set_track_group(id, group);
        clips[id] = clip;
        return id;
    }
    // One that plays `level` on both sides.
    TrackId steady(float level, std::optional<TrackId> group = {})
    {
        return track({std::vector<float>(96000, level)}, group);
    }
    TrackId group(std::optional<TrackId> parent = {})
    {
        const TrackId id = project.add_group("Group");
        project.set_track_group(id, parent);
        return id;
    }

    void launch_all()
    {
        engine.update(project);
        for (const auto& [track, clip] : ids) {
            REQUIRE(engine.launch_clip(track, clip));
        }
    }

    // The mix done by hand, in 64 bits: every track through its strip, into what
    // holds it. Adds what is in `group` to `left` and `right`.
    void sum(std::optional<TrackId> group, std::vector<double>& left,
             std::vector<double>& right) const
    {
        for (const Track& track : project.tracks()) {
            if (track.group != group) {
                continue;
            }
            std::vector<double> in_left(left.size());
            std::vector<double> in_right(left.size());
            if (track.kind == TrackKind::group) {
                sum(track.id, in_left, in_right);
            } else {
                const Channels& clip = clips.at(track.id);
                std::copy_n(clip.front().begin(), left.size(), in_left.begin());
                std::copy_n(clip.back().begin(), left.size(), in_right.begin());
            }
            const double volume = db_to_gain(track.mixer.volume_db);
            const PanGains pan = pan_gains(track.mixer.pan);
            for (std::size_t n = 0; n < left.size(); ++n) {
                left[n] += volume * pan.left * in_left[n];
                right[n] += volume * pan.right * in_right[n];
            }
        }
    }
};

std::vector<float> rounded(const std::vector<double>& samples)
{
    std::vector<float> narrow;
    for (const double sample : samples) {
        narrow.push_back(static_cast<float>(sample));
    }
    return narrow;
}

// The largest step between two samples in a row, the first after `before`.
float largest_step(const std::vector<float>& samples, float before)
{
    float largest = 0.0f;
    for (const float sample : samples) {
        largest = std::max(largest, std::abs(sample - before));
        before = sample;
    }
    return largest;
}

} // namespace

TEST_CASE("Tracks in nested Groups render sample for sample as the same mix summed by hand",
          "[engine][GRP-1][GRP-3][SIG-4][RT-3]")
{
    constexpr std::size_t frames = 2000;
    std::uint32_t seed = 4711;
    const auto noise = [&seed] {
        Channels clip(2);
        for (std::vector<float>& channel : clip) {
            for (std::size_t n = 0; n < frames; ++n) {
                seed = seed * 1664525u + 1013904223u;
                const float value = static_cast<float>(seed >> 8) / static_cast<float>(1u << 24);
                channel.push_back((value * 2.0f - 1.0f) * (n % 2 == 0 ? 1.0f : 1e-5f));
            }
        }
        return clip;
    };
    Mix mix;
    Project& project = mix.project;
    const std::size_t threads = GENERATE(std::size_t{1}, std::size_t{8});
    CAPTURE(threads);
    mix.engine.set_render_threads(threads);

    (void)mix.track(noise());
    const TrackId drums = mix.group();
    const TrackId kick = mix.track(noise(), drums);
    const TrackId hats = mix.group(drums);
    (void)mix.track(noise(), hats);
    const TrackId open = mix.track(noise(), hats);
    const TrackId empty = mix.group(hats);
    const TrackId snare = mix.track(noise(), drums);
    const TrackId bass = mix.track(noise());
    project.set_track_volume(drums, -2.5);
    project.set_track_pan(drums, 0.2);
    project.set_track_volume(hats, 3.0);
    project.set_track_pan(hats, -0.7);
    project.set_track_volume(empty, 6.0);
    project.set_track_volume(kick, -4.0);
    project.set_track_pan(open, 0.9);
    project.set_track_volume(snare, 1.5);
    project.set_track_pan(bass, -0.1);

    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const RenderedChannels played = renderer.render(frames);
    std::vector<double> left(frames);
    std::vector<double> right(frames);
    mix.sum({}, left, right);
    REQUIRE(largest_step(played[0], 0.0f) > 0.1f);
    CHECK(played[0] == rounded(left));
    CHECK(played[1] == rounded(right));
}

TEST_CASE("A Group's volume, pan and mute act on everything in it", "[engine][GRP-1][GRP-3][MIX-1]")
{
    Mix mix;
    const TrackId outer = mix.group();
    const TrackId inner = mix.group(outer);
    const TrackId first = mix.steady(0.25f, inner);
    (void)mix.steady(0.5f, outer);
    (void)mix.steady(0.125f);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto heard = [&] {
        mix.engine.update_mixer(mix.project);
        (void)renderer.render(settled_after);
        const RenderedChannels block = renderer.render(64);
        return std::pair{static_cast<double>(block[0].back()),
                         static_cast<double>(block[1].back())};
    };
    const double in_inner = 0.25 * centre;
    const double in_outer = 0.5 * centre;
    const double apart = 0.125 * centre;
    CHECK(heard().first == Approx((in_inner * centre + in_outer) * centre + apart));

    mix.project.set_track_volume(outer, -6.0);
    CHECK(heard().first
          == Approx((in_inner * centre + in_outer) * centre * db_to_gain(-6.0) + apart));
    // Its meter shows the level of the sum (MIX-5).
    CHECK(mix.engine.track_level(outer).peak_left
          >= (in_inner * centre + in_outer) * centre * db_to_gain(-6.0) * 0.999);

    mix.project.set_track_volume(outer, 0.0);
    mix.project.set_track_pan(outer, 1.0);
    CHECK(heard().first == Approx(apart));
    CHECK(heard().second == Approx(in_inner * centre + in_outer + apart));

    mix.project.set_track_pan(outer, 0.0);
    mix.project.set_track_mute(inner, true);
    CHECK(heard().first == Approx(in_outer * centre + apart));
    mix.project.set_track_mute(outer, true);
    CHECK(heard().first == Approx(apart));
    // What is in it plays on, unheard.
    CHECK(mix.engine.playback(first).clip.has_value());
    mix.project.set_track_mute(outer, false);
    mix.project.set_track_mute(inner, false);
    CHECK(heard().first == Approx((in_inner * centre + in_outer) * centre + apart));
}

TEST_CASE("A soloed track is heard through its Groups, and a soloed Group with all it holds",
          "[engine][GRP-1][GRP-3][MIX-4]")
{
    Mix mix;
    const TrackId outer = mix.group();
    const TrackId inner = mix.group(outer);
    const TrackId first = mix.steady(0.25f, inner);
    (void)mix.steady(0.5f, inner);
    (void)mix.steady(0.0625f, outer);
    const TrackId apart = mix.steady(0.125f);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto heard = [&](TrackId solo) {
        mix.project.set_track_solo(solo, true);
        mix.engine.update_mixer(mix.project);
        (void)renderer.render(settled_after);
        return static_cast<double>(renderer.render(64)[0].back());
    };
    CHECK(heard(first) == Approx(0.25 * centre * centre * centre));
    CHECK(heard(inner) == Approx(0.75 * centre * centre * centre));
    CHECK(heard(outer) == Approx((0.75 * centre + 0.0625) * centre * centre));
    CHECK(heard(apart) == Approx(0.125 * centre));
}

TEST_CASE("Moving a playing track into, between and out of Groups fades from one to the other",
          "[engine][GRP-1][RT-2]")
{
    Mix mix;
    const TrackId quiet = mix.group();
    const TrackId loud = mix.group();
    const TrackId within = mix.group(loud);
    const TrackId track = mix.steady(0.5f);
    mix.project.set_track_volume(quiet, -inf);
    mix.project.set_track_volume(loud, 6.0);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    float before = renderer.render(settled_after)[0].back();
    REQUIRE(before == static_cast<float>(0.5 * centre));

    const double grouped = 0.5 * centre * centre * db_to_gain(6.0);
    const auto move = [&](std::optional<TrackId> group, double level) {
        mix.project.set_track_group(track, group);
        mix.engine.update(mix.project);
        const std::vector<float> after = renderer.render(settled_after)[0];
        CHECK(largest_step(after, before) < 0.01f);
        CHECK(static_cast<double>(after.back()) == Approx(level));
        // The clip plays on, from where it was.
        CHECK(mix.engine.playback(track).clip.has_value());
        before = after.back();
    };
    move(loud, grouped);
    move(within, grouped * centre);
    move(quiet, 0.0);
    move(loud, grouped);
    move(std::nullopt, 0.5 * centre);
}

TEST_CASE("Moving a whole Group with a playing track in it makes no click",
          "[engine][GRP-1][RT-2]")
{
    Mix mix;
    const TrackId outer = mix.group();
    const TrackId inner = mix.group();
    (void)mix.steady(0.5f, inner);
    mix.project.set_track_volume(outer, -20.0);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const float before = renderer.render(settled_after)[0].back();
    mix.project.set_track_group(inner, outer);
    mix.engine.update(mix.project);
    const std::vector<float> after = renderer.render(settled_after)[0];
    CHECK(largest_step(after, before) < 0.01f);
    CHECK(static_cast<double>(after.back()) == Approx(0.05 * centre * centre * centre));
}

TEST_CASE("Removing a Group fades out all that plays in it", "[engine][GRP-1][RT-2]")
{
    Mix mix;
    const TrackId outer = mix.group();
    const TrackId inner = mix.group(outer);
    const TrackId track = mix.steady(0.5f, inner);
    (void)mix.steady(0.125f);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const float before = renderer.render(settled_after)[0].back();

    SECTION("with its tracks")
    {
        const TrackId removed = GENERATE_COPY(outer, inner, track);
        mix.project.remove_track(removed);
        mix.engine.update(mix.project);
        const std::vector<float> after = renderer.render(settled_after)[0];
        CHECK(largest_step(after, before) < 0.01f);
        CHECK(after.back() == static_cast<float>(0.125 * centre));
    }
    SECTION("once its tracks are moved out: they play on")
    {
        mix.project.set_track_group(track, std::nullopt);
        mix.project.remove_track(outer);
        mix.engine.update(mix.project);
        const std::vector<float> after = renderer.render(settled_after)[0];
        CHECK(largest_step(after, before) < 0.01f);
        CHECK(static_cast<double>(after.back()) == Approx(0.625 * centre));
    }
    SECTION("while a track moves into it")
    {
        // The move is still fading when the Group goes.
        const TrackId late = mix.steady(0.25f);
        mix.launch_all();
        float last = renderer.render(settled_after)[0].back();
        mix.project.set_track_group(late, inner);
        mix.engine.update(mix.project);
        for (const bool remove : {false, true}) {
            if (remove) {
                mix.project.remove_track(outer);
                mix.engine.update(mix.project);
            }
            const std::vector<float> after = renderer.render(remove ? settled_after : 64)[0];
            CHECK(largest_step(after, last) < 0.01f);
            last = after.back();
        }
        CHECK(last == static_cast<float>(0.125 * centre));
    }
}

TEST_CASE("Two edits that turn Groups inside out within a fade still settle on the last",
          "[engine][GRP-1][RT-2]")
{
    Mix mix;
    const TrackId first = mix.group();
    const TrackId second = mix.group(first);
    (void)mix.steady(0.5f, second);
    (void)mix.steady(0.25f, first);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(settled_after);
    // `second` is still fading out of `first` when `first` goes into it.
    mix.project.set_track_group(second, std::nullopt);
    mix.engine.update(mix.project);
    (void)renderer.render(64);
    mix.project.set_track_group(first, second);
    mix.engine.update(mix.project);
    const std::vector<float> after = renderer.render(settled_after)[0];
    CHECK(std::ranges::all_of(after, [](float sample) { return sample > 0.0f && sample < 1.0f; }));
    CHECK(static_cast<double>(after.back()) == Approx((0.5 + 0.25 * centre) * centre * centre));
}
