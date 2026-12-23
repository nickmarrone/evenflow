// SPDX-License-Identifier: AGPL-3.0-or-later

// Audio clips played backwards (TED-10), against the noise they hold turned round by hand.

#include "../support/arrange.hpp"
#include "../support/samples.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/reverse.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <vector>

using namespace evenflow::test;
using namespace evenflow::test::timeline;

namespace {

enum class Kind { by_frames, repitch, high_quality };

// The Sound's clip on the Timeline: a part of its noise, at its own speed.
ClipId put(Sound& sound, Kind kind, Tick at, Tick from, Tick to)
{
    Project& project = sound.project;
    const ClipId clip = copy_to_timeline(project, sound.source, sound.track, at);
    if (kind == Kind::by_frames) {
        project.set_clip_stretch(clip, false);
        project.set_clip_region(clip, static_cast<std::size_t>(frame_of(from, 0, Tempo{})),
                                static_cast<std::size_t>(frame_of(to, 0, Tempo{})));
    } else {
        project.set_clip_stretch_mode(clip, kind == Kind::repitch ? StretchMode::repitch
                                                                  : StretchMode::high_quality);
        project.set_clip_tick_region(clip, from, to);
    }
    return clip;
}

const TimelineClip& clip_of(const Sound& sound)
{
    return sound.project.track(sound.track).timeline.at(0);
}

// But for the end at frame `end`: what is cut fades out over what the file holds after it, which
// is something else backwards.
void check_same(const std::vector<float>& heard, const std::vector<float>& wanted,
                std::size_t end, float within)
{
    REQUIRE(heard.size() == wanted.size());
    for (std::size_t n = 0; n < heard.size(); ++n) {
        if ((n < end || n >= end + fade) && std::abs(heard[n] - wanted[n]) > within) {
            FAIL("frame " << n << ": " << heard[n] << ", not " << wanted[n]);
        }
    }
}

} // namespace

TEST_CASE("A reversed clip plays the same part backwards, in the same place and with its fades "
          "turned round",
          "[engine][TED-10][TEST-13]")
{
    const Kind kind = GENERATE(Kind::by_frames, Kind::repitch, Kind::high_quality);
    const std::uint32_t block = GENERATE(128U, 441U);
    CAPTURE(static_cast<int>(kind), block);
    Sound sound;
    const ClipId clip = put(sound, kind, bar, quarter, quarter + bar);
    const std::vector<float> plain = sound.render(static_cast<std::size_t>(5 * rate), block);
    sound.project.reverse_clip(clip);
    CHECK(clip_of(sound).position == bar);
    CHECK(clip_of(sound).end(Tempo{}) == 2 * bar);

    std::vector<float> wanted = plain;
    std::reverse(wanted.begin() + 2 * rate, wanted.begin() + 4 * rate);
    check_same(sound.render(static_cast<std::size_t>(5 * rate), block), wanted, 4 * rate,
               2.0e-5F);

    // What faded in fades out, along the same curve.
    sound.project.reverse_clip(clip);
    const std::int64_t length = kind == Kind::by_frames ? 24'000 : quarter;
    sound.project.set_clip_fade_in(clip, {.length = length, .curve = 0.5});
    std::vector<float> faded = sound.render(static_cast<std::size_t>(5 * rate), block);
    sound.project.reverse_clip(clip);
    CHECK(clip_of(sound).fade_in == Fade{});
    CHECK(clip_of(sound).fade_out == Fade{.length = length, .curve = 0.5});
    std::reverse(faded.begin() + 2 * rate, faded.begin() + 4 * rate);
    // The gain of a frame is that of its start, which is its end backwards.
    check_same(sound.render(static_cast<std::size_t>(5 * rate), block), faded, 4 * rate, 2.0e-4F);
}

