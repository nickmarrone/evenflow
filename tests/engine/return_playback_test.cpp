// SPDX-License-Identifier: AGPL-3.0-or-later

// Sends and Returns as the engine plays them (SEND-1..7): what a track sends,
// before or after its strip, is summed into the Return and goes through its strip,
// and no edit of one is heard as a click. How the Project holds them is in
// return_test.cpp.

#include "../../engine/src/render_graph.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/problem.hpp>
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
#include <numbers>
#include <optional>
#include <string>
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
// More than one ramp or fade makes of the levels here.
constexpr float click = 0.01f;

using Channels = std::vector<std::vector<float>>;

const double centre = pan_gains(0.0).left;

// A Project whose Audio Tracks each have one clip in their first Slot, and an
// engine playing it. Launches take effect at once.
struct Mix {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    std::map<TrackId, ClipId> clips;
    OfflineRenderer renderer;

    explicit Mix(std::uint32_t block_frames = stereo.max_block_frames)
        : renderer(engine, {.sample_rate = stereo.sample_rate,
                            .max_block_frames = block_frames,
                            .output_channels = stereo.output_channels})
    {
        project.set_launch_quantization(LaunchQuantization::none());
    }

    TrackId track(const Channels& clip)
    {
        const std::string name = "clip" + std::to_string(clips.size());
        const TrackId id = project.add_audio_track(name);
        const auto file = sources.write(name + ".wav", float_wav_file(48000, clip));
        clips[id] = project.import_audio_clip(id, 0, file).id;
        return id;
    }
    // One that plays `level` on both sides, and only its Sends are heard.
    TrackId unheard(float level)
    {
        const TrackId id = steady(level);
        project.set_track_volume(id, -inf);
        return id;
    }
    TrackId steady(float level) { return track({std::vector<float>(96000, level)}); }
    // One that plays a single sample of 1, at frame `at`, and only its Sends are heard.
    TrackId impulse(std::size_t at)
    {
        std::vector<float> clip(96000, 0.0f);
        clip[at] = 1.0f;
        const TrackId id = track({clip});
        project.set_track_volume(id, -inf);
        return id;
    }
    // Sends all of `from`, whatever its strip does.
    void send_all(TrackId from, TrackId to)
    {
        project.set_send_level(from, to, 0.0);
        project.set_send_pre_fader(from, to, true);
    }

    void launch_all()
    {
        engine.update(project);
        for (const auto& [track, clip] : clips) {
            REQUIRE(engine.launch_clip(track, clip));
        }
    }
    // What Main's left side settles at.
    double settled()
    {
        (void)renderer.render(settled_after);
        return static_cast<double>(renderer.render(64)[0].back());
    }
    double after_mixer_move()
    {
        engine.update_mixer(project);
        return settled();
    }
};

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

// The frames at which there is any sound.
std::vector<std::size_t> sounding(const std::vector<float>& samples)
{
    std::vector<std::size_t> frames;
    for (std::size_t n = 0; n < samples.size(); ++n) {
        if (samples[n] != 0.0f) {
            frames.push_back(n);
        }
    }
    return frames;
}

Channels noise(std::uint32_t& seed, std::size_t frames)
{
    Channels clip(2);
    for (std::vector<float>& channel : clip) {
        for (std::size_t n = 0; n < frames; ++n) {
            seed = seed * 1664525u + 1013904223u;
            channel.push_back(static_cast<float>(seed >> 8) / static_cast<float>(1u << 23) - 1.0f);
        }
    }
    return clip;
}

} // namespace

