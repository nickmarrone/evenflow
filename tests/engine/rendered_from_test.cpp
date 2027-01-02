// SPDX-License-Identifier: AGPL-3.0-or-later

// Which edits change what is being rendered in the background, and so cancel it (FRZ-7). Of those
// that do not, the test renders what was and what is, and compares the files.

#include "finished_export.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/freeze.hpp>
#include <evenflow/engine/rendered_from.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test::timeline;
using evenflow::test::add_unity_track;
using Tap = RenderedFrom::Tap;

namespace {

// Noise on a track with a filter that an LFO moves, and a compressor that hears another track; and
// a third one that has nothing to do with it.
struct Song : Sound {
    Song()
    {
        project.remove_clip(source);
        placed = project.place_clip(track, clip, 0);
        in_slot = project.put_in_slot(track, 0, clip);
        heard_clip = project.place_clip(heard, clip, bar / 2);
        other_clip = project.place_clip(other, clip, 0);
        filter = project.add_device(track, EffectDevice::of(EffectKind::filter));
        compressor = project.add_device(track, EffectDevice::of(EffectKind::compressor));
        project.set_device(track, compressor, &EffectDevice::sidechain, Sidechain{.source = heard});
        lfo = project.add_lfo(track);
        moved = project.add_offset(lfo, cutoff(), 0.25);
    }
    [[nodiscard]] EffectSettingDestination cutoff() const
    {
        return {.device = filter, .setting = FilterSetting::frequency};
    }

