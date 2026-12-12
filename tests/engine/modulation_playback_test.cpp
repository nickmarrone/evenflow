// SPDX-License-Identifier: AGPL-3.0-or-later

// An LFO driving a track's volume, rendered offline through the engine
// (MOD-1, MOD-2, MOD-6, MOD-13, LFO-1, LFO-2, MIX-8, RT-2).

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
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

constexpr double sample_rate = 48000.0;
constexpr double inf = std::numeric_limits<double>::infinity();
const AudioFormat stereo{.sample_rate = sample_rate, .max_block_frames = 64, .output_channels = 2};
constexpr float level = 0.5f;
const double centre = pan_gains(0.0).left;

// One sine LFO's output at frame `n` counted from when it started.
double sine(double rate_hz, std::size_t n)
{
    return std::sin(2.0 * std::numbers::pi * rate_hz * static_cast<double>(n) / sample_rate);
}

// What a centred track of constant `level` plays at a travel.
double played_at(double travel)
{
    return static_cast<double>(level) * centre * volume_gain_at(travel);
}

// Audio Tracks each playing a long constant clip from their first Slot, and an
// engine playing them; launches take effect at once.
struct Modulated {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;

    Modulated() { project.set_launch_quantization(LaunchQuantization::none()); }

    TrackId add(double volume_db)
    {
        const std::string name = "clip" + std::to_string(tracks.size());
        tracks.push_back(project.add_audio_track(name));
        project.set_track_volume(tracks.back(), volume_db);
        const auto file =
            sources.write(name + ".wav", float_wav_file(48000, {std::vector<float>(48000, level)}));
        clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
        return tracks.back();
    }

    ModulatorId lfo(TrackId track, double rate_hz)
    {
        const ModulatorId id = project.add_lfo(track);
        project.set_lfo_rate(id, rate_hz);
        return id;
    }

    void launch_all()
    {
        for (std::size_t t = 0; t < tracks.size(); ++t) {
            REQUIRE(engine.launch_clip(tracks[t], clips[t]));
        }
    }
};

// Checks every frame of `played` against `expected(n)` for frames from
// `first` on, counting frames from `offset`.
template <typename Expected>
void check_frames(const RenderedChannels& played, std::size_t offset, Expected expected)
{
    for (std::size_t n = 0; n < played[0].size(); ++n) {
        const double want = expected(offset + n);
        INFO("frame " << offset + n);
        REQUIRE(static_cast<double>(played[0][n]) == Approx(want).margin(1e-7));
        REQUIRE(played[1][n] == played[0][n]);
    }
}

} // namespace

TEST_CASE("The rendered volume follows the LFO sample by sample",
          "[engine][MOD-13][MOD-1][MOD-2][LFO-2][MIX-8]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    const ModulatorId lfo = mix.lfo(track, 5.0);
    (void)mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.3);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(9600);

    const double base = volume_travel(-6.0);
    check_frames(played, 0, [&](std::size_t n) { return played_at(base + 0.3 * sine(5.0, n)); });
    // It moves, a lot: from well below to well above the fader's level.
    const auto [low, high] = std::minmax_element(played[0].begin(), played[0].end());
    CHECK(static_cast<double>(*low) < played_at(base) * 0.3);
    CHECK(static_cast<double>(*high) > played_at(base) * 2.0);
}

TEST_CASE("A track without Amounts plays exactly as before", "[engine][MOD-1][MIX-1]")
{
    Modulated mix;
    const TrackId plain = mix.add(-6.0);
    const TrackId modulated = mix.add(-6.0);
    // An LFO on the plain track with nothing to drive, and one on the other.
    (void)mix.lfo(plain, 5.0);
    const ModulatorId lfo = mix.lfo(modulated, 5.0);
    (void)mix.project.add_offset(lfo, TrackVolumeDestination{modulated}, 0.3);
    mix.project.set_track_pan(modulated, 1.0);
    mix.project.set_track_pan(plain, -1.0);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(2000);
    // Hard left: the plain track alone, exactly the fader's gain.
    const float expected = static_cast<float>(static_cast<double>(level) * db_to_gain(-6.0));
    CHECK(std::all_of(played[0].begin(), played[0].end(),
                      [expected](float sample) { return sample == expected; }));
    CHECK(mix.engine.modulated_volume_db(plain) == std::nullopt);
}

TEST_CASE("The LFO carries on through an edit that replaces the render graph",
          "[engine][MOD-13][RT-2][LFO-1]")
{
    Modulated mix;
    const TrackId track = mix.add(-3.0);
    const ModulatorId lfo = mix.lfo(track, 7.0);
    (void)mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const double base = volume_travel(-3.0);
    const auto expected = [&](std::size_t n) { return played_at(base + 0.25 * sine(7.0, n)); };

    check_frames(renderer.render(1000), 0, expected);
    // A new graph: a track added and renamed. Phase and strength go on.
    (void)mix.project.add_audio_track("Other");
    mix.project.rename_track(track, "Renamed");
    mix.engine.update(mix.project);
    check_frames(renderer.render(3000), 1000, expected);
}

