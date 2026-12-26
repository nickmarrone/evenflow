// SPDX-License-Identifier: AGPL-3.0-or-later

// The mixer strips and the mix into Main, rendered offline through the engine
// (MIX-1..4, MIX-7, SIG-2, SIG-4, TRK-4, TRK-13).

#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/main_outputs.hpp>
#include <evenflow/engine/metronome.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Approx;
using evenflow::engine::AudioFormat;
using evenflow::engine::ClipId;
using evenflow::engine::db_to_gain;
using evenflow::engine::Engine;
using evenflow::engine::LaunchQuantization;
using evenflow::engine::MainOutputs;
using evenflow::engine::MixerStrip;
using evenflow::engine::OfflineRenderer;
using evenflow::engine::pan_gains;
using evenflow::engine::Project;
using evenflow::engine::TrackId;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::set_outputs;

namespace {

constexpr double sample_rate = 48000.0;
constexpr double inf = std::numeric_limits<double>::infinity();
const AudioFormat stereo{.sample_rate = sample_rate, .max_block_frames = 64, .output_channels = 2};
// Long enough for any ramp to have finished (a few milliseconds).
constexpr std::size_t settled_after = 960; // 20 ms

using Channels = std::vector<std::vector<float>>;

// A centred track's gain on each side: 3 dB below hard left or right (MIX-2).
const double centre = pan_gains(0.0).left;

// What a centred track at 0 dB makes of `level`, as the engine computes it.
float centred(double level)
{
    return static_cast<float>(level * centre);
}

std::vector<float> constant(std::size_t frames, float value)
{
    return std::vector<float>(frames, value);
}

bool all_equal(const std::vector<float>& samples, std::size_t from, std::size_t to, float value)
{
    return std::all_of(samples.begin() + static_cast<std::ptrdiff_t>(from),
                       samples.begin() + static_cast<std::ptrdiff_t>(to),
                       [value](float sample) { return sample == value; });
}

// A Project of Audio Tracks, each with one clip in its first Slot, and an
// engine playing it. Launches take effect at once.
struct Mix {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    std::vector<TrackId> tracks;
    std::vector<ClipId> clips;

    Mix() { project.set_launch_quantization(LaunchQuantization::none()); }

    // Adds a track playing `channels` (one or two) from its first Slot.
    std::size_t add(const Channels& channels)
    {
        const std::string name = "clip" + std::to_string(tracks.size());
        tracks.push_back(project.add_audio_track(name));
        const auto file = sources.write(name + ".wav", float_wav_file(48000, channels));
        clips.push_back(project.import_audio_clip(tracks.back(), 0, file).id);
        return tracks.size() - 1;
    }

    void start()
    {
        engine.update(project);
    }

    // Launches every clip.
    void launch_all()
    {
        for (std::size_t t = 0; t < tracks.size(); ++t) {
            REQUIRE(engine.launch_clip(tracks[t], clips[t]));
        }
    }
};

} // namespace

TEST_CASE("A sum of 64 tracks is bit-exact against a 64-bit reference",
          "[engine][SIG-4][TRK-13][MIX-7]")
{
    constexpr std::size_t track_count = 64;
    constexpr std::size_t frames = 2000;
    Mix mix;

    // Samples spread over several magnitudes, so that adding them in 32 bits
    // would round and adding them in 64 bits does not.
    std::vector<std::vector<float>> left(track_count);
    std::vector<std::vector<float>> right(track_count);
    std::uint32_t seed = 12345;
    const auto random = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / static_cast<float>(1u << 24) * 2.0f - 1.0f;
    };
    for (std::size_t t = 0; t < track_count; ++t) {
        for (std::size_t n = 0; n < frames; ++n) {
            const float scale = (n + t) % 3 == 0 ? 1.0f : (n + t) % 3 == 1 ? 1e-4f : 1e-7f;
            left[t].push_back(random() * scale);
            right[t].push_back(random() * scale);
        }
        (void)mix.add({left[t], right[t]});
    }
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(frames);

    // The reference: the same tracks, in order, in 64-bit accumulators, rounded
    // to 32 bits once at the end.
    std::size_t differing_from_32_bit = 0;
    for (std::size_t n = 0; n < frames; ++n) {
        double reference_left = 0.0;
        double reference_right = 0.0;
        float narrow_left = 0.0f;
        for (std::size_t t = 0; t < track_count; ++t) {
            reference_left += centre * static_cast<double>(left[t][n]);
            reference_right += centre * static_cast<double>(right[t][n]);
            narrow_left += centred(static_cast<double>(left[t][n]));
        }
        REQUIRE(played[0][n] == static_cast<float>(reference_left));
        REQUIRE(played[1][n] == static_cast<float>(reference_right));
        differing_from_32_bit += narrow_left != static_cast<float>(reference_left) ? 1 : 0;
    }
    // The test could tell: summing in 32 bits would have given other samples.
    CHECK(differing_from_32_bit > 0);
}