    TimelineClip clip = project.as_on_timeline(source);
    TrackId heard = add_unity_track(project, "Heard");
    TrackId other = add_unity_track(project, "Other");
    ClipId placed{};
    ClipId in_slot{};
    ClipId heard_clip{};
    ClipId other_clip{};
    DeviceId filter{};
    DeviceId compressor{};
    ModulatorId lfo{};
    AmountId moved{};
};

struct Edit {
    std::string name;
    // Whether it changes what is rendered, taken before the strip and after it.
    bool before_strip = false;
    bool after_strip = false;
    std::function<void(Song&)> make;
};

const std::vector<Edit>& edits()
{
    constexpr bool cancels = true;
    constexpr bool goes_on = false;
    static const std::vector<Edit> all{
        // What is rendered.
        {"the clip moves", cancels, cancels,
         [](Song& song) { song.project.clear_timeline(song.track, 0, bar / 2); }},
        {"the clip in the Slot is louder", cancels, cancels,
         [](Song& song) { song.project.set_clip_gain_db(song.in_slot, 3.0); }},
        {"a Device goes", cancels, cancels,
         [](Song& song) { song.project.remove_device(song.track, song.filter); }},
        {"the track itself goes", cancels, cancels,
         [](Song& song) { song.project.remove_track(song.track); }},
        {"the tempo", cancels, cancels,
         [](Song& song) { song.project.set_tempo(Tempo::from_bpm(90.0)); }},
        // What moves it.
        {"how far the LFO moves the filter", cancels, cancels,
         [](Song& song) { song.project.set_amount_strength(song.moved, 0.5); }},
        {"a new mapping within the track", cancels, cancels,
         [](Song& song) {
             (void)song.project.add_offset(
                 song.lfo,
                 EffectSettingDestination{.device = song.filter,
                                          .setting = FilterSetting::resonance},
                 0.5);
         }},
        {"a mapping from another track", cancels, cancels,
         [](Song& song) {
             (void)song.project.add_offset(LaunchSource{song.other}, song.cutoff(), 0.5);
         }},
        {"automation of its filter", cancels, cancels,
         [](Song& song) { song.project.set_automation(song.cutoff(), {{.tick = 0, .value = 400.0}}); }},
        // The tracks that it hears.
        {"the clip of a track that it hears", cancels, cancels,
         [](Song& song) { song.project.remove_clip(song.heard_clip); }},
        {"the volume of a track that it hears", cancels, cancels,
         [](Song& song) { song.project.set_track_volume(song.heard, -12.0); }},
        {"it hears another track", cancels, cancels,
         [](Song& song) {
             song.project.set_device(song.track, song.compressor, &EffectDevice::sidechain,
                                     Sidechain{.source = song.other});
         }},
        {"the track that it hears goes", cancels, cancels,
         [](Song& song) { song.project.remove_track(song.heard); }},
        // What is not heard of a track that it hears, or of others.
        {"a clip in a Slot of a track that it hears", goes_on, goes_on,
         [](Song& song) { (void)song.project.put_in_slot(song.heard, 0, song.clip); }},
        {"the clip of another track", goes_on, goes_on,
         [](Song& song) { song.project.remove_clip(song.other_clip); }},
        {"a mapping within another track", goes_on, goes_on,
         [](Song& song) {
             (void)song.project.add_offset(song.project.add_lfo(song.other),
                                           TrackPanDestination{song.other}, 0.5);
         }},
        {"automation of another track", goes_on, goes_on,
         [](Song& song) {
             song.project.set_automation(TrackVolumeDestination{song.other},
                                         {{.tick = 0, .value = -6.0}});
         }},
        {"another track goes", goes_on, goes_on,
         [](Song& song) { song.project.remove_track(song.other); }},
        {"a new track", goes_on, goes_on,
         [](Song& song) { (void)song.project.add_midi_track("New"); }},
        {"a Device on Main", goes_on, goes_on,
         [](Song& song) {
             (void)song.project.add_device(main_track, EffectDevice::of(EffectKind::delay));
         }},
        {"a groove that nothing uses", goes_on, goes_on,
         [](Song& song) {
             (void)song.project.add_groove({.name = "Mine", .steps = {{}, {.move = 5'000}}});
         }},
        // Another track's solo is only heard after the strip (BNC-3).
        {"another track is soloed", goes_on, cancels,
         [](Song& song) { song.project.set_track_solo(song.other, true); }},
        // What is only for the eye, and what only plays live.
        {"names and colours", goes_on, goes_on,
         [](Song& song) {
             song.project.rename_track(song.track, "New name");
             song.project.set_track_colour(song.track, Colour{});
             song.project.rename_track(song.heard, "New name too");
             song.project.set_clip_name(song.placed, "Renamed");
             song.project.set_clip_colour(song.in_slot, Colour{});
             Modulator named = song.project.modulator(song.lfo);
             named.name = "Wobble";
             song.project.set_modulator(named);
         }},
        {"places, Scenes and the loop range", goes_on, goes_on,
         [](Song& song) {
             (void)song.project.add_place(bar, "Here");
             song.project.rename_scene(0, "Intro");
             song.project.set_loop_range({.start = 0, .end = bar});
         }},
        {"how clips are launched", goes_on, goes_on,
         [](Song& song) {
             song.project.set_launch_quantization(LaunchQuantization{});
             song.project.set_clip_launch_quantization(song.in_slot, LaunchQuantization::none());
         }},
    };
    return all;
}

std::string rendered(const Project& project, TrackId track, const std::filesystem::path& folder)
{
    std::string all;
    for (FreezeJob& job : freeze_plan(project, track, {.tail = 0.25}).jobs) {
        ExportSettings settings = job.settings;
        settings.files.front().path = folder / "rendered.wav";
        TimelineExport made(job.project, settings);
        evenflow::test::wait_for(made);
        REQUIRE(made.state() == TimelineExport::State::done);
        std::ifstream in(settings.files.front().path, std::ios::binary);
        all.append(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    return all;
}

} // namespace

TEST_CASE("An edit cancels what is being rendered if it changes what comes out, and only then",
          "[engine][FRZ-7][BNC-1]")
{
    const Edit& edit = edits().at(GENERATE(range(std::size_t{0}, edits().size())));
    INFO(edit.name);
    Song song;
    const Project before = song.project;
    const RenderedFrom frozen(before, {song.track}, Tap::before_strip);
    const RenderedFrom bounced(before, {song.track}, Tap::after_strip);
    REQUIRE(frozen.same_in(song.project));
    REQUIRE(bounced.same_in(song.project));

    edit.make(song);
    CHECK(frozen.same_in(song.project) == !edit.before_strip);
    CHECK(bounced.same_in(song.project) == !edit.after_strip);
    if (!edit.before_strip) {
        CHECK(rendered(before, song.track, song.folder.path())
              == rendered(song.project, song.track, song.folder.path()));
    }
    song.project = before;
    CHECK(frozen.same_in(song.project));
}

TEST_CASE("The strip of a track counts once another hears it, or what is rendered is after it",
          "[engine][FRZ-7]")
{
    Song song;
    Project& project = song.project;
    const RenderedFrom alone(project, {song.other}, Tap::before_strip);
    const RenderedFrom after(project, {song.other}, Tap::after_strip);
    const RenderedFrom heard(project, {song.track}, Tap::before_strip);
    SECTION("its volume")
    {
        project.set_track_volume(song.other, -6.0);
        CHECK(alone.same_in(project));
        CHECK_FALSE(after.same_in(project));
        CHECK(heard.same_in(project));
    }
    SECTION("what moves its volume")
    {
        (void)project.add_offset(LaunchSource{song.other}, TrackVolumeDestination{song.other}, 0.5);
        CHECK(alone.same_in(project));
        CHECK_FALSE(after.same_in(project));
    }
    SECTION("the volume of one that is heard")
    {
        project.set_track_volume(song.heard, -6.0);
        CHECK(alone.same_in(project));
        CHECK_FALSE(heard.same_in(project));
    }
}

TEST_CASE("Where it is not certain what a track hears, any edit of the sound counts",
          "[engine][FRZ-7]")
{
    Song song;
    Project& project = song.project;
    // What a track does to the Project's own LFO may reach any.
    const ModulatorId shared = project.add_lfo();
    (void)project.add_offset(LaunchSource{song.other},
                             ModulatorSettingDestination{.modulator = shared,
                                                         .setting = LfoSetting::rate},
                             0.5);
    const RenderedFrom from(project, {song.track}, Tap::before_strip);
    SECTION("of another track")
    {
        project.remove_clip(song.other_clip);
        CHECK_FALSE(from.same_in(project));
    }
    SECTION("or of Main")
    {
        (void)project.add_device(main_track, EffectDevice::of(EffectKind::delay));
        CHECK_FALSE(from.same_in(project));
    }
    SECTION("but not a name")
    {
        project.rename_track(song.other, "Another");
        CHECK(from.same_in(project));
    }
}