TEST_CASE("A reversed clip with a loop plays its passes backwards", "[engine][TED-10]")
{
    const Kind kind = GENERATE(Kind::repitch, Kind::high_quality);
    // To the end of a pass, and to the middle of one.
    const Tick length = GENERATE(bar, bar + quarter / 2);
    CAPTURE(static_cast<int>(kind), length);
    Sound sound;
    const ClipId clip = put(sound, kind, 0, quarter, 2 * quarter);
    sound.project.set_clip_loop(clip, true, quarter, quarter);
    set_timeline_length(sound.project, clip, length);
    sound.project.reverse_clip(clip);
    CHECK(clip_of(sound).end(Tempo{}) == length);

    const std::int64_t frames = frame_of(length, 0, Tempo{});
    const std::vector<float> heard = sound.render(static_cast<std::size_t>(frames), 128);
    std::vector<float> wanted;
    for (std::int64_t n = frames - 1; n >= 0; --n) {
        wanted.push_back(sound.noise[static_cast<std::size_t>(rate / 2 + n % (rate / 2))]);
    }
    // But for the declick where the loop comes round.
    std::size_t apart = 0;
    for (std::size_t n = 0; n < heard.size(); ++n) {
        apart += std::abs(heard[n] - wanted[n]) > 1.0e-3F ? 1U : 0U;
    }
    CHECK(apart < 6 * fade);
}

