// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"
#include "../support/device.hpp"

#include <evenflow/app/timeline_model.hpp>

#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::copy_to_timeline;
using evenflow::test::set_timeline_length;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;

struct Rig {
    TempFolder sources;
    TempFolder folder;
    std::shared_ptr<BackgroundWorker> worker = std::make_shared<BackgroundWorker>();
    Project project{folder.path(), 4, {.cache = nullptr, .worker = worker}};
    Engine engine;
    TrackId notes = project.add_midi_track("Keys");
    TrackId audio = project.add_audio_track("Breaks");
    ProjectEditor editor{project, engine};
    GridModel grid{editor, engine};
    TimelineModel timeline{editor, engine, grid};
    OfflineRenderer renderer{engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};

    Rig() { project.set_launch_quantization(LaunchQuantization::none()); }

    ClipId phrase(const std::vector<MidiNote>& clip_notes, Tick length)
    {
        const ClipId clip = project.create_midi_clip(notes, 0).id;
        project.set_midi_clip_length(clip, length);
        for (const MidiNote& one : clip_notes) {
            project.add_midi_note(clip, one);
        }
        return clip;
    }
    void hand_over() { engine.update(project); }
    void run(std::size_t frames) { (void)renderer.render(frames); }
};

MidiNote note(std::uint8_t pitch, Tick start, Tick length)
{
    return {.pitch = pitch, .start = start, .length = length, .velocity = 100};
}

} // namespace

