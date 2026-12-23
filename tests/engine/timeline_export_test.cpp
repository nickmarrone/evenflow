// SPDX-License-Identifier: AGPL-3.0-or-later

// Exporting what Main plays (EXP-2, EXP-3, EXP-11 to EXP-13): the file against playing.

#include "timeline_rig.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/timeline_export.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

using namespace evenflow::engine;
using namespace evenflow::test::timeline;

namespace {

constexpr std::uint32_t block = 256;

// Noise with a delay and a reverb, a change of the tempo and a Lane on the volume.
struct Song : Sound {
    Song()
    {
        project.remove_clip(source);
        project.place_clip(track, clip, 0);
        project.place_clip(track, clip, 3 * bar);
        project.add_device(track, EffectDevice::of(EffectKind::delay));
        const TrackId far = project.add_return("Far");
        project.add_device(far, EffectDevice::of(EffectKind::reverb));
        project.set_send_level(track, far, -6.0);
        project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                                   {.tick = bar, .tempo = Tempo::from_bpm(90.0), .ramps = true},
                                   {.tick = 2 * bar, .tempo = Tempo::from_bpm(150.0)}});
        project.set_automation(TrackVolumeDestination{track},
                               {{.tick = 0, .value = 0.0}, {.tick = 4 * bar, .value = -20.0}});
    }
    // Both channels, played by an engine from `from` on.
    [[nodiscard]] RenderedChannels played(std::size_t frames, Tick from) const
    {
        Engine engine;
        engine.transport().set_tempo(project.tempo());
        engine.update(project);
        OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                          .max_block_frames = block,
                                          .output_channels = 2});
        REQUIRE(engine.transport().locate(from));
        REQUIRE(engine.transport().play());
        const std::size_t late = engine.compensated_latency();
        RenderedChannels heard = renderer.render(frames + late);
        for (auto& channel : heard) {
            channel.erase(channel.begin(), channel.begin() + static_cast<std::ptrdiff_t>(late));
        }
        return heard;
    }
    [[nodiscard]] ExportSettings settings(Tick from, Tick to) const
    {
        return {.files = {{out.path() / "Main.wav"}}, .from = from, .to = to,
                .sample_rate = static_cast<std::uint32_t>(rate), .block_frames = block};
    }
    [[nodiscard]] std::size_t files_left() const
    {
        return static_cast<std::size_t>(
            std::distance(std::filesystem::directory_iterator(out.path()), {}));
    }

    evenflow::test::TempFolder out;
    TimelineClip clip = project.as_on_timeline(source);
};

