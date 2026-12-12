// SPDX-License-Identifier: AGPL-3.0-or-later

// The clock output device (CV-30, CV-31, CV-33) through the engine, observed
// through the loopback device (TEST-2): which samples a pulse rises on, how
// long it stays high, and when nothing is sent.
//
// At 120 BPM and 48 kHz a quarter note is 24 000 frames, so every rate gives a
// whole number of frames between pulses, and each pulse falls on exactly the
// frame k * 24 000 / rate.

#include "wav_writer.hpp"

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using evenflow::engine::AudioBlock;
using evenflow::engine::AudioCallback;
using evenflow::engine::AudioFormat;
using evenflow::engine::ClockDevice;
using evenflow::engine::ClockWidthMode;
using evenflow::engine::CvLevelDevice;
using evenflow::engine::DeviceId;
using evenflow::engine::Engine;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::Project;
using evenflow::engine::TrackId;
using evenflow::test::TempFolder;

namespace {

constexpr std::uint32_t block_frames = 64;
constexpr std::size_t clock_channel = 2;
constexpr std::size_t other_channel = 3;
constexpr std::size_t quarter_frames = 24000;
const AudioFormat format{.sample_rate = 48000.0,
                         .max_block_frames = block_frames,
                         .input_channels = 4,
                         .output_channels = 4,
                         .midi_output_ports = 0};

// Records what the device feeds back: the samples the engine wrote one block
// earlier.
class Tap final : public AudioCallback {
public:
    explicit Tap(Engine& engine) : engine_(engine) {}

    void prepare(const AudioFormat& stream) override
    {
        heard.assign(stream.input_channels, {});
        engine_.prepare(stream);
    }
    void process(const AudioBlock& block) noexcept override
    {
        for (std::size_t c = 0; c < heard.size(); ++c) {
            heard[c].insert(heard[c].end(), block.inputs[c], block.inputs[c] + block.frames);
        }
        engine_.process(block);
    }
    void release() noexcept override { engine_.release(); }

    [[nodiscard]] float output(std::size_t c, std::size_t frame) const
    {
        return heard[c].at(frame + block_frames);
    }

    std::vector<std::vector<float>> heard;

private:
    Engine& engine_;
};

// A volts value as the sample a 10 V span gives for it.
constexpr float sample(double volts)
{
    return static_cast<float>(volts / 10.0);
}
const float high = sample(ClockDevice::high_volts);

// An Audio Track with a clock device sending to "Clock" (10 V span, channel
// 2), an engine and the loopback device around it.
struct Rig {
    Rig() : project(folder.path(), 1), track(project.add_audio_track("Clock track"))
    {
        project.set_launch_quantization(evenflow::engine::LaunchQuantization::none());
        device_id = project.add_device(track, ClockDevice{.output = "Clock"});
        engine.set_cv_outputs({{"Clock", clock_channel, 10.0}, {"Other", other_channel, 10.0}});
    }
    ~Rig() { device.stop(); }

    void update() { engine.update(project); }
    void play()
    {
        update();
        REQUIRE(engine.transport().play());
    }
    void run(std::size_t frames) { device.step(frames + block_frames); }

    // The frames in [from, to) of channel `c` that are not `value`.
    [[nodiscard]] std::size_t count_not(std::size_t c, std::size_t from, std::size_t to,
                                        float value) const
    {
        std::size_t count = 0;
        for (std::size_t n = from; n < to; ++n) {
            count += tap.output(c, n) != value ? 1U : 0U;
        }
        return count;
    }
    [[nodiscard]] bool all(std::size_t c, std::size_t from, std::size_t to, float value) const
    {
        return count_not(c, from, to, value) == 0;
    }
    // The frames in [0, frames) of the clock channel at which it goes from 0 V
    // to high.
    [[nodiscard]] std::vector<std::size_t> rises(std::size_t frames) const
    {
        std::vector<std::size_t> at;
        float before = 0.0f;
        for (std::size_t n = 0; n < frames; ++n) {
            const float now = tap.output(clock_channel, n);
            if (now == high && before == 0.0f) {
                at.push_back(n);
            }
            before = now;
        }
        return at;
    }
    [[nodiscard]] std::size_t high_frames(std::size_t from, std::size_t to) const
    {
        return (to - from) - count_not(clock_channel, from, to, high);
    }

