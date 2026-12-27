// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording what the Grid plays into the Timeline (REC-1 to REC-9): what was recorded is
// played back, and compared with what was heard.

#include "../support/arrange.hpp"
#include "../support/device.hpp"
#include "timeline_rig.hpp"

#include <evenflow/engine/automation_edit.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/recording.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <random>
#include <utility>
#include <vector>

using namespace evenflow::test::timeline;
using evenflow::test::copy_to_timeline;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_outputs;

namespace {

const DestinationSurroundings nothing_around{.plugins = nullptr, .cv_span = {}};
constexpr std::int64_t bar_frames = 2 * rate; // at 120 BPM

void drain(Engine& engine, Recording& recording, const Project& project)
{
    while (const auto event = engine.recorder().take_event()) {
        recording.take(*event, project);
    }
}

// A track of notes that is played by hand and recorded.
struct Played : Notes {
    explicit Played(std::uint32_t block = 441) : Notes(block)
    {
        project.set_launch_quantization(LaunchQuantization::none());
    }
    void run(std::int64_t frames)
    {
        device.step(static_cast<std::size_t>(frames));
        frame += frames;
        while (const auto event = engine.recorder().take_event()) {
            if (event->kind == RecordedEvent::Kind::with_timeline) {
                back.push_back(event->tick);
            }
            recording.take(*event, project);
        }
    }
    // Four notes in a bar, `pitch` and up.
    ClipId phrase(std::uint8_t pitch)
    {
        std::vector<MidiNote> notes;
        for (int n = 0; n < 4; ++n) {
            notes.push_back({.pitch = static_cast<std::uint8_t>(pitch + n),
                             .start = n * quarter,
                             .length = quarter / 2,
                             .velocity = 90});
        }
        const ClipId id = project.create_midi_clip(track, next_scene++).id;
        project.set_midi_clip_length(id, bar);
        for (const MidiNote& note : notes) {
            project.add_midi_note(id, note);
        }
        return id;
    }
    void quantize(LaunchQuantization quantization)
    {
        project.set_launch_quantization(quantization);
        engine.update(project);
    }
    [[nodiscard]] Project recorded(Tick now = 0) const
    {
        Project copy = project;
        (void)recording.write(copy, nothing_around, now);
        return copy;
    }
    [[nodiscard]] static std::vector<TimelineClip> timeline(const Project& of)
    {
        return of.tracks().front().timeline;
    }

    Recording recording;
    std::int64_t frame = 0;
    std::vector<std::int64_t> nudges; // on these frames
    std::vector<Tick> back; // where the track went back to its Timeline
    std::size_t next_scene = 0; // a Slot for each phrase
};

// What the first track sends when its Timeline is played.
std::vector<Event> replayed(const Project& project, std::uint32_t block, std::int64_t frames)
{
    Engine engine;
    LoopbackDevice device(engine, {.sample_rate = static_cast<double>(rate),
                                   .max_block_frames = block,
                                   .input_channels = 0,
                                   .output_channels = 2,
                                   .midi_output_ports = 1});
    set_midi_outputs(engine, {{"Synth"}});
    engine.transport().set_tempo(project.tempo());
    engine.update(project);
    device.start();
    REQUIRE(engine.transport().play());
    device.step(static_cast<std::size_t>(frames));
    std::vector<Event> events;
    for (const auto& event : device.midi_events(0)) {
        const bool on = event.message.is_note_on();
        events.push_back({static_cast<std::int64_t>(event.frame), on, event.message.data1,
                          on ? event.message.data2 : 0});
    }
    device.stop();
    std::ranges::sort(events);
    return events;
}

// In order of the pitch, so that two that swap places by a sample are still pairs.
void check_alike(std::vector<Event> heard, std::vector<Event> again)
{
    const auto by_note = [](const Event& a, const Event& b) {
        return std::pair(a.pitch, a.frame) < std::pair(b.pitch, b.frame);
    };
    std::ranges::stable_sort(heard, by_note);
    std::ranges::stable_sort(again, by_note);
    CHECK(heard.size() == again.size());
    for (std::size_t n = 0; n < std::min(heard.size(), again.size()); ++n) {
        CAPTURE(n, heard[n], again[n]);
        CHECK(heard[n].pitch == again[n].pitch);
        CHECK(heard[n].on == again[n].on);
        CHECK(std::abs(heard[n].frame - again[n].frame) <= 1);
    }
}

} // namespace

