// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios of milestone 5 that the engine plays by itself and that go through much at
// once. The others are with what they are about: docs/spec/m5/coverage.md says where.

#include "level_mix.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/groove.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/note_tools.hpp>
#include <evenflow/engine/scales.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using Catch::Approx;
using evenflow::test::copy_to_timeline;
using evenflow::test::float_wav_file;
using evenflow::test::Mix;

namespace {

constexpr Tick sixteenth = quarter / 4;

std::vector<float> noise(std::size_t frames, float level)
{
    std::minstd_rand random(9);
    std::uniform_real_distribution<float> each(-level, level);
    std::vector<float> sound(frames);
    std::ranges::generate(sound, [&] { return each(random); });
    return sound;
}

// The farthest from one sample to the next.
float steepest(const std::vector<float>& sound, std::size_t from, std::size_t to)
{
    float most = 0.0F;
    for (std::size_t n = from + 1; n < to; ++n) {
        most = std::max(most, std::abs(sound[n] - sound[n - 1]));
    }
    return most;
}

} // namespace

TEST_CASE("Acceptance scenario 66: a track is heard on headphones alone, in time, while the "
          "crossfader moves",
          "[engine][CUE-1][CUE-2][XFD-1][XFD-2][acceptance][scenario-66]")
{
    constexpr float on_a = 0.25F;
    constexpr float on_b = 0.5F;
    const auto played = [&](bool cue) {
        Mix mix;
        DeviceConnections connections = mix.engine.connections();
        connections.cue = MainOutputs{.left = 6, .right = 7};
        mix.engine.connect(std::move(connections));
        // The same noise on two tracks on the left: one in Main, and one with its fader down.
        const auto file = mix.sources.write(
            "noise.wav", float_wav_file(48'000, {noise(192'000, 0.4F)}));
        const auto add = [&](const char* name) {
            const TrackId track = mix.project.add_audio_track(name);
            mix.clips[track] = mix.project.import_audio_clip(track, 0, file).id;
            mix.project.set_track_pan(track, -1.0);
            return track;
        };
        (void)add("Heard");
        const TrackId next = add("Next");
        mix.project.set_track_volume(next, MixerStrip::min_volume_db);
        // Two levels on the right, on the two sides. One of them is late by its limiter, and all
        // the others wait for it.
        for (const auto& [level, side] : {std::pair{on_a, CrossfadeSide::a},
                                          std::pair{on_b, CrossfadeSide::b}}) {
            const TrackId track = mix.track(level);
            mix.project.set_track_pan(track, 1.0);
            mix.project.set_crossfade_side(track, side);
            if (side == CrossfadeSide::a) {
                mix.project.add_device(track, EffectDevice::of(EffectKind::limiter));
            }
        }
        const ModulatorId lfo = mix.project.add_lfo();
        mix.project.set_lfo_rate(lfo, 1.0);
        (void)mix.project.add_offset(lfo, CrossfaderDestination{}, 1.0);
        mix.launch_all();
        RenderedChannels all = mix.renderer.render(9'600);
        mix.engine.set_cued(next, cue);
        const RenderedChannels more = mix.renderer.render(96'000);
        for (std::size_t channel = 0; channel < all.size(); ++channel) {
            all[channel].insert(all[channel].end(), more[channel].begin(), more[channel].end());
        }
        return all;
    };
    const RenderedChannels with = played(true);
    const RenderedChannels without = played(false);
    CHECK(with[0] == without[0]);
    CHECK(with[1] == without[1]);

    // What is cued is the noise that Main has, sample for sample.
    const std::size_t from = 9'600 + evenflow::test::settled_after;
    float apart = 0.0F;
    for (std::size_t n = from; n < with[0].size(); ++n) {
        apart = std::max(apart, std::abs(with[6][n] - with[0][n]));
    }
    CHECK(apart < 1e-5F);
    CHECK(steepest(with[6], from, with[6].size()) > 0.5F);
    CHECK(steepest(without[6], 0, without[6].size()) == 0.0F);

    // At each end of its way only one side is there.
    const auto reaches = [&](float level) {
        return std::ranges::any_of(with[1].begin() + static_cast<std::ptrdiff_t>(from),
                                   with[1].end(), [level](float each) {
                                       return std::abs(each - level) < 0.002F;
                                   });
    };
    CHECK(reaches(on_a));
    CHECK(reaches(on_b));
    CHECK(steepest(with[1], from, with[1].size()) < 0.001F);
}