TEST_CASE("Sends render sample for sample as the same mix summed by hand",
          "[engine][SEND-1][SEND-4][SIG-4][RT-3]")
{
    constexpr std::size_t frames = 2000;
    const std::size_t threads = GENERATE(std::size_t{1}, std::size_t{8});
    CAPTURE(threads);
    std::uint32_t seed = 4711;
    const Channels one = noise(seed, frames);
    const Channels two = noise(seed, frames);
    Mix mix;
    Project& project = mix.project;
    mix.engine.set_render_threads(threads);
    const TrackId first = mix.track(one);
    const TrackId second = mix.track(two);
    const TrackId wide = project.add_return("Wide");
    const TrackId deep = project.add_return("Deep");
    project.set_track_volume(first, -3.0);
    project.set_track_pan(first, -0.4);
    project.set_track_volume(second, 2.0);
    project.set_track_pan(wide, 0.3);
    project.set_track_volume(deep, -5.0);
    project.set_send_level(first, wide, -6.0);
    project.set_send_level(second, wide, -1.0);
    project.set_send_pre_fader(second, wide, true);
    project.set_send_level(second, deep, 0.0);
    project.set_send_level(wide, deep, -9.0);

    mix.launch_all();
    const RenderedChannels played = mix.renderer.render(frames);
    const PanGains first_pan = pan_gains(-0.4);
    const PanGains wide_pan = pan_gains(0.3);
    for (std::size_t side = 0; side < 2; ++side) {
        const auto of = [side](const PanGains& pan) { return side == 0 ? pan.left : pan.right; };
        std::size_t wrong = 0;
        for (std::size_t n = 0; n < frames; ++n) {
            const double a = static_cast<double>(one[side][n]);
            const double b = static_cast<double>(two[side][n]);
            const double a_out = a * db_to_gain(-3.0) * of(first_pan);
            const double b_out = b * db_to_gain(2.0) * centre;
            const double w = (a_out * db_to_gain(-6.0) + b * db_to_gain(-1.0)) * of(wide_pan);
            const double d = (b_out + w * db_to_gain(-9.0)) * db_to_gain(-5.0) * centre;
            wrong += std::abs(static_cast<double>(played[side][n]) - (a_out + b_out + w + d)) > 4e-7
                         ? 1u
                         : 0u;
        }
        CHECK(wrong == 0);
    }
}

TEST_CASE("The mix with Sends is the same for any number of threads", "[engine][SEND-1][RT-3]")
{
    const auto render = [](std::size_t threads) {
        std::uint32_t seed = 99;
        Mix mix;
        mix.engine.set_render_threads(threads);
        for (std::size_t n = 0; n < 6; ++n) {
            (void)mix.track(noise(seed, 1000));
        }
        const std::vector<TrackId> returns{mix.project.add_return("A"), mix.project.add_return("B"),
                                           mix.project.add_return("C")};
        double level = -1.0;
        const std::vector<Track> tracks = mix.project.tracks();
        for (const Track& track : tracks) {
            for (const TrackId to : returns) {
                // All to all, so there are loops too.
                mix.project.set_send_level(track.id, to, level -= 0.5);
            }
        }
        mix.launch_all();
        return mix.renderer.render(1500);
    };
    const RenderedChannels alone = render(1);
    REQUIRE(largest_step(alone[0], 0.0f) > 0.1f);
    CHECK(render(8) == alone);
}

TEST_CASE("A post-fader Send follows the track's strip, a pre-fader one does not",
          "[engine][SEND-4]")
{
    Mix mix;
    const TrackId track = mix.steady(0.5f);
    const TrackId to = mix.project.add_return("Return");
    mix.project.set_send_level(track, to, -6.0);
    mix.launch_all();
    const double direct = 0.5 * centre;
    const double sent = db_to_gain(-6.0) * centre;
    CHECK(mix.settled() == Approx(direct + direct * sent));
    CHECK(mix.engine.track_level(to).peak_left == Approx(direct * sent));

    mix.project.set_track_volume(track, -12.0);
    CHECK(mix.after_mixer_move() == Approx(direct * db_to_gain(-12.0) * (1.0 + sent)));
    mix.project.set_send_pre_fader(track, to, true);
    CHECK(mix.after_mixer_move() == Approx(direct * db_to_gain(-12.0) + 0.5 * sent));
    // Even where nothing of the track itself is heard.
    mix.project.set_track_volume(track, -inf);
    CHECK(mix.after_mixer_move() == Approx(0.5 * sent));
    mix.project.set_track_volume(track, 0.0);
    mix.project.set_track_pan(track, 1.0);
    CHECK(mix.after_mixer_move() == Approx(0.5 * sent));
    mix.project.set_send_pre_fader(track, to, false);
    CHECK(mix.after_mixer_move() == Approx(0.0).margin(1e-9));
}

TEST_CASE("A muted track sends nothing, before or after its fader", "[engine][SEND-5]")
{
    Mix mix;
    const bool pre_fader = GENERATE(false, true);
    CAPTURE(pre_fader);
    const TrackId track = mix.steady(0.5f);
    const TrackId other = mix.steady(0.0f);
    const TrackId to = mix.project.add_return("Return");
    mix.project.set_send_level(track, to, 0.0);
    mix.project.set_send_pre_fader(track, to, pre_fader);
    mix.launch_all();
    const double heard = mix.settled();
    REQUIRE(heard > 0.1);
    mix.project.set_track_mute(track, true);
    CHECK(mix.after_mixer_move() == 0.0);
    mix.project.set_track_mute(track, false);
    CHECK(mix.after_mixer_move() == heard);
    // Silenced by another's solo, it sends nothing either, though the Return is
    // never silenced.
    mix.project.set_solo_safe(to, true);
    mix.project.set_track_solo(other, true);
    CHECK(mix.after_mixer_move() == 0.0);
}

