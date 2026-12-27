// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios of milestone 2 that need no plugins (docs/spec/m2/08-acceptance.md).
// Those with plugins are in tests/plugins/milestone_2_scenarios_test.cpp.

#include "../support/arrange.hpp"
#include "../support/device.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/hardware_outputs.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/main_outputs.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/next_action.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::set_track_group;
using evenflow::test::float_wav_file;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_midi_outputs;
using evenflow::test::set_outputs;

namespace {

using Samples = std::vector<float>;

constexpr Tick beat = ticks_per_quarter_note;

std::size_t first_heard(const Samples& side)
{
    const auto found = std::ranges::find_if(side, [](float sample) { return sample != 0.0f; });
    return static_cast<std::size_t>(found - side.begin());
}

double furthest(const Samples& a, const Samples& b)
{
    double most = a.size() == b.size() ? 0.0 : 1.0e9;
    for (std::size_t n = 0; n < std::min(a.size(), b.size()); ++n) {
        most = std::max(most, std::abs(static_cast<double>(a[n]) - static_cast<double>(b[n])));
    }
    return most;
}

double loudest(const Samples& samples)
{
    double most = 0.0;
    for (const float sample : samples) {
        most = std::max(most, std::abs(static_cast<double>(sample)));
    }
    return most;
}

// Audio Tracks that each play a clip, launched at once.
struct Mix {
    explicit Mix(std::uint32_t block, std::uint32_t channels = 2)
        : renderer(engine, {.sample_rate = 48000.0,
                            .max_block_frames = block,
                            .output_channels = channels})
    {
        project.set_launch_quantization(LaunchQuantization::none());
    }
    TrackId track(const std::string& name, const std::vector<Samples>& sound)
    {
        const TrackId added = project.add_audio_track(name);
        const auto file = sources.write(name + ".wav", float_wav_file(48000, sound));
        playing.emplace_back(added, project.import_audio_clip(added, 0, file).id);
        return added;
    }
    DeviceId effect(TrackId on, EffectKind kind)
    {
        return project.add_device(on, EffectDevice::of(kind));
    }
    // A compressor that changes nothing but is late by 480 frames.
    void make_late(TrackId on)
    {
        const DeviceId late = effect(on, EffectKind::compressor);
        project.set_effect_setting(on, late, CompressorSetting::ratio, 1.0);
        project.set_effect_setting(on, late, CompressorSetting::look_ahead,
                                   static_cast<double>(LookAheadChoice::ten_ms));
    }
    RenderedChannels play(std::size_t frames)
    {
        engine.update(project);
        for (const auto& [on, clip] : playing) {
            REQUIRE(engine.launch_clip(on, clip));
        }
        return renderer.render(frames);
    }

    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;
    OfflineRenderer renderer;
    std::vector<std::pair<TrackId, ClipId>> playing;
};

} // namespace

TEST_CASE("Three tracks send to a reverb, which sends to a delay, which sends back",
          "[engine][SEND-6][LAT-4][LAT-5][RVB-1][DLY-1][acceptance][scenario-12]")
{
    constexpr std::uint32_t block = 256;
    constexpr std::size_t length = 48'000;
    constexpr std::size_t struck = 100;
    constexpr std::size_t late = 480;
    Samples impulse(length, 0.0f);
    impulse[struck] = 0.5f;

    // Main on the first two outputs, the reverb and the delay on two of their own each.
    // `returned`, if there is one, is played into the reverb in place of what the delay
    // sends back.
    const auto play = [&](bool loop, const std::vector<Samples>& returned) {
        Mix mix(block, 6);
        set_outputs(mix.engine, {}, {}, {{"Reverb", 2, 3}, {"Delay", 4, 5}});
        std::vector<TrackId> tracks;
        for (const char* const name : {"One", "Two", "Three"}) {
            tracks.push_back(mix.track(name, {impulse, impulse}));
        }
        mix.make_late(tracks[1]);
        const TrackId reverb = mix.project.add_return("Reverb");
        const TrackId delay = mix.project.add_return("Delay");
        (void)mix.effect(reverb, EffectKind::reverb);
        const DeviceId echo = mix.effect(delay, EffectKind::delay);
        mix.project.set_effect_setting(delay, echo, DelaySetting::synced, 0.0);
        mix.project.set_effect_setting(delay, echo, DelaySetting::left_time, 50.0);
        mix.project.set_effect_setting(delay, echo, DelaySetting::feedback, 0.0);
        mix.project.set_track_output(reverb, AudioOutput::to_hardware("Reverb"));
        mix.project.set_track_output(delay, AudioOutput::to_hardware("Delay"));
        for (const TrackId track : tracks) {
            mix.project.set_send_level(track, reverb, -6.0);
        }
        mix.project.set_send_level(reverb, delay, -3.0);
        if (loop) {
            mix.project.set_send_level(delay, reverb, -6.0);
        }
        if (!returned.empty()) {
            const TrackId by_hand = mix.track("By hand", returned);
            mix.project.set_track_output(by_hand, AudioOutput::sends_only());
            mix.project.set_send_level(by_hand, reverb, -6.0);
        }
        return mix.play(length);
    };

    const RenderedChannels round = play(true, {});
    // The dry tracks together, and the first echo with them, however late one of them is.
    CHECK(first_heard(round[0]) == struck + late);
    const RenderedChannels once = play(false, {});
    const std::size_t reverb_at = first_heard(once[2]);
    CHECK(first_heard(round[2]) == reverb_at);
    CHECK(reverb_at >= struck + late);
    CHECK(loudest(round[2]) > 0.001);
    CHECK(furthest(round[2], once[2]) > 1.0e-4); // the loop is heard

    // What the delay puts out, a block later, and as it is before a track's strip: played into
    // the reverb from a clip it makes the same sound, every time round.
    const double centre = loudest(once[0]) / (3.0 * 0.5);
    std::vector<Samples> returned(2, Samples(length, 0.0f));
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t n = block + late; n < length; ++n) {
            // The clip's track is held back by as much as the late one, so it starts earlier.
            returned[side][n - late] =
                static_cast<float>(static_cast<double>(round[4 + side][n - block]) / centre);
        }
    }
    const RenderedChannels by_hand = play(false, returned);
    for (std::size_t c = 0; c < 6; ++c) {
        CAPTURE(c);
        CHECK(furthest(round[c], by_hand[c]) < 2.0e-6);
    }
}

