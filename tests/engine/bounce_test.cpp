// SPDX-License-Identifier: AGPL-3.0-or-later

// Bounce (BNC-1 to BNC-4): clips become audio, and sound as they did.

#include "finished_export.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/bounce.hpp>
#include <evenflow/engine/timeline_edit.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using evenflow::test::wait_for;

namespace {

constexpr float below_90_db = 3.1622776e-5F;

std::string bytes_of(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Noise in a Slot, looped, and twice on the Timeline, through a delay.
struct Bounced : Sound {
    Bounced()
    {
        project.remove_clip(source);
        in_slot = project.put_in_slot(track, 0, clip);
        project.set_clip_loop(in_slot, true);
        first = project.place_clip(track, clip, 0);
        second = project.place_clip(track, clip, 3 * bar);
        delay = project.add_device(track, EffectDevice::of(EffectKind::delay));
        project.set_track_volume(track, -6.0);
    }
    std::vector<ClipId> bounce(const BounceChoice& choice, const BounceSettings& settings)
    {
        parts.clear();
        for (const BounceJob& job : bounce_plan(project, choice, settings)) {
            TimelineExport render(job.project, job.settings);
            wait_for(render);
            REQUIRE(render.state() == TimelineExport::State::done);
            parts.push_back(job.part);
        }
        return put_bounced(project, parts, settings);
    }
    // What the output has of one track, or of all.
    [[nodiscard]] RenderedChannels played(std::size_t frames, std::optional<TrackId> alone = {},
                                          std::optional<ClipId> launched = {}) const
    {
        Project heard = project;
        for (const Track& each : project.tracks()) {
            if (alone && each.id != *alone) {
                heard.set_track_mute(each.id, true);
            }
        }
        Engine engine;
        engine.transport().set_tempo(project.tempo());
        engine.update(heard);
        OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                          .max_block_frames = 256,
                                          .output_channels = 2});
        if (launched) {
            REQUIRE(engine.launch_clip(alone.value_or(track), *launched));
        } else {
            REQUIRE(engine.transport().play());
        }
        return renderer.render(frames);
    }

    TimelineClip clip = project.as_on_timeline(source);
    ClipId in_slot{};
    ClipId first{};
    ClipId second{};
    DeviceId delay{};
    std::vector<BouncedPart> parts;
};

float difference(const RenderedChannels& a, const RenderedChannels& b, std::size_t from = 0)
{
    float most = 0.0F;
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t n = from; n < std::min(a[side].size(), b[side].size()); ++n) {
            most = std::max(most, std::abs(a[side][n] - b[side][n]));
        }
    }
    return most;
}

float loudest(const RenderedChannels& sound)
{
    return difference(sound, RenderedChannels(2, std::vector<float>(sound[0].size())));
}

} // namespace