void wait_for(const TimelineExport& made)
{
    while (made.running()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

std::string bytes_of(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

} // namespace

TEST_CASE("An export of Main is what playing from there puts out",
          "[engine][EXP-2][EXP-3][EXP-13][acceptance]")
{
    Song song;
    // Neither a clip of the Grid nor the loop range is in it.
    (void)song.project.put_in_slot(song.track, 0, song.clip);
    song.project.set_loops(true);
    const Tick from = GENERATE(Tick{0}, bar + quarter);
    const Tick to = 4 * bar;

    std::vector<std::string> files;
    for (int time = 0; time < 2; ++time) {
        TimelineExport made(song.project, song.settings(from, to));
        wait_for(made);
        REQUIRE(made.state() == TimelineExport::State::done);
        CHECK(made.progress() == 1.0);
        files.push_back(bytes_of(song.out.path() / "Main.wav"));
    }
    CHECK(files[0] == files[1]);
    CHECK(song.files_left() == 1);

    const AudioData file = read_audio_file(song.out.path() / "Main.wav");
    const TempoMap& map = song.project.tempo_map();
    const double seconds = map.seconds_at(static_cast<double>(to))
                           - map.seconds_at(static_cast<double>(from));
    CHECK(file.sample_rate() == static_cast<std::uint32_t>(rate));
    REQUIRE(file.channel_count() == 2);
    CHECK(static_cast<double>(file.frames()) >= seconds * rate - 0.01);
    CHECK(static_cast<double>(file.frames()) <= seconds * rate + 1.01);
    song.project.set_loops(false);
    const RenderedChannels heard = song.played(file.frames(), from);
    REQUIRE(std::ranges::any_of(heard[0], [](float sample) { return std::abs(sample) > 0.1F; }));
    for (std::size_t channel = 0; channel < 2; ++channel) {
        const auto samples = file.channel(channel);
        CHECK(first_difference({samples.begin(), samples.end()}, heard[channel])
              == heard[channel].size());
    }
}

TEST_CASE("A cancelled export leaves nothing, and what was there before stays",
          "[engine][EXP-11][EXP-12]")
{
    const Song song;
    const auto there = song.out.path() / "Main.wav";
    std::ofstream(there) << "before";
    {
        TimelineExport made(song.project, song.settings(0, 2000 * bar));
        while (made.running() && made.progress() == 0.0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(made.state() == TimelineExport::State::rendering);
        CHECK(song.files_left() == 2);
        made.cancel();
        wait_for(made);
        CHECK(made.state() == TimelineExport::State::cancelled);
    }
    CHECK(song.files_left() == 1);
    CHECK(bytes_of(there) == "before");
}

TEST_CASE("An export that cannot be written says so and leaves nothing", "[engine][EXP-11]")
{
    const Song song;
    ExportSettings settings = song.settings(0, bar);
    settings.files[0].path = song.out.path() / "gone" / "Main.wav";
    TimelineExport made(song.project, settings);
    wait_for(made);
    CHECK(made.state() == TimelineExport::State::failed);
    CHECK(made.failure().find("\"Main.wav\" could not be written") != std::string::npos);
    CHECK(song.files_left() == 0);

    CHECK_THROWS_AS(TimelineExport(song.project, song.settings(bar, bar)), std::invalid_argument);
}

TEST_CASE("The files of the tracks add up to Main's, and start on the same sample",
          "[engine][EXP-3][EXP-4][EXP-5][TEST-15][acceptance]")
{
    Song song;
    Project& project = song.project;
    // Two tracks in a Group whose filter is late by nothing, one with a delay of its own, one
    // that is muted, and one that has a hardware output.
    const auto another = [&](const std::string& name) {
        const TrackId made = evenflow::test::add_unity_track(project, name);
        project.place_clip(made, song.clip, bar);
        return made;
    };
    const TrackId one = another("One");
    const TrackId two = another("Two");
    const TrackId group = project.group_tracks({one, two}, "Both");
    project.set_track_volume(group, -6.0);
    project.set_track_pan(two, 0.5);
    project.set_track_mute(another("Muted"), true);
    const TrackId out = another("Out");
    project.set_track_output(out, AudioOutput{.kind = AudioOutput::Kind::hardware,
                                              .hardware = "Phones"});

    CHECK(tracks_to_export(project, true).size() == 7);
    ExportSettings settings = song.settings(quarter, 4 * bar);
    settings.hardware = {{.name = "Phones", .left = 0, .right = 1}};
    for (const TrackId track : tracks_to_export(project, false)) {
        settings.files.push_back(
            {song.out.path() / (project.track(track).name + ".wav"), track});
    }
    REQUIRE(settings.files.size() == 6);
    TimelineExport made(project, settings);
    wait_for(made);
    REQUIRE(made.state() == TimelineExport::State::done);

    const AudioData main = read_audio_file(settings.files[0].path);
    std::vector<double> sum(main.frames());
    for (std::size_t n = 1; n < settings.files.size(); ++n) {
        const AudioData file = read_audio_file(settings.files[n].path);
        REQUIRE(file.frames() == main.frames());
        const auto samples = file.channel(0);
        const bool sounds = std::ranges::any_of(samples, [](float each) { return each != 0.0F; });
        CHECK(sounds == (project.track(*settings.files[n].track).name != "Muted"));
        if (settings.files[n].track != out) {
            for (std::size_t at = 0; at < samples.size(); ++at) {
                sum[at] += static_cast<double>(samples[at]);
            }
        }
    }
    double most = 0.0;
    for (std::size_t at = 0; at < sum.size(); ++at) {
        most = std::max(most, std::abs(sum[at] - static_cast<double>(main.channel(0)[at])));
    }
    CHECK(most < 1e-6); // -120 dBFS
}

TEST_CASE("An export goes on until all is quiet, or to the end of its tail with a fade",
          "[engine][EXP-9][TEST-15]")
{
    Song song;
    const Tick to = 5 * bar;
    ExportSettings settings = song.settings(4 * bar + 2 * quarter, to);
    const auto rendered = [&](std::optional<double> tail) {
        settings.tail = tail;
        TimelineExport made(song.project, settings);
        wait_for(made);
        REQUIRE(made.state() == TimelineExport::State::done);
        return read_audio_file(settings.files[0].path);
    };
    const AudioData plain = rendered(std::nullopt);
    const AudioData whole = rendered(30.0);
    const AudioData cut = rendered(0.25);
    const auto second = static_cast<std::size_t>(rate);
    REQUIRE(whole.frames() > plain.frames() + second);
    CHECK(whole.frames() < plain.frames() + 30 * second);
    CHECK(std::ranges::equal(whole.channel(0).first(plain.frames()), plain.channel(0)));
    const auto loud = [](float sample) { return std::abs(sample) >= 3.17e-5F; };
    CHECK(std::ranges::none_of(whole.channel(0).last(second), loud));
    const std::size_t before = whole.frames() - second - 1;
    CHECK((std::abs(whole.channel(0)[before]) >= 3.16e-5F
           || std::abs(whole.channel(1)[before]) >= 3.16e-5F));

    REQUIRE(cut.frames() == plain.frames() + second / 4);
    const std::size_t fades = cut.frames() - second / 100;
    CHECK(std::ranges::equal(cut.channel(0).first(fades), whole.channel(0).first(fades)));
    CHECK(cut.channel(0).back() == 0.0F);
}

TEST_CASE("A loop begins with what still sounds from its end", "[engine][EXP-1][EXP-10][TEST-15]")
{
    Sound sound;
    Project& project = sound.project;
    // One hit at the start, whose reverb is longer than the loop.
    TimelineClip clip = project.as_on_timeline(sound.source);
    project.remove_clip(sound.source);
    const ClipId placed = project.place_clip(sound.track, clip, 0);
    project.clear_timeline(sound.track, quarter / 4, 2 * bar);
    (void)placed;
    project.add_device(sound.track, EffectDevice::of(EffectKind::reverb));
    const evenflow::test::TempFolder out;
    ExportSettings settings{.files = {{out.path() / "Loop.wav"}},
                            .from = 0,
                            .to = 2 * quarter,
                            .as_loop = true,
                            .sample_rate = static_cast<std::uint32_t>(rate),
                            .block_frames = block};
    TimelineExport made(project, settings);
    wait_for(made);
    REQUIRE(made.state() == TimelineExport::State::done);
    const AudioData loop = read_audio_file(settings.files[0].path);
    CHECK(loop.frames() == static_cast<std::size_t>(rate)); // two beats at 120 BPM

    // The same played twice in a row by hand is what the second time round has.
    Project twice = project;
    twice.place_clip(sound.track, twice.track(sound.track).timeline.front(), 2 * quarter);
    TimelineExport by_hand(twice, {.files = {{out.path() / "Twice.wav"}},
                                   .from = 0,
                                   .to = 4 * quarter,
                                   .sample_rate = static_cast<std::uint32_t>(rate),
                                   .block_frames = block});
    wait_for(by_hand);
    REQUIRE(by_hand.state() == TimelineExport::State::done);
    const AudioData both = read_audio_file(out.path() / "Twice.wav");
    double most = 0.0;
    double tail = 0.0;
    for (std::size_t n = 0; n < loop.frames(); ++n) {
        const auto heard = static_cast<double>(loop.channel(0)[n]);
        most = std::max(most, std::abs(heard - static_cast<double>(both.channel(0)[loop.frames() + n])));
        tail = std::max(tail, std::abs(heard - static_cast<double>(both.channel(0)[n])));
    }
    CHECK(most < 1e-4);
    CHECK(tail > 1e-3); // which the first time round does not have
}

TEST_CASE("An engine that rests is silent and stopped, and goes on as it was",
          "[engine][EXP-12][EXP-15]")
{
    Song song;
    Project& project = song.project;
    Engine engine;
    engine.transport().set_tempo(project.tempo());
    engine.set_cv_outputs({CvOutput{"Bend", 2}});
    project.add_device(song.track, CvLevelDevice{.output = "Bend", .level_volts = 2.5});
    engine.update(project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = block,
                                      .output_channels = 3});
    const auto loud = [](const std::vector<float>& samples) {
        return std::ranges::any_of(samples, [](float each) { return std::abs(each) > 1e-3F; });
    };
    REQUIRE(engine.transport().play());
    CHECK(loud(renderer.render(10 * block)[0]));

    engine.set_resting(true);
    (void)renderer.render(4 * block); // it fades out
    const Tick there = engine.transport().state().tick;
    REQUIRE(engine.transport().play());
    const RenderedChannels rests = renderer.render(100 * block);
    CHECK(std::ranges::all_of(rests[0], [](float each) { return each == 0.0F; }));
    CHECK(rests[2].back() != 0.0F); // the voltage holds
    CHECK_FALSE(engine.transport().state().playing);
    CHECK(engine.transport().state().tick == there);

    engine.set_resting(false);
    (void)renderer.render(4 * block);
    CHECK_FALSE(engine.transport().state().playing); // what was asked meanwhile is forgotten
    REQUIRE(engine.transport().play());
    CHECK(loud(renderer.render(10 * block)[0]));
}

#ifndef _WIN32
TEST_CASE("Without room on the disk an export leaves nothing", "[engine][EXP-11]")
{
    const Song song;
    const auto there = song.out.path() / "Main.wav";
    // A limit on a file's size stands in for a full disk.
    rlimit before{};
    REQUIRE(getrlimit(RLIMIT_FSIZE, &before) == 0);
    const auto handler = std::signal(SIGXFSZ, SIG_IGN);
    rlimit small = before;
    small.rlim_cur = 100'000;
    REQUIRE(setrlimit(RLIMIT_FSIZE, &small) == 0);
    TimelineExport::State state{};
    std::string failure;
    {
        TimelineExport made(song.project, song.settings(0, 4 * bar));
        wait_for(made);
        state = made.state();
        failure = made.state() == TimelineExport::State::failed ? made.failure() : "";
    }
    REQUIRE(setrlimit(RLIMIT_FSIZE, &before) == 0);
    (void)std::signal(SIGXFSZ, handler);
    CHECK(state == TimelineExport::State::failed);
    CHECK(failure.find("the disk may be full") != std::string::npos);
    CHECK(song.files_left() == 0);
}
#endif
