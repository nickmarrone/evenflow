// SPDX-License-Identifier: AGPL-3.0-or-later

// Exporting what Main plays (EXP-2, EXP-3, EXP-11 to EXP-13): the file against playing.

#include "timeline_rig.hpp"

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/audio_file_writer.hpp>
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
        return {.file = out.path() / "Main.wav", .from = from, .to = to,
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
    settings.file = song.out.path() / "gone" / "Main.wav";
    TimelineExport made(song.project, settings);
    wait_for(made);
    CHECK(made.state() == TimelineExport::State::failed);
    CHECK(made.failure().find("\"Main.wav\" could not be written") != std::string::npos);
    CHECK(song.files_left() == 0);

    CHECK_THROWS_AS(TimelineExport(song.project, song.settings(bar, bar)), std::invalid_argument);
    // 4 GB of a WAV file are six hours.
    CHECK_THROWS_AS(AudioFileWriter(song.out.path() / "long.wav", 48'000, 540'000'000),
                    std::runtime_error);
    CHECK(song.files_left() == 0);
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