TEST_CASE("The modulated volume is clamped to its range at both ends", "[engine][MOD-1][MIX-8]")
{
    Modulated mix;
    const TrackId top = mix.add(MixerStrip::max_volume_db);
    const TrackId bottom = mix.add(-inf);
    const ModulatorId up = mix.lfo(top, 10.0);
    const ModulatorId down = mix.lfo(bottom, 10.0);
    (void)mix.project.add_offset(up, TrackVolumeDestination{top}, 1.0);
    (void)mix.project.add_offset(down, TrackVolumeDestination{bottom}, 0.5);
    mix.project.set_track_pan(top, -1.0);
    mix.project.set_track_pan(bottom, 1.0);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(4800);

    std::size_t at_top = 0;
    std::size_t silent = 0;
    for (std::size_t n = 0; n < 4800; ++n) {
        const double lfo = sine(10.0, n);
        INFO("frame " << n);
        // Hard-panned, so each side is one track at unity pan.
        const double left = static_cast<double>(level) * volume_gain_at(1.0 + lfo);
        const double right = static_cast<double>(level) * volume_gain_at(0.5 * lfo);
        REQUIRE(static_cast<double>(played[0][n]) == Approx(left).margin(1e-7));
        REQUIRE(static_cast<double>(played[1][n]) == Approx(right).margin(1e-7));
        if (lfo > 0.0) {
            REQUIRE(played[0][n] == static_cast<float>(static_cast<double>(level) * max_volume_gain));
            ++at_top;
        }
        if (lfo < 0.0) {
            REQUIRE(played[1][n] == 0.0f);
            ++silent;
        }
    }
    CHECK(at_top > 2000);
    CHECK(silent > 2000);
}

TEST_CASE("Two Offsets on one volume add", "[engine][MOD-1][MOD-9]")
{
    Modulated mix;
    const TrackId track = mix.add(-12.0);
    const ModulatorId slow = mix.lfo(track, 3.0);
    const ModulatorId fast = mix.lfo(track, 11.0);
    (void)mix.project.add_offset(slow, TrackVolumeDestination{track}, 0.2);
    (void)mix.project.add_offset(fast, TrackVolumeDestination{track}, -0.15);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const double base = volume_travel(-12.0);
    check_frames(renderer.render(4800), 0, [&](std::size_t n) {
        return played_at(base + 0.2 * sine(3.0, n) - 0.15 * sine(11.0, n));
    });
}

TEST_CASE("A new Amount and a fader move on a modulated track never step the sound",
          "[engine][MOD-10][MIX-1][RT-2]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    // The LFO runs from the start, so it is near its peak when mapped.
    const ModulatorId lfo = mix.lfo(track, 20.0);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    std::vector<float> all = renderer.render(640)[0];
    const auto append = [&all](const RenderedChannels& more) {
        all.insert(all.end(), more[0].begin(), more[0].end());
    };
    CHECK(sine(20.0, 640) > 0.99);

    (void)mix.project.add_offset(lfo, TrackVolumeDestination{track}, 1.0);
    mix.engine.update(mix.project);
    append(renderer.render(4800));
    mix.project.set_track_volume(track, 6.0);
    mix.engine.update_mixer(mix.project);
    append(renderer.render(4800));

    // A full-strength 20 Hz sweep moves at most a few thousandths a frame; a
    // step would be far more.
    double largest = 0.0;
    for (std::size_t n = 1; n < all.size(); ++n) {
        largest = std::max(largest, std::abs(static_cast<double>(all[n] - all[n - 1])));
    }
    CHECK(largest < 0.01);
    // And the Amount did take hold.
    const auto [low, high] = std::minmax_element(all.begin() + 2000, all.end());
    CHECK(*high - *low > 0.3f);
}

TEST_CASE("The engine publishes a modulated volume's current value", "[engine][MOD-6]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    const ModulatorId lfo = mix.lfo(track, 2.0);
    (void)mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.25);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const double base = volume_travel(-6.0);

    std::vector<double> seen;
    for (std::size_t block = 1; block <= 4; ++block) {
        (void)renderer.render(3200);
        const std::optional<double> value = mix.engine.modulated_volume_db(track);
        REQUIRE(value.has_value());
        // The value at the last frame rendered.
        const double travel = base + 0.25 * sine(2.0, block * 3200 - 1);
        CHECK(*value == Approx(volume_db_at(travel)).margin(1e-9));
        seen.push_back(*value);
    }
    CHECK(seen[0] != seen[1]);
}

TEST_CASE("Taking a volume's last Amount away puts the fader's level back without a step",
          "[engine][MOD-10][MIX-1][RT-2]")
{
    Modulated mix;
    // Away from 0 dB, so a gain that lost the fader's level would show.
    const TrackId track = mix.add(-12.0);
    const ModulatorId lfo = mix.lfo(track, 20.0);
    // At no strength the modulated volume is the fader's, so nothing should
    // move when the Amount goes.
    const AmountId amount = mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.0);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    std::vector<float> all = renderer.render(640)[0];
    mix.project.remove_amount(amount);
    mix.engine.update(mix.project);
    const auto after = renderer.render(4800)[0];
    all.insert(all.end(), after.begin(), after.end());

    const double fader = played_at(volume_travel(-12.0));
    for (std::size_t n = 0; n < all.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(static_cast<double>(all[n]) == Approx(fader).margin(1e-6));
    }
}

