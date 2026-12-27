// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios of milestone 1 that need plugins and CV together
// (docs/spec/m1/11-acceptance.md): one LFO on everything it can reach, and a
// Project that uses it all, saved and opened again.

#include "../engine/output_tap.hpp"
#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"
#include "plugin_state_support.hpp"

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/plugin_parameters.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"
#include "../support/device.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::float_wav_file;
using evenflow::test::found_plugin;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;
using namespace std::chrono_literals;

namespace {

constexpr double sample_rate = 48000.0;
constexpr std::uint32_t block = 64;
constexpr double span = 10.0;
constexpr double rate_hz = 5.0;
// Main on outputs 0 and 1, then the CV output "Mod" on 2.
constexpr std::size_t mod_channel = 2;
const AudioFormat format{.sample_rate = sample_rate,
                         .max_block_frames = block,
                         .input_channels = 3,
                         .output_channels = 3};

double sine(std::size_t frame)
{
    return std::sin(2.0 * std::numbers::pi * rate_hz * static_cast<double>(frame) / sample_rate);
}

PluginHosting hosting()
{
    return PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                         .plugins = {found_plugin(tp::Kind::recorder_effect, tp::Format::clap),
                                     found_plugin(tp::Kind::recorder_effect, tp::Format::vst3)},
                         .wait = 10s,
                         .loading = PluginLoading::blocking};
}

// An Audio Track playing a steady 0.5 through a CLAP and a VST3 effect, and
// one LFO on its volume, on a parameter of each effect and on a CV output.
struct Everywhere {
    tp::ScopedLog log; // before the Sandboxes start
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId track = project.add_audio_track("Audio");
    ClipId clip{};

    Everywhere()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        const auto file =
            sources.write("level.wav", float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
        clip = project.import_audio_clip(track, 0, file).id;
        project.set_track_volume(track, -6.0);
        const DeviceId clap = project.add_plugin_effect(
            track, found_plugin(tp::Kind::recorder_effect, tp::Format::clap));
        const DeviceId vst3 = project.add_plugin_effect(
            track, found_plugin(tp::Kind::recorder_effect, tp::Format::vst3));
        const DeviceId level =
            project.add_device(track, CvLevelDevice{.output = "Mod", .level_volts = 1.0});

        const ModulatorId lfo = project.add_lfo(track);
        project.set_lfo_rate(lfo, rate_hz);
        (void)project.add_offset(lfo, TrackVolumeDestination{track}, 0.3);
        const AmountId range =
            project.add_offset(lfo, PluginParameterDestination{clap, tp::param_tone}, 1.0);
        project.set_amount_range(range, 0.2, 0.6);
        (void)project.add_offset(lfo, PluginParameterDestination{vst3, tp::param_tone}, 0.25);
        (void)project.add_offset(lfo, CvLevelDestination{level}, 0.2);
    }
};

std::size_t frame_of(const tp::LoggedEvent& event)
{
    return static_cast<std::size_t>(event.integer("block")) * block
           + static_cast<std::size_t>(event.integer("offset"));
}

// Plays `project` through the loopback for a whole cycle of the LFO, and checks
// every Destination, frame by frame.
void check_every_destination(const Project& project, TrackId track, ClipId clip,
                             const tp::ScopedLog& log)
{
    constexpr std::size_t frames = 10'000;
    Engine engine;
    set_cv_outputs(engine, {{"Mod", mod_channel, span}});
    engine.plugins().set_hosting(hosting());
    Tap tap{engine};
    LoopbackDevice device{tap, format};
    engine.update(project);
    REQUIRE(engine.launch_clip(track, clip));
    device.step(frames + block);
    device.stop();

    const double travel = volume_travel(-6.0);
    for (std::size_t n = 0; n < frames; ++n) {
        INFO("frame " << n);
        // A fifth of the range, which is 20 V wide, either way of 1 V.
        const double volts = static_cast<double>(tap.output(mod_channel, n)) * span;
        REQUIRE(std::abs(volts - (1.0 + 0.2 * 2.0 * span * sine(n))) < 0.001 * span);
        const double gain = volume_gain_at(travel + 0.3 * sine(n));
        REQUIRE(static_cast<double>(tap.output(0, n))
                == Approx(0.5 * pan_gains(0.0).left * gain).margin(5e-5));
    }

    // The CLAP plugin hears how far its 0.5 is moved, the VST3 plugin where to.
    const auto events = tp::read_recorder_log(log.path());
    const auto clap = tp::events_of_kind(events, "param_mod");
    REQUIRE(clap.size() >= frames / PluginParameters::point_spacing);
    for (const auto& event : clap) {
        CHECK(event.integer("param") == tp::param_tone);
        CHECK(0.5 + event.real("amount") == Approx(0.4 + 0.2 * sine(frame_of(event))));
    }
    const auto vst3 = tp::events_of_kind(events, "param_value");
    REQUIRE(vst3.size() >= frames / PluginParameters::point_spacing);
    for (const auto& event : vst3) {
        CHECK(event.integer("param") == tp::param_tone);
        CHECK(event.real("value") == Approx(0.5 + 0.25 * sine(frame_of(event))));
    }
}

} // namespace

TEST_CASE("One LFO drives a volume, a CLAP and a VST3 parameter and a CV output at once",
          "[engine][MOD-2][MOD-3][MOD-13][PLG-23][CV-5][TEST-2][test_plugins][TEST-5]"
          "[acceptance][scenario-4]")
{
    const Everywhere everywhere;
    check_every_destination(everywhere.project, everywhere.track, everywhere.clip,
                            everywhere.log);
}

TEST_CASE("A Project that uses everything opens as it was saved, and plays the same",
          "[engine][PRJ-3][MOD-2][PLG-23][CV-5][test_plugins][TEST-5][acceptance][scenario-9]")
{
    Everywhere everywhere;
    Project& project = everywhere.project;
    // Beside the LFO's track: a clip in Smooth, notes, and poly CV, clock
    // and a plugin on their tracks, each as the other scenarios use them.
    const TrackId loop = project.add_audio_track("Loop");
    const auto bar = everywhere.sources.write(
        "bar.wav", float_wav_file(48000, {std::vector<float>(96'000, 0.25f)}));
    (void)project.import_audio_clip(loop, 0, bar, true);
    project.set_clip_stretch_mode(project.clip_at(loop, 0), StretchMode::high_quality);
    const TrackId voices = project.add_midi_track("Voices");
    (void)project.create_midi_clip(voices, 0);
    project.add_midi_note(project.clip_at(voices, 0),
        MidiNote{.pitch = 60, .start = 0, .length = ticks_per_quarter_note, .velocity = 100});
    (void)project.add_device(voices, PitchGateDevice{});
    (void)project.add_device(loop, ClockDevice{.output = "Clock"});
    save_project(project);

    const Project opened = open_project(everywhere.folder.path());
    CHECK(project_document(opened) == project_document(project));
    check_every_destination(opened, everywhere.track, everywhere.clip, everywhere.log);
}