    TempFolder folder;
    Project project;
    TrackId track;
    DeviceId device_id{};
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device{tap, format};
};

} // namespace

TEST_CASE("The clock device sits on any track and keeps its settings", "[engine][CV-30][CV-31]")
{
    Project project("clock-device-test", 2);
    const TrackId audio = project.add_audio_track("Audio");
    const TrackId midi = project.add_midi_track("Notes");

    const DeviceId first = project.add_device(audio, ClockDevice{});
    const DeviceId second = project.add_device(midi, ClockDevice{.output = "Clock 1"});
    CHECK(first != second);
    const ClockDevice& fresh = *project.track(audio).devices_of<ClockDevice>().at(0);
    CHECK(fresh.output == std::nullopt);
    CHECK(fresh.pulses_per_quarter == 4);
    CHECK(fresh.width_mode == ClockWidthMode::percent);
    CHECK(fresh.width_percent == 50.0);
    CHECK(fresh.width_ms == 5.0);
    CHECK(project.track(midi).devices_of<ClockDevice>().at(0)->output == "Clock 1");

    project.set_device(audio, first, &ClockDevice::output, "Out");
    project.set_device(audio, first, &ClockDevice::pulses_per_quarter, 48);
    project.set_device(audio, first, &ClockDevice::width_mode, ClockWidthMode::milliseconds);
    project.set_device(audio, first, &ClockDevice::width_percent, 25.0);
    project.set_device(audio, first, &ClockDevice::width_ms, 12.5);
    const ClockDevice& set = *project.track(audio).devices_of<ClockDevice>().at(0);
    CHECK(set.output == "Out");
    CHECK(set.pulses_per_quarter == 48);
    CHECK(set.width_mode == ClockWidthMode::milliseconds);
    CHECK(set.width_percent == 25.0);
    CHECK(set.width_ms == 12.5);

    project.remove_device(audio, first);
    CHECK(project.track(audio).devices_of<ClockDevice>().empty());
    CHECK(project.track(midi).devices_of<ClockDevice>().size() == 1);
}

TEST_CASE("A duplicated track has clock devices of its own", "[engine][CV-30]")
{
    Project project("clock-device-test", 1);
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_device(track, ClockDevice{.output = "A"});
    project.set_device(track, device, &ClockDevice::pulses_per_quarter, 24);

    const TrackId copy = project.duplicate_track(track);
    REQUIRE(project.track(copy).devices_of<ClockDevice>().size() == 1);
    const ClockDevice copied = *project.track(copy).devices_of<ClockDevice>()[0];
    CHECK(copied.id != device);
    CHECK(copied.output == "A");
    CHECK(copied.pulses_per_quarter == 24);
    project.set_device(copy, copied.id, &ClockDevice::pulses_per_quarter, 2);
    CHECK(project.track(track).devices_of<ClockDevice>()[0]->pulses_per_quarter == 24);
}