TEST_CASE("A launched clip is on the Timeline from where it started to where it stopped",
          "[engine][REC-1][REC-2]")
{
    Played rig;
    const ClipId phrase = rig.phrase(60);
    rig.project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::one_bar});
    rig.engine.recorder().set_on(true);
    rig.engine.update(rig.project);
    rig.device.start();
    rig.run(4'000); // it waits
    CHECK(rig.engine.recorder().state().on);
    CHECK_FALSE(rig.recording.begun());
    REQUIRE(rig.engine.transport().play());
    rig.run(bar_frames / 2);
    CHECK(rig.recording.begun());
    REQUIRE(rig.engine.launch_clip(rig.track, phrase));
    rig.run(3 * bar_frames); // in the middle of the fourth bar, in its third pass
    REQUIRE(rig.engine.stop_track(rig.track));
    rig.run(bar_frames);
    REQUIRE(rig.engine.transport().stop());
    rig.run(4'000);
    CHECK(rig.recording.ended());
    CHECK_FALSE(rig.engine.recorder().state().on); // Stop has ended it

    const auto timeline = Played::timeline(rig.recorded());
    REQUIRE(timeline.size() == 1); // its passes are one clip
    CHECK(timeline[0].position == bar);
    CHECK(timeline[0].plays_for() == 3 * bar);
    CHECK(timeline[0].clip->name == rig.project.as_on_timeline(phrase).clip->name);
}

TEST_CASE("What was on the Timeline is replaced while the track is with the Grid",
          "[engine][REC-3]")
{
    Played rig;
    const ClipId phrase = rig.phrase(60);
    const ClipId song = rig.phrase(40);
    copy_to_timeline(rig.project, song, rig.track, 0);
    evenflow::test::set_timeline_length(
        rig.project, rig.project.tracks().front().timeline.front().id(), 8 * bar);
    const TrackId other = rig.project.add_midi_track("Other");
    copy_to_timeline(rig.project, song, other, 0);
    // A lane that goes up to 0 dB; the control is at its own value.
    const ModulationDestination volume = TrackVolumeDestination{rig.track};
    rig.project.set_automation(volume, {{.tick = 0, .value = -30.0},
                                        {.tick = 8 * bar, .value = 0.0}});
    const AutomationPoints line = rig.project.lane(volume)->points();
    rig.project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::one_bar});
    rig.engine.recorder().set_on(true);
    rig.play(0);
    rig.run(bar_frames / 2);
    REQUIRE(rig.engine.launch_clip(rig.track, phrase)); // at 1 bar
    rig.run(bar_frames);
    REQUIRE(rig.engine.stop_track(rig.track)); // at 2 bars
    rig.run(bar_frames);
    REQUIRE(rig.engine.back_to_timeline(rig.track)); // at 3 bars
    rig.run(2 * bar_frames);
    rig.engine.recorder().set_on(false);
    rig.run(441);
    CHECK(rig.recording.ended());

    const Project after = rig.recorded();
    const auto timeline = Played::timeline(after);
    REQUIRE(timeline.size() == 3);
    CHECK(timeline[0].plays_for() == bar);
    CHECK(timeline[1].position == bar);
    CHECK(timeline[1].plays_for() == bar);
    CHECK(timeline[2].position == 3 * bar); // and silence before it
    CHECK(timeline[2].plays_for() == 5 * bar);
    CHECK(after.track(other).timeline == rig.project.track(other).timeline);
    const DestinationRange range = destination_reach(after, nothing_around, volume)->range;
    const auto at = [&](const AutomationPoints& points, Tick tick) {
        return part_of(points, range, tick, tick + 1).front().value;
    };
    const AutomationPoints& now = after.lane(volume)->points();
    const double own = destination_reach(rig.project, nothing_around, volume)->base_value;
    CHECK(std::abs(at(now, bar / 2) - at(line, bar / 2)) < 1.0e-6);
    CHECK(std::abs(at(now, 2 * bar) - own) < 1.0e-6);
    CHECK(std::abs(at(now, 3 * bar - 1) - own) < 1.0e-6);
    CHECK(std::abs(at(now, 4 * bar) - at(line, 4 * bar)) < 1.0e-6);
}

