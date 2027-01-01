// SPDX-License-Identifier: AGPL-3.0-or-later

// An export that the device plays, for the sound of gear outside the computer (EXP-17 to EXP-21).
// The device is a loopback, and the test is what has it run.

#include "timeline_rig.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/freeze.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using namespace evenflow::test::timeline;

using evenflow::test::set_hardware_inputs;
using evenflow::test::set_outputs;

namespace {

constexpr std::uint32_t trip = 700;
constexpr std::uint32_t block = 256;

// A track with noise and an effect that wobbles by itself, and another whose noise goes through
// gear that is but a cable.
struct Song : Sound {
    Song()
    {
        project.remove_clip(source);
        project.place_clip(track, clip, 0);
        project.place_clip(track, clip, bar);
        project.add_device(track, EffectDevice::of(EffectKind::delay));
        const ModulatorId wobble = project.add_lfo();
        project.add_offset(wobble, TrackVolumeDestination{track}, 0.2);
        through = project.add_audio_track("Through");
        project.place_clip(through, clip, 0);
        EffectDevice gear = EffectDevice::of(EffectKind::hardware_effect);
        gear.cables.output = "To gear";
        gear.cables.input = "From gear";
        project.add_device(through, gear);

        set_outputs(engine, {}, {}, {{.name = "To gear", .left = 2, .right = 3}});
        set_hardware_inputs(engine,
            {{.name = "From gear", .left = 2, .right = 3, .trip_frames = trip}});
        device.start();
        engine.update(project);
        device.step(block);
    }
    ~Song() { device.stop(); }
    [[nodiscard]] ExportSettings settings(const std::string& name, bool live)
    {
        ExportSettings made{.files = {{out.path() / (name + " main.wav")},
                                      {out.path() / (name + " dry.wav"), track},
                                      {out.path() / (name + " through.wav"), through}},
                            .from = 0,
                            .to = 2 * bar,
                            .format = {.bits = 32},
                            .sample_rate = static_cast<std::uint32_t>(rate),
                            .block_frames = block};
        made.on_device = live ? &engine : nullptr;
        return made;
    }
    // Has the device run at several times its pace until it is over.
    void play(const TimelineExport& made)
    {
        while (made.running()) {
            device.step(block);
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
    }
    [[nodiscard]] std::vector<float> read(const std::string& name) const
    {
        const AudioData data = read_audio_file(out.path() / (name + ".wav"));
        return {data.channel(0).begin(), data.channel(0).end()};
    }

    evenflow::test::TempFolder out;
    TimelineClip clip = project.as_on_timeline(source);
    TrackId through{};
    Engine engine;
    LoopbackDevice device{engine,
                          {.sample_rate = static_cast<double>(rate),
                           .max_block_frames = block,
                           .input_channels = 4,
                           .output_channels = 4},
                          trip};
};

float farthest(const std::vector<float>& one, const std::vector<float>& other)
{
    REQUIRE(one.size() == other.size());
    float most = 0.0F;
    for (std::size_t n = 0; n < one.size(); ++n) {
        most = std::max(most, std::fabs(one[n] - other[n]));
    }
    return most;
}

} // namespace

TEST_CASE("In real time the gear is in the files, and the rest is as in a fast export",
          "[engine][EXP-17][EXP-18][EXP-21][TEST-24][acceptance][scenario-56]")
{
    Song song;
    CHECK(tracks_from_hardware(song.project, song.engine.connections().hardware_inputs, {})
          == std::vector<TrackId>{song.through});
    TimelineExport fast(song.project, song.settings("fast", false));
    while (fast.running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    TimelineExport live(song.project, song.settings("live", true));
    song.play(live);
    INFO(live.failure());
    REQUIRE(live.state() == TimelineExport::State::done);
    CHECK_FALSE(song.engine.device_is_lent());
    CHECK(live.written().size() == 3);

    CHECK(song.read("live dry") == song.read("fast dry"));
    // In the fast one the sound passes the gear by, and here the gear is a cable.
    REQUIRE(farthest(song.read("live through"), std::vector<float>(song.read("live through").size()))
            > 0.1F);
    CHECK(farthest(song.read("live through"), song.read("fast through")) < 1e-6F);
    CHECK(farthest(song.read("live main"), song.read("fast main")) < 1e-5F);
}

TEST_CASE("A track with gear is frozen in real time, its Timeline and its Slots",
          "[engine][FRZ-8]")
{
    Song song;
    (void)song.project.put_in_slot(song.through, 0, song.clip);
    song.engine.update(song.project);
    const auto render = [&song](bool live) {
        std::vector<std::vector<float>> files;
        std::vector<RenderedPart> parts;
        FreezePlan plan = freeze_plan(song.project, song.through,
                                      {.sample_rate = static_cast<std::uint32_t>(rate),
                                       .block_frames = block,
                                       .tail = 0.5});
        for (FreezeJob& job : plan.jobs) {
            job.settings.on_device = live ? &song.engine : nullptr;
            (void)song.engine.transport().locate(job.settings.from);
            std::filesystem::create_directories(job.part.file.parent_path());
            TimelineExport made(job.project, job.settings);
            song.play(made);
            INFO(made.failure());
            REQUIRE(made.state() == TimelineExport::State::done);
            const AudioData data = read_audio_file(job.part.file);
            files.emplace_back(data.channel(0).begin(), data.channel(0).end());
            parts.push_back(job.part);
        }
        return std::pair{files, parts};
    };
    const auto [fast, unused] = render(false);
    const auto [live, parts] = render(true);
    REQUIRE(live.size() == 2);
    for (std::size_t n = 0; n < 2; ++n) {
        const std::size_t both = std::min(live[n].size(), fast[n].size());
        const std::vector<float> heard(live[n].begin(), live[n].begin() + static_cast<std::ptrdiff_t>(both));
        CHECK(farthest(heard, std::vector<float>(both)) > 0.1F);
        CHECK(farthest(heard, {fast[n].begin(), fast[n].begin() + static_cast<std::ptrdiff_t>(both)})
              < 1e-6F);
    }
    song.project.freeze(song.through, parts);
    CHECK(song.project.track(song.through).frozen);
}

TEST_CASE("The tail in real time is as long as it says, and a loop goes round twice",
          "[engine][EXP-19]")
{
    Song song;
    ExportSettings settings = song.settings("tail", true);
    settings.tail = 0.5;
    TimelineExport tail(song.project, settings);
    song.play(tail);
    REQUIRE(tail.state() == TimelineExport::State::done);
    const auto half = static_cast<std::uint64_t>(rate) / 2;
    const std::uint64_t range = tail.written()[0].frames - half;

    settings = song.settings("loop", true);
    settings.as_loop = true;
    TimelineExport loop(song.project, settings);
    song.play(loop);
    REQUIRE(loop.state() == TimelineExport::State::done);
    CHECK(loop.written()[0].frames == range);
}

TEST_CASE("A dropout is told with its place, and a device that goes away ends it",
          "[engine][EXP-20][EXP-11][scenario-56]")
{
    Song song;
    TimelineExport live(song.project, song.settings("live", true));
    SECTION("a buffer that was missed")
    {
        while (live.progress() < 0.6) {
            song.device.step(block);
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
        // The progress is that of the files, which can be behind the device here: it waits until
        // they have caught up.
        double at = live.progress();
        for (double before = -1.0; at != before; at = live.progress()) {
            before = at;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        song.engine.performance().report_xrun();
        song.play(live);
        REQUIRE(live.state() == TimelineExport::State::done);
        const auto near = [&](const TimelineExport::Spoilt& each) {
            const double part = static_cast<double>(each.at) / static_cast<double>(2 * bar);
            return part > at - 0.05 && part < at + 0.15;
        };
        CHECK(std::ranges::any_of(live.spoilt(), near));
    }
    SECTION("the device")
    {
        while (live.progress() < 0.2) {
            song.device.step(block);
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
        song.device.stop();
        while (live.running()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(live.state() == TimelineExport::State::failed);
        CHECK(live.failure().find("device") != std::string::npos);
        CHECK(std::filesystem::is_empty(song.out.path()));
    }
    SECTION("cancelled")
    {
        while (live.progress() < 0.2) {
            song.device.step(block);
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
        live.cancel();
        song.play(live);
        CHECK(live.state() == TimelineExport::State::cancelled);
        CHECK_FALSE(song.engine.device_is_lent());
        CHECK(std::filesystem::is_empty(song.out.path()));
    }
}