TEST_CASE("A Group sends the sum of what it holds", "[engine][SEND-2][GRP-3]")
{
    Mix mix;
    const TrackId group = mix.project.add_group("Group");
    const TrackId first = mix.steady(0.25f);
    const TrackId second = mix.steady(0.125f);
    mix.project.set_track_group(first, group);
    mix.project.set_track_group(second, group);
    mix.project.set_track_volume(group, -inf);
    const TrackId to = mix.project.add_return("Return");
    mix.project.set_send_level(group, to, 0.0);
    mix.project.set_send_pre_fader(group, to, true);
    mix.launch_all();
    CHECK(mix.settled() == Approx(0.375 * centre * centre));
}

TEST_CASE("A Send is turned up from nothing, and down again, without a click",
          "[engine][SEND-3][SEND-7][MIX-7]")
{
    Mix mix;
    const TrackId track = mix.unheard(0.5f);
    const TrackId to = mix.project.add_return("Return");
    mix.project.set_send_pre_fader(track, to, true);
    mix.launch_all();
    REQUIRE(mix.settled() == 0.0);

    float before = 0.0f;
    for (const double level : {0.0, -20.0, -inf, -3.0, -inf, -inf}) {
        CAPTURE(level);
        mix.project.set_send_level(track, to, level);
        mix.engine.update_mixer(mix.project);
        const std::vector<float> after = mix.renderer.render(settled_after)[0];
        CHECK(largest_step(after, before) < click);
        CHECK(static_cast<double>(after.back()) == Approx(0.5 * centre * db_to_gain(level)));
        before = after.back();
    }
    for (const bool pre_fader : {false, true, false}) {
        mix.project.set_send_level(track, to, 0.0);
        mix.project.set_send_pre_fader(track, to, pre_fader);
        mix.engine.update_mixer(mix.project);
        const std::vector<float> after = mix.renderer.render(settled_after)[0];
        CHECK(largest_step(after, before) < click);
        CHECK(static_cast<double>(after.back()) == Approx(pre_fader ? 0.5 * centre : 0.0));
        before = after.back();
    }
}

TEST_CASE("A Send at -inf that nothing modulates adds nothing to the render graph",
          "[engine][SEND-7]")
{
    TempFolder folder;
    Project project(folder.path());
    const TrackId track = project.add_audio_track("Track");
    const TrackId first = project.add_return("First");
    const TrackId second = project.add_return("Second");
    const auto sends = [&] {
        RenderGraph graph(project, [](const auto& clip) { return evenflow::engine::SelectedAudio{.audio = clip.audio}; });
        CHECK(graph.has_sends_of(project));
        std::vector<TrackId> found;
        for (const SendNode& send : graph.find(track)->sends) {
            found.push_back(send.to);
        }
        return found;
    };
    CHECK(sends().empty());
    project.set_send_level(track, second, -20.0);
    CHECK(sends() == std::vector{second});
    const ModulatorId lfo = project.add_lfo(track);
    const AmountId amount = project.add_offset(lfo, SendLevelDestination{track, first}, 0.0);
    CHECK(sends() == std::vector{first, second});
    project.remove_amount(amount);
    project.set_send_level(track, second, -inf);
    CHECK(sends().empty());
}

TEST_CASE("An LFO moves a Send's level sample by sample, from nothing too",
          "[engine][SEND-3][SEND-7][MOD-13]")
{
    Mix mix;
    const TrackId track = mix.unheard(0.5f);
    const TrackId to = mix.project.add_return("Return");
    mix.project.set_send_pre_fader(track, to, true);
    const double base = GENERATE(-inf, -9.0);
    CAPTURE(base);
    mix.project.set_send_level(track, to, base);
    const ModulatorId lfo = mix.project.add_lfo(track);
    mix.project.set_lfo_rate(lfo, 5.0);
    (void)mix.project.add_offset(lfo, SendLevelDestination{track, to}, 0.4);
    mix.launch_all();
    const std::vector<float> played = mix.renderer.render(9600)[0];
    const double travel = volume_travel(base, 1.0);
    for (std::size_t n = 0; n < played.size(); ++n) {
        const double moved =
            travel + 0.4 * std::sin(2.0 * std::numbers::pi * 5.0 * static_cast<double>(n) / 48000.0);
        INFO("frame " << n);
        REQUIRE(static_cast<double>(played[n])
                == Approx(0.5 * centre * volume_gain_at(std::clamp(moved, 0.0, 1.0), 1.0))
                       .margin(1e-6));
    }
    CHECK(mix.engine.modulated(SendLevelDestination{track, to}).has_value());
    CHECK(mix.engine.modulated(SendLevelDestination{to, to}) == std::nullopt);
}