TEST_CASE("A recorded performance plays back as it was heard", "[engine][REC-2][REC-7]")
{
    const auto seed = GENERATE(Catch::Generators::range(1U, 13U));
    CAPTURE(seed);
    std::minstd_rand random(seed);
    Played rig(GENERATE(64U, 441U));
    const auto any = [&](int from, int to) {
        return std::uniform_int_distribution<int>(from, to)(random);
    };
    // One with a lead-in to its loop, one with Legato, and one that ends by itself.
    std::vector<ClipId> clips{rig.phrase(40), rig.phrase(50), rig.phrase(60), rig.phrase(70)};
    rig.project.set_midi_clip_region(clips[1], quarter / 2, std::nullopt);
    rig.project.set_midi_clip_loop(clips[1], true, 2 * quarter, quarter);
    rig.project.set_clip_legato(clips[2], true);
    rig.project.set_midi_clip_loop(clips[3], false);
    copy_to_timeline(rig.project, clips[0], rig.track, 0);
    rig.engine.recorder().set_on(true);
    rig.play(0);
    for (int n = 0; n < 30; ++n) {
        switch (any(0, 7)) {
        case 0: REQUIRE(rig.engine.stop_track(rig.track)); break;
        case 1: REQUIRE(rig.engine.back_to_timeline(rig.track)); break;
        case 2:
            REQUIRE(rig.engine.nudge(rig.track, any(0, 1) == 0 ? -1 : 1));
            rig.nudges.push_back(rig.frame);
            break;
        case 3:
            REQUIRE(rig.engine.launch_clip_from(rig.track, clips[static_cast<std::size_t>(any(0, 3))],
                                                static_cast<double>(any(0, 3)) * quarter));
            break;
        case 4:
            rig.quantize(any(0, 1) == 0 ? LaunchQuantization::none()
                                        : LaunchQuantization{.grid = QuantizationGrid::one_bar});
            break;
        default:
            REQUIRE(rig.engine.launch_clip(rig.track, clips[static_cast<std::size_t>(any(0, 3))]));
        }
        rig.run(any(1'000, 70'000));
    }
    REQUIRE(rig.engine.transport().stop());
    rig.run(4'000);
    REQUIRE(rig.recording.ended());
    const auto last = std::ranges::max(rig.heard(), {}, &Event::frame).frame;
    // The song goes on after the recording, where nothing was heard.
    Project after = rig.recorded();
    after.clear_timeline(rig.track, rig.engine.recorder().state().until, 1'000 * bar);
    std::vector<Event> heard = rig.heard();
    std::vector<Event> again = replayed(after, 256, last + 2 * rate);
    // A track that goes back to its Timeline in the middle of a note plays the rest of it. The
    // clip is cut there afterwards, and a clip does not play a note that starts before it.
    for (const Tick tick : rig.back) {
        const std::int64_t at = frame_of(tick, 0, rig.project.tempo());
        const auto late = std::ranges::find_if(heard, [at](const Event& event) {
            return event.on && std::abs(event.frame - at) <= 1;
        });
        if (late != heard.end()
            && std::ranges::none_of(again, [&](const Event& event) {
                   return event.on && event.pitch == late->pitch
                          && std::abs(event.frame - late->frame) <= 1;
               })) {
            const auto end = std::find_if(late, heard.end(), [&](const Event& event) {
                return !event.on && event.pitch == late->pitch;
            });
            REQUIRE(end != heard.end());
            heard.erase(end);
            heard.erase(std::ranges::find(heard, *late));
        }
    }
    CHECK(heard.size() > 20);
    // A nudge to where the clip is anyway ends a note, which rings on in the clip that is there
    // afterwards.
    const auto by_note = [](const Event& a, const Event& b) {
        return std::pair(a.pitch, a.frame) < std::pair(b.pitch, b.frame);
    };
    std::ranges::sort(heard, by_note);
    std::ranges::sort(again, by_note);
    for (std::size_t n = 0; n < std::min(heard.size(), again.size()); ++n) {
        const bool cut = std::ranges::any_of(rig.nudges, [&](std::int64_t at) {
            return std::abs(heard[n].frame - at) <= 1;
        });
        if (cut && !heard[n].on && !again[n].on && heard[n].pitch == again[n].pitch
            && again[n].frame > heard[n].frame && again[n].frame <= heard[n].frame + rate / 4) {
            again[n].frame = heard[n].frame;
        }
    }
    check_alike(heard, again);
}

TEST_CASE("Recorded audio gives the same samples", "[engine][REC-7]")
{
    Sound sound;
    const bool stretched = GENERATE(true, false);
    CAPTURE(stretched);
    sound.project.set_clip_stretch(sound.source, stretched);
    if (stretched) {
        sound.project.set_clip_loop(sound.source, true, bar / 2, bar);
    }
    Engine engine;
    engine.transport().set_tempo(sound.project.tempo());
    engine.update(sound.project);
    OfflineRenderer renderer(engine, {.sample_rate = static_cast<double>(rate),
                                      .max_block_frames = 441,
                                      .output_channels = 2});
    engine.recorder().set_on(true);
    Recording recording;
    std::vector<float> heard;
    const auto run = [&](std::size_t frames) {
        const auto rendered = renderer.render(frames)[0];
        heard.insert(heard.end(), rendered.begin(), rendered.end());
        drain(engine, recording, sound.project);
    };
    REQUIRE(engine.launch_clip(sound.track, sound.source)); // starts the transport too
    run(static_cast<std::size_t>(3 * bar_frames / 2));
    sound.project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::half_note});
    engine.update(sound.project);
    REQUIRE(engine.nudge(sound.track, -1));
    run(static_cast<std::size_t>(bar_frames / 4));
    REQUIRE(engine.launch_clip(sound.track, sound.source)); // on the half bar
    run(static_cast<std::size_t>(bar_frames));
    engine.recorder().set_on(false);
    run(441);
    REQUIRE(recording.ended());

    Project after = sound.project;
    CHECK(recording.write(after, nothing_around, 0).tracks == std::vector{sound.track});
    const auto until = static_cast<std::size_t>(
        frame_of(engine.recorder().state().until, 0, sound.project.tempo()));
    std::swap(after, sound.project);
    std::vector<float> again = sound.render(until, 441);
    heard.resize(until);
    // The launch may begin a block after the transport is asked to play.
    const auto first = [](const std::vector<float>& sound_of) {
        return std::ranges::find_if(sound_of, [](float s) { return s != 0.0F; })
               - sound_of.begin();
    };
    heard.erase(heard.begin(), heard.begin() + first(heard));
    again.erase(again.begin(), again.begin() + first(again));
    const std::size_t both = std::min(heard.size(), again.size());
    CHECK(both > static_cast<std::size_t>(2 * bar_frames));
    // The new clips are faded in over the ones before them, as clips on the Timeline are not.
    std::size_t differ = 0;
    for (std::size_t n = 0; n < both; ++n) {
        differ += std::abs(heard[n] - again[n]) > 1.0e-5F ? 1U : 0U;
    }
    CHECK(differ < 3 * fade);
}