TEST_CASE("A soloed track is heard with its Groups' effects and its reverb, and nothing else is",
          "[engine][MIX-10][MIX-11][GRP-3][acceptance][scenario-13]")
{
    constexpr std::size_t length = 24'000;
    const auto wave = [](double step) {
        Samples samples(length);
        for (std::size_t n = 0; n < length; ++n) {
            samples[n] = 0.4f * static_cast<float>(std::sin(step * static_cast<double>(n)));
        }
        return std::vector<Samples>{samples, samples};
    };
    // With the solo, or without the clips of the others.
    const auto play = [&](bool solo) {
        Mix mix(512);
        const TrackId outer = mix.project.add_group("Outer");
        const TrackId inner = mix.project.add_group("Inner");
        set_track_group(mix.project, inner, outer);
        const TrackId voice = mix.track("Voice", wave(0.03));
        set_track_group(mix.project, voice, inner);
        const TrackId beside = mix.track("Beside", wave(0.05));
        set_track_group(mix.project, beside, inner);
        const TrackId in_outer = mix.track("In outer", wave(0.07));
        set_track_group(mix.project, in_outer, outer);
        const TrackId apart = mix.track("Apart", wave(0.11));
        const TrackId hall = mix.project.add_return("Hall");
        const TrackId other = mix.project.add_return("Other");
        (void)mix.effect(hall, EffectKind::reverb);
        (void)mix.effect(other, EffectKind::delay);
        // Not linear: anything else in the Group would change what it does to the voice.
        const DeviceId squeeze = mix.effect(inner, EffectKind::compressor);
        mix.project.set_effect_setting(inner, squeeze, CompressorSetting::threshold, -30.0);
        const DeviceId quieter = mix.effect(outer, EffectKind::utility);
        mix.project.set_effect_setting(outer, quieter, UtilitySetting::gain, -3.0);
        for (const TrackId track : {voice, beside, in_outer, apart}) {
            mix.project.set_send_level(track, hall, -6.0);
        }
        mix.project.set_send_level(apart, other, 0.0);
        if (solo) {
            mix.project.set_track_solo(voice, true);
        } else {
            std::erase_if(mix.playing, [voice](const auto& each) { return each.first != voice; });
        }
        return mix.play(length);
    };
    const RenderedChannels soloed = play(true);
    const RenderedChannels alone = play(false);
    REQUIRE(loudest(alone[0]) > 0.01);
    CHECK(furthest(soloed[0], alone[0]) < 1.0e-6);
    CHECK(furthest(soloed[1], alone[1]) < 1.0e-6);
}