TEST_CASE("Reversed twice, a clip is as it was", "[engine][TED-10]")
{
    Sound sound;
    Project& project = sound.project;
    const ClipId there = put(sound, Kind::repitch, bar, quarter, bar);
    project.set_clip_fade_in(there, {.length = quarter / 2, .curve = 0.3});
    project.set_clip_anchors(there, {{.sample = 1'000, .tick = 10},
                                     {.sample = 90'000, .tick = bar - 7},
                                     {.sample = 150'000, .tick = 2 * bar - 100}});
    SECTION("without a loop") {}
    SECTION("with one it starts in")
    {
        project.set_clip_loop(there, true, quarter / 2, 2 * quarter);
        set_timeline_length(project, there, bar + 77);
    }
    SECTION("with one after its start")
    {
        project.set_clip_loop(there, true, 2 * quarter, quarter);
        set_timeline_length(project, there, bar);
    }
    SECTION("not stretched, whatever its ticks say")
    {
        project.set_clip_stretch(there, false);
        project.set_clip_region(there, 4'000, 60'000);
    }
    const TimelineClip before = clip_of(sound);
    project.reverse_clip(there);
    CHECK(clip_of(sound).clip.audio()->reversed);
    CHECK(clip_of(sound).clip.audio()->audio == before.clip.audio()->audio);
    CHECK(clip_of(sound).clip.audio()->file == before.clip.audio()->file);
    CHECK(clip_of(sound).plays_for() == before.plays_for());
    CHECK_FALSE(clip_of(sound) == before);
    project.reverse_clip(there);
    CHECK(clip_of(sound) == before);

    // One edited in between keeps the edit: what it lost at its end is lost at its start.
    if (!before.clip.audio()->stretch) {
        project.reverse_clip(there);
        project.set_clip_region(there, clip_of(sound).clip.audio()->start,
                                *clip_of(sound).clip.audio()->end - 5'000);
        project.reverse_clip(there);
        CHECK(clip_of(sound).clip.audio()->start == 9'000);
        CHECK(clip_of(sound).clip.audio()->end == 60'000);
        CHECK_FALSE(clip_of(sound).clip.audio()->reversed);
    }

    // In a Slot too.
    const AudioClip slot = *project.track(sound.track).slots.at(0).clip.audio();
    project.reverse_clip(sound.source);
    CHECK_FALSE(*project.track(sound.track).slots.at(0).clip.audio() == slot);
    project.reverse_clip(sound.source);
    CHECK(*project.track(sound.track).slots.at(0).clip.audio() == slot);
}

TEST_CASE("A clip in a Slot is reversed while it plays, without a click", "[engine][TED-10][RT-2]")
{
    const Kind kind = GENERATE(Kind::by_frames, Kind::repitch, Kind::high_quality);
    const double device_rate = GENERATE(48'000.0, 44'100.0);
    CAPTURE(static_cast<int>(kind), device_rate);
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path()};
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = add_unity_track(project, "Audio");
    // It grows louder all along: backwards, quieter.
    std::vector<float> tone(static_cast<std::size_t>(4 * rate));
    for (std::size_t n = 0; n < tone.size(); ++n) {
        const double t = static_cast<double>(n) / static_cast<double>(rate);
        tone[n] = static_cast<float>((0.05 + 0.1 * t)
                                     * std::sin(2.0 * std::numbers::pi * 220.0 * t));
    }
    const auto file = sources.write("tone.wav", float_wav_file(48'000, {tone}));
    const ClipId clip = project.import_audio_clip(track, 0, file, true).id;
    if (kind == Kind::by_frames) {
        project.set_clip_stretch(clip, false);
    } else {
        project.set_clip_anchors(clip, {{.sample = 0, .tick = 0},
                                        {.sample = tone.size(), .tick = 2 * bar}});
        project.set_clip_source_tempo(clip, Tempo::from_bpm(120.0));
        project.set_clip_tick_region(clip, 0, 2 * bar);
        project.set_clip_loop(clip, false);
        project.set_clip_stretch_mode(clip, kind == Kind::repitch ? StretchMode::repitch
                                                                  : StretchMode::high_quality);
    }

    Engine engine;
    engine.transport().set_tempo(project.tempo());
    engine.update(project);
    OfflineRenderer renderer(
        engine, {.sample_rate = device_rate, .max_block_frames = 128, .output_channels = 2});
    REQUIRE(engine.transport().play());
    REQUIRE(engine.launch_clip(track, clip));
    const auto second = static_cast<std::size_t>(device_rate);
    std::vector<float> heard = renderer.render(second)[0];
    const auto more = [&] {
        const std::vector<float> next = renderer.render(second)[0];
        heard.insert(heard.end(), next.begin(), next.end());
    };
    const auto level = [&](std::size_t from) {
        float most = 0.0F;
        for (std::size_t n = from; n < from + second / 20; ++n) {
            most = std::max(most, std::abs(heard.at(n)));
        }
        return most;
    };
    CHECK(std::abs(level(second * 9 / 10) - 0.143F) < 0.01F);

    project.reverse_clip(clip);
    engine.update(project);
    more();
    CHECK(engine.playback(track).clip == clip);
    // One second in from the end, and going down.
    CHECK(std::abs(level(second * 11 / 10) - 0.34F) < 0.015F);
    CHECK(std::abs(level(second * 19 / 10) - 0.26F) < 0.015F);

    project.reverse_clip(clip);
    engine.update(project);
    more();
    // Forwards again, two seconds in.
    CHECK(std::abs(level(second * 29 / 10) - 0.343F) < 0.015F);
    // No step but the tone's own.
    CHECK(largest_step(heard) < 0.4F * 2.0F * std::numbers::pi_v<float> * 220.0F
                                    / static_cast<float>(device_rate) * 1.5F);
}

TEST_CASE("A reversed clip is saved and opened as it is, its file untouched",
          "[engine][TED-10][PRJ-3]")
{
    Sound sound;
    const ClipId clip = put(sound, Kind::repitch, bar, quarter, quarter + bar);
    const TimelineClip before = clip_of(sound);
    sound.project.reverse_clip(clip);
    save_project(sound.project);
    auto opened = open_project(sound.folder.path());
    const TimelineClip& there = opened.track(sound.track).timeline.at(0);
    CHECK(there.clip.audio()->reversed == clip_of(sound).clip.audio()->reversed);
    CHECK(there.clip.audio()->anchors == clip_of(sound).clip.audio()->anchors);
    CHECK(there.clip.audio()->start_tick == clip_of(sound).clip.audio()->start_tick);
    CHECK(std::ranges::equal(there.clip.audio()->audio->channel(0), sound.noise));
    opened.reverse_clip(clip);
    CHECK(there.clip.audio()->anchors == before.clip.audio()->anchors);
    CHECK(there.clip.audio()->start == before.clip.audio()->start);
    CHECK(there.clip.audio()->end == before.clip.audio()->end);
    CHECK(there.clip.audio()->start_tick == before.clip.audio()->start_tick);
}

TEST_CASE("Only a clip with a file at hand is reversed", "[engine][TED-10]")
{
    Sound sound;
    AudioClip gone = *sound.project.track(sound.track).slots.at(0).clip.audio();
    gone.audio.reset();
    CHECK_THROWS_AS(reverse(gone), std::invalid_argument);
    const TrackId notes = sound.project.add_midi_track("Notes");
    const ClipId midi = sound.project.create_midi_clip(notes, 0).id;
    CHECK_THROWS(sound.project.reverse_clip(midi));
}