TEST_CASE("While recording the loop range does nothing, and a jump begins anew",
          "[engine][REC-8][REC-2]")
{
    Played rig;
    const ClipId phrase = rig.phrase(60);
    rig.project.set_loop_range({.start = 0, .end = bar});
    rig.project.set_loops(true);
    rig.engine.recorder().set_on(true);
    rig.play(0);
    REQUIRE(rig.engine.launch_clip(rig.track, phrase));
    rig.run(2 * bar_frames);
    CHECK(rig.engine.transport().state().tick >= 2 * bar - quarter);
    REQUIRE(rig.engine.transport().locate(8 * bar));
    rig.run(bar_frames);
    rig.engine.recorder().set_on(false);
    rig.run(441);
    const auto timeline = Played::timeline(rig.recorded());
    REQUIRE(timeline.size() == 2);
    CHECK(timeline[1].position == 8 * bar);
    // The clip plays on through the jump.
    CHECK(timeline[1].clip.midi()->start % bar == timeline[0].plays_for() % bar);
}

TEST_CASE("A clip that is changed while it is recorded goes on as it is then", "[engine][REC-2]")
{
    Played rig;
    const ClipId phrase = rig.phrase(60);
    rig.engine.recorder().set_on(true);
    rig.play(0);
    REQUIRE(rig.engine.launch_clip(rig.track, phrase));
    rig.run(3 * bar_frames / 2);
    rig.project.add_midi_note(phrase, {.pitch = 100, .start = 3 * quarter, .length = quarter,
                                       .velocity = 90});
    rig.engine.update(rig.project);
    rig.recording.follow(rig.project, rig.engine.recorder().state().until);
    rig.run(bar_frames);
    REQUIRE(rig.engine.transport().stop()); // on a note, which is not heard
    rig.run(441);
    const Project after = rig.recorded();
    const auto timeline = Played::timeline(after);
    REQUIRE(timeline.size() == 2);
    CHECK(timeline[0].clip.midi()->notes.size() == 4);
    CHECK(timeline[1].clip.midi()->notes.size() == 5);
    check_alike(rig.heard(), replayed(after, 256, 3 * bar_frames));
}