TEST_CASE("Adding and removing Returns while they play makes no click", "[engine][SEND-2][RT-2]")
{
    Mix mix;
    const TrackId track = mix.unheard(0.5f);
    mix.launch_all();
    float before = mix.renderer.render(settled_after)[0].back();
    const auto edited = [&](double level) {
        mix.engine.update(mix.project);
        const std::vector<float> after = mix.renderer.render(settled_after)[0];
        CHECK(largest_step(after, before) < click);
        CHECK(static_cast<double>(after.back()) == Approx(level));
        before = after.back();
    };
    const double one = 0.5 * centre;
    const TrackId first = mix.project.add_return("First");
    mix.project.set_send_level(track, first, 0.0);
    mix.project.set_send_pre_fader(track, first, true);
    edited(one);
    const TrackId second = mix.project.add_return("Second");
    mix.project.set_send_level(track, second, -6.0);
    mix.project.set_send_pre_fader(track, second, true);
    edited(one * (1.0 + db_to_gain(-6.0)));
    mix.project.set_send_level(first, second, 0.0);
    edited(one * (1.0 + db_to_gain(-6.0) + centre));
    mix.project.remove_track(second);
    edited(one);
    mix.project.remove_track(first);
    edited(0.0);
}

TEST_CASE("Removing a track that sends fades its sound in the Return too", "[engine][SEND-2][RT-2]")
{
    Mix mix;
    const TrackId track = mix.unheard(0.5f);
    const TrackId to = mix.project.add_return("Return");
    mix.project.set_send_level(track, to, 0.0);
    mix.project.set_send_pre_fader(track, to, true);
    mix.launch_all();
    const float before = mix.renderer.render(settled_after)[0].back();
    REQUIRE(before > 0.3f);
    mix.project.remove_track(track);
    mix.engine.update(mix.project);
    const std::vector<float> after = mix.renderer.render(settled_after)[0];
    CHECK(largest_step(after, before) < click);
    CHECK(after.back() == 0.0f);
}

TEST_CASE("A sound goes round a loop of two Returns one block late each time",
          "[engine][SEND-6][LAT-5][RT-3]")
{
    const std::size_t threads = GENERATE(std::size_t{1}, std::size_t{8});
    // The last is longer than the engine renders in one go.
    const std::uint32_t block = GENERATE(32u, 64u, 480u, 6000u);
    CAPTURE(threads, block);
    Mix mix(block);
    mix.engine.set_render_threads(threads);
    const TrackId track = mix.impulse(10);
    const TrackId first = mix.project.add_return("First");
    const TrackId second = mix.project.add_return("Second");
    mix.send_all(track, first);
    mix.project.set_send_level(first, second, -3.0);
    mix.project.set_send_level(second, first, -2.0);
    mix.launch_all();

    const std::size_t rounds = 4;
    std::vector<float> played;
    // A device may ask for less than its longest block: the loop is no shorter for it.
    const std::size_t shorter = GENERATE(0u, 7u);
    while (played.size() < rounds * block) {
        const std::vector<float> more =
            mix.renderer.render(shorter != 0 ? std::min<std::size_t>(block - shorter, 1000)
                                             : block)[0];
        played.insert(played.end(), more.begin(), more.end());
    }
    played.resize(rounds * block);
    std::vector<float> expected(played.size(), 0.0f);
    const double there = centre * db_to_gain(-3.0);
    const double back = centre * db_to_gain(-2.0);
    double level = 1.0;
    for (std::size_t round = 0; round < rounds; ++round) {
        expected[10 + round * block] = static_cast<float>(level * (centre + there * centre));
        level *= there * back;
    }
    CHECK(sounding(played) == sounding(expected));
    for (const std::size_t n : sounding(expected)) {
        CHECK(played[n] == Approx(expected[n]));
    }
}

