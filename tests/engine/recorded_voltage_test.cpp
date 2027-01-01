// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording a voltage (REC-40 to REC-42): what the Lane or the clip's curve says is held against
// what the module did while it was recorded.

#include "../support/device.hpp"
#include "output_tap.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/recorded_voltage.hpp>
#include <evenflow/engine/recording.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <utility>
#include <vector>

using namespace evenflow::test::timeline;
using Catch::Approx;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

const DestinationSurroundings nothing_around{.plugins = nullptr, .cv_span = {}};

double at(const std::vector<VoltagePoint>& points, double tick)
{
    const auto next = std::ranges::upper_bound(
        points, tick, {}, [](const VoltagePoint& point) { return static_cast<double>(point.tick); });
    if (next == points.begin()) {
        return next->value;
    }
    const VoltagePoint& was = *std::prev(next);
    if (next == points.end()) {
        return was.value;
    }
    return std::lerp(was.value, next->value,
                     (tick - static_cast<double>(was.tick))
                         / static_cast<double>(next->tick - was.tick));
}

// A module's output is patched to the volume of its track, and told while it plays.
struct Rig : Notes {
    explicit Rig(ModulatorKind kind, std::uint32_t block = 441)
        : Notes(block), module(project.add_module(std::move(kind), track))
    {
        cable = project.add_offset(module, volume(), 0.4);
        engine.recorder().set_on(true);
    }
    [[nodiscard]] TrackVolumeDestination volume() const { return {track}; }

    // Whether the module's cable is there.
    [[nodiscard]] bool patched(const Project& in) const
    {
        return std::ranges::find(in.amounts(), cable, &ModulationAmount::id) != in.amounts().end();
    }

    void tape(const TapedSignal& signal)
    {
        engine.update(project);
        told = engine.recorder().tape_voltage(signal);
    }
    void run(std::int64_t frames)
    {
        while (frames > 0) {
            const std::int64_t some = std::min<std::int64_t>(frames, 4'410);
            device.step(static_cast<std::size_t>(some));
            frames -= some;
            while (const auto event = engine.recorder().take_event()) {
                recording.take(*event, project);
            }
            while (const auto point = told->read()) {
                points.push_back(*point);
            }
        }
        REQUIRE_FALSE(told->lost_some());
    }
    [[nodiscard]] std::pair<Project, bool> recorded(const RecordedVoltage::Into& into)
    {
        Project copy = project;
        const Tick now = engine.recorder().state().until;
        Recording::Written written = recording.write(copy, nothing_around, now);
        const bool whole = recording.write_voltage(
            copy, nothing_around, {.into = into, .points = points}, now, written);
        return {std::move(copy), whole};
    }

    ModulatorId module;
    AmountId cable{};
    std::shared_ptr<VoltageTape> told;
    Recording recording;
    std::vector<TapedPoint> points;
};

// What was told at that tick, which is in one stretch.
double told_at(const std::vector<TapedPoint>& points, double tick)
{
    const auto next = std::ranges::upper_bound(points, tick, {}, &TapedPoint::tick);
    REQUIRE(next != points.begin());
    const TapedPoint& was = *std::prev(next);
    return next == points.end()
               ? was.value
               : std::lerp(was.value, next->value, (tick - was.tick) / (next->tick - was.tick));
}

} // namespace