TEST_CASE("What is recorded up to now can be written while it goes on", "[engine][REC-6]")
{
    Played rig;
    const ClipId phrase = rig.phrase(60);
    rig.engine.recorder().set_on(true);
    rig.play(0);
    REQUIRE(rig.engine.launch_clip(rig.track, phrase));
    rig.run(3 * bar_frames);
    CHECK_FALSE(rig.recording.ended());
    const auto timeline = Played::timeline(rig.recorded(rig.engine.recorder().state().until));
    REQUIRE(timeline.size() == 1);
    CHECK(timeline[0].position + timeline[0].plays_for() == rig.engine.recorder().state().until);
}

TEST_CASE("A recording that is not kept up with ends, and what there is is good",
          "[engine][REC-9]")
{
    Played rig(64);
    const ClipId phrase = rig.phrase(60);
    for (int n = 0; n < 40; ++n) {
        const TrackId more = rig.project.add_midi_track("More");
        (void)rig.project.create_midi_clip(more, 0);
    }
    rig.engine.recorder().set_on(true);
    rig.play(0);
    REQUIRE(rig.engine.launch_clip(rig.track, phrase));
    const SceneId scene = rig.project.scenes().front().id;
    for (int n = 0; n < 400 && !rig.engine.recorder().state().overran; ++n) {
        REQUIRE(rig.engine.launch_scene(scene));
        rig.device.step(64); // and nobody takes what it tells
    }
    REQUIRE(rig.engine.recorder().state().overran);
    CHECK_FALSE(rig.engine.recorder().state().on);
    drain(rig.engine, rig.recording, rig.project);
    CHECK_FALSE(rig.recording.ended());
    const Tick until = rig.engine.recorder().state().until;
    CHECK(until > 0);
    rig.recording.end(until);
    const Project after = rig.recorded();
    for (const Track& track : after.tracks()) {
        for (const TimelineClip& clip : track.timeline) {
            CHECK(clip.position + clip.plays_for() <= until);
        }
    }
    // And another one can begin.
    rig.engine.recorder().set_on(true);
    CHECK_FALSE(rig.engine.recorder().state().overran);
}