TEST_CASE("A bounce to a new track is the export of the track, and sounds like it",
          "[engine][BNC-1][BNC-2][BNC-3][acceptance][scenario-74]")
{
    Bounced song;
    const TrackSpan span{.track = song.track, .from = 0, .to = 5 * bar};
    BounceSettings settings{.as_one = true};
    settings.tap = GENERATE(BounceTap::after_effects, BounceTap::after_strip);
    const RenderedChannels before = song.played(5 * 96'000, song.track);
    REQUIRE(loudest(before) > 0.1F);

    const auto file = song.project.folder() / "export.wav";
    TimelineExport whole(song.project,
                         {.files = {{.path = file,
                                     .track = song.track,
                                     .before_strip = settings.tap != BounceTap::after_strip}},
                          .from = span.from,
                          .to = span.to,
                          .tail = settings.most_tail,
                          .format = {.kind = AudioFileKind::wav, .bits = 32},
                          .sample_rate = 48'000,
                          .block_frames = settings.block_frames});
    wait_for(whole);
    const std::vector<ClipId> made = song.bounce({.spans = {span}, .in_slots = {}}, settings);
    REQUIRE(made.size() == 1);
    CHECK(bytes_of(song.parts.front().file) == bytes_of(file));

    REQUIRE(song.project.tracks().size() == 2);
    const Track& track = song.project.tracks()[1];
    CHECK(track.kind == TrackKind::audio);
    CHECK(track.devices.empty());
    CHECK(song.project.track(song.track).devices.size() == 1);
    CHECK(song.project.track(song.track).timeline.size() == 2);
    const RenderedChannels after = song.played(5 * 96'000, track.id);
    CHECK(difference(before, after) < below_90_db);
}

TEST_CASE("A bounce in place takes the Devices away, and the tails go as far as the next clip",
          "[engine][BNC-1][BNC-2]")
{
    Bounced song;
    const RenderedChannels before = song.played(5 * 96'000);
    const std::vector<ClipId> made =
        song.bounce(all_clips_of(song.project, song.track), {.in_place = true});
    CHECK(made.size() == 3);
    REQUIRE(song.project.tracks().size() == 1);
    const Track& track = song.project.track(song.track);
    CHECK(track.devices.empty());
    REQUIRE(track.timeline.size() == 2);
    CHECK(track.timeline[0].position == 0);
    CHECK(track.timeline[0].end(song.project.tempo_map()) == 3 * bar);
    CHECK(track.timeline[1].position == 3 * bar);
    CHECK_FALSE(track.slots[0].empty());
    // The tail of the first is cut where the second begins.
    const RenderedChannels after = song.played(5 * 96'000);
    REQUIRE(loudest(after) > 0.1F);
    for (std::size_t n = 0; n < 2 * 96'000; ++n) {
        REQUIRE(std::abs(before[0][n] - after[0][n]) < below_90_db);
    }
}

TEST_CASE("Without its tail a bounce ends where the clip did, and before the effects it is dry",
          "[engine][BNC-2]")
{
    Bounced song;
    const Tick length = song.project.track(song.track).timeline[0].end(song.project.tempo_map());
    const TrackSpan span{.track = song.track, .from = 0, .to = length};
    const auto made = song.bounce({.spans = {span}, .in_slots = {}},
                                  {.tap = BounceTap::before_effects, .tail = false});
    REQUIRE(made.size() == 1);
    const TrackId track = song.project.tracks()[1].id;
    CHECK(song.project.track(track).timeline[0].end(song.project.tempo_map()) == length);
    const RenderedChannels bounced = song.played(96'000, track);
    song.project.remove_device(song.track, song.delay);
    REQUIRE(loudest(bounced) > 0.1F);
    CHECK(difference(bounced, song.played(96'000, song.track)) < below_90_db);
}

TEST_CASE("A bounce is rendered with the tracks that it hears, and is the same file as with all",
          "[engine][BNC-2][BNC-3]")
{
    Bounced song;
    Project& project = song.project;
    const TrackId heard = project.add_audio_track("Heard");
    const TrackId apart = project.add_audio_track("Apart");
    project.place_clip(heard, song.clip, bar / 2);
    project.place_clip(apart, song.clip, 0);
    const DeviceId compressor =
        project.add_device(song.track, EffectDevice::of(EffectKind::compressor));
    project.set_device(song.track, compressor, &EffectDevice::sidechain, Sidechain{.source = heard});
    const BounceTap tap =
        GENERATE(BounceTap::before_effects, BounceTap::after_effects, BounceTap::after_strip);
    const bool solo = GENERATE(false, true);
    project.set_track_solo(apart, solo);

    BounceSettings settings{.tap = tap, .as_one = true};
    settings.most_tail = 0.5;
    BounceJob job = bounce_plan(project, {.spans = {{song.track, 0, bar}}, .in_slots = {}}, settings).at(0);
    const auto has = [&job](TrackId track) {
        return std::ranges::count(job.project.tracks(), track, &Track::id) != 0;
    };
    CHECK(has(heard) == (tap != BounceTap::before_effects || has(apart)));
    // A solo elsewhere silences what is taken after the strip, so there it has to be known.
    CHECK(has(apart) == (solo && tap == BounceTap::after_strip));

    const auto rendered = [&](const Project& from, const char* name) {
        ExportSettings render = job.settings;
        render.files.front().path = song.folder.path() / name;
        TimelineExport made(from, render);
        wait_for(made);
        REQUIRE(made.state() == TimelineExport::State::done);
        return bytes_of(song.folder.path() / name);
    };
    Project all = project;
    if (tap == BounceTap::before_effects) {
        for (const Device& device : project.track(song.track).devices) {
            all.remove_device(song.track, id_of(device));
        }
    }
    const std::string alone = rendered(job.project, "alone.wav");
    CHECK(alone == rendered(all, "all.wav"));
    CHECK(alone.size() > 48'000);
}

TEST_CASE("The loop of a bounced Slot has no seam", "[engine][BNC-4][acceptance][scenario-74]")
{
    Bounced song;
    const Tick pass = path_of(song.project.as_on_timeline(song.in_slot), song.project.tempo_map()).lasts;
    const auto loop = static_cast<std::size_t>(frame_of(pass, 0, song.project.tempo()));
    const RenderedChannels before = song.played(4 * loop, song.track, song.in_slot);
    const bool first = GENERATE(false, true);
    const auto made =
        song.bounce({.spans = {}, .in_slots = {song.in_slot}}, {.first_pass = first});
    REQUIRE(made.size() == 1);
    const Track& track = song.project.tracks()[1];
    REQUIRE_FALSE(track.slots[0].empty());
    CHECK(track.slots[0].clip.audio()->loop);
    const RenderedChannels after = song.played(4 * loop, track.id, made[0]);
    REQUIRE(loudest(after) > 0.1F);
    // The first pass has nothing of a tail in it, and the ones after it have.
    const std::size_t late = first ? 0 : loop;
    for (std::size_t n = 0; n < loop; ++n) {
        REQUIRE(std::abs(before[0][n + late] - after[0][n]) < below_90_db);
    }
    // It goes round as the original does, once the tail is in each pass.
    for (std::size_t n = loop; !first && n < 3 * loop; ++n) {
        REQUIRE(std::abs(after[0][n] - after[0][n - loop]) < below_90_db);
    }
}

TEST_CASE("What a bounce in place would spoil is refused", "[engine][BNC-1]")
{
    Bounced song;
    const BounceChoice one{.spans = {}, .in_slots = {song.in_slot}};
    CHECK_FALSE(bounce_refusal(song.project, one, {.in_place = true}).empty());
    CHECK(bounce_refusal(song.project, one, {.in_place = false}).empty());
    CHECK(bounce_refusal(song.project, one,
                         {.tap = BounceTap::before_effects, .in_place = true})
              .empty());
    CHECK_FALSE(bounce_refusal(song.project, all_clips_of(song.project, song.track),
                               {.tap = BounceTap::after_strip, .in_place = true})
                    .empty());
    CHECK(bounce_refusal(song.project, {}, {}) == "There are no clips to bounce.");
}