TEST_CASE("A Return sends to itself one block later", "[engine][SEND-6][LAT-5]")
{
    Mix mix;
    const TrackId track = mix.impulse(63);
    const TrackId to = mix.project.add_return("Return");
    mix.send_all(track, to);
    mix.project.set_send_level(to, to, -1.0);
    mix.launch_all();
    const std::vector<float> played = mix.renderer.render(64 * 5)[0];
    REQUIRE(sounding(played) == std::vector<std::size_t>{63, 127, 191, 255, 319});
    for (std::size_t round = 0; round < 5; ++round) {
        CHECK(played[63 + round * 64]
              == Approx(centre * std::pow(centre * db_to_gain(-1.0), static_cast<double>(round))));
    }
}

TEST_CASE("Which Send of a loop is late depends only on the order of the Returns",
          "[engine][SEND-6]")
{
    const bool made_first = GENERATE(true, false);
    const bool comes_first = GENERATE(true, false);
    CAPTURE(made_first, comes_first);
    Mix mix;
    const TrackId track = mix.impulse(10);
    TrackId one{};
    TrackId two{};
    (made_first ? one : two) = mix.project.add_return("Return");
    (made_first ? two : one) = mix.project.add_return("Return");
    // Only the other one is heard.
    mix.send_all(track, one);
    mix.send_all(one, two);
    mix.send_all(two, one);
    mix.project.set_track_volume(one, -inf);
    const std::size_t place = mix.project.tracks().size() - 2;
    mix.project.move_track(one, comes_first ? place : place + 1);
    mix.launch_all();
    const std::vector<std::size_t> heard = sounding(mix.renderer.render(192)[0]);
    CHECK(heard
          == (comes_first ? std::vector<std::size_t>{10, 74, 138}
                          : std::vector<std::size_t>{74, 138}));
}

TEST_CASE("A Send at -inf closes no loop", "[engine][SEND-7]")
{
    Mix mix;
    const TrackId track = mix.impulse(10);
    const TrackId first = mix.project.add_return("First");
    const TrackId second = mix.project.add_return("Second");
    mix.project.set_send_level(first, second, -inf);
    mix.send_all(track, second);
    mix.send_all(second, first);
    mix.project.set_track_volume(second, -inf);
    mix.launch_all();
    CHECK(sounding(mix.renderer.render(192)[0]) == std::vector<std::size_t>{10});
}

TEST_CASE("A loop falls silent, and starts anew with the device", "[engine][SEND-6][SIG-3]")
{
    Mix mix;
    const TrackId track = mix.impulse(10);
    const TrackId to = mix.project.add_return("Return");
    mix.send_all(track, to);
    mix.project.set_send_level(to, to, -40.0);
    mix.launch_all();
    REQUIRE(sounding(mix.renderer.render(128)[0]) == std::vector<std::size_t>{10, 74});
    // What was on its way round is not for the next device.
    OfflineRenderer next(mix.engine, {.sample_rate = 48000.0,
                                      .max_block_frames = 128,
                                      .output_channels = 2});
    CHECK(sounding(next.render(1280)[0]).empty());
}

TEST_CASE("A loop that grows without end is silenced, reset and named",
          "[engine][SEND-6][SIG-2][SIG-5]")
{
    Mix mix;
    const TrackId track = mix.impulse(10);
    const TrackId first = mix.project.add_return("First");
    const TrackId second = mix.project.add_return("Second");
    const TrackId beside = mix.project.add_return("Beside");
    mix.send_all(track, first);
    mix.send_all(first, second);
    mix.send_all(second, first);
    mix.send_all(second, beside);
    // The first makes it louder each time round. Each has something to reset.
    const auto add_utility = [&](TrackId to, double gain_db) {
        const DeviceId utility = mix.project.add_device(to, EffectDevice::of(EffectKind::utility));
        mix.project.set_effect_setting(to, utility, UtilitySetting::gain, gain_db);
    };
    add_utility(first, 24.0);
    add_utility(second, 0.0);
    add_utility(beside, 0.0);
    add_utility(main_track, 0.0);
    mix.launch_all();

    float loudest = 0.0f;
    std::size_t last = 0;
    for (std::size_t at = 0; at < 100; ++at) {
        const std::vector<float> played = mix.renderer.render(64)[0];
        for (const float sample : played) {
            REQUIRE(std::isfinite(sample));
            loudest = std::max(loudest, std::abs(sample));
            last = sample != 0.0f ? at : last;
        }
    }
    // Finite levels are not limited, however high (SIG-2).
    CHECK(loudest > 1e12f);
    // 24 dB more each time are 300 dB after 13 times, and nothing is left of them.
    CHECK(last >= 11);
    CHECK(last <= 14);
    const std::optional<Problem> problem = mix.engine.pop_problem();
    REQUIRE(problem);
    CHECK(problem->kind == ProblemKind::broken_loop);
    CHECK(problem->subject == static_cast<std::uint32_t>(second));
    CHECK(problem->detail == static_cast<std::int64_t>(first));
    CHECK_FALSE(mix.engine.pop_problem());
}

