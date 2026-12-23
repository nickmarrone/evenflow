// SPDX-License-Identifier: AGPL-3.0-or-later

// A track's delay (TRK-30): it moves the track's audio, the notes it sends to
// hardware and its CV, and a negative one delays all the others instead (LAT-3).

#include "../support/arrange.hpp"
#include "output_tap.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::set_track_group;
using evenflow::test::float_wav_file;
using evenflow::test::Tap;
using evenflow::test::TempFolder;

namespace {

using Frames = std::vector<std::size_t>;

constexpr std::uint32_t block_frames = 64;
constexpr std::size_t pulse_channel = 2;
// 10 ms at 48 kHz.
constexpr std::size_t ten_ms = 480;

// Two Audio Tracks that each play a click at each quarter note, one hard left and
// one hard right; a MIDI Track that plays a note at a quarter note (24 000 frames)
// on a MIDI port; and on the first Audio Track, a clock that pulses a CV output at
// each quarter note.
struct Rig {
    Rig()
    {
        project.set_launch_quantization(LaunchQuantization::none());
        // A bar of clicks, one at each quarter note.
        std::vector<float> click(96'000, 0.0f);
        for (std::size_t n = 0; n < click.size(); n += 24'000) {
            click[n] = 1.0f;
        }
        const auto file = sources.write("click.wav", float_wav_file(48'000, {click}));
        for (const auto& [track, pan] : {std::pair{left, -1.0}, std::pair{right, 1.0}}) {
            project.set_track_pan(track, pan);
            launches.emplace_back(track, project.import_audio_clip(track, 0, file).id);
        }
        project.set_track_midi_output(notes, MidiOutputTarget{.port = "Port", .channel = 1});
        launches.emplace_back(notes, project.create_midi_clip(notes, 0).id);
        project.add_midi_note(project.clip_at(notes, 0), MidiNote{.pitch = 60,
                                                 .start = ticks_per_quarter_note,
                                                 .length = ticks_per_quarter_note / 4,
                                                 .velocity = 100});
        (void)project.add_device(left, ClockDevice{.output = "Pulse", .pulses_per_quarter = 1});
        engine.set_cv_outputs({{"Pulse", pulse_channel, 10.0}});
        engine.set_midi_outputs({{"Port", false, 0.0}});
    }
    ~Rig() { device.stop(); }

    void launch()
    {
        device.start();
        engine.update(project);
        for (const auto& [track, clip] : launches) {
            REQUIRE(engine.launch_clip(track, clip));
        }
    }
    // Where the clicks of an output channel are.
    [[nodiscard]] Frames clicks(std::size_t channel) const
    {
        Frames at;
        const std::vector<float> out = tap.output(channel);
        for (std::size_t n = 0; n < out.size(); ++n) {
            if (std::abs(out[n]) > 0.5f) {
                at.push_back(n);
            }
        }
        return at;
    }
    [[nodiscard]] Frames sent_notes() const
    {
        Frames at;
        for (const auto& event : device.midi_events(0)) {
            if (event.message.is_channel_message()) {
                at.push_back(static_cast<std::size_t>(event.frame));
            }
        }
        return at;
    }
    [[nodiscard]] Frames pulses() const
    {
        Frames at;
        const std::vector<float> out = tap.output(pulse_channel);
        for (std::size_t n = 0; n < out.size(); ++n) {
            if (out[n] != 0.0f && (n == 0 || out[n - 1] == 0.0f)) {
                at.push_back(n);
            }
        }
        return at;
    }

    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId left = project.add_audio_track("Left");
    TrackId right = project.add_audio_track("Right");
    TrackId notes = project.add_midi_track("Notes");
    std::vector<std::pair<TrackId, ClipId>> launches;
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device{tap, AudioFormat{.sample_rate = 48'000.0,
                                           .max_block_frames = block_frames,
                                           .input_channels = 3,
                                           .output_channels = 3,
                                           .midi_output_ports = 1}};
};

TrackDelay ms(double amount)
{
    return TrackDelay{.amount = amount, .unit = TrackDelay::Unit::ms};
}

} // namespace

TEST_CASE("A track's delay is kept in ms or in samples, within its limits",
          "[engine][TRK-30]")
{
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    CHECK(project.track(track).delay == TrackDelay{});
    CHECK(TrackDelay{}.frames(48'000.0) == 0);

    project.set_track_delay(track, ms(-10.0));
    CHECK(project.track(track).delay.frames(48'000.0) == -480);
    // Too far either way is as far as it goes.
    project.set_track_delay(track, ms(900.0));
    CHECK(project.track(track).delay == ms(TrackDelay::max_ms));
    const TrackDelay samples{.amount = 100.4, .unit = TrackDelay::Unit::samples};
    project.set_track_delay(track, samples);
    CHECK(project.track(track).delay.amount == 100.0);
    CHECK(project.track(track).delay.frames(96'000.0) == 100);
    // In samples, it is still no more than 500 ms at the device's rate *(proposed)*.
    project.set_track_delay(track, {.amount = -30'000, .unit = TrackDelay::Unit::samples});
    CHECK(project.track(track).delay.frames(48'000.0) == -24'000);
    CHECK(project.track(track).delay.frames(96'000.0) == -30'000);
    CHECK_THROWS_AS(project.set_track_delay(track, ms(std::nan(""))), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_delay(TrackId{999}, ms(1.0)), std::out_of_range);
}

TEST_CASE("A track's delay moves its audio, its notes and its CV", "[engine][TRK-30][LAT-1]")
{
    Rig rig;
    rig.project.set_track_delay(rig.left, ms(10.0));
    rig.project.set_track_delay(rig.notes, ms(10.0));
    rig.launch();
    rig.device.step(32'000);
    CHECK(rig.engine.compensated_latency() == 0);
    CHECK(rig.clicks(0) == Frames{ten_ms, 24'000 + ten_ms});
    CHECK(rig.clicks(1) == Frames{0, 24'000});
    CHECK(rig.sent_notes() == Frames{24'000 + ten_ms, 30'000 + ten_ms});
    CHECK(rig.pulses() == Frames{ten_ms, 24'000 + ten_ms});
}

TEST_CASE("A negative delay makes a track early by delaying all the others",
          "[engine][TRK-30][LAT-1][LAT-3]")
{
    Rig rig;
    rig.project.set_track_delay(rig.left, ms(-10.0));
    rig.launch();
    CHECK(rig.engine.compensated_latency() == ten_ms);
    rig.device.step(32'000);
    CHECK(rig.clicks(0) == Frames{0, 24'000});
    CHECK(rig.clicks(1) == Frames{ten_ms, 24'000 + ten_ms});
    CHECK(rig.sent_notes() == Frames{24'000 + ten_ms, 30'000 + ten_ms});
    CHECK(rig.pulses() == Frames{0, 24'000});
}

TEST_CASE("A negative delay of the notes makes the audio wait for them",
          "[engine][TRK-30][LAT-1][LAT-3]")
{
    Rig rig;
    rig.project.set_track_delay(rig.notes, ms(-10.0));
    rig.launch();
    CHECK(rig.engine.compensated_latency() == ten_ms);
    rig.device.step(32'000);
    CHECK(rig.sent_notes() == Frames{24'000, 30'000});
    CHECK(rig.clicks(0) == Frames{ten_ms, 24'000 + ten_ms});
    CHECK(rig.pulses() == Frames{ten_ms, 24'000 + ten_ms});
}

TEST_CASE("A delay in a Group moves all it holds", "[engine][TRK-30][LAT-4]")
{
    Rig rig;
    const TrackId group = rig.project.add_group("Group");
    set_track_group(rig.project, rig.right, group);
    rig.project.set_track_delay(group, ms(-10.0));
    rig.launch();
    CHECK(rig.engine.compensated_latency() == ten_ms);
    rig.device.step(32'000);
    CHECK(rig.clicks(1) == Frames{0, 24'000});
    CHECK(rig.clicks(0) == Frames{ten_ms, 24'000 + ten_ms});
}

TEST_CASE("A delay changed while playing leaves no note hanging",
          "[engine][TRK-30][LAT-2][MID-11]")
{
    Rig rig;
    rig.project.set_track_delay(rig.notes, ms(100.0));
    rig.launch();
    // The note has started, and its end is waiting.
    rig.device.step(30'000);
    CHECK(rig.sent_notes() == Frames{24'000 + 4'800});
    const double new_delay = GENERATE(0.0, 300.0, -200.0);
    CAPTURE(new_delay);
    rig.project.set_track_delay(rig.notes, ms(new_delay));
    rig.project.set_track_delay(rig.left, ms(new_delay));
    rig.engine.update(rig.project);
    rig.device.step(60'000);
    // Each note that started ends.
    std::size_t sounding = 0;
    for (const auto& event : rig.device.midi_events(0)) {
        if (event.message.is_note_on() && event.message.data2 != 0) {
            ++sounding;
        } else if (event.message.is_note_off() || event.message.is_note_on()) {
            REQUIRE(sounding > 0);
            --sounding;
        }
    }
    CHECK(sounding == 0);
    CHECK(rig.sent_notes().size() == 2);
    // The sound fades from one time to the other (DelayLine, LAT-2), and is
    // heard at the new one.
    const auto late = static_cast<std::size_t>(std::max(0.0, -new_delay) * 48.0);
    CHECK(rig.clicks(1).back() == 72'000 + late);
}

TEST_CASE("A track's delay is saved, in the unit it was typed in", "[engine][TRK-30][PRJ-1]")
{
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId in_ms = project.add_audio_track("ms");
    const TrackId in_samples = project.add_midi_track("samples");
    const TrackId none = project.add_group("none");
    project.set_track_delay(in_ms, ms(-12.5));
    project.set_track_delay(in_samples, {.amount = 300, .unit = TrackDelay::Unit::samples});
    save_project(project);
    const Project opened = open_project(folder.path());
    CHECK(opened.track(in_ms).delay == ms(-12.5));
    CHECK(opened.track(in_samples).delay
          == TrackDelay{.amount = 300, .unit = TrackDelay::Unit::samples});
    CHECK(opened.track(none).delay == TrackDelay{});
}