TEST_CASE("A line is thinned to the corners that it needs", "[engine][REC-40]")
{
    // Straight, whatever was told on the way.
    std::vector<VoltagePoint> line;
    for (Tick tick = 0; tick <= 1'000; ++tick) {
        line.push_back({.tick = tick, .value = 0.001 * static_cast<double>(tick)});
    }
    CHECK(thinned(line, 1e-6) == std::vector<VoltagePoint>{line.front(), line.back()});

    // A gate: each jump stays on its tick, with both of its sides.
    const std::vector<VoltagePoint> gate{{0, 0.0}, {100, 0.0}, {100, 1.0}, {150, 1.0},
                                         {150, 0.0}, {400, 0.0}};
    CHECK(thinned(gate, 0.01) == gate);

    // Of more than two at one tick the first and the last.
    const std::vector<VoltagePoint> spike{{0, 0.0}, {10, 0.0}, {10, 5.0}, {10, 1.0}, {20, 1.0}};
    CHECK(thinned(spike, 0.01)
          == std::vector<VoltagePoint>{{0, 0.0}, {10, 0.0}, {10, 1.0}, {20, 1.0}});

    // Whatever it is, no further than that from where it was.
    std::minstd_rand random(11);
    std::vector<VoltagePoint> walk{{0, 0.5}};
    for (int n = 0; n < 20'000; ++n) {
        const double step = static_cast<double>(random() % 2'001) / 1'000.0 - 1.0;
        walk.push_back({walk.back().tick + static_cast<Tick>(random() % 40),
                        walk.back().value + (n % 97 == 0 ? step : 0.0004 * step)});
    }
    const std::vector<VoltagePoint> thin = thinned(walk, 0.002);
    CHECK(thin.size() < walk.size() / 4);
    CHECK(thin.back() == walk.back());
    double most = 0.0;
    for (Tick tick = 0; tick < walk.back().tick; ++tick) {
        const double middle = static_cast<double>(tick) + 0.5;
        most = std::max(most, std::abs(at(thin, middle) - at(walk, middle)));
    }
    CHECK(most <= 0.0021);
}

TEST_CASE("A recorded Lane moves its Destination as the module did", "[engine][REC-40]")
{
    Rig rig(Lfo{.waveform = LfoWaveform::sine, .rate_hz = 3.7});
    rig.tape(ModulationDestination{rig.volume()});
    rig.play(0);
    rig.run(3 * rate);
    rig.engine.recorder().set_on(false);
    rig.run(4'410);

    const auto [project, whole] = rig.recorded(ModulationDestination{rig.volume()});
    CHECK(whole);
    const AutomationLane* const lane = project.lane(rig.volume());
    REQUIRE(lane != nullptr);
    CHECK(lane->points().size() > 20);
    CHECK(lane->points().size() < 2'000);
    // It is the Lane alone that moves it now.
    CHECK_FALSE(rig.patched(project));

    const auto range = destination_reach(project, nothing_around, rig.volume())->range;
    double most = 0.0;
    double moved = 0.0;
    for (Tick tick = quarter / 8; tick < 5 * quarter; tick += 331) {
        const double was = told_at(rig.points, static_cast<double>(tick));
        const double is = travel_at(lane->points(), range, tick);
        most = std::max(most, std::abs(is - was));
        moved = std::max(moved, std::abs(was - told_at(rig.points, quarter / 8)));
    }
    CHECK(most < 0.001);
    CHECK(moved > 0.1);
}

TEST_CASE("A gate is recorded as jumps, each on its sample", "[engine][REC-42]")
{
    Rig rig(Lfo{.waveform = LfoWaveform::square, .rate_hz = 5.0});
    rig.tape(ModulationDestination{rig.volume()});
    rig.play(0);
    rig.run(2 * rate);
    rig.engine.recorder().set_on(false);
    rig.run(4'410);

    const auto [project, whole] = rig.recorded(ModulationDestination{rig.volume()});
    CHECK(whole);
    const AutomationLane* const lane = project.lane(rig.volume());
    REQUIRE(lane != nullptr);
    std::vector<Tick> jumps;
    const AutomationPoints& points = lane->points();
    for (std::size_t n = 1; n < points.size(); ++n) {
        if (points[n].tick == points[n - 1].tick) {
            jumps.push_back(points[n].tick);
        }
    }
    REQUIRE(jumps.size() >= 18);
    // A sample is 3.36 ticks at 120 BPM.
    constexpr double ticks_per_frame = 2.0 * static_cast<double>(quarter) / rate;
    for (std::size_t n = 1; n < jumps.size(); ++n) {
        const double frames = static_cast<double>(jumps[n] - jumps[n - 1]) / ticks_per_frame;
        CAPTURE(n, jumps[n]);
        CHECK(frames == Approx(4'800.0).margin(1.01));
    }
}

TEST_CASE("What moves faster than the points of CV is not recorded as points", "[engine][REC-42]")
{
    Rig rig(Noise{});
    rig.tape(ModulationDestination{rig.volume()});
    rig.play(0);
    rig.run(rate);
    // It is another on each frame.
    const auto [project, whole] = rig.recorded(ModulationDestination{rig.volume()});
    CHECK_FALSE(whole);
    CHECK(project.lane(rig.volume()) == nullptr);
    CHECK(rig.patched(project));
}

TEST_CASE("A voltage is recorded into the clip that plays, for its Clip Modulation",
          "[engine][REC-40]")
{
    Rig rig(Lfo{.waveform = LfoWaveform::triangle, .rate_hz = 0.5});
    const ClipId clip = rig.clip({{.pitch = 60, .start = 0, .length = quarter, .velocity = 90}},
                                 4 * bar);
    rig.project.set_launch_quantization(LaunchQuantization::none());
    const ModulatorId source = rig.project.add_clip_modulation(rig.track);
    rig.tape(ModulationSource{rig.module});
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.play(0);
    rig.run(3 * rate);
    rig.engine.recorder().set_on(false);
    rig.run(4'410);

    const auto [project, whole] = rig.recorded(RecordedVoltage::IntoClips{source});
    CHECK(whole);
    const auto& placed = project.track(rig.track).timeline;
    REQUIRE(placed.size() == 1);
    // How far into it the song began.
    const Tick ahead = placed.front().clip.midi()->start;
    const auto check = [&](const std::vector<ClipCurve>& curves) {
        REQUIRE(curves.size() == 1);
        CHECK(curves.front().source == source);
        double most = 0.0;
        for (Tick tick = quarter / 8; tick < 5 * quarter; tick += 1'009) {
            const double was = told_at(rig.points, static_cast<double>(tick)) / 5.0;
            const double is = ClipCurve::range.value_at(
                travel_at(*curves.front().points, ClipCurve::range, tick + ahead));
            most = std::max(most, std::abs(is - was));
        }
        CHECK(most < 0.0021);
    };
    check(project.clip_curves(clip)); // in the Slot
    check(placed.front().clip->curves); // and what was recorded of it
    // The cable stays: nothing of it was recorded into a Lane.
    CHECK(rig.patched(project));
}

TEST_CASE("A CV level plays the sound of its track as the volts it was recorded from",
          "[engine][REC-42]")
{
    constexpr std::uint32_t block = 480;
    TempFolder folder;
    TempFolder sources;
    Project project{folder.path()};
    const TrackId track = project.add_audio_track("Volts");
    project.set_launch_quantization(LaunchQuantization::none());
    std::minstd_rand random(3);
    std::vector<double> volts; // steps, up to the span
    while (volts.size() < 96'000) {
        const double level = 20.0 * static_cast<double>(random() % 10'001) / 10'000.0 - 10.0;
        volts.insert(volts.end(), 37, level);
    }
    std::vector<float> samples;
    for (const double each : volts) {
        samples.push_back(static_cast<float>(each / CvLevelDevice::sound_volts));
    }
    const auto file = sources.write("volts.wav", float_wav_file(48'000, {samples}));
    const ClipId clip = project.import_audio_clip(track, 0, file).id;
    project.add_device(track, CvLevelDevice{.output = "Level", .plays_sound = true});

    Engine engine;
    evenflow::test::Tap tap{engine};
    LoopbackDevice device{tap, {.sample_rate = 48'000.0,
                                .max_block_frames = block,
                                .input_channels = 3,
                                .output_channels = 3,
                                .midi_output_ports = 0}};
    evenflow::test::set_cv_outputs(engine, {{"Level", 2, 10.0}});
    engine.update(project);
    device.start();
    REQUIRE(engine.launch_clip(track, clip));
    device.step(60'000);
    device.stop();
    double most = 0.0;
    float mix = 0.0F;
    for (std::size_t n = fade; n < 50'000; ++n) {
        most = std::max(most, std::abs(10.0 * static_cast<double>(tap.output(2, n)) - volts[n]));
        mix = std::max(mix, std::abs(tap.output(0, n)));
    }
    CHECK(most < 0.001);
    CHECK(mix == 0.0F); // and nothing of it goes to the loudspeakers
}