TEST_CASE("A follower on the drums drives a voltage, in time with their sound",
          "[engine][FOL-1][FOL-7][CV-20][LAT-4][acceptance][scenario-18]")
{
    constexpr std::size_t length = 48'000;
    constexpr std::size_t loud_at = 1'000;
    constexpr std::size_t quiet_at = 24'000;
    Samples drums(length, 0.0f);
    std::fill(drums.begin() + loud_at, drums.begin() + 12'000, 0.8f);
    std::fill(drums.begin() + quiet_at, drums.begin() + 36'000, 0.2f);
    const bool drums_late = GENERATE(false, true);
    const bool other_late = GENERATE(false, true);
    CAPTURE(drums_late, other_late);

    Mix mix(256, 3);
    constexpr double span = 10.0;
    set_cv_outputs(mix.engine, {{"Level", 2, span}});
    const TrackId kit = mix.track("Drums", {drums, drums});
    const TrackId rack = mix.project.add_audio_track("Rack");
    const DeviceId level = mix.project.add_device(rack, CvLevelDevice{.output = "Level"});
    if (drums_late) {
        mix.make_late(kit);
    }
    if (other_late) {
        mix.make_late(rack);
    }
    const ModulatorId follower = mix.project.add_follower(rack);
    Modulator changed = mix.project.modulator(follower);
    changed.follower()->source = kit;
    changed.follower()->tap = TapPoint::after_effects;
    changed.follower()->rise_s = 0.0;
    changed.follower()->fall_s = 0.0;
    mix.project.set_modulator(changed);
    (void)mix.project.add_offset(follower, CvLevelDestination{level}, 0.25);

    const RenderedChannels heard = mix.play(length);
    const std::size_t at = first_heard(heard[0]);
    CHECK(at == loud_at + (drums_late || other_late ? std::size_t{480} : 0));
    // Worked out every 16 frames, it goes there in a straight line (TOOL-38).
    CHECK(first_heard(heard[2]) >= at);
    CHECK(first_heard(heard[2]) <= at + 32);
    // Steady while the drums are, and by as much as they are loud.
    const auto volts = [&](std::size_t frame) {
        return static_cast<double>(heard[2][frame]) * span;
    };
    const double loud = volts(10'000);
    const double quiet = volts(34'000);
    CHECK(loud > 1.0);
    CHECK(std::abs(loud - volts(11'000)) < 0.001 * span);
    CHECK(quiet > 0.0);
    CHECK(quiet < loud);
    CHECK(std::abs(volts(20'000)) < 0.001 * span);
}

TEST_CASE("Four Scenes play by themselves for ten minutes, and the same again",
          "[engine][NEXT-2][NEXT-6][NEXT-10][NEXT-12][NEXT-14][acceptance][scenario-19]")
{
    constexpr std::uint64_t beat_frames = 24'000;
    constexpr std::uint64_t beats = 1200; // ten minutes at 120 BPM
    const auto play = [] {
        TempFolder folder;
        Project project(folder.path(), 5); // the last is empty and ends the run
        project.set_launch_quantization(LaunchQuantization::none());
        const TrackId track = project.add_midi_track("Notes");
        project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 1});
        for (std::size_t scene = 0; scene < 4; ++scene) {
            (void)project.create_midi_clip(track, scene);
            project.set_midi_clip_length(project.clip_at(track, scene), beat);
            project.add_midi_note(project.clip_at(track, scene),
                                  {.pitch = static_cast<std::uint8_t>(60 + scene),
                                   .start = 0,
                                   .length = beat / 4,
                                   .velocity = 100});
            // On to the next clip, or this one again.
            project.set_clip_next_action(project.clip_at(track, scene),
                {.on = true,
                 .a = {.what = NextChoice::next},
                 .b = {.what = NextChoice::again},
                 .chance = 50});
            project.set_scene_next_action(
                scene, {.on = true,
                        .a = {.what = NextChoice::next},
                        .fixed = true,
                        .length = static_cast<Tick>(2 + scene) * 4 * beat});
        }
        Engine engine;
        set_midi_outputs(engine, {{"Synth"}});
        engine.update(project);
        LoopbackDevice device(engine, {.sample_rate = 48000.0,
                                       .max_block_frames = 1'000,
                                       .input_channels = 0,
                                       .output_channels = 2,
                                       .midi_output_ports = 1});
        REQUIRE(engine.launch_scene(project.scenes()[0].id));
        device.step(beats * beat_frames - 6'400);
        std::vector<std::pair<std::uint64_t, int>> begun;
        for (const auto& event : device.midi_events(0)) {
            if (event.message.is_note_on()) {
                begun.emplace_back(event.frame, event.message.data1);
            }
        }
        device.stop();
        return begun;
    };
    const auto first = play();
    REQUIRE(first.size() == beats);
    std::size_t off = 0;
    std::set<std::pair<int, int>> steps; // from which clip to which
    for (std::size_t n = 0; n < beats; ++n) {
        off += first[n].first != n * beat_frames ? 1U : 0U;
        if (n > 0) {
            steps.emplace(first[n - 1].second, first[n].second);
        }
    }
    CHECK(off == 0);
    // Each clip was followed by itself and by the next.
    for (int pitch = 60; pitch < 64; ++pitch) {
        CHECK(steps.contains({pitch, pitch}));
        CHECK(steps.contains({pitch, pitch == 63 ? 60 : pitch + 1}));
    }
    CHECK(play() == first);
}

TEST_CASE("Scenes at 90 BPM in 3/4 and 120 BPM in 4/4 change everything on the same downbeat",
          "[engine][GRID-45][TR-13][LFO-3][SYNC-2][CV-30][acceptance][scenario-20]")
{
    // Main, the CV clock and a voltage that an LFO of a beat switches on every beat.
    TempFolder sources;
    TempFolder folder;
    Project project(folder.path(), 2);
    const TrackId audio = project.add_audio_track("Audio");
    Samples clicks(96'000, 0.0f);
    for (std::size_t n = 0; n < clicks.size(); n += 24'000) {
        std::fill_n(clicks.begin() + static_cast<std::ptrdiff_t>(n), 200, 0.5f);
    }
    const auto file = sources.write("clicks.wav", float_wav_file(48'000, {clicks}));
    for (std::size_t scene = 0; scene < 2; ++scene) {
        (void)project.import_audio_clip(audio, scene, file);
        project.set_clip_source_tempo(project.clip_at(audio, scene), Tempo::from_bpm(120.0));
        project.set_clip_stretch(project.clip_at(audio, scene), true);
        project.set_clip_stretch_mode(project.clip_at(audio, scene), StretchMode::repitch);
        project.set_clip_loop(project.clip_at(audio, scene), true);
        project.set_clip_declick(project.clip_at(audio, scene), false);
    }
    project.set_scene_tempo(0, Tempo::from_bpm(90.0));
    project.set_scene_time_signature(0, TimeSignature{.numerator = 3, .denominator = 4});
    project.set_scene_tempo(1, Tempo::from_bpm(120.0));
    project.set_scene_time_signature(1, TimeSignature{.numerator = 4, .denominator = 4});
    (void)project.add_device(audio, ClockDevice{.output = "Clock", .pulses_per_quarter = 1});
    const DeviceId level = project.add_device(audio, CvLevelDevice{.output = "Beat"});
    const ModulatorId lfo = project.add_lfo(audio);
    project.set_lfo(lfo, {.waveform = LfoWaveform::square,
                          .synced = true,
                          .cycle = {.bars = 0, .note = 4}});
    (void)project.add_offset(lfo, CvLevelDestination{level}, 0.1);

    Engine engine;
    set_cv_outputs(engine, {{"Clock", 2, 10.0}, {"Beat", 3, 10.0}});
    set_midi_outputs(engine, {{.name = "Synth", .sync = true}});
    engine.update(project);
    Tap tap(engine);
    LoopbackDevice device(tap, {.sample_rate = 48'000.0,
                                   .max_block_frames = 480 + 7,
                                   .input_channels = 4,
                                   .output_channels = 4,
                                   .midi_output_ports = 1});
    const auto launch = [&](std::size_t scene) {
        REQUIRE(engine.launch_scene(project.scenes()[scene].id));
    };
    launch(0);
    device.step(10'000);
    launch(1); // at the end of the bar of three beats at 90 BPM: 96 000
    device.step(100'000);
    launch(0); // at the end of the bar of four beats at 120 BPM: 192 000
    device.step(190'000);

    std::vector<std::size_t> beats;
    for (std::size_t n = 0; n < 96'000; n += 32'000) {
        beats.push_back(n);
    }
    for (std::size_t n = 96'000; n < 192'000; n += 24'000) {
        beats.push_back(n);
    }
    for (std::size_t n = 192'000; n < 290'000; n += 32'000) {
        beats.push_back(n);
    }
    const auto rises = [&](std::size_t channel, float over) {
        std::vector<std::size_t> found;
        const Samples played = tap.output(channel);
        for (std::size_t n = 0; n < 290'000; ++n) {
            if (played[n] > over && (n == 0 || played[n - 1] <= over)) {
                found.push_back(n);
            }
        }
        return found;
    };
    CHECK(rises(0, 0.1f) == beats);
    CHECK(rises(2, 0.1f) == beats);
    CHECK(rises(3, 0.0f) == beats);
    // Every 24th MIDI clock is a beat.
    std::vector<std::size_t> clocks;
    for (const auto& event : device.midi_events(0)) {
        if (event.message == MidiMessage::clock()) {
            clocks.push_back(static_cast<std::size_t>(event.frame));
        }
    }
    std::vector<std::size_t> on_beats;
    for (std::size_t n = 0; n < clocks.size() && on_beats.size() < beats.size(); n += 24) {
        on_beats.push_back(clocks[n]);
    }
    CHECK(on_beats == beats);
    device.stop();
}