TEST_CASE("The Timeline shows the clips that are in sight, and what they are", "[app][UI-122]")
{
    Rig rig;
    const ClipId phrase = rig.phrase({note(60, 0, quarter)}, bar);
    const ClipId first = copy_to_timeline(rig.project, phrase, rig.notes, 2 * bar);
    set_timeline_length(rig.project, first, 3 * bar);
    const ClipId second = copy_to_timeline(rig.project, phrase, rig.notes, 8 * bar);
    rig.project.set_clip_active(second, false);
    rig.hand_over();
    rig.run(480);
    const std::size_t row = *rig.grid.track_position(rig.notes);
    CHECK(rig.timeline.rows().size() == 2);

    auto clips = rig.timeline.clips(row, 0, 20 * bar);
    REQUIRE(clips.size() == 2);
    CHECK(clips[0].id == first);
    CHECK(clips[0].midi);
    CHECK(clips[0].start == 2 * bar);
    CHECK(clips[0].end == 5 * bar);
    CHECK(clips[0].comes_round == std::vector<Tick>{3 * bar, 4 * bar});
    CHECK(clips[0].active);
    CHECK_FALSE(clips[0].plays);
    CHECK_FALSE(clips[1].active);
    CHECK(rig.timeline.end() == 9 * bar);

    // Only what is in sight, one that began before it too.
    clips = rig.timeline.clips(row, 3 * bar + 1, 8 * bar);
    REQUIRE(clips.size() == 1);
    CHECK(clips[0].comes_round == std::vector<Tick>{4 * bar});
    CHECK(rig.timeline.clips(row, 5 * bar, 8 * bar).empty());
    CHECK(rig.timeline.clips(99, 0, bar).empty());

    // Under the position it plays, and with the Grid it does not.
    rig.timeline.locate(3 * bar);
    REQUIRE(rig.engine.transport().play());
    rig.run(4'800);
    CHECK(rig.timeline.now().playing);
    CHECK(rig.timeline.now().position > 3 * bar);
    CHECK(rig.timeline.clips(row, 0, 20 * bar)[0].plays);
    REQUIRE(rig.engine.stop_track(rig.notes));
    rig.run(4'800);
    CHECK_FALSE(rig.timeline.clips(row, 0, 20 * bar)[0].plays);
    CHECK(rig.timeline.clips(row, 0, 20 * bar)[0].with_grid);
}

TEST_CASE("Each press of a key moves the position on, however quickly they come",
          "[app][UI-139]")
{
    Rig rig;
    rig.hand_over();
    rig.run(480);
    // Three before the engine has a turn.
    rig.timeline.step_position(bar, bar);
    rig.timeline.step_position(bar, bar);
    rig.timeline.step_position(bar, bar);
    rig.run(480);
    CHECK(rig.timeline.now().position == 3 * bar);
    rig.timeline.step_position(-bar, bar);
    rig.run(480);
    CHECK(rig.timeline.now().position == 2 * bar);

    // From between two lines to the one beside it.
    rig.timeline.locate(2 * bar + quarter);
    rig.timeline.step_position(-bar, bar);
    rig.run(480);
    CHECK(rig.timeline.now().position == 2 * bar);
    rig.timeline.step_position(-5 * bar, bar);
    rig.run(480);
    CHECK(rig.timeline.now().position == 0);
}

TEST_CASE("A clip on the Timeline shows its notes, round its loop too", "[app][UI-122]")
{
    Rig rig;
    const ClipId phrase =
        rig.phrase({note(60, 0, quarter), note(72, 2 * quarter, 8 * quarter)}, bar);
    const ClipId clip = copy_to_timeline(rig.project, phrase, rig.notes, bar);
    set_timeline_length(rig.project, clip, 2 * bar + quarter);
    using Mark = TimelineModel::NoteMark;
    CHECK(rig.timeline.notes(clip, 0, 20 * bar)
          == std::vector<Mark>{{bar, bar + quarter, 0.0},
                               {bar + 2 * quarter, 2 * bar, 1.0},
                               {2 * bar, 2 * bar + quarter, 0.0},
                               {2 * bar + 2 * quarter, 3 * bar, 1.0},
                               {3 * bar, 3 * bar + quarter, 0.0}});
    CHECK(rig.timeline.notes(clip, 2 * bar + quarter, 3 * bar)
          == std::vector<Mark>{{2 * bar + 2 * quarter, 3 * bar, 1.0}});
    CHECK(rig.timeline.notes(clip, 4 * bar, 5 * bar).empty());
}

TEST_CASE("A clip on the Timeline shows its waveform where it plays", "[app][UI-122]")
{
    Rig rig;
    // Two seconds, a bar at 120 BPM: silent, then loud.
    std::vector<float> samples(96'000, 0.0F);
    std::ranges::fill(samples.begin() + 48'000, samples.end(), 0.5F);
    const auto file = rig.sources.write("half.wav", float_wav_file(48'000, {samples}));
    const std::size_t row = *rig.grid.track_position(rig.audio);
    REQUIRE(rig.grid.import_file(row, 0, file).empty());
    const ClipId source = rig.project.tracks()[row].slots[0].clip->id;
    const ClipId clip = copy_to_timeline(rig.project, source, rig.audio, bar);
    while (!rig.timeline.sound_complete(clip)) {
        std::this_thread::yield();
    }
    const auto peaks = rig.timeline.sound(clip, static_cast<double>(bar), quarter / 2.0, 8);
    REQUIRE(peaks.size() == 8);
    CHECK(peaks[1].max == 0.0F);
    CHECK(peaks[2].max == 0.0F);
    CHECK(peaks[5].max == 0.5F);
    CHECK(peaks[7].max == 0.5F);
    // Nothing is there before its start.
    CHECK(rig.timeline.sound(clip, 0.0, quarter / 2.0, 6)[5].max == 0.0F);

    rig.project.reverse_clip(clip); // loud, then silent (TED-10)
    const auto turned = rig.timeline.sound(clip, static_cast<double>(bar), quarter / 2.0, 8);
    CHECK(turned[0].max == 0.5F);
    CHECK(turned[2].max == 0.5F);
    CHECK(turned[5].max == 0.0F);
    CHECK(turned[7].max == 0.0F);
}

TEST_CASE("The loop range is set in steps to undo, its switch is not one", "[app][TR-18][UI-124]")
{
    Rig rig;
    const std::size_t steps = rig.editor.history().size();
    CHECK(rig.timeline.set_loop_range({.start = 2 * bar, .end = 4 * bar}).empty());
    CHECK(rig.timeline.loop_range() == LoopRange{.start = 2 * bar, .end = 4 * bar});
    CHECK(rig.editor.history().size() == steps + 1);
    CHECK(rig.timeline.set_loop_range({.start = -bar, .end = -bar}).empty());
    CHECK(rig.timeline.loop_range() == LoopRange{.start = 0, .end = LoopRange::least});
    REQUIRE(rig.editor.undo());
    CHECK(rig.timeline.loop_range() == LoopRange{.start = 2 * bar, .end = 4 * bar});

    const std::size_t before = rig.editor.history().size();
    rig.timeline.set_loops(true);
    CHECK(rig.timeline.loops());
    CHECK(rig.editor.history().size() == before);
    // The engine has it: the transport goes round.
    rig.timeline.locate(4 * bar - quarter);
    REQUIRE(rig.engine.transport().play());
    rig.run(48'000);
    CHECK(rig.timeline.now().position < 3 * bar);
}

TEST_CASE("Under Lock the loop range stays, and its switch and locating work",
          "[app][UI-110][UI-124]")
{
    Rig rig;
    EditLock lock;
    ProjectEditor editor(rig.project, rig.engine, {}, &lock);
    GridModel grid(editor, rig.engine);
    TimelineModel timeline(editor, rig.engine, grid);
    lock.set(true);
    const LoopRange before = timeline.loop_range();
    CHECK(timeline.set_loop_range({.start = bar, .end = 2 * bar}) == EditLock::message);
    CHECK(timeline.loop_range() == before);
    timeline.set_loops(true);
    CHECK(timeline.loops());
    timeline.locate(7 * bar);
    rig.run(480);
    CHECK(timeline.now().position == 7 * bar);
}

TEST_CASE("A track that plays CV shows its voltages", "[app][UI-121]")
{
    Rig rig;
    const std::vector<CvOutput> outputs{{"Pitch out", 2, 5.0}, {"Gate out", 3, 10.0}};
    set_cv_outputs(rig.engine, outputs);
    const std::size_t row = *rig.grid.track_position(rig.notes);
    CHECK(rig.timeline.voltages(row, outputs).empty());
    PitchGateDevice device;
    device.voices.front().pitch = "Pitch out";
    device.voices.front().gate = "Gone";
    (void)rig.project.add_device(rig.notes, device);
    rig.hand_over();
    rig.run(480);
    const auto shown = rig.timeline.voltages(row, outputs);
    REQUIRE(shown.size() == 2);
    CHECK(shown[0].name == "pitch");
    CHECK(shown[1] == TimelineModel::Voltage{"gate", std::nullopt});
    CHECK(rig.timeline.voltages(*rig.grid.track_position(rig.audio), outputs).empty());
}

TEST_CASE("Looking at the Timeline changes no sample of the sound", "[app][UI-120][UI-125]")
{
    const auto played = [](bool looked_at) {
        Rig rig;
        std::vector<float> tone(96'000);
        for (std::size_t n = 0; n < tone.size(); ++n) {
            tone[n] = 0.5F * std::sin(static_cast<float>(n) * 0.05F);
        }
        const auto wav = rig.sources.path() / "tone.wav";
        evenflow::test::write_file(wav, float_wav_file(48'000, {tone}));
        const ClipId clip = rig.project.import_audio_clip(rig.audio, 0, wav).id;
        (void)copy_to_timeline(rig.project, clip, rig.audio, 0);
        (void)copy_to_timeline(rig.project, clip, rig.audio, 5 * quarter);
        rig.hand_over();
        REQUIRE(rig.engine.transport().play());
        std::vector<float> heard;
        const std::size_t row = *rig.grid.track_position(rig.audio);
        for (int block = 0; block < 400; ++block) {
            if (looked_at) {
                // As the view does when it is scrolled and zoomed.
                const Tick from = block * quarter / 16;
                for (const auto& seen : rig.timeline.clips(row, from, from + (block % 9 + 1) * bar)) {
                    (void)rig.timeline.sound(seen.id, static_cast<double>(from), 40.0, 300);
                }
                (void)rig.timeline.rows();
                (void)rig.timeline.now();
                (void)rig.timeline.end();
            }
            const auto output = rig.renderer.render(480);
            heard.insert(heard.end(), output[0].begin(), output[0].end());
        }
        return heard;
    };
    const std::vector<float> alone = played(false);
    CHECK(*std::ranges::max_element(alone) > 0.1F);
    CHECK(played(true) == alone);
}

TEST_CASE("Clips and the position are shown by the tempos and bars of their place",
          "[app][UI-122][TMP-4][TMP-8]")
{
    Rig rig;
    const auto file = rig.sources.write(
        "second.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(48'000, 0.5F)}));
    const ClipId clip = rig.project.import_audio_clip(rig.audio, 0, file).id;
    rig.project.set_clip_stretch(clip, false);
    copy_to_timeline(rig.project, clip, rig.audio, 0);
    copy_to_timeline(rig.project, clip, rig.audio, 4 * bar);
    // 120 BPM, and 240 from the fifth bar on, which are bars of 3/4.
    rig.project.set_tempo_changes({{.tick = 0, .tempo = Tempo::from_bpm(120.0)},
                                   {.tick = 4 * bar, .tempo = Tempo::from_bpm(240.0)}});
    rig.project.set_signature_changes(
        {{}, {.tick = 4 * bar, .signature = {.numerator = 3, .denominator = 4}}});
    rig.hand_over();
    rig.run(480);
    const auto clips = rig.timeline.clips(*rig.grid.track_position(rig.audio), 0, 20 * bar);
    REQUIRE(clips.size() == 2);
    CHECK(std::abs(clips[0].end - 2 * quarter) <= 2);
    CHECK(std::abs(clips[1].end - (4 * bar + 4 * quarter)) <= 2);
    CHECK(rig.timeline.now().signature == TimeSignature{});
    rig.timeline.locate(5 * bar);
    rig.run(480);
    CHECK(rig.timeline.now().signature == TimeSignature{.numerator = 3, .denominator = 4});
    CHECK(rig.timeline.now().song == rig.project.tempo_map());
}
