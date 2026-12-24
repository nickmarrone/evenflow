// SPDX-License-Identifier: AGPL-3.0-or-later

// Automation as it is heard, against values worked out by a plain, slow reference from the
// points (AUT-3 to AUT-10).

#include "../support/arrange.hpp"
#include "output_tap.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/automation_player.hpp>
#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/lfo.hpp>
#include <evenflow/engine/mixer.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace evenflow::test::timeline;
using Catch::Approx;
using evenflow::test::copy_to_timeline;

namespace {

constexpr std::size_t ramp = 96;
constexpr std::size_t longest = 441;
// Counted in tenths of the travel. The first is smoothed, as a volume, the second not, as CV.
constexpr DestinationRange ten{.min = 0.0, .max = 10.0};
constexpr DestinationRange raw{.min = 0.0, .max = 10.0, .smoothed = false};
const ModulationDestination volume = TrackVolumeDestination{TrackId{1}};

// Where the points put the value in the frame, played from tick `from`: from first principles,
// without what is left of a jump.
double by_hand(const AutomationPoints& points, std::int64_t frame, Tick from, Tempo tempo)
{
    std::size_t passed = 0;
    while (passed < points.size() && frame_of(points[passed].tick, from, tempo) <= frame) {
        ++passed;
    }
    if (passed == 0) {
        return points.front().value;
    }
    const AutomationPoint& a = points[passed - 1];
    if (passed == points.size() || a.hold || frame == frame_of(a.tick, from, tempo)) {
        return a.value;
    }
    const AutomationPoint& b = points[passed];
    const double tick = static_cast<double>(from)
                        + static_cast<double>(frame) * TickRate(48'000, tempo).ticks_per_sample();
    const double part =
        (tick - static_cast<double>(a.tick)) / static_cast<double>(b.tick - a.tick);
    return a.value + bent(part, a.curve) * (b.value - a.value);
}

// One Destination with a Lane, run by hand.
struct Automated {
    DestinationValues values;
    DestinationValues::Index index = 0;
    TickRate rate;
    TickPosition at{};
    bool plays = true;

    Automated(const DestinationRange& range, const AutomationPoints& points,
              const std::vector<ModulationAmount>& amounts = {}, std::size_t lateness = 0,
              Tempo tempo = Tempo::from_bpm(131.7))
        : Automated(range,
                    points.empty() ? std::nullopt : std::optional(AutomationLane(volume, points)),
                    amounts, lateness, tempo)
    {
    }
    Automated(const DestinationRange& range, const std::optional<AutomationLane>& lane,
              const std::vector<ModulationAmount>& amounts = {}, std::size_t lateness = 0,
              Tempo tempo = Tempo::from_bpm(131.7))
        : rate(48'000, tempo)
    {
        values.add_modulator({.id = ModulatorId{1}, .kind = Lfo{.rate_hz = 5.0}});
        index = values.add(volume, range);
        values.set_lateness(index, lateness);
        values.connect(amounts);
        if (lane) {
            REQUIRE(values.add_lane(*lane).size() == 1);
        }
        values.reserve_block(longest);
        values.set_base(index, 3.0);
    }

    std::vector<double> run(std::size_t frames, std::size_t block = longest)
    {
        std::vector<double> all;
        while (all.size() < frames) {
            const std::size_t count = std::min(block, frames - all.size());
            values.run(count,
                       {.seconds_per_frame = 1.0 / 48'000.0,
                        .ticks_per_frame = rate.ticks_per_sample(),
                        .tick = at.tick,
                        .into_tick = static_cast<double>(at.fraction)
                                     / static_cast<double>(rate.fraction_denominator()),
                        .playing = plays},
                       ramp);
            const DestinationBlock got = values.at(index);
            for (std::size_t n = 0; n < count; ++n) {
                all.push_back(got.at(n));
            }
            if (plays) {
                at = rate.advance(at, static_cast<std::int64_t>(count));
            }
        }
        return all;
    }
};

ModulationAmount offset(double strength)
{
    return {.id = AmountId{1},
            .source = ModulatorId{1},
            .destination = volume,
            .strength = strength};
}

ModulationAmount range(double low, double high)
{
    return {.id = AmountId{2},
            .source = ModulatorId{1},
            .destination = volume,
            .mode = ModulationMode::range,
            .minimum = low,
            .maximum = high};
}

double sine(std::size_t n)
{
    return std::sin(2.0 * std::numbers::pi * 5.0 * static_cast<double>(n) / 48'000.0);
}

const AutomationPoints shape{{.tick = 1'000, .value = 2.0, .curve = 0.6},
                             {.tick = 9'001, .value = 8.0},
                             {.tick = 20'000, .value = 1.0, .curve = -0.8},
                             {.tick = 20'000, .value = 6.0},
                             {.tick = 25'003, .value = 6.0, .hold = true},
                             {.tick = 30'000, .value = 9.0, .hold = true},
                             {.tick = 30'001, .value = 4.0},
                             {.tick = 40'000, .value = 5.0}};

} // namespace

TEST_CASE("A Lane plays between its points along their curves, on the sample",
          "[engine][AUT-3][AUT-4][AUT-5][TEST-13]")
{
    const std::size_t block = GENERATE(16U, 128U, 441U);
    const Tick from = GENERATE(Tick{0}, Tick{12'345});
    const Tempo tempo = GENERATE(Tempo{}, Tempo::from_bpm(131.7));
    CAPTURE(block, from);
    Automated one(raw, shape, {}, 0, tempo);
    one.at.tick = from;
    const std::vector<double> played = one.run(14'000, block);
    for (std::size_t n = 0; n < played.size(); ++n) {
        const double expected = by_hand(shape, static_cast<std::int64_t>(n), from, tempo);
        if (std::abs(played[n] - expected) > 1.0e-9) {
            FAIL("frame " << n << ": " << played[n] << ", not " << expected);
        }
    }
}

TEST_CASE("A jump is gone over in a few milliseconds, but not in CV", "[engine][AUT-5]")
{
    const AutomationPoints jump{{.tick = 1'000, .value = 2.0},
                                {.tick = 1'000, .value = 8.0}};
    const auto at = static_cast<std::size_t>(frame_of(1'000, 0, Tempo::from_bpm(131.7)));
    Automated cv(raw, jump);
    const std::vector<double> stepped = cv.run(1'000);
    CHECK(stepped[at - 1] == Approx(2.0));
    CHECK(stepped[at] == Approx(8.0));
    Automated smooth(ten, jump);
    const std::vector<double> smoothed = smooth.run(1'000, 16);
    CHECK(smoothed[at - 1] == Approx(2.0));
    CHECK(smoothed[at + ramp] == Approx(8.0));
    for (std::size_t n = 1; n < smoothed.size(); ++n) {
        REQUIRE(smoothed[n] - smoothed[n - 1] < 1.01 * 6.0 / static_cast<double>(ramp));
        REQUIRE(smoothed[n] >= smoothed[n - 1] - 1.0e-9);
    }
}

TEST_CASE("A Destination with discrete values holds each until the next", "[engine][AUT-3]")
{
    Automated one(DestinationRange::stepped(0.0, 10.0, 11),
                  AutomationPoints{{.tick = 0, .value = 2.0}, {.tick = 2'000, .value = 9.0}});
    const std::vector<double> played = one.run(2'000);
    const auto at = static_cast<std::size_t>(frame_of(2'000, 0, Tempo::from_bpm(131.7)));
    CHECK(std::all_of(played.begin(), played.begin() + static_cast<std::ptrdiff_t>(at),
                      [](double value) { return value == 2.0; }));
    CHECK(std::all_of(played.begin() + static_cast<std::ptrdiff_t>(at), played.end(),
                      [](double value) { return value == 9.0; }));
}

TEST_CASE("A Lane is lined up with sound that is late, also over a jump of the transport",
          "[engine][AUT-5][MOD-14]")
{
    const std::size_t late = GENERATE(37U, 512U, 3'000U);
    CAPTURE(late);
    Automated now(raw, shape);
    Automated later(raw, shape, {}, late);
    std::vector<double> expected;
    std::vector<double> played;
    for (const Tick from : {Tick{0}, Tick{18'000}, Tick{500}}) {
        now.at = later.at = {.tick = from};
        for (const double value : now.run(5'000, 128)) {
            expected.push_back(value);
        }
        for (const double value : later.run(5'000, 441)) {
            played.push_back(value);
        }
    }
    for (std::size_t n = late; n < played.size(); ++n) {
        REQUIRE(played[n] == Approx(expected[n - late]).margin(1.0e-9));
    }
}

TEST_CASE("Going elsewhere on the Timeline is no step, and a Lane counts while it stands",
          "[engine][AUT-5][AUT-9]")
{
    Automated one(ten, AutomationPoints{{.tick = 0, .value = 1.0}, {.tick = 40'000, .value = 9.0}});
    one.plays = false;
    one.at.tick = 20'000;
    CHECK(one.run(500).back() == Approx(5.0));
    CHECK(one.values.at(one.index).steady);
    one.at.tick = 40'000;
    const std::vector<double> moved = one.run(500, 16);
    CHECK(moved.front() == Approx(5.0).margin(4.0 / 96.0 * 1.01));
    CHECK(moved[ramp] == Approx(9.0));
    CHECK(moved.back() == Approx(9.0));
}

TEST_CASE("The Base Value comes from the hand, the Range mapping, the Lane or the control, "
          "and the Offsets are added",
          "[engine][AUT-7][AUT-8][MOD-1]")
{
    const AutomationPoints seven{{.tick = 0, .value = 7.0}};
    const bool with_offset = GENERATE(false, true);
    CAPTURE(with_offset);
    std::vector<ModulationAmount> amounts;
    if (with_offset) {
        amounts.push_back(offset(0.1));
    }
    const auto check = [&](const std::vector<double>& played, std::size_t first, auto base) {
        for (std::size_t n = 0; n < played.size(); ++n) {
            const double added = with_offset ? sine(first + n) : 0.0;
            REQUIRE(played[n] == Approx(base(first + n) + added).margin(1.0e-9));
        }
    };
    SECTION("its control")
    {
        Automated one(ten, std::nullopt, amounts);
        check(one.run(1'000), 0, [](std::size_t) { return 3.0; });
        CHECK_FALSE(one.values.base_setting(volume));
    }
    SECTION("its Lane, which goes before the control")
    {
        Automated one(ten, seven, amounts);
        check(one.run(1'000), 0, [](std::size_t) { return 7.0; });
        one.values.set_base(one.index, 1.0);
        check(one.run(1'000), 1'000, [](std::size_t) { return 7.0; });
        REQUIRE(one.values.base_setting(volume));
        CHECK(*one.values.base_setting(volume) == Approx(7.0));
    }
    SECTION("the control, while the Lane rests")
    {
        Automated one(ten, seven, amounts);
        one.values.set_lane_counts(one.index, false);
        check(one.run(1'000), 0, [](std::size_t) { return 3.0; });
        CHECK_FALSE(one.values.base_setting(volume));
        one.values.set_lane_counts(one.index, true, 100);
        const std::vector<double> back = one.run(400);
        CHECK(back[99] == Approx(3.0 + (with_offset ? sine(1'099) : 0.0)));
        CHECK(back[100] < 3.0 + 4.0 / 96.0 * 1.01 + (with_offset ? sine(1'100) : 0.0));
        check(one.run(400), 1'400, [](std::size_t) { return 7.0; });
    }
    SECTION("its Range mapping, which goes before the Lane")
    {
        amounts.push_back(range(2.0, 4.0));
        Automated one(ten, seven, amounts);
        check(one.run(1'000), 0, [](std::size_t n) { return 3.0 + sine(n); });
        SECTION("and the hand before that")
        {
            one.values.take_over(volume, 9.0);
            (void)one.run(ramp);
            check(one.run(500), 1'000 + ramp, [](std::size_t) { return 9.0; });
        }
        SECTION("until it is removed, and the Lane counts again without a step")
        {
            amounts.pop_back();
            Automated without(ten, seven, amounts);
            const double last = one.run(1).back();
            without.at = one.at;
            without.values.take_over_from(one.values);
            const std::vector<double> after = without.run(2 * ramp);
            CHECK(after.front() == Approx(last).margin(0.1));
            check(without.run(500), 1'001 + 2 * ramp, [](std::size_t) { return 7.0; });
        }
    }
}

TEST_CASE("Points that are edited, and a Lane that comes or goes, make no step",
          "[engine][AUT-5][AUT-19][RT-2]")
{
    const AutomationPoints rise{{.tick = 0, .value = 1.0}, {.tick = 40'000, .value = 9.0}};
    const auto smooth_from = [](Automated& next, Automated& before) {
        const double last = before.run(1'000, 128).back();
        next.at = before.at;
        next.values.take_over_from(before.values);
        std::vector<double> after = next.run(1'000, 128);
        double at = last;
        for (const double value : after) {
            REQUIRE(std::abs(value - at) < 0.1);
            at = value;
        }
        return after;
    };
    const std::optional<AutomationLane> lane(AutomationLane(volume, rise));
    Automated before(ten, lane);
    SECTION("other points")
    {
        Automated next(ten, AutomationPoints{{.tick = 0, .value = 8.0}});
        CHECK(smooth_from(next, before).back() == Approx(8.0));
    }
    SECTION("the same go on as if nothing was")
    {
        Automated next(ten, lane); // whose points every copy of the Project shares
        const std::vector<double> after = smooth_from(next, before);
        for (std::size_t n = 0; n < after.size(); ++n) {
            REQUIRE(after[n]
                    == Approx(by_hand(rise, static_cast<std::int64_t>(1'000 + n), 0,
                                      Tempo::from_bpm(131.7))));
        }
    }
    SECTION("none, and the control's own value counts")
    {
        Automated next(ten, std::nullopt);
        CHECK(smooth_from(next, before).back() == Approx(3.0));
    }
    SECTION("the first ones")
    {
        Automated none(ten, std::nullopt);
        Automated next(ten, AutomationPoints{{.tick = 0, .value = 8.0}});
        CHECK(smooth_from(next, none).back() == Approx(8.0));
    }
}

TEST_CASE("A track's volume is automated in the Project",
          "[engine][AUT-5][AUT-2][TEST-13]")
{
    const std::uint32_t block = GENERATE(16U, 441U);
    Sound sound;
    const ClipId clip = copy_to_timeline(sound.project, sound.source, sound.track, 0);
    sound.project.set_clip_stretch(clip, false);
    const std::vector<float> plain = sound.render(40'000, block);
    const AutomationPoints points{{.tick = 0, .value = -12.0},
                                  {.tick = quarter, .value = 0.0, .curve = 0.5},
                                  {.tick = 2 * quarter, .value = -20.0}};
    sound.project.set_automation(TrackVolumeDestination{sound.track}, points);
    const std::vector<float> played = sound.render(40'000, block);
    AutomationPoints travels = points;
    for (AutomationPoint& point : travels) {
        point.value = volume_travel(point.value);
    }
    const double own =
        volume_gain_at(volume_travel(sound.project.track(sound.track).mixer.volume_db));
    for (std::size_t n = 0; n < played.size(); ++n) {
        const double gain =
            volume_gain_at(by_hand(travels, static_cast<std::int64_t>(n), 0, Tempo{})) / own;
        REQUIRE(static_cast<double>(played[n])
                == Approx(static_cast<double>(plain[n]) * gain).margin(1.0e-6));
    }
}

TEST_CASE("A track's Lanes rest while it is with the Grid, from the sample on, and Main's count",
          "[engine][AUT-9][GRID-60]")
{
    Sound sound;
    Project& project = sound.project;
    const std::uint32_t block = GENERATE(64U, 4'096U);
    CAPTURE(block);
    const ModulationDestination pan = TrackPanDestination{sound.track};
    project.set_automation(pan, {{.tick = 0, .value = 1.0}});
    project.set_automation(MainVolumeDestination{}, {{.tick = 0, .value = -6.0}});
    project.set_launch_quantization(LaunchQuantization{});
    Engine engine;
    engine.update(project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = block,
                                      .output_channels = 2});
    REQUIRE(engine.transport().play());
    (void)renderer.render(1'000);
    CHECK(engine.driven_base(pan) == Approx(1.0));
    // At the next bar, two seconds in.
    REQUIRE(engine.launch_clip(sound.track, sound.source));
    const auto played = renderer.render(4 * static_cast<std::size_t>(rate));
    CHECK_FALSE(engine.driven_base(pan));
    CHECK(engine.driven_base(MainVolumeDestination{}) == Approx(-6.0));
    const auto starts = 2 * static_cast<std::size_t>(rate) - 1'000;
    REQUIRE(played[1][starts - 1] == 0.0F);
    // The pan goes from the right to the middle in no more than a ramp from there.
    std::optional<std::size_t> even;
    for (std::size_t n = starts; n < starts + 2'000 && !even; ++n) {
        if (std::abs(played[0][n] - played[1][n]) < 1.0e-6F) {
            even = n - starts;
        }
    }
    REQUIRE(even);
    CHECK(*even > 0);
    CHECK(*even < 1'000);
}

TEST_CASE("A jump in the Lane of a CV output is on its sample", "[engine][AUT-5][CV-5][scenario-40]")
{
    constexpr double span = 10.0;
    const std::uint32_t block = GENERATE(64U, 512U);
    evenflow::test::TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_audio_track("Audio");
    const DeviceId level = project.add_device(track, CvLevelDevice{.output = "Mod"});
    const AutomationPoints points{{.tick = 1'111, .value = -2.0},
                                  {.tick = 5'000, .value = 3.0},
                                  {.tick = 5'000, .value = 7.5, .hold = true},
                                  {.tick = 9'999, .value = 0.0}};
    project.set_automation(CvLevelDestination{level}, points);
    Engine engine;
    engine.set_cv_outputs({{"Mod", 2, span}});
    engine.update(project);
    evenflow::test::Tap tap{engine};
    LoopbackDevice device{tap, {.sample_rate = static_cast<double>(rate),
                                .max_block_frames = block,
                                .input_channels = 3,
                                .output_channels = 3}};
    REQUIRE(engine.transport().play());
    device.step(6'000);
    for (std::size_t n = 0; n < 5'000; ++n) {
        INFO("frame " << n);
        REQUIRE(static_cast<double>(tap.output(2, n)) * span
                == Approx(by_hand(points, static_cast<std::int64_t>(n), 0, Tempo{}))
                       .margin(1.0e-5));
    }
    device.stop();
}

TEST_CASE("A hand holds what a Lane drives through everything but the end of the Lane, and gives "
          "it back where it is due",
          "[engine][MOD-26][MOD-27][AUT-7]")
{
    const std::optional<AutomationLane> lane(
        AutomationLane(volume, {{.tick = 0, .value = 1.0}, {.tick = 400'000, .value = 9.0}}));
    const std::vector<ModulationAmount> amounts{offset(0.1)};
    Automated one(ten, lane, amounts);
    Automated untouched(ten, lane, amounts);
    std::vector<double> played = one.run(1'000, 128);
    (void)untouched.run(1'000);
    const auto go_on = [&](std::size_t frames) {
        (void)untouched.run(frames);
        for (const double value : one.run(frames, 128)) {
            // The hand goes 6 in a ramp, the way back 5 in 480 frames.
            REQUIRE(std::abs(value - played.back()) < 0.07);
            played.push_back(value);
        }
    };
    const auto offset_now = [&] { return sine(played.size() - 1); };
    one.values.take_over(volume, 7.0);
    go_on(ramp);
    CHECK(played.back() == Approx(7.0 + offset_now()));
    REQUIRE(one.values.base_setting(volume));
    CHECK(*one.values.base_setting(volume) == Approx(7.0));

    // To the Grid and back.
    one.values.set_lane_counts(one.index, false, 50);
    go_on(1'000);
    CHECK(played.back() == Approx(7.0 + offset_now()));
    one.values.set_lane_counts(one.index, true, 60);
    go_on(1'000);
    CHECK(played.back() == Approx(7.0 + offset_now()));
    // A stop, and somewhere else.
    one.plays = false;
    go_on(500);
    one.plays = true;
    one.at = {.tick = 350'000};
    go_on(500);
    CHECK(played.back() == Approx(7.0 + offset_now()));
    one.at = untouched.at;

    SECTION("released, it is where it would have been")
    {
        one.values.release(volume, 480);
        go_on(1'000);
        CHECK(played.back() == Approx(untouched.values.last(untouched.index)));
    }
    SECTION("released while the Lane rests, it is at the control's own value")
    {
        one.values.set_lane_counts(one.index, false);
        one.values.release(volume, 480);
        go_on(1'000);
        CHECK(played.back() == Approx(3.0 + offset_now()));
    }
    SECTION("the Lane is edited, a Range comes and the Lane goes: it is held still")
    {
        Automated edited(ten, AutomationLane(volume, {{.tick = 0, .value = 2.0}}), amounts);
        edited.values.take_over(volume, 7.0);
        edited.values.take_over_from(one.values);
        CHECK(edited.run(500).back() == Approx(7.0 + sine(played.size() + 499)));
        std::vector<ModulationAmount> both = amounts;
        both.push_back(range(0.0, 1.0));
        Automated ranged(ten, std::nullopt, both);
        ranged.values.take_over(volume, 7.0);
        ranged.values.take_over_from(edited.values);
        const std::vector<double> after = ranged.run(500);
        for (std::size_t n = 0; n < after.size(); ++n) {
            REQUIRE(after[n] == Approx(7.0 + sine(played.size() + 500 + n)));
        }
    }
    SECTION("the Lane goes, with nothing else to drive it: the control's own value counts")
    {
        Automated bare(ten, std::nullopt, amounts);
        bare.values.take_over_from(one.values);
        const std::vector<double> after = bare.run(500);
        CHECK(after.front() == Approx(played.back()).margin(0.07));
        CHECK(after.back() == Approx(3.0 + sine(played.size() + 499)));
        CHECK_FALSE(bare.values.base_setting(volume));
    }
}

TEST_CASE("Against the automation: a volume is taken over in a fade, and held until it is released",
          "[engine][MOD-26][MOD-27][acceptance][scenario-36]")
{
    evenflow::test::TempFolder sources;
    evenflow::test::TempFolder folder;
    Project project{folder.path()};
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = evenflow::test::add_unity_track(project, "Audio");
    const TrackId other = project.add_midi_track("Other");
    const ClipId phrase = project.create_midi_clip(other, 0).id;
    const auto seconds = static_cast<std::uint32_t>(20 * rate);
    const auto file = sources.write(
        "steady.wav", evenflow::test::float_wav_file(
                          static_cast<std::uint32_t>(rate), {std::vector<float>(seconds, 0.5F)}));
    const ClipId steady = project.import_audio_clip(track, 0, file).id;
    project.set_clip_stretch(copy_to_timeline(project, steady, track, 0), false);
    const ModulationDestination level = TrackVolumeDestination{track};
    project.set_automation(level, {{.tick = 0, .value = 0.0}, {.tick = 8 * bar, .value = -30.0}});
    const ModulatorId lfo = project.add_lfo(track);
    project.set_lfo_rate(lfo, 1.0);
    (void)project.add_offset(lfo, level, 0.05);
    const std::string document = project_document(project);

    Engine engine;
    engine.update(project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = 256,
                                      .output_channels = 2});
    const auto play = [&](std::size_t frames) {
        const std::vector<float> heard = renderer.render(frames)[0];
        // Behind the clip's own fade in.
        for (std::size_t n = fade + 1; n < heard.size(); ++n) {
            if (std::abs(heard[n] - heard[n - 1]) > 0.004F) {
                FAIL("a step at frame " << n);
            }
        }
        const auto [low, high] = std::minmax_element(heard.begin() + fade, heard.end());
        CHECK(*high - *low > 0.005F); // the Offset goes on
    };
    REQUIRE(engine.transport().play());
    play(48'000);
    REQUIRE(engine.driven_base(level));
    engine.take_over(level, -3.0);
    play(48'000);
    CHECK(engine.driven_base(level) == Approx(-3.0));
    REQUIRE(engine.launch_clip(other, phrase));
    play(48'000);
    REQUIRE(engine.transport().stop());
    (void)renderer.render(9'600);
    CHECK(engine.driven_base(level) == Approx(-3.0));
    REQUIRE(engine.transport().play());
    play(48'000);
    CHECK(engine.held_controls().size() == 1);
    CHECK(engine.driven_base(level) == Approx(-3.0));
    engine.release_all();
    play(48'000);
    CHECK(engine.held_controls().empty());
    REQUIRE(engine.driven_base(level));
    CHECK(*engine.driven_base(level) < -3.0);
    CHECK(project_document(project) == document);
}

TEST_CASE("A Lane is the same worked out a few frames or a whole block at a time",
          "[engine][automation][AUT-3][PERF-8]")
{
    // Blocks of 3 frames are too short for stretches to be filled at once.
    const DestinationRange range = GENERATE(ten, raw);
    std::minstd_rand random(7);
    const auto below = [&random](unsigned count) { return static_cast<int>(random() % count); };
    AutomationPoints points;
    Tick tick = 0;
    for (int n = 0; n < 60; ++n) {
        points.push_back({.tick = tick,
                          .value = static_cast<double>(below(11)),
                          .curve = below(3) == 0 ? 0.5 : 0.0,
                          .hold = below(4) == 0});
        tick += below(5) == 0 ? 0 : below(2'000); // some at one tick
    }
    const auto shared = std::make_shared<const AutomationPoints>(points);
    AutomationPlayer whole(shared, range);
    AutomationPlayer parts(shared, range);
    whole.reserve(100, longest);
    parts.reserve(100, longest);
    constexpr double per_frame = 1.37;
    double at = 0.0;
    for (int block = 0; block < 400; ++block) {
        if (below(25) == 0) {
            at = below(40'000); // a locate
        }
        const bool plays = below(20) != 0;
        const bool counts = below(6) != 0;
        const auto from = static_cast<std::size_t>(below(longest));
        const auto time_at = [&](std::size_t frame) {
            const double place = at + (plays ? static_cast<double>(frame) * per_frame : 0.0);
            return ModulationTime{.ticks_per_frame = per_frame,
                                  .tick = static_cast<Tick>(std::floor(place)),
                                  .into_tick = place - std::floor(place),
                                  .playing = plays};
        };
        whole.set_counts(counts, from);
        whole.run(longest, time_at(0), ramp);
        for (std::size_t n = 0; n < longest; n += 3) {
            if (n == from / 3 * 3) {
                parts.set_counts(counts, from - n);
            } else {
                parts.set_counts(n < from ? !counts : counts); // as the switch has it
            }
            parts.run(3, time_at(n), ramp);
        }
        std::size_t wrong = 0;
        bool flowed = true;
        for (std::size_t ago = 1; ago <= longest; ++ago) {
            const auto a = whole.ago(ago);
            const auto b = parts.ago(ago);
            wrong += std::abs(a.travel - b.travel) > 1.0e-9 || a.counts != b.counts
                     || a.jumps != b.jumps;
            flowed = flowed && b.counts && !b.jumps;
        }
        INFO("block " << block << " at " << at);
        REQUIRE(wrong == 0);
        REQUIRE(whole.flowed_for(longest) == flowed);
        if (whole.stood_for(longest)) {
            CHECK(parts.stood_for(longest));
        }
        at += plays ? static_cast<double>(longest) * per_frame : 0.0;
    }
}