TEST_CASE("Nothing clips inside the mix", "[engine][SIG-2][SIG-4]")
{
    Mix mix;
    for (int t = 0; t < 4; ++t) {
        (void)mix.add({constant(4000, 0.9f)});
    }
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(2000);
    // Four 0.9 at the centre sum to 2.55, well past 0 dBFS, and reach the
    // device intact.
    const float sum = centred(4.0 * static_cast<double>(0.9f));
    CHECK(sum > 2.5f);
    CHECK(all_equal(played[0], 0, 2000, sum));
    CHECK(all_equal(played[1], 0, 2000, sum));

    // Main's volume works on the whole sum, so turning it down brings the
    // peak back under: the loud mix was never clipped on the way.
    mix.project.set_main_volume(-12.0);
    mix.engine.update_mixer(mix.project);
    const auto lowered = renderer.render(2000);
    CHECK(lowered[0].back() == Approx(static_cast<double>(sum) * db_to_gain(-12.0)).epsilon(1e-6));
}

TEST_CASE("A track at its defaults plays its clip 3 dB down on both sides",
          "[engine][MIX-1][MIX-2][TRK-4]")
{
    Mix mix;
    const std::vector<float> samples{0.5f, -0.25f, 0.125f, 0.75f};
    (void)mix.add({samples});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto played = renderer.render(4);
    std::vector<float> expected;
    for (const float sample : samples) {
        expected.push_back(centred(static_cast<double>(sample)));
    }
    CHECK(played[0] == expected);
    CHECK(played[1] == expected);
}