TEST_CASE("A loop that is silenced starts anew with what goes into it", "[engine][SEND-6][SIG-5]")
{
    Mix mix;
    const TrackId track = mix.unheard(0.5f);
    const TrackId to = mix.project.add_return("Return");
    mix.send_all(track, to);
    mix.send_all(to, to);
    const DeviceId utility = mix.project.add_device(to, EffectDevice::of(EffectKind::utility));
    mix.project.set_effect_setting(to, utility, UtilitySetting::gain, 24.0);
    mix.launch_all();
    std::size_t times = 0;
    for (std::size_t at = 0; at < 100; ++at) {
        const std::vector<float> played = mix.renderer.render(64)[0];
        CHECK(std::ranges::all_of(played, [](float sample) { return std::isfinite(sample); }));
        while (const std::optional<Problem> problem = mix.engine.pop_problem()) {
            CHECK(problem->kind == ProblemKind::broken_loop);
            ++times;
        }
    }
    CHECK(times > 4);
    CHECK(times < 12);
    // Once it is turned down, what is in it dies away by 6 dB each time, from up to
    // 300, and it plays as it would have from the start.
    mix.project.set_effect_setting(to, utility, UtilitySetting::gain, 0.0);
    mix.project.set_send_level(to, to, -6.0);
    mix.engine.update(mix.project);
    (void)mix.renderer.render(std::size_t{100} * 64);
    CHECK(mix.settled() == Approx(0.5 * centre / (1.0 - db_to_gain(-6.0))).epsilon(1e-4));
}

TEST_CASE("Edits of a loop that plays make no click", "[engine][SEND-6][RT-2]")
{
    // Shorter and longer than an edit's fade.
    const std::uint32_t block = GENERATE(32u, 64u, 512u);
    CAPTURE(block);
    Mix mix(block);
    const TrackId track = mix.unheard(0.1f);
    const TrackId first = mix.project.add_return("First");
    const TrackId second = mix.project.add_return("Second");
    mix.send_all(track, first);
    mix.project.set_send_level(first, second, -6.0);
    mix.launch_all();
    // Enough rounds to settle.
    const std::size_t long_enough = 12 * std::size_t{block} + settled_after;
    float before = mix.renderer.render(long_enough)[0].back();
    const auto edited = [&](const char* what, double level) {
        INFO(what);
        mix.engine.update(mix.project);
        const std::vector<float> after = mix.renderer.render(long_enough)[0];
        CHECK(largest_step(after, before) < click);
        CHECK(static_cast<double>(after.back()) == Approx(level).epsilon(1e-4));
        before = after.back();
    };
    const double once = centre * db_to_gain(-6.0);
    // What the first has in it while the loop is closed, and what both put out.
    const double in_loop = 0.1 / (1.0 - once * once);
    const double both = in_loop * centre * (1.0 + once);
    mix.project.set_send_level(second, first, -6.0);
    edited("closing it", both);
    mix.project.move_track(second, mix.project.tracks().size() - 2);
    edited("the other Send closes it", both);
    mix.project.set_send_level(second, first, -inf);
    edited("opening it at the Send in time", 0.1 * centre * (1.0 + once));
    mix.project.set_send_level(second, first, -6.0);
    edited("closing it again", both);
    mix.project.set_send_level(first, second, -inf);
    edited("opening it at the late Send", 0.1 * centre);
    mix.project.set_send_level(first, second, -6.0);
    edited("closing it once more", both);
    mix.project.set_send_level(first, first, -20.0);
    edited("another loop in it",
           0.1 / (1.0 - once * once - centre * db_to_gain(-20.0)) * centre * (1.0 + once));
    mix.project.remove_track(second);
    edited("taking one Return out of it", 0.1 / (1.0 - centre * db_to_gain(-20.0)) * centre);
    mix.project.remove_track(first);
    edited("and the other", 0.0);
}