TEST_CASE("The clock device refuses a rate or width it cannot hold", "[engine][CV-31]")
{
    Project project("clock-device-test", 1);
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId device = project.add_device(track, ClockDevice{.output = "A"});

    for (const std::uint8_t rate : std::vector<std::uint8_t>{0, 3, 5, 6, 16, 47, 49, 96, 255}) {
        INFO("rate " << int{rate});
        CHECK_THROWS_AS(project.set_device(track, device, &ClockDevice::pulses_per_quarter, rate),
                        std::invalid_argument);
    }
    for (const double percent : {0.0, 0.5, 99.5, 100.0, -5.0, std::nan("")}) {
        CHECK_THROWS_AS(project.set_device(track, device, &ClockDevice::width_percent, percent),
                        std::invalid_argument);
    }
    for (const double ms : {0.0, 0.05, 1000.5, -1.0, std::nan("")}) {
        CHECK_THROWS_AS(project.set_device(track, device, &ClockDevice::width_ms, ms),
                        std::invalid_argument);
    }
    CHECK_THROWS_AS(project.set_device(track, device, &ClockDevice::output, ""),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.add_device(track, ClockDevice{.output = ""}), std::invalid_argument);
    CHECK_THROWS_AS(project.set_device(track, DeviceId{999}, &ClockDevice::pulses_per_quarter, 4),
                    std::out_of_range);
    CHECK_THROWS_AS(project.set_device(TrackId{999}, device, &ClockDevice::pulses_per_quarter, 4),
                    std::out_of_range);
    CHECK_THROWS_AS(project.remove_device(track, DeviceId{999}), std::out_of_range);
    CHECK_THROWS_AS(project.add_device(TrackId{999}, ClockDevice{}), std::out_of_range);
    // Nothing changed.
    const ClockDevice& kept = *project.track(track).devices_of<ClockDevice>().at(0);
    CHECK(kept.pulses_per_quarter == 4);
    CHECK(kept.width_percent == 50.0);
    CHECK(kept.width_ms == 5.0);
    CHECK(kept.output == "A");
}

TEST_CASE("Every rate divides the quarter note into whole ticks", "[engine][CV-31]")
{
    for (const std::uint8_t rate : ClockDevice::rates) {
        CHECK(evenflow::engine::ticks_per_quarter_note % rate == 0);
    }
}

TEST_CASE("Pulses rise on the expected samples for each rate, from the downbeat",
          "[engine][CV-30][CV-31][CV-5]")
{
    const std::uint8_t rate = GENERATE(as<std::uint8_t>{}, 1, 2, 4, 8, 12, 24, 48);
    INFO("rate " << int{rate});
    Rig rig;
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::pulses_per_quarter, rate);
    rig.play();
    const std::size_t frames = 2 * quarter_frames + 1000;
    rig.run(frames);

    const std::size_t period = quarter_frames / static_cast<std::size_t>(rate);
    std::vector<std::size_t> expected;
    for (std::size_t at = 0; at < frames; at += period) {
        expected.push_back(at);
    }
    CHECK(rig.rises(frames) == expected);
    // The first pulse is on the first frame, and the output is 0 V otherwise,
    // at the default 50 % width.
    CHECK(rig.tap.output(clock_channel, 0) == high);
    CHECK(rig.high_frames(0, frames) == (frames / period) * (period / 2)
                                            + std::min(frames % period, period / 2));
    // Nothing else leaves on the other CV output.
    CHECK(rig.all(other_channel, 0, frames, 0.0f));
}

TEST_CASE("A percentage width is that share of the pulse period", "[engine][CV-31]")
{
    const double percent = GENERATE(1.0, 10.0, 25.0, 50.0, 75.0, 99.0);
    INFO("percent " << percent);
    Rig rig;
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::width_percent, percent);
    rig.play();
    rig.run(4 * 6000);
    // The default rate: 6000 frames between pulses.
    const auto wide = static_cast<std::size_t>(std::lround(6000.0 * percent / 100.0));
    for (std::size_t pulse = 0; pulse < 4; ++pulse) {
        INFO("pulse " << pulse);
        CHECK(rig.all(clock_channel, pulse * 6000, pulse * 6000 + wide, high));
        CHECK(rig.all(clock_channel, pulse * 6000 + wide, (pulse + 1) * 6000, 0.0f));
    }
}

TEST_CASE("A fixed width is that time, 5 ms by default", "[engine][CV-31]")
{
    Rig rig;
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::width_mode,
                           ClockWidthMode::milliseconds);
    rig.play();
    rig.run(3 * 6000);
    // 5 ms is 240 frames at 48 kHz.
    for (std::size_t pulse = 0; pulse < 3; ++pulse) {
        CHECK(rig.all(clock_channel, pulse * 6000, pulse * 6000 + 240, high));
        CHECK(rig.all(clock_channel, pulse * 6000 + 240, (pulse + 1) * 6000, 0.0f));
    }
}