TEST_CASE("Acceptance scenario 67: a stiff beat gets the groove of drums, and is written as it is "
          "heard",
          "[engine][MID-41][GRV-2][GRV-3][GRV-5][acceptance][scenario-67]")
{
    Notes rig(64);
    // Played by hand, up to a hundredth of a beat off, and straightened.
    std::minstd_rand random(3);
    std::vector<MidiNote> played;
    for (int n = 0; n < 16; ++n) {
        const Tick off = n == 0 ? 0 : static_cast<Tick>(random() % 1'600) - 800;
        played.push_back({.pitch = static_cast<std::uint8_t>(40 + n),
                          .start = n * sixteenth + off,
                          .length = sixteenth / 2,
                          .velocity = 80});
    }
    std::vector<std::size_t> all(played.size());
    std::iota(all.begin(), all.end(), std::size_t{0});
    const ChangedNotes straight = quantize_notes(played, all, {.step = sixteenth}, bar);
    for (std::size_t n = 0; n < straight.notes.size(); ++n) {
        CHECK(straight.notes[n].start == static_cast<Tick>(n) * sixteenth);
    }
    const ClipId in_slot = rig.clip(straight.notes);
    const ClipId beat = copy_to_timeline(rig.project, in_slot, rig.track, 0);

    // The drums are a recording, whose every second hit is late by a 24th of a beat.
    constexpr std::size_t late = 1'000; // frames
    std::vector<float> drums(96'000, 0.0F);
    const std::vector<float> hit = noise(1'200, 0.9F);
    for (std::size_t n = 0; n < 16; ++n) {
        const std::size_t at = n * 6'000 + (n % 2 == 1 ? late : 0);
        for (std::size_t frame = 0; frame < hit.size(); ++frame) {
            drums[at + frame] = hit[frame]
                                * static_cast<float>(std::exp(-static_cast<double>(frame) / 200.0));
        }
    }
    evenflow::test::TempFolder sources;
    const TrackId audio = rig.project.add_audio_track("Drums");
    const ClipId recorded =
        rig.project.import_audio_clip(audio, 0, sources.write("drums.wav", float_wav_file(48'000, {drums})),
                                      true)
            .id;
    rig.project.set_clip_anchors(recorded,
                                 {{.sample = 0, .tick = 0}, {.sample = drums.size(), .tick = bar}});
    const Groove groove = rig.project.groove_from_clip(recorded, sixteenth, "Drums");
    rig.project.set_clip_groove(beat, GrooveUse{.groove = rig.project.add_groove(groove)});

    const auto ons = [&] {
        Notes other(64);
        other.engine.update(rig.project);
        other.device.start();
        REQUIRE(other.engine.transport().play());
        other.device.step(96'000);
        std::vector<Event> found = other.heard();
        std::erase_if(found, [](const Event& event) { return !event.on; });
        return found;
    };
    const std::vector<Event> heard = ons();
    REQUIRE(heard.size() == 16);
    for (std::size_t n = 0; n < heard.size(); ++n) {
        CAPTURE(n, heard[n].frame);
        const auto due = static_cast<std::int64_t>(n * 6'000 + (n % 2 == 1 ? late : 0));
        CHECK(std::abs(heard[n].frame - due) < 100); // 2 ms, which is how well a hit is found
    }

    rig.project.write_groove(beat);
    const MidiClip& written = *rig.project.track(rig.track).timeline.front().clip.midi();
    CHECK_FALSE(written.groove);
    REQUIRE(written.notes.size() == 16);
    for (std::size_t n = 0; n < heard.size(); ++n) {
        // A note is heard on the first frame at its tick or behind it.
        CAPTURE(n);
        CHECK(std::min(std::abs(frame_of(written.notes[n].start - 1, 0, Tempo{}) - heard[n].frame),
                       std::abs(frame_of(written.notes[n].start + 1, 0, Tempo{}) - heard[n].frame))
              == 0);
    }
    CHECK(ons() == heard);
}

TEST_CASE("Acceptance scenario 71: a chord becomes an arpeggio, and no note of it hangs",
          "[engine][CHD-1][SCA-1][ARP-1][LEN-1][MFX-2][MFX-4][acceptance][scenario-71]")
{
    Notes rig(64);
    // The chord is C, E and G, over the two bars; of C minor the E is no part.
    std::vector<MidiNote> chord;
    for (const int pitch : {60, 64, 67}) {
        chord.push_back({.pitch = static_cast<std::uint8_t>(pitch), .length = 2 * bar,
                         .velocity = 100});
    }
    const ClipId in_slot = rig.clip(chord, 2 * bar);
    const Scale minor{.root = 0, .steps = 0b0101'1010'1101};
    const auto in_minor = [&](EffectDevice& device, std::size_t first) {
        device.values[first + EffectScaleSetting::root] = minor.root;
        device.values[first + EffectScaleSetting::name] =
            static_cast<double>(named_scales().size()); // one of its own
        for (std::size_t n = 0; n < Scale::pitches; ++n) {
            device.values[first + EffectScaleSetting::own + n] = (minor.steps >> n) & 1U;
        }
    };
    EffectDevice octave = EffectDevice::of(EffectKind::chord);
    for (std::size_t n = 0; n < ChordSetting::most_notes; ++n) {
        octave.values[ChordSetting::of_note(n, ChordSetting::note_on)] = n == 0 ? 1.0 : 0.0;
    }
    octave.values[ChordSetting::of_note(0, ChordSetting::note_interval)] = 12.0;
    EffectDevice scale = EffectDevice::of(EffectKind::scale);
    in_minor(scale, ScaleSetting::scale);
    EffectDevice arpeggiator = EffectDevice::of(EffectKind::arpeggiator);
    arpeggiator.values[ArpeggiatorSetting::order] = ArpeggiatorSetting::up;
    arpeggiator.values[ArpeggiatorSetting::octaves] = 1.0;
    arpeggiator.values[ArpeggiatorSetting::unit] = ArpeggiatorSetting::by_note;
    const auto word = std::ranges::find_if(lfo_cycle_words, [](const auto& each) {
        return each.word == "1/16";
    });
    REQUIRE(word != lfo_cycle_words.end());
    arpeggiator.values[ArpeggiatorSetting::note] =
        static_cast<double>(word - lfo_cycle_words.begin());
    EffectDevice length = EffectDevice::of(EffectKind::note_length);
    length.values[NoteLengthSetting::unit] = NoteLengthSetting::by_share;
    length.values[NoteLengthSetting::share] = 50.0;
    for (const EffectDevice& device : {octave, scale, arpeggiator, length}) {
        rig.project.add_device(rig.track, device);
    }
    const ClipId placed = copy_to_timeline(rig.project, in_slot, rig.track, 0);
    rig.project.set_midi_clip_loop(placed, false);

    // From `after` on: each starts on a step, and all have ended.
    const auto check = [&](std::size_t after) {
        const auto& events = rig.device.midi_events(0);
        std::array<int, 128> sounding{};
        std::set<int> pitches;
        std::size_t starts = 0;
        for (std::size_t n = after; n < events.size(); ++n) {
            const MidiMessage& message = events[n].message;
            if (message.is_note_on()) {
                ++sounding[message.data1];
                CHECK(sounding[message.data1] == 1);
                CHECK(minor.has(message.data1));
                pitches.insert(message.data1);
                ++starts;
            } else if (message.is_note_off()) {
                --sounding[message.data1];
            }
        }
        CHECK(std::ranges::all_of(sounding, [](int each) { return each == 0; }));
        CHECK(pitches == std::set<int>{60, 63, 67, 72, 75, 79});
        return starts;
    };

    rig.play(0);
    rig.device.step(2 * 96'000 + 4'800);
    CHECK(check(0) == 32);
    for (const auto& event : rig.device.midi_events(0)) {
        if (event.message.is_note_on()) {
            CAPTURE(event.frame);
            CHECK(event.frame % 6'000 == 0); // at 120 BPM a sixteenth
        }
    }
    // What was heard, as a clip of its own.
    CHECK(rig.project.notes_to_clip(rig.track, 0) == 1);
    const MidiClip made = *rig.project.track(rig.track).slots[1].clip.midi();
    std::vector<Event> by_clip;
    for (const MidiNote& note : made.notes) {
        by_clip.push_back({frame_of(note.start, 0, Tempo{}), true, note.pitch, note.velocity});
        by_clip.push_back({frame_of(note.end(), 0, Tempo{}), false, note.pitch, 0});
    }
    std::ranges::sort(by_clip);
    const std::vector<Event> heard = rig.heard();
    REQUIRE(heard.size() == by_clip.size());
    for (std::size_t n = 0; n < heard.size(); ++n) {
        CAPTURE(n);
        CHECK(heard[n].pitch == by_clip[n].pitch);
        CHECK(heard[n].velocity == by_clip[n].velocity);
        CHECK(std::abs(heard[n].frame - by_clip[n].frame) <= 1);
    }

    // Located, looped and stopped in the middle of notes.
    const std::size_t before = rig.device.midi_events(0).size();
    rig.project.set_loop_range({.start = sixteenth * 3 + 77, .end = bar + 1'234});
    rig.project.set_loops(true);
    rig.play(0);
    for (const Tick to : {bar + 99, Tick{5}, bar / 2 + 4'321, sixteenth * 7}) {
        rig.device.step(130'000);
        REQUIRE(rig.engine.transport().locate(to));
    }
    rig.device.step(20'111);
    REQUIRE(rig.engine.transport().stop());
    rig.device.step(48'000);
    CHECK(check(before) > 60);
}

TEST_CASE("Acceptance scenario 72: a mix goes through the seven effects, moved all the time",
          "[engine][LIM-1][LIM-2][GAT-1][SAT-1][DST-1][CHO-1][PHA-1][FLA-1][FX-2][acceptance]"
          "[scenario-72]")
{
    constexpr double ceiling = -3.0;
    evenflow::test::TempFolder folder;
    evenflow::test::TempFolder sources;
    Project project(folder.path());
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = evenflow::test::add_unity_track(project, "Mix");
    std::vector<DeviceId> effects;
    const auto add = [&](EffectKind kind) {
        effects.push_back(project.add_device(track, EffectDevice::of(kind)));
        return effects.back();
    };
    const DeviceId gate = add(EffectKind::gate);
    const DeviceId saturator = add(EffectKind::saturator);
    const DeviceId distortion = add(EffectKind::distortion);
    const DeviceId chorus = add(EffectKind::chorus);
    const DeviceId phaser = add(EffectKind::phaser);
    const DeviceId flanger = add(EffectKind::flanger);
    const DeviceId limiter = add(EffectKind::limiter);
    project.set_effect_setting(track, limiter, LimiterSetting::ceiling, ceiling);

    SECTION("no sample is above the ceiling")
    {
        // Loud noise that comes and goes, driven hard.
        std::vector<float> sound = noise(5 * 48'000, 0.9F);
        for (std::size_t n = 0; n < sound.size(); ++n) {
            sound[n] *= n / 12'000 % 3 == 2 ? 0.001F : 1.0F;
        }
        const ClipId clip =
            project.import_audio_clip(track, 0, sources.write("loud.wav", float_wav_file(48'000, {sound})))
                .id;
        project.set_effect_setting(track, saturator, SaturatorSetting::drive, 18.0);
        project.set_effect_setting(track, limiter, LimiterSetting::gain, 12.0);
        double rate_hz = 0.7;
        for (const auto& [device, setting] :
             {std::pair{gate, GateSetting::threshold}, std::pair{saturator, SaturatorSetting::drive},
              std::pair{distortion, DistortionSetting::drive},
              std::pair{chorus, ChorusSetting::depth}, std::pair{phaser, PhaserSetting::frequency},
              std::pair{flanger, FlangerSetting::delay}, std::pair{limiter, LimiterSetting::gain}}) {
            const ModulatorId lfo = project.add_lfo(track);
            project.set_lfo_rate(lfo, rate_hz);
            rate_hz *= 1.7;
            (void)project.add_offset(lfo, EffectSettingDestination{device, setting}, 0.4);
        }
        Engine engine;
        engine.update(project);
        OfflineRenderer renderer(engine, {.sample_rate = 48'000.0, .max_block_frames = 128,
                                          .output_channels = 2});
        REQUIRE(engine.launch_clip(track, clip));
        const RenderedChannels heard = renderer.render(5 * 48'000);
        const auto most = static_cast<float>(std::pow(10.0, ceiling / 20.0));
        for (const std::vector<float>& side : heard) {
            const float loudest = *std::ranges::max_element(
                side, {}, [](float each) { return std::abs(each); });
            CHECK(std::abs(loudest) <= most * 1.000001F);
            CHECK(std::abs(loudest) > 0.9F * most); // it has something to do
            CHECK(std::ranges::all_of(side, [](float each) { return std::isfinite(each); }));
        }
    }
    SECTION("switching each makes no click")
    {
        // A low tone, whose own steps are small.
        std::vector<float> tone(20 * 48'000);
        for (std::size_t n = 0; n < tone.size(); ++n) {
            tone[n] = 0.25F
                      * static_cast<float>(std::sin(2.0 * 3.14159265358979 * 80.0
                                                    * static_cast<double>(n) / 48'000.0));
        }
        const ClipId clip =
            project.import_audio_clip(track, 0, sources.write("tone.wav", float_wav_file(48'000, {tone})))
                .id;
        Engine engine;
        engine.update(project);
        OfflineRenderer renderer(engine, {.sample_rate = 48'000.0, .max_block_frames = 128,
                                          .output_channels = 2});
        REQUIRE(engine.launch_clip(track, clip));
        (void)renderer.render(48'000);
        for (const DeviceId effect : effects) {
            CAPTURE(effect_type(project.track(track).device<EffectDevice>(effect)->effect).name);
            const std::vector<float> on = renderer.render(24'000)[0];
            project.set_device(track, effect, &EffectDevice::enabled, false);
            engine.update(project);
            std::vector<float> off = renderer.render(36'000)[0];
            project.set_device(track, effect, &EffectDevice::enabled, true);
            engine.update(project);
            const std::vector<float> again = renderer.render(24'000)[0];
            const float ordinary = std::max(steepest(on, 0, on.size()),
                                            steepest(off, 12'000, off.size()));
            CHECK(steepest(off, 0, 12'000) < 1.5F * ordinary + 0.002F);
            CHECK(steepest(again, 0, again.size()) < 1.5F * ordinary + 0.002F);
            CHECK(std::abs(again.front() - off.back()) < 1.5F * ordinary + 0.002F);
        }
    }
}
