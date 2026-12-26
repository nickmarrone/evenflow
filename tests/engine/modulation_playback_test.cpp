// SPDX-License-Identifier: AGPL-3.0-or-later

// An LFO driving a track's volume, pan and mute, rendered offline through the
// engine (MIX-6, MOD-1, MOD-2, MOD-6, MOD-13, LFO-1, LFO-2, MIX-8, RT-2).

#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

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
using evenflow::test::mappings_of;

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

// An LFO is worked out every 16 frames and goes straight in between (TOOL-38): how far the
// sound may be from what its curve would make of it.
constexpr double straight = 5e-5;

// Checks every frame of `played` against `expected(n)` for frames from
// `first` on, counting frames from `offset`.
template <typename Expected>
void check_frames(const RenderedChannels& played, std::size_t offset, Expected expected)
{
    for (std::size_t n = 0; n < played[0].size(); ++n) {
        const double want = expected(offset + n);
        INFO("frame " << offset + n);
        REQUIRE(static_cast<double>(played[0][n]) == Approx(want).margin(straight));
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

TEST_CASE("Main's volume follows an LFO sample by sample, and through an edit",
          "[engine][MIX-14][MOD-13]")
{
    Modulated mix;
    const TrackId track = mix.add(0.0);
    mix.project.set_main_volume(-6.0);
    const ModulatorId lfo = mix.lfo(track, 5.0);
    (void)mix.project.add_offset(lfo, MainVolumeDestination{}, 0.3);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const double base = volume_travel(-6.0);
    const auto expected = [&](std::size_t n) { return played_at(base + 0.3 * sine(5.0, n)); };
    check_frames(renderer.render(4800), 0, expected);
    REQUIRE(mix.engine.modulated(MainVolumeDestination{}));
    mix.project.set_track_pan(mix.add(-6.0), 0.5);
    mix.engine.update(mix.project);
    check_frames(renderer.render(4800), 4800, expected);
}

TEST_CASE("An LFO that modulates another's Amount is heard, sample by sample",
          "[engine][MOD-7][MOD-13][MOD-11]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    const ModulatorId wobble = mix.lfo(track, 5.0);
    const ModulatorId slow = mix.project.add_lfo();
    mix.project.set_lfo_rate(slow, 0.5);
    const AmountId amount = mix.project.add_offset(wobble, TrackVolumeDestination{track}, 0.1);
    (void)mix.project.add_offset(slow, AmountDestination{amount}, 0.05);
    mix.engine.update(mix.project);
    CHECK(mix.engine.modulated(AmountDestination{amount}) == std::nullopt); // nothing has played yet
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(24000);

    const double base = volume_travel(-6.0);
    const auto strength = [](std::size_t n) { return 0.1 + 0.1 * sine(0.5, n); };
    check_frames(played, 0, [&](std::size_t n) {
        return played_at(base + strength(n) * sine(5.0, n));
    });
    const std::optional<double> shown = mix.engine.modulated(AmountDestination{amount});
    REQUIRE(shown);
    CHECK(*shown == Approx(strength(23999)).margin(1e-9));
}

TEST_CASE("A document whose Amounts modulate each other in a loop plays", "[engine][MOD-15][MOD-7]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    const ModulatorId lfo = mix.lfo(track, 300.0);
    const AmountId heard = mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.1);
    const AmountId first = mix.project.add_offset(lfo, AmountDestination{heard}, 0.5);
    const AmountId second = mix.project.add_offset(lfo, AmountDestination{first}, 0.5);
    // The app maps onto what is there, so it makes no loop of these, but a
    // document can hold one: the first moves the second in place of the one heard.
    const auto moves = [](AmountId amount) {
        return R"("destination": {"kind": "amount", "amount": )"
               + std::to_string(static_cast<std::uint64_t>(amount)) + "}";
    };
    std::string document = project_document(mix.project);
    const std::size_t at = document.find(moves(heard));
    REQUIRE(at != std::string::npos);
    document.replace(at, moves(heard).size(), moves(second));
    const Project looped = read_project_document(document, mix.folder.path());
    REQUIRE(mappings_of(looped)[1].destination == ModulationDestination{AmountDestination{second}});

    mix.engine.update(looped);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const double base = volume_travel(-6.0);
    check_frames(renderer.render(9600), 0,
                 [&](std::size_t n) { return played_at(base + 0.1 * sine(300.0, n)); });
    for (const AmountId amount : {first, second}) {
        const std::optional<double> strength = mix.engine.modulated(AmountDestination{amount});
        REQUIRE(strength);
        CHECK(std::abs(*strength) <= 1.0);
    }

    // It can be taken apart too, all at once with its LFO.
    Project without = read_project_document(document, mix.folder.path());
    without.remove_amount(first);
    REQUIRE(mappings_of(without).size() == 1);
    CHECK(mappings_of(without)[0].id == heard);
    without = read_project_document(document, mix.folder.path());
    without.remove_modulator(lfo);
    CHECK(mappings_of(without).empty());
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
    CHECK(mix.engine.modulated(TrackVolumeDestination{plain}) == std::nullopt);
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

TEST_CASE("The rendered pan follows the LFO sample by sample",
          "[engine][MIX-6][MIX-2][MOD-13][RT-5]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    mix.project.set_track_pan(track, -0.2);
    const ModulatorId lfo = mix.lfo(track, 5.0);
    // A quarter of the range each way, which is 2 wide; with the volume moving or not.
    const bool volume_too = GENERATE(false, true);
    (void)mix.project.add_offset(lfo, TrackPanDestination{track}, 0.25);
    if (volume_too) {
        (void)mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.3);
    }
    mix.engine.update(mix.project);
    CHECK(mix.engine.modulated(TrackPanDestination{track}) == std::nullopt); // nothing has played yet
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(9600);

    const auto pan = [](std::size_t n) { return -0.2 + 0.5 * sine(5.0, n); };
    for (std::size_t n = 0; n < played[0].size(); ++n) {
        const double angle = (pan(n) + 1.0) * std::numbers::pi / 4.0;
        const double travel = volume_travel(-6.0) + (volume_too ? 0.3 * sine(5.0, n) : 0.0);
        const double sound = static_cast<double>(level) * volume_gain_at(travel);
        INFO("frame " << n);
        REQUIRE(static_cast<double>(played[0][n]) == Approx(sound * std::cos(angle)).margin(straight));
        REQUIRE(static_cast<double>(played[1][n]) == Approx(sound * std::sin(angle)).margin(straight));
    }
    const std::optional<double> shown = mix.engine.modulated(TrackPanDestination{track});
    REQUIRE(shown);
    CHECK(*shown == Approx(pan(9599)).margin(1e-9));
    CHECK(mix.engine.modulated(TrackMuteDestination{track}) == std::nullopt);
}

TEST_CASE("A modulated pan stops at the sides, where the far one is silent",
          "[engine][MIX-6][MOD-1]")
{
    Modulated mix;
    const TrackId track = mix.add(0.0);
    const ModulatorId lfo = mix.lfo(track, 10.0);
    (void)mix.project.add_offset(lfo, TrackPanDestination{track}, 1.0);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(4800);
    std::size_t at_side = 0;
    for (std::size_t n = 0; n < played[0].size(); ++n) {
        INFO("frame " << n);
        if (sine(10.0, n) > 0.53) {
            REQUIRE(played[0][n] == 0.0f);
            REQUIRE(played[1][n] == level);
            ++at_side;
        } else if (sine(10.0, n) < -0.53) {
            REQUIRE(played[0][n] == level);
            REQUIRE(played[1][n] == 0.0f);
            ++at_side;
        }
    }
    CHECK(at_side > 3000);
}

TEST_CASE("An LFO mutes a track and lets it be heard, without a step",
          "[engine][MIX-6][MOD-8][MIX-3]")
{
    Modulated mix;
    const TrackId track = mix.add(0.0);
    const bool muted_by_hand = GENERATE(false, true);
    mix.project.set_track_mute(track, muted_by_hand);
    const ModulatorId lfo = mix.lfo(track, 4.9);
    (void)mix.project.add_offset(lfo, TrackMuteDestination{track}, 1.0);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(19200);

    const double heard = static_cast<double>(level) * centre;
    // Muted from halfway up: an unmuted track at the top of the LFO's swing, and a
    // muted one in all but the bottom of it.
    const auto muted = [&](std::size_t n) {
        return (muted_by_hand ? 1.0 : 0.0) + sine(4.9, n) >= 0.5;
    };
    std::size_t since = 0; // frames since it last changed
    std::size_t silent = 0;
    double largest = 0.0;
    for (std::size_t n = 1; n < played[0].size(); ++n) {
        INFO("frame " << n);
        since = muted(n) == muted(n - 1) ? since + 1 : 0;
        largest = std::max(largest, std::abs(static_cast<double>(played[0][n] - played[0][n - 1])));
        if (since > 480) {
            REQUIRE(static_cast<double>(played[0][n])
                    == Approx(muted(n) ? 0.0 : heard).margin(1e-7));
            silent += muted(n) ? std::size_t{1} : std::size_t{0};
        }
    }
    CHECK(largest < 0.01);
    CHECK(silent > 4000);
    CHECK(silent < 15000);
    CHECK(mix.engine.modulated(TrackMuteDestination{track}) == (muted(19199) ? 1.0 : 0.0));
}

TEST_CASE("A Range mapping takes the place of the pan control and of the Mute button",
          "[engine][MIX-6][MOD-3][MOD-8]")
{
    Modulated mix;
    const TrackId panned = mix.add(0.0);
    const TrackId muted = mix.add(0.0);
    const ModulatorId lfo = mix.lfo(panned, 2.0);
    // Set by hand to what the mappings never are.
    mix.project.set_track_pan(panned, -1.0);
    mix.project.set_track_mute(muted, true);
    mix.project.set_amount_range(mix.project.add_offset(lfo, TrackPanDestination{panned}, 0.5),
                                 1.0, 1.0);
    mix.project.set_amount_range(mix.project.add_offset(lfo, TrackMuteDestination{muted}, 0.5),
                                 0.0, 0.0);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(4800);
    const auto played = renderer.render(64);
    const double side = static_cast<double>(level) * centre;
    CHECK(static_cast<double>(played[0].back()) == Approx(side).margin(1e-7));
    CHECK(static_cast<double>(played[1].back())
          == Approx(side + static_cast<double>(level)).margin(1e-7));
    CHECK(mix.engine.modulated(TrackPanDestination{panned}) == 1.0);
    CHECK(mix.engine.modulated(TrackMuteDestination{muted}) == 0.0);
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
        REQUIRE(static_cast<double>(played[0][n]) == Approx(left).margin(straight));
        REQUIRE(static_cast<double>(played[1][n]) == Approx(right).margin(straight));
        if (lfo > 0.03) {
            REQUIRE(played[0][n] == static_cast<float>(static_cast<double>(level) * max_volume_gain));
            ++at_top;
        }
        if (lfo < -0.03) {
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
        const std::optional<double> value = mix.engine.modulated(TrackVolumeDestination{track});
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
        mix.project.remove_modulator(lfo);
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
    CHECK(mix.engine.modulated(TrackVolumeDestination{track}) == std::nullopt);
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
    const std::optional<double> value = mix.engine.modulated(TrackVolumeDestination{track});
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

TEST_CASE("A module of the Project moves any track, a Return and Main, and a track's own modules",
          "[engine][cv][TOOL-70]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    const TrackId other = mix.add(-6.0);
    const TrackId back = mix.project.add_return("Echo");
    mix.project.set_track_volume(back, -6.0);
    // A steady 5 V, all of the way of what has both sides.
    const ModulatorId steady = mix.project.add_module(Attenuverter{.offset = 5.0}, {});
    const ModulationSource out = ModuleOutput(steady, 0);
    const ModulatorId own = mix.project.add_module(Attenuverter{.channels = {{.level = 1.0}}}, track);
    (void)mix.project.add_offset(out, TrackVolumeDestination{track}, -0.25);
    (void)mix.project.add_offset(out, TrackVolumeDestination{back}, -0.25);
    (void)mix.project.add_offset(out, MainVolumeDestination{}, -0.25);
    (void)mix.project.add_offset(
        out, ModulatorSettingDestination{own, std::size_t{Attenuverter::channel}}, 1.0);
    (void)mix.project.add_offset(ModuleOutput(own, 0), TrackVolumeDestination{other}, -0.25);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(4800);
    const auto moved = [&](const ModulationDestination& to, double base) {
        const std::optional<double> now = mix.engine.modulated(to);
        REQUIRE(now.has_value());
        CHECK(volume_travel(*now) == Approx(volume_travel(base) - 0.25).margin(1e-6));
    };
    moved(TrackVolumeDestination{track}, -6.0);
    moved(TrackVolumeDestination{back}, -6.0);
    moved(MainVolumeDestination{}, 0.0);
    moved(TrackVolumeDestination{other}, -6.0); // through the module of the first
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

TEST_CASE("A synced LFO stays locked to the song across stop and start",
          "[engine][LFO-3][LFO-7][MOD-13]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    const ModulatorId lfo = mix.project.add_lfo(track);
    (void)mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.3);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    const double base = volume_travel(-6.0);
    // After a block that ends `frames` into the song: the last frame's value. A bar
    // is 2 seconds at 120 BPM.
    const auto check_at = [&](std::size_t frames) {
        const double want = volume_db_at(base + 0.3 * sine(0.5, frames - 1));
        CHECK(mix.engine.modulated(TrackVolumeDestination{track}).value() == Approx(want).margin(1e-4));
    };
    REQUIRE(mix.engine.transport().play());
    (void)renderer.render(12800);
    check_at(12800);
    REQUIRE(mix.engine.transport().stop());
    (void)renderer.render(6400);
    check_at(12801); // it stands where the transport does
    REQUIRE(mix.engine.transport().play());
    (void)renderer.render(19200);
    check_at(32000);

    // An edit elsewhere does not move it.
    mix.project.rename_track(track, "Renamed");
    mix.engine.update(mix.project);
    (void)renderer.render(6400);
    check_at(38400);

    // Nor does it run on when retriggered.
    REQUIRE(mix.engine.retrigger_lfo(lfo));
    (void)renderer.render(6400);
    check_at(44800);
}

TEST_CASE("A free LFO starts again when the transport starts and when retriggered",
          "[engine][LFO-8][MOD-13]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    const ModulatorId lfo = mix.lfo(track, 1.0);
    (void)mix.project.add_offset(lfo, TrackVolumeDestination{track}, 0.3);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    const double base = volume_travel(-6.0);
    const auto check_since_start = [&](std::size_t frames) {
        const double want = volume_db_at(base + 0.3 * sine(1.0, frames - 1));
        CHECK(mix.engine.modulated(TrackVolumeDestination{track}).value() == Approx(want).margin(1e-6));
    };
    (void)renderer.render(6400);
    check_since_start(6400);
    REQUIRE(mix.engine.transport().play());
    (void)renderer.render(3200);
    check_since_start(3200);
    REQUIRE(mix.engine.transport().stop());
    (void)renderer.render(3200);
    check_since_start(6400); // it runs on
    REQUIRE(mix.engine.retrigger_lfo(lfo));
    REQUIRE(mix.engine.retrigger_lfo(ModulatorId{999})); // none of this Project's
    (void)renderer.render(640);
    check_since_start(640);
}

TEST_CASE("A step sequencer moves a track's volume step by step, locked to the song",
          "[engine][SEQ-1][SEQ-3][MOD-13]")
{
    Modulated mix;
    const TrackId track = mix.add(-6.0);
    const ModulatorId sequencer = mix.project.add_step_sequencer(track);
    Modulator settings = mix.project.modulator(sequencer);
    StepSequencer steps;
    steps.count = 4;
    steps.steps = {0.0, 1.0, -1.0, 0.5};
    settings.kind = steps;
    mix.project.set_modulator(settings);
    (void)mix.project.add_offset(sequencer, TrackVolumeDestination{track}, 0.3);
    mix.engine.update(mix.project);
    OfflineRenderer renderer(mix.engine, stereo);
    const double base = volume_travel(-6.0);
    // A 1/16 note is 6000 frames at 120 BPM.
    const auto check = [&](double step) {
        CHECK(mix.engine.modulated(TrackVolumeDestination{track}).value()
              == Approx(volume_db_at(base + 0.3 * step)).margin(1e-6));
    };
    REQUIRE(mix.engine.transport().play());
    (void)renderer.render(6400);
    check(1.0);
    (void)renderer.render(6400);
    check(-1.0);
    REQUIRE(mix.engine.transport().stop());
    (void)renderer.render(12800);
    check(-1.0); // it stands where the transport does
    REQUIRE(mix.engine.transport().play());
    (void)renderer.render(6400);
    check(0.5);
    (void)renderer.render(6400);
    check(0.0);
}

TEST_CASE("A random Modulator moves a track's volume, and reseeding it does not click",
          "[engine][RND-5][RND-8][MOD-13]")
{
    const auto played = [](bool reseeded) {
        Modulated mix;
        const TrackId track = mix.add(-6.0);
        const ModulatorId random = mix.project.add_random(track);
        Modulator settings = mix.project.modulator(random);
        settings.kind = RandomModulator{.length = {.bars = 0, .note = 16}};
        mix.project.set_modulator(settings);
        (void)mix.project.add_offset(random, TrackVolumeDestination{track}, 0.3);
        mix.engine.update(mix.project);
        OfflineRenderer renderer(mix.engine, stereo);
        std::vector<double> volumes;
        const auto render = [&] {
            for (int n = 0; n < 100; ++n) {
                (void)renderer.render(64);
                volumes.push_back(mix.engine.modulated(TrackVolumeDestination{track}).value());
            }
        };
        REQUIRE(mix.engine.transport().play());
        render();
        if (reseeded) {
            settings.random()->sequence = 5;
            mix.project.set_modulator(settings);
            mix.engine.update(mix.project);
        }
        render();
        return volumes;
    };
    const auto kept = played(false);
    CHECK(played(false) == kept); // the same each time
    const auto reseeded = played(true);
    CHECK(std::vector(reseeded.begin(), reseeded.begin() + 100)
          == std::vector(kept.begin(), kept.begin() + 100));
    CHECK(reseeded.back() != kept.back());
    CHECK(kept.front() != kept.back());
}