TEST_CASE("An Amount taken away at the top of its swing does not step the sound",
          "[engine][MOD-12][MIX-1][RT-2]")
{
    // With its LFO, or without.
    const bool with_lfo = GENERATE(false, true);
    Modulated mix;
    const TrackId track = mix.add(-12.0);
    const ModulatorId lfo = mix.lfo(track, 20.0);
    const AmountId amount = mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.4);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    std::vector<float> all = renderer.render(640)[0];
    CHECK(sine(20.0, 640) > 0.99);
    if (with_lfo) {
        mix.project.remove_lfo(lfo);
    } else {
        mix.project.remove_amount(amount);
    }
    mix.engine.update(mix.project);
    const auto after = renderer.render(4800)[0];
    all.insert(all.end(), after.begin(), after.end());

    double largest = 0.0;
    for (std::size_t n = 1; n < all.size(); ++n) {
        largest = std::max(largest, std::abs(static_cast<double>(all[n] - all[n - 1])));
    }
    CHECK(largest < 0.01);
    // And it ends on exactly what the fader gives.
    const double fader = static_cast<double>(level) * (db_to_gain(-12.0) * centre);
    CHECK(all.back() == static_cast<float>(fader));
    CHECK(mix.engine.modulated_volume_db(track) == std::nullopt);
}

TEST_CASE("A volume modulated again starts from where its fader is now",
          "[engine][MOD-10][MIX-1][RT-2]")
{
    Modulated mix;
    const TrackId track = mix.add(-24.0);
    const ModulatorId lfo = mix.lfo(track, 20.0);
    const AmountId amount = mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.0);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(640);
    mix.project.remove_amount(amount);
    mix.engine.update(mix.project);
    (void)renderer.render(64);
    mix.project.set_track_volume(track, -6.0);
    mix.engine.update_mixer(mix.project);
    (void)renderer.render(960);

    (void)mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.0);
    mix.engine.update(mix.project);
    check_frames(renderer.render(960), 0,
                 [&](std::size_t) { return played_at(volume_travel(-6.0)); });
}

TEST_CASE("A modulated volume on a track playing nothing still follows its fader",
          "[engine][MOD-6][MIX-1][SIG-3]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    const ModulatorId lfo = mix.lfo(track, 2.0);
    (void)mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.0);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    // Nothing launched: the track adds nothing, but its volume moves on with
    // the clock all the same, reaching the fader within the frames that pass.
    (void)renderer.render(640);
    mix.project.set_track_volume(track, -18.0);
    mix.engine.update_mixer(mix.project);
    (void)renderer.render(960);
    const std::optional<double> value = mix.engine.modulated_volume_db(track);
    REQUIRE(value.has_value());
    CHECK(*value == Approx(-18.0).margin(1e-6));
}

TEST_CASE("LFOs on another track and on the Project move a track's volume together",
          "[engine][MOD-11][MOD-13][LFO-1]")
{
    Modulated mix;
    const TrackId from = mix.add(0.0);
    const TrackId to = mix.add(-6.0);
    const ModulatorId other = mix.lfo(from, 5.0);
    const ModulatorId projects = mix.project.add_lfo();
    mix.project.set_lfo_rate(projects, 3.0);
    (void)mix.project.add_offset(other, TrackVolumeDestination{to}, 0.2);
    (void)mix.project.add_offset(projects, TrackVolumeDestination{to}, 0.1);
    // Only the modulated track plays: the Source's is silent, and its LFO runs.
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    REQUIRE(mix.engine.launch_clip(to, mix.clips[1]));
    const double base = volume_travel(-6.0);
    check_frames(renderer.render(4800), 0, [&](std::size_t n) {
        return played_at(base + 0.2 * sine(5.0, n) + 0.1 * sine(3.0, n));
    });

    // An edit elsewhere: both carry on.
    mix.project.rename_track(from, "Renamed");
    mix.engine.update(mix.project);
    check_frames(renderer.render(4800), 4800, [&](std::size_t n) {
        return played_at(base + 0.2 * sine(5.0, n) + 0.1 * sine(3.0, n));
    });
}

TEST_CASE("A Range mapping plays the volume between its ends, whatever the fader says",
          "[engine][MOD-3][MOD-5][MOD-13][MIX-8]")
{
    Modulated mix;
    const TrackId track = mix.add(-30.0);
    const ModulatorId lfo = mix.lfo(track, 5.0);
    const AmountId amount = mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.3);
    mix.project.set_amount_range(amount, 0.0, -24.0); // inverted
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(9600);
    const double minimum = volume_travel(0.0);
    const double maximum = volume_travel(-24.0);
    check_frames(played, 0, [&](std::size_t n) {
        return played_at(minimum + 0.5 * (sine(5.0, n) + 1.0) * (maximum - minimum));
    });
}