TEST_CASE("A fixed width of another time follows the setting", "[engine][CV-31]")
{
    Rig rig;
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::width_mode,
                           ClockWidthMode::milliseconds);
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::width_ms, 0.5);
    rig.play();
    rig.run(2 * 6000);
    CHECK(rig.high_frames(0, 6000) == 24);
    CHECK(rig.high_frames(6000, 12000) == 24);
}

TEST_CASE("A width that would reach the next pulse leaves the output low between pulses",
          "[engine][CV-31]")
{
    Rig rig;
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::pulses_per_quarter,
                           48); // 500 frames apart
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::width_mode,
                           ClockWidthMode::milliseconds);
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::width_ms,
                           ClockDevice::max_width_ms);
    rig.play();
    rig.run(10000);
    // Held high but for the last frame of each period, so each pulse still
    // rises: also the one at 8000, the first frame of a block.
    static_assert(8000 % block_frames == 0);
    CHECK(rig.rises(10000).size() == 20);
    for (std::size_t pulse = 0; pulse < 20; ++pulse) {
        CHECK(rig.tap.output(clock_channel, pulse * 500 + 499) == 0.0f);
        CHECK(rig.tap.output(clock_channel, pulse * 500 + 498) == high);
    }

    // The same at the widest percentage, at a rate fast enough for one frame to
    // matter.
    Rig narrow;
    narrow.project.set_device(narrow.track, narrow.device_id, &ClockDevice::pulses_per_quarter, 48);
    narrow.project.set_device(narrow.track, narrow.device_id, &ClockDevice::width_percent,
                              ClockDevice::max_width_percent);
    narrow.play();
    narrow.run(5000);
    CHECK(narrow.rises(5000).size() == 10);
    CHECK(narrow.tap.output(clock_channel, 499) == 0.0f);
}

TEST_CASE("The pulses follow the tempo", "[engine][CV-30]")
{
    Rig rig;
    rig.update();
    rig.engine.transport().set_tempo(evenflow::engine::Tempo::from_bpm(60.0));
    REQUIRE(rig.engine.transport().play());
    rig.run(3 * 12000);
    // At 60 BPM a quarter note is 48 000 frames, so 12 000 between pulses.
    CHECK(rig.rises(3 * 12000) == std::vector<std::size_t>{0, 12000, 24000});
}

TEST_CASE("A tempo rise during a wide pulse still leaves the output low before the next",
          "[engine][CV-30][CV-31]")
{
    // A pulse a quarter note at 60 BPM (1.68 ticks a frame), 99 % wide, then
    // 240 BPM (6.72 ticks a frame) from frame `change`: the next pulse comes
    // long before the one in progress would have ended. It falls in the middle
    // of a block, or on the first frame of one.
    const auto [change, next] = GENERATE(std::pair<std::size_t, std::size_t>{4800, 15600},
                                         std::pair<std::size_t, std::size_t>{4736, 15552});
    CAPTURE(change, next);
    Rig rig;
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::pulses_per_quarter, 1);
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::width_percent, 99.0);
    rig.engine.transport().set_tempo(evenflow::engine::Tempo::from_bpm(60.0));
    rig.play();
    rig.device.step(change);
    rig.engine.transport().set_tempo(evenflow::engine::Tempo::from_bpm(240.0));
    rig.run(next + 12500 - change);
    CHECK(rig.rises(next + 12500) == std::vector<std::size_t>{0, next, next + 12000});
    CHECK(rig.all(clock_channel, 0, next - 1, high));
    CHECK(rig.tap.output(clock_channel, next - 1) == 0.0f);
}

TEST_CASE("Nothing is sent while the transport is stopped", "[engine][CV-33]")
{
    Rig rig;
    rig.update();
    rig.run(8192);
    CHECK(rig.all(clock_channel, 0, 8192, 0.0f));
}

