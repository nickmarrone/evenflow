// SPDX-License-Identifier: AGPL-3.0-or-later

// Launch modes (GRID-30 to 35): what pressing and releasing a Slot's own launch control
// does with its clip, on which sample.

#include "unity_level.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::set_midi_outputs;

namespace {

constexpr std::size_t beat = 24'000; // frames at 120 BPM
constexpr std::size_t burst = 400;   // frames of sound at a clip's start
constexpr LaunchQuantization every_beat{.grid = QuantizationGrid::quarter_note};

// An Audio Track with two clips, each a short burst and then a long silence, so that
// every start can be seen. The Project's quantization is a bar, the clips' own a beat.
struct Rig {
    explicit Rig(LaunchMode mode, LaunchQuantization own = every_beat, std::uint32_t block = 64)
        : format{.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2}
    {
        for (std::size_t scene = 0; scene < 2; ++scene) {
            std::vector<float> samples(400'000, 0.0f);
            std::fill_n(samples.begin(), burst, 0.5f);
            const auto file =
                sources.write("clip" + std::to_string(scene) + ".wav", float_wav_file(48000, {samples}));
            clips.push_back(project.import_audio_clip(track, scene, file).id);
            project.set_clip_launch_quantization(project.clip_at(track, scene), own);
        }
        project.set_clip_launch_mode(project.clip_at(track, 0), mode);
        engine.update(project);
        renderer.emplace(engine, format);
        REQUIRE(engine.transport().play());
    }
    void press(std::size_t scene = 0) { REQUIRE(engine.press_clip(track, clips[scene])); }
    void release(std::size_t scene = 0) { REQUIRE(engine.release_clip(track, clips[scene])); }
    void run_to(std::size_t frame)
    {
        REQUIRE(frame >= heard.size());
        const RenderedChannels more = renderer->render(frame - heard.size());
        heard.insert(heard.end(), more[0].begin(), more[0].end());
    }
    // The frames on which a clip started.
    [[nodiscard]] std::vector<std::size_t> starts() const
    {
        std::vector<std::size_t> found;
        for (std::size_t n = 0; n < heard.size(); ++n) {
            if (heard[n] == 0.5f && (n == 0 || heard[n - 1] == 0.0f)) {
                found.push_back(n);
            }
        }
        return found;
    }
    [[nodiscard]] std::optional<ClipId> playing() const { return engine.playback(track).clip; }
    [[nodiscard]] std::optional<ClipId> pending() const { return engine.playback(track).pending; }

    using Starts = std::vector<std::size_t>;

    AudioFormat format;
    TempFolder sources;
    TempFolder folder;
    Project project{folder.path(), 2};
    TrackId track = evenflow::test::add_unity_track(project, "Audio 1");
    std::vector<ClipId> clips;
    Engine engine;
    std::optional<OfflineRenderer> renderer;
    std::vector<float> heard;
};

} // namespace

TEST_CASE("A Trigger clip is launched by the press, and the release does nothing",
          "[engine][GRID-30][GRID-31]")
{
    Rig rig(LaunchMode::trigger);
    rig.run_to(1'000);
    rig.press();
    rig.run_to(2'000);
    rig.release();
    rig.run_to(3 * beat);
    CHECK(rig.starts() == Rig::Starts{beat});
    CHECK(rig.playing() == rig.clips[0]);
}

TEST_CASE("A Gate clip plays while it is held, and stops on its own next boundary",
          "[engine][GRID-32][RT-1]")
{
    Rig rig(LaunchMode::gate);
    rig.run_to(1'000);
    rig.press();
    rig.run_to(beat + 100);
    CHECK(rig.playing() == rig.clips[0]);
    rig.release();
    // Not before, and not only on the Project's next bar.
    rig.run_to(2 * beat - 64);
    CHECK(rig.playing() == rig.clips[0]);
    rig.run_to(2 * beat + 1'000);
    CHECK_FALSE(rig.playing().has_value());
    CHECK(rig.starts() == Rig::Starts{beat});
}

TEST_CASE("Releasing a Gate clip before it has started takes the launch back",
          "[engine][GRID-32]")
{
    Rig rig(LaunchMode::gate);
    rig.press(1); // a Trigger clip, which plays on
    rig.run_to(beat + 1'000);
    rig.press();
    rig.run_to(beat + 2'000);
    CHECK(rig.pending() == rig.clips[0]);
    rig.release();
    rig.run_to(3 * beat);
    CHECK_FALSE(rig.pending().has_value());
    CHECK(rig.starts() == Rig::Starts{0});
    CHECK(rig.playing() == rig.clips[1]);
}

TEST_CASE("A Gate clip never plays on with nothing held", "[engine][GRID-32]")
{
    // Released, pressed and released again, all before the boundary it would stop on.
    Rig rig(LaunchMode::gate);
    rig.press();
    rig.run_to(1'000);
    rig.release();
    rig.run_to(2'000);
    rig.press();
    rig.run_to(3'000);
    rig.release();
    rig.run_to(beat + 1'000);
    CHECK_FALSE(rig.playing().has_value());
    CHECK(rig.starts() == Rig::Starts{0});
}

TEST_CASE("A Gate clip without quantization starts and stops at once", "[engine][GRID-32]")
{
    Rig rig(LaunchMode::gate, LaunchQuantization::none());
    rig.run_to(1'000);
    rig.press();
    rig.run_to(1'100);
    CHECK(rig.playing() == rig.clips[0]);
    rig.release();
    rig.run_to(1'200);
    CHECK_FALSE(rig.playing().has_value());
}

TEST_CASE("A Toggle clip is launched and stopped in turn, whatever the releases",
          "[engine][GRID-33]")
{
    Rig rig(LaunchMode::toggle);
    rig.press();
    rig.release();
    rig.run_to(1'000);
    CHECK(rig.playing() == rig.clips[0]);
    rig.press();
    rig.release();
    rig.run_to(beat - 64);
    CHECK(rig.playing() == rig.clips[0]);
    rig.run_to(beat + 1'000);
    CHECK_FALSE(rig.playing().has_value());
    rig.press();
    rig.run_to(3 * beat);
    CHECK(rig.starts() == Rig::Starts{0, 2 * beat});
}

TEST_CASE("Pressing a Toggle clip again before its boundary takes back what waits",
          "[engine][GRID-33]")
{
    Rig rig(LaunchMode::toggle);
    rig.run_to(1'000);
    rig.press();
    rig.run_to(2'000);
    CHECK(rig.pending() == rig.clips[0]);
    rig.press(); // the launch
    rig.run_to(beat + 1'000);
    CHECK(rig.starts().empty());
    rig.press();
    rig.run_to(2 * beat + 1'000);
    REQUIRE(rig.playing() == rig.clips[0]);
    rig.press();
    rig.run_to(2 * beat + 2'000);
    rig.press(); // the stop
    rig.run_to(4 * beat);
    CHECK(rig.playing() == rig.clips[0]);
    CHECK(rig.starts() == Rig::Starts{2 * beat});
}

TEST_CASE("A Repeat clip starts again on every boundary while it is held, then plays on",
          "[engine][GRID-34][RT-1]")
{
    Rig rig(LaunchMode::repeat);
    rig.run_to(1'000);
    rig.press();
    rig.run_to(3 * beat + 1'000);
    CHECK(rig.starts() == Rig::Starts{beat, 2 * beat, 3 * beat});
    rig.release();
    rig.run_to(6 * beat);
    CHECK(rig.starts() == Rig::Starts{beat, 2 * beat, 3 * beat});
    CHECK(rig.playing() == rig.clips[0]);
    CHECK_FALSE(rig.pending().has_value());
    CHECK(rig.engine.playback(rig.track).progress > 0.1);
}

TEST_CASE("A Repeat clip released before its boundary is launched once", "[engine][GRID-34]")
{
    Rig rig(LaunchMode::repeat);
    rig.run_to(1'000);
    rig.press();
    rig.run_to(2'000);
    rig.release();
    rig.run_to(3 * beat);
    CHECK(rig.starts() == Rig::Starts{beat});
}

TEST_CASE("Without quantization a Repeat clip is a Trigger", "[engine][GRID-34]")
{
    Rig rig(LaunchMode::repeat, LaunchQuantization::none());
    rig.run_to(1'024);
    rig.press();
    rig.run_to(2 * beat);
    CHECK(rig.starts() == Rig::Starts{1'024});
}

TEST_CASE("The starts of a Repeat clip are exact, however many fall in a block",
          "[engine][GRID-34][TR-12]")
{
    // The shortest there is: 2000 frames.
    Rig rig(LaunchMode::repeat,
            {.grid = QuantizationGrid::thirty_second_note, .triplet = true},
            GENERATE(std::uint32_t{64}, std::uint32_t{4'096}, std::uint32_t{8'192}));
    rig.press();
    rig.run_to(3 * 8'192);
    Rig::Starts expected;
    for (std::size_t frame = 0; frame < 3 * 8'192; frame += 2'000) {
        expected.push_back(frame);
    }
    CHECK(rig.starts() == expected);
}

TEST_CASE("A MIDI clip repeats with its notes ended and begun on each boundary",
          "[engine][GRID-34][MID-11]")
{
    const auto block = static_cast<std::uint32_t>(GENERATE(64, 8'192));
    TempFolder folder;
    Project project{folder.path(), 1};
    const TrackId track = project.add_midi_track("Notes");
    project.set_track_midi_output(track, MidiOutputTarget{.port = "Synth", .channel = 1});
    const ClipId clip = project.create_midi_clip(track, 0).id;
    project.add_midi_note(project.clip_at(track, 0),
        {.pitch = 60, .start = 0, .length = ticks_per_quarter_note, .velocity = 100});
    project.set_clip_launch_quantization(project.clip_at(track, 0),
        LaunchQuantization{.grid = QuantizationGrid::thirty_second_note});
    project.set_clip_launch_mode(project.clip_at(track, 0), LaunchMode::repeat);
    Engine engine;
    set_midi_outputs(engine, {{"Synth"}});
    LoopbackDevice device(engine, {.sample_rate = 48000.0,
                                   .max_block_frames = block,
                                   .input_channels = 0,
                                   .output_channels = 2,
                                   .midi_output_ports = 1});
    engine.update(project);
    REQUIRE(engine.press_clip(track, clip));
    device.step(8'192);

    std::vector<std::uint64_t> ons;
    std::vector<std::uint64_t> offs;
    for (const auto& event : device.midi_events(0)) {
        (event.message.is_note_on() ? ons : offs).push_back(event.frame);
    }
    CHECK(ons == std::vector<std::uint64_t>{0, 3'000, 6'000});
    CHECK(offs == std::vector<std::uint64_t>{3'000, 6'000});
    device.stop();
}

TEST_CASE("A launch from a Scene is a Trigger, whatever the clip's mode", "[engine][GRID-35]")
{
    Rig rig(GENERATE(LaunchMode::gate, LaunchMode::toggle, LaunchMode::repeat));
    const SceneId scene = rig.project.scenes()[0].id;
    REQUIRE(rig.engine.launch_scene(scene));
    rig.run_to(1'000);
    REQUIRE(rig.engine.launch_scene(scene));
    rig.run_to(7 * beat);
    // Again on the Project's bar, and not stopped or repeated.
    CHECK(rig.starts() == Rig::Starts{0, 4 * beat});
    CHECK(rig.playing() == rig.clips[0]);
}

TEST_CASE("A Scene or a stop takes over from a control that is held",
          "[engine][GRID-32][GRID-34][GRID-5]")
{
    Rig rig(GENERATE(LaunchMode::gate, LaunchMode::repeat));
    rig.press();
    rig.run_to(1'000);
    REQUIRE(rig.engine.launch_scene(rig.project.scenes()[1].id));
    rig.run_to(2'000);
    rig.release();
    rig.run_to(5 * beat);
    CHECK(rig.starts() == Rig::Starts{0, 4 * beat});
    CHECK(rig.playing() == rig.clips[1]);

    REQUIRE(rig.engine.stop_track(rig.track));
    rig.run_to(9 * beat);
    CHECK_FALSE(rig.playing().has_value());
}

TEST_CASE("A held clip goes on through an edit, and ends with the transport",
          "[engine][GRID-34][RT-2][TR-2]")
{
    Rig rig(LaunchMode::repeat);
    rig.press();
    rig.run_to(beat + 1'000);
    rig.project.rename_track(rig.track, "Other");
    rig.engine.update(rig.project);
    rig.run_to(2 * beat + 1'000);
    CHECK(rig.starts() == Rig::Starts{0, beat, 2 * beat});
    REQUIRE(rig.engine.transport().stop());
    rig.run_to(4 * beat);
    CHECK_FALSE(rig.playing().has_value());
    CHECK_FALSE(rig.pending().has_value());
    REQUIRE(rig.engine.transport().play());
    rig.run_to(6 * beat);
    CHECK(rig.starts().size() == 3);
}

TEST_CASE("A Slot without its stop mark lets its track play through a Scene launch",
          "[engine][GRID-40][GRID-10]")
{
    Rig rig(LaunchMode::trigger);
    rig.project.remove_clip(rig.track, 1);
    const TrackId other = evenflow::test::add_unity_track(rig.project, "Audio 2");
    rig.project.set_launch_quantization(LaunchQuantization::none());
    const bool marked = GENERATE(true, false);
    CAPTURE(marked);
    rig.project.set_stop_mark(rig.track, 1, marked);
    rig.engine.update(rig.project);
    rig.press();
    rig.run_to(1'000);
    REQUIRE(rig.engine.launch_scene(rig.project.scenes()[1].id));
    rig.run_to(3'000);
    CHECK(rig.playing().has_value() != marked);
    // The track's own stop still stops it, as clicking a mark does.
    REQUIRE(rig.engine.stop_track(rig.track));
    rig.run_to(5'000);
    CHECK_FALSE(rig.playing().has_value());
    CHECK_FALSE(rig.engine.playback(other).clip.has_value());
}

TEST_CASE("A cancelled launch or stop leaves what plays untouched", "[engine][GRID-41]")
{
    Rig rig(LaunchMode::trigger);
    const SceneId second = rig.project.scenes()[1].id;
    rig.press();
    rig.run_to(beat);
    // Each way of launching, and of taking it back.
    const auto cancel = GENERATE(0, 1, 2);
    CAPTURE(cancel);
    REQUIRE(rig.engine.launch_scene(second));
    rig.run_to(beat + 1'000);
    REQUIRE(rig.pending() == rig.clips[1]);
    // Another Scene's is not taken back.
    REQUIRE(rig.engine.cancel_scene_launch(rig.project.scenes()[0].id));
    rig.run_to(beat + 2'000);
    REQUIRE(rig.pending() == rig.clips[1]);
    REQUIRE((cancel == 0   ? rig.engine.cancel_launches()
             : cancel == 1 ? rig.engine.cancel_launch(rig.track)
                           : rig.engine.cancel_scene_launch(second)));
    rig.run_to(beat + 3'000);
    CHECK_FALSE(rig.pending().has_value());
    rig.run_to(5 * beat);
    CHECK(rig.playing() == rig.clips[0]);
    CHECK(rig.starts() == Rig::Starts{0});

    REQUIRE(rig.engine.stop_track(rig.track));
    rig.run_to(5 * beat + 1'000);
    REQUIRE(rig.engine.cancel_launches());
    rig.run_to(9 * beat);
    CHECK(rig.playing() == rig.clips[0]);
}

TEST_CASE("Stop all stops every track on the global boundary, and the transport runs on",
          "[engine][GRID-42]")
{
    Rig rig(LaunchMode::trigger);
    const TrackId notes = rig.project.add_midi_track("Notes");
    const ClipId clip = rig.project.create_midi_clip(notes, 0).id;
    rig.engine.update(rig.project);
    rig.press();
    REQUIRE(rig.engine.launch_clip(notes, clip));
    rig.run_to(beat);
    REQUIRE(rig.engine.playback(notes).clip == clip);
    REQUIRE(rig.engine.stop_all());
    rig.run_to(4 * beat - 64);
    CHECK(rig.playing() == rig.clips[0]);
    CHECK(rig.engine.playback(notes).clip == clip);
    rig.run_to(4 * beat + 1'000);
    CHECK_FALSE(rig.playing().has_value());
    CHECK_FALSE(rig.engine.playback(notes).clip.has_value());
    CHECK(rig.engine.transport().state().playing);
}