TEST_CASE("Volume scales a track from -inf to +6 dB", "[engine][MIX-1]")
{
    Mix mix;
    const std::size_t track = mix.add({constant(48000, 0.25f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(100);

    const auto level = [&](double db) {
        mix.project.set_track_volume(mix.tracks[track], db);
        mix.engine.update_mixer(mix.project);
        (void)renderer.render(settled_after);
        return renderer.render(64);
    };
    const auto six = level(6.0);
    CHECK(six[0].back() == Approx(0.25 * centre * db_to_gain(6.0)).epsilon(1e-6));
    CHECK(six[1].back() == six[0].back());
    const auto minus_six = level(-6.0);
    CHECK(minus_six[0].back() == Approx(0.25 * centre * db_to_gain(-6.0)).epsilon(1e-6));
    const auto silent = level(-inf);
    CHECK(all_equal(silent[0], 0, 64, 0.0f));
    CHECK(all_equal(silent[1], 0, 64, 0.0f));
    const auto back = level(0.0);
    CHECK(all_equal(back[0], 0, 64, centred(0.25)));
}

TEST_CASE("Pan at the centre is -3 dB relative to hard left or right, which are unity",
          "[engine][MIX-2]")
{
    Mix mix;
    const std::size_t track = mix.add({constant(48000, 0.1f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();

    const auto render_at = [&](double pan) {
        mix.project.set_track_pan(mix.tracks[track], pan);
        mix.engine.update_mixer(mix.project);
        (void)renderer.render(settled_after);
        return renderer.render(64);
    };
    const auto middle = render_at(0.0);
    const auto left = render_at(-1.0);
    const auto right = render_at(1.0);

    // Hard left puts the signal on the left alone, hard right on the right.
    CHECK(all_equal(left[1], 0, 64, 0.0f));
    CHECK(all_equal(right[0], 0, 64, 0.0f));
    // A hard-panned side passes the signal unchanged.
    CHECK(all_equal(left[0], 0, 64, 0.1f));
    CHECK(all_equal(right[1], 0, 64, 0.1f));
    // The centre is 3 dB down on either side.
    const double centre_db_left =
        20.0 * std::log10(static_cast<double>(middle[0].back()) / static_cast<double>(left[0].back()));
    const double centre_db_right = 20.0
        * std::log10(static_cast<double>(middle[1].back()) / static_cast<double>(right[1].back()));
    CHECK(centre_db_left == Approx(-3.0103).margin(1e-3));
    CHECK(centre_db_right == Approx(-3.0103).margin(1e-3));

    // A quarter of the way across, the power is the same as anywhere.
    const auto quarter = render_at(-0.5);
    const auto q_left = static_cast<double>(quarter[0].back());
    const auto q_right = static_cast<double>(quarter[1].back());
    const double power = q_left * q_left + q_right * q_right;
    CHECK(power == Approx(0.1 * 0.1).epsilon(1e-5));
}

TEST_CASE("Mute silences a track and un-muting restores it", "[engine][MIX-3]")
{
    Mix mix;
    const std::size_t first = mix.add({constant(48000, 0.25f)});
    (void)mix.add({constant(48000, 0.5f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    CHECK(all_equal(renderer.render(settled_after)[0], settled_after - 1, settled_after,
                    centred(0.75)));

    mix.project.set_track_mute(mix.tracks[first], true);
    mix.engine.update_mixer(mix.project);
    (void)renderer.render(settled_after);
    const auto muted = renderer.render(64);
    CHECK(all_equal(muted[0], 0, 64, centred(0.5)));
    CHECK(all_equal(muted[1], 0, 64, centred(0.5)));
    // A muted clip still plays on, silently: the mute is not a stop.
    CHECK(mix.engine.playback(mix.tracks[first]).clip == mix.clips[first]);

    mix.project.set_track_mute(mix.tracks[first], false);
    mix.engine.update_mixer(mix.project);
    (void)renderer.render(settled_after);
    CHECK(all_equal(renderer.render(64)[0], 0, 64, centred(0.75)));
}

TEST_CASE("Exclusive solo plays only the soloed track; modifier solo adds tracks",
          "[engine][MIX-4]")
{
    Mix mix;
    (void)mix.add({constant(48000, 0.125f)});
    (void)mix.add({constant(48000, 0.25f)});
    (void)mix.add({constant(48000, 0.5f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(100);

    const auto heard = [&] {
        mix.engine.update_mixer(mix.project);
        (void)renderer.render(settled_after);
        return renderer.render(64)[0].back();
    };
    CHECK(heard() == centred(0.875)); // nothing soloed: everything plays

    mix.project.set_track_solo(mix.tracks[0], true);
    CHECK(heard() == centred(0.125));
    // Soloing another un-soloes the first.
    mix.project.set_track_solo(mix.tracks[2], true);
    CHECK(heard() == centred(0.5));
    // With the modifier, both are heard.
    mix.project.set_track_solo(mix.tracks[1], true, false);
    CHECK(heard() == centred(0.75));
    // Mute still silences a soloed track.
    mix.project.set_track_mute(mix.tracks[2], true);
    CHECK(heard() == centred(0.25));
    mix.project.set_track_mute(mix.tracks[2], false);
    // Un-soloing the last soloed track brings every track back.
    mix.project.set_track_solo(mix.tracks[1], false);
    mix.project.set_track_solo(mix.tracks[2], false);
    CHECK(heard() == centred(0.875));
}

TEST_CASE("Main's volume scales the whole mix, from -inf to +6 dB", "[engine][MIX-7]")
{
    Mix mix;
    (void)mix.add({constant(48000, 0.25f)});
    (void)mix.add({constant(48000, 0.25f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(100);

    const auto heard = [&](double db) {
        mix.project.set_main_volume(db);
        mix.engine.update_mixer(mix.project);
        (void)renderer.render(settled_after);
        return renderer.render(64);
    };
    CHECK(heard(6.0)[1].back() == Approx(0.5 * centre * db_to_gain(6.0)).epsilon(1e-6));
    CHECK(heard(-20.0)[0].back() == Approx(0.05 * centre).epsilon(1e-6));
    const auto silent = heard(-inf);
    CHECK(all_equal(silent[0], 0, 64, 0.0f));
    CHECK(all_equal(silent[1], 0, 64, 0.0f));
}

TEST_CASE("An edit while Main's volume moves does not step the mix", "[engine][MIX-7][RT-2]")
{
    Mix mix;
    (void)mix.add({constant(48000, 0.5f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    std::vector<float> heard = renderer.render(640)[0];
    REQUIRE(heard.back() == centred(0.5));
    const auto append = [&] {
        const Channels more = renderer.render(64);
        heard.insert(heard.end(), more[0].begin(), more[0].end());
    };

    mix.project.set_main_volume(-inf);
    mix.engine.update_mixer(mix.project);
    append();
    REQUIRE(heard.back() > 0.0f); // on its way
    (void)mix.project.add_audio_track("New");
    mix.engine.update(mix.project);
    for (int block = 0; block < 15; ++block) {
        append();
    }
    CHECK(heard.back() == 0.0f);
    for (std::size_t n = 640; n < heard.size(); ++n) {
        INFO("frame " << n);
        REQUIRE(std::abs(heard[n] - heard[n - 1]) < 0.01f);
    }
}

TEST_CASE("The metronome sent to Main follows Main's volume, on its own output it does not",
          "[engine][MIX-7][TR-7]")
{
    Mix mix;
    (void)mix.add({constant(100, 0.0f)});
    mix.start();
    mix.project.set_main_volume(-inf);
    mix.engine.update_mixer(mix.project);
    mix.engine.metronome().set_enabled(true);
    mix.engine.metronome().set_volume(1.0);
    const AudioFormat quad{.sample_rate = sample_rate, .max_block_frames = 64, .output_channels = 4};
    OfflineRenderer renderer(mix.engine, quad);
    REQUIRE(mix.engine.transport().play());

    // To Main: silent with Main's volume at -inf.
    const auto to_main = renderer.render(2000);
    for (const auto& channel : to_main) {
        CHECK(all_equal(channel, 0, 2000, 0.0f));
    }

    // On its own output it is heard whatever Main does.
    mix.engine.metronome().set_output(3);
    (void)renderer.render(settled_after);
    const auto own = renderer.render(48000);
    CHECK(*std::max_element(own[3].begin(), own[3].end()) > 0.1f);
    CHECK(all_equal(own[0], 0, 48000, 0.0f));
}

TEST_CASE("A fader move ramps: no step larger than the ramp allows", "[engine][MIX-1][RT-2]")
{
    Mix mix;
    (void)mix.add({constant(96000, 0.5f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    const auto before = renderer.render(1000);
    REQUIRE(before[0].back() == centred(0.5));

    mix.project.set_track_volume(mix.tracks[0], -inf);
    mix.engine.update_mixer(mix.project);
    const auto after = renderer.render(2000);

    // From the centred 0.5 to 0 in a few milliseconds, in even steps.
    std::size_t ramp_frames = 0;
    while (ramp_frames < after[0].size() && after[0][ramp_frames] != 0.0f) {
        ++ramp_frames;
    }
    CHECK(ramp_frames > 48);  // longer than 1 ms: not a step
    CHECK(ramp_frames < 960); // shorter than 20 ms: soon there
    float largest = std::abs(before[0].back() - after[0][0]);
    for (std::size_t n = 1; n < after[0].size(); ++n) {
        largest = std::max(largest, std::abs(after[0][n] - after[0][n - 1]));
    }
    CHECK(largest <= centred(0.5) / static_cast<float>(ramp_frames) * 1.05f);
    CHECK(all_equal(after[0], ramp_frames, 2000, 0.0f));
    CHECK(after[0] == after[1]);
}

TEST_CASE("Mute and solo ramp too", "[engine][MIX-3][MIX-4][RT-2]")
{
    Mix mix;
    (void)mix.add({constant(96000, 0.5f)});
    (void)mix.add({constant(96000, 0.5f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(1000);

    const auto largest_step = [](const std::vector<float>& samples, float from) {
        float largest = std::abs(samples[0] - from);
        for (std::size_t n = 1; n < samples.size(); ++n) {
            largest = std::max(largest, std::abs(samples[n] - samples[n - 1]));
        }
        return largest;
    };
    // Muting one of two: from 1.0 down to 0.5 (each 3 dB down at the centre),
    // no jump of 0.5 at once.
    mix.project.set_track_mute(mix.tracks[0], true);
    mix.engine.update_mixer(mix.project);
    const auto muted = renderer.render(2000);
    CHECK(largest_step(muted[0], centred(1.0)) < 0.05f);
    CHECK(muted[0].back() == centred(0.5));

    // Soloing the muted track silences the other one, and the muted one stays
    // silent (mute wins): the mix ramps from 0.5 down to nothing.
    mix.project.set_track_solo(mix.tracks[0], true);
    mix.engine.update_mixer(mix.project);
    const auto soloed = renderer.render(2000);
    CHECK(largest_step(soloed[0], centred(0.5)) < 0.05f);
    CHECK(soloed[0].back() == 0.0f);
}

TEST_CASE("A new graph carries the mixer's ramps over, and compiles its values from the Project",
          "[engine][MIX-1][RT-2]")
{
    Mix mix;
    (void)mix.add({constant(96000, 0.5f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(1000);

    mix.project.set_track_volume(mix.tracks[0], -inf);
    mix.engine.update_mixer(mix.project);
    const auto part = renderer.render(100); // mid-ramp
    REQUIRE(part[0].back() > 0.0f);
    REQUIRE(part[0].back() < 0.5f);

    // A full update in the middle of the ramp neither jumps nor restarts it.
    mix.engine.update(mix.project);
    const auto rest = renderer.render(2000);
    float previous = part[0].back();
    float largest = 0.0f;
    for (const float sample : rest[0]) {
        largest = std::max(largest, std::abs(sample - previous));
        previous = sample;
    }
    CHECK(largest < 0.01f);
    CHECK(rest[0].back() == 0.0f);

    // And the values it compiled are the Project's: a track's pan and volume.
    mix.project.set_track_volume(mix.tracks[0], 0.0);
    mix.project.set_track_pan(mix.tracks[0], 1.0);
    mix.project.set_main_volume(-6.0);
    mix.engine.update(mix.project);
    (void)renderer.render(settled_after);
    const auto changed = renderer.render(64);
    CHECK(all_equal(changed[0], 0, 64, 0.0f));
    CHECK(changed[1].back() == Approx(0.5 * pan_gains(1.0).right * db_to_gain(-6.0)).epsilon(1e-6));
}

TEST_CASE("A mixer change handed over before the engine has taken the graph is not lost",
          "[engine][MIX-1][RT-2]")
{
    Mix mix;
    (void)mix.add({constant(96000, 0.5f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(1000);

    // An edit is waiting to be taken, and the mixer changes after it.
    (void)mix.add({constant(96000, 0.25f)});
    mix.engine.update(mix.project);
    mix.project.set_track_volume(mix.tracks[0], -inf);
    mix.project.set_main_volume(-6.0);
    mix.engine.update_mixer(mix.project);

    (void)renderer.render(settled_after);
    const auto heard = renderer.render(64);
    CHECK(all_equal(heard[0], 0, 64, 0.0f)); // the new track was not launched
    // Launch the new track's clip: only it is heard, at Main's level.
    REQUIRE(mix.engine.launch_clip(mix.tracks[1], mix.clips[1]));
    (void)renderer.render(settled_after);
    CHECK(renderer.render(64)[0].back() == Approx(0.25 * centre * db_to_gain(-6.0)).epsilon(1e-6));
}

TEST_CASE("A clip that fades out after an edit fades through its track's strip", "[engine][MIX-1][RT-2]")
{
    Mix mix;
    (void)mix.add({constant(96000, 0.5f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, stereo);
    mix.launch_all();
    (void)renderer.render(1000);

    // The clip is removed from its Slot: it fades out at the level the strip
    // gave it, not at full level.
    mix.project.set_track_volume(mix.tracks[0], -6.0);
    mix.engine.update_mixer(mix.project);
    (void)renderer.render(settled_after);
    const auto before = renderer.render(64);
    mix.project.remove_clip(mix.tracks[0], 0);
    mix.engine.update(mix.project);
    const auto after = renderer.render(settled_after);
    CHECK(after[0][0] == Approx(before[0].back()).epsilon(0.05));
    CHECK(after[0].back() == 0.0f);
}

TEST_CASE("A mixer change survives the graph being rebuilt for a new device rate",
          "[engine][MIX-1][AUD-5]")
{
    Mix mix;
    (void)mix.add({constant(48000, 0.5f)});
    mix.start();
    // Turned down with update_mixer() alone, before the device starts...
    mix.project.set_track_volume(mix.tracks[0], -inf);
    mix.engine.update_mixer(mix.project);
    // ...then the device starts at a rate that makes the engine compile the
    // Project again: the fader must still be down.
    const AudioFormat other_rate{.sample_rate = 44100.0, .max_block_frames = 64, .output_channels = 2};
    OfflineRenderer renderer(mix.engine, other_rate);
    mix.launch_all();
    const auto played = renderer.render(2000);
    CHECK(all_equal(played[0], 0, 2000, 0.0f));
    CHECK(all_equal(played[1], 0, 2000, 0.0f));
}

TEST_CASE("Main goes to the output pair chosen for it, and nowhere else", "[engine][TRK-13]")
{
    const AudioFormat six{.sample_rate = sample_rate, .max_block_frames = 64, .output_channels = 6};
    Mix mix;
    (void)mix.add({constant(48'000, 0.5f), constant(48'000, 0.25f)});
    mix.start();
    OfflineRenderer renderer(mix.engine, six);
    mix.launch_all();
    const float left = centred(0.5);
    const float right = centred(0.25);
    (void)renderer.render(settled_after);

    // The other way round as well: the left side on the higher channel.
    for (const MainOutputs main : {MainOutputs{}, MainOutputs{2, 3}, MainOutputs{5, 1}}) {
        set_outputs(mix.engine, main, {});
        CHECK(mix.engine.connections().main == main);
        const auto played = renderer.render(640);
        for (std::uint32_t c = 0; c < 6; ++c) {
            INFO("main " << main.left << ", " << main.right << ", channel " << c);
            const float expected = c == main.left ? left : c == main.right ? right : 0.0f;
            CHECK(all_equal(played[c], 0, 640, expected));
        }
    }

    // A device without those outputs plays nothing.
    set_outputs(mix.engine, {8, 9}, {});
    for (const auto& channel : renderer.render(640)) {
        CHECK(all_equal(channel, 0, 640, 0.0f));
    }
}

TEST_CASE("Main's two outputs are different ones", "[engine][TRK-13]")
{
    Engine engine;
    CHECK_THROWS_AS(set_outputs(engine, {2, 2}, {}), std::invalid_argument);
    CHECK(engine.connections().main == MainOutputs{});
}
