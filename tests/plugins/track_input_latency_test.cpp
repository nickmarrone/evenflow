// SPDX-License-Identifier: AGPL-3.0-or-later

// Latency compensation of what an Audio Track takes in (LAT-4, TRK-23), and the tap
// points of a MIDI Track with an Instrument (TRK-24). What an input plays otherwise
// is in tests/engine/track_input_playback_test.cpp.

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::problems_of;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
constexpr std::size_t latency = 256; // what the latent effect reports
const AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

struct Session {
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    Engine engine;

    Session()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        engine.plugins().set_hosting(
            PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                          .plugins = {found_plugin(tp::Kind::latent_effect),
                                      found_plugin(tp::Kind::recorder_instrument)},
                          .wait = 10s,
                          .loading = PluginLoading::blocking});
    }
    void make_late(TrackId track, std::size_t times = 1)
    {
        for (std::size_t n = 0; n < times; ++n) {
            (void)project.add_plugin_effect(track, found_plugin(tp::Kind::latent_effect));
        }
    }
    // Plays all clips from the start.
    RenderedChannels play(std::size_t frames)
    {
        OfflineRenderer renderer(engine, stereo);
        engine.update(project);
        for (const Track& track : project.tracks()) {
            if (track.slots.empty()) {
                continue;
            }
            const Slot& slot = track.slots.front();
            if (slot.clip) {
                REQUIRE(engine.launch_clip(track.id, slot.clip->id));
            } else if (slot.midi_clip) {
                REQUIRE(engine.launch_clip(track.id, slot.midi_clip->id));
            }
        }
        return renderer.render(frames);
    }
};

std::vector<std::size_t> heard_at(const std::vector<float>& samples)
{
    std::vector<std::size_t> frames;
    for (std::size_t n = 0; n < samples.size(); ++n) {
        if (samples[n] != 0.0f) {
            frames.push_back(n);
        }
    }
    return frames;
}

bool same_sound(const std::vector<float>& late, const std::vector<float>& samples,
                std::size_t frames, float gain = 1.0f)
{
    for (std::size_t n = 0; n < late.size(); ++n) {
        if (std::abs(late[n] - (n < frames ? 0.0f : gain * samples[n - frames])) > 2.0e-6f) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("What an Audio Track takes in arrives in time with its clip, at every tap point",
          "[engine][LAT-4][TRK-20][TRK-23][TRK-24][test_plugins][TEST-5]")
{
    constexpr std::size_t at = 100;
    Session session;
    Project& project = session.project;
    std::vector<std::vector<float>> clip(2, std::vector<float>(at + 1, 0.0f));
    clip[0][at] = clip[1][at] = 0.125f;
    const auto file = session.sources.write("clip.wav", float_wav_file(48000, clip));
    const auto add_track = [&](const char* name) {
        const TrackId track = project.add_audio_track(name);
        (void)project.import_audio_clip(track, 0, file);
        return track;
    };
    // `taken` is heard only where `taker` takes it, and `sent` goes through `taker` too.
    const TrackId taken = add_track("taken");
    const TrackId sent = add_track("sent");
    const TrackId taker = add_track("taker");
    const TrackId apart = add_track("apart");
    const TapPoint tap =
        GENERATE(TapPoint::before_effects, TapPoint::after_effects, TapPoint::after_strip);
    CAPTURE(static_cast<int>(tap));
    project.set_track_output(taken, AudioOutput::sends_only());
    project.set_track_input(taker, taken, tap);
    project.set_track_output(sent, AudioOutput::to_track(taker));
    session.make_late(taken, 3);
    session.make_late(sent);
    session.make_late(taker, 2);
    session.make_late(apart);

    // Before its effects, it is not late.
    const std::size_t total = (tap == TapPoint::before_effects ? 3 : 5) * latency;
    const RenderedChannels heard = session.play(8 * block);
    CHECK(session.engine.compensated_latency() == total);
    for (const std::vector<float>& channel : heard) {
        REQUIRE(heard_at(channel) == std::vector<std::size_t>{at + total});
        CHECK(std::abs(channel[at + total] - 4 * 0.125f * static_cast<float>(pan_gains(0.0).left))
              < 0.15f);
    }
    CHECK(problems_of(session.engine).empty());
}

TEST_CASE("A MIDI Track can be taken in before its effects, as its Instrument plays it",
          "[engine][TRK-24][LAT-4][test_plugins][TEST-5]")
{
    constexpr std::size_t frames = 16 * block;
    enum class Heard { alone, before_effects, after_effects };
    const auto play = [&](Heard heard) {
        Session session;
        Project& project = session.project;
        const TrackId notes = project.add_midi_track("Notes");
        (void)project.set_instrument(notes, found_plugin(tp::Kind::recorder_instrument));
        (void)project.create_midi_clip(notes, 0);
        project.add_midi_note(project.clip_at(notes, 0),
                              MidiNote{.pitch = 60,
                                       .start = 0,
                                       .length = ticks_per_quarter_note,
                                       .velocity = 100});
        project.set_track_pan(notes, -1.0);
        if (heard != Heard::alone) {
            const TrackId taker = project.add_audio_track("Taker");
            project.set_track_pan(taker, -1.0);
            project.set_track_input(taker, notes,
                                    heard == Heard::before_effects ? TapPoint::before_effects
                                                                   : TapPoint::after_effects);
            project.set_track_mute(notes, true);
            // Effects that halve the sound and make it late.
            EffectDevice utility = EffectDevice::of(EffectKind::utility);
            utility.values[UtilitySetting::gain] = gain_to_db(0.5);
            (void)project.add_device(notes, utility);
            session.make_late(notes);
        }
        return session.play(frames)[0];
    };
    const std::vector<float> alone = play(Heard::alone);
    REQUIRE(std::ranges::any_of(alone, [](float sample) { return std::abs(sample) > 0.01f; }));
    // Main waits for the muted track's own way too.
    CHECK(same_sound(play(Heard::before_effects), alone, latency));
    CHECK(same_sound(play(Heard::after_effects), alone, latency, 0.5f));
}