TEST_CASE("Stopping sets the output to 0 V at once, in the middle of a pulse", "[engine][CV-33]")
{
    Rig rig;
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::width_percent, 99.0);
    rig.play();
    rig.run(1024);
    REQUIRE(rig.all(clock_channel, 0, 1024, high));

    REQUIRE(rig.engine.transport().stop());
    rig.device.step(2048);
    // 0 V from the first frame of the block after the stop, and it stays.
    std::size_t at = 1024;
    while (at < 3072 && rig.tap.output(clock_channel, at) != 0.0f) {
        ++at;
    }
    CHECK(at <= 1024 + 2 * block_frames);
    CHECK(rig.all(clock_channel, at, 3072, 0.0f));
}

TEST_CASE("Playing on after a stop in the middle of a pulse waits for the next one",
          "[engine][CV-30][CV-33]")
{
    Rig rig;
    rig.play();
    rig.device.step(1024); // the pulse would go on to frame 3000
    REQUIRE(rig.engine.transport().stop());
    rig.device.step(1024);
    REQUIRE(rig.engine.transport().play());
    rig.run(6000);
    // The transport goes on from frame 1024 of the music, so the pulse due at
    // 6000 comes the 1024 stopped frames later. What was left of the first one
    // is not sent.
    CHECK(rig.all(clock_channel, 0, 1024, high));
    CHECK(rig.all(clock_channel, 1024, 7024, 0.0f));
    CHECK(rig.all(clock_channel, 7024, 8000, high));
}

TEST_CASE("A device with no output sends nothing", "[engine][CV-30]")
{
    Rig rig;
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::output, std::nullopt);
    rig.play();
    rig.run(8000);
    CHECK(rig.all(clock_channel, 0, 8000, 0.0f));
    CHECK(rig.all(other_channel, 0, 8000, 0.0f));

    // And one naming an output the device does not have.
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::output, "Not there");
    rig.update();
    rig.device.step(8000);
    CHECK(rig.all(clock_channel, 8000, 16000, 0.0f));
}

TEST_CASE("The pulses add to a CV level device sending to the same output", "[engine][CV-30][CV-20]")
{
    Rig rig;
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Clock", .level_volts = 1.0});
    rig.play();
    rig.run(6000);
    CHECK(rig.all(clock_channel, 0, 3000, sample(6.0)));
    CHECK(rig.all(clock_channel, 3000, 6000, sample(1.0)));
}

TEST_CASE("A pulse above the span clips like any other voltage", "[engine][CV-30][CV-4]")
{
    Rig rig;
    rig.engine.set_cv_outputs({{"Clock", clock_channel, 2.0}});
    rig.play();
    rig.run(6000);
    CHECK(rig.all(clock_channel, 0, 3000, 1.0f));
    CHECK(rig.all(clock_channel, 3000, 6000, 0.0f));
}

TEST_CASE("A graph swap in the middle of a pulse neither cuts it nor repeats it",
          "[engine][CV-5][RT-2][CV-30]")
{
    Rig rig;
    rig.play();
    rig.run(1000); // 3000 frames of pulse to go
    // An edit of something else, then one of the width itself (no effect on the
    // pulse in progress), each a new graph.
    (void)rig.project.add_device(rig.track, CvLevelDevice{.output = "Other", .level_volts = 0.0});
    rig.update();
    rig.device.step(500);
    rig.project.set_device(rig.track, rig.device_id, &ClockDevice::width_percent, 50.0);
    rig.update();
    rig.device.step(6000);
    const std::size_t frames = 7500 - block_frames;
    CHECK(rig.rises(frames) == std::vector<std::size_t>{0, 6000});
    CHECK(rig.all(clock_channel, 0, 3000, high));
    CHECK(rig.all(clock_channel, 3000, 6000, 0.0f));
    CHECK(rig.all(clock_channel, 6000, 6000 + 1000, high));
}
