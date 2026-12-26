// SPDX-License-Identifier: AGPL-3.0-or-later

// A CLAP instrument in a MIDI Track's Instrument position, run by the engine in
// the shared Sandbox (ADR 0005, PLG-4, PLG-24): the track's notes reach it on
// their frames with note ids, every note that reaches it also ends, and its
// sound is the track's. The recorder instrument records what it gets in the
// Sandbox process (TEST-5).

#include "../engine/midi_bytes.hpp"
#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"
#include "../support/samples.hpp"
#include "playback_support.hpp"
#include "process_support.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "common/plugin_spec.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <numbers>
#include <ostream>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::MidiTrackBytes;
using evenflow::test::TempFolder;
using evenflow::test::found_plugin;
using evenflow::test::kill_process;
using evenflow::test::midi_file_bytes;
using evenflow::test::problems_of;
using evenflow::test::recorder_effect;
using evenflow::test::silent;
using evenflow::test::set_midi_inputs;
using evenflow::test::set_midi_outputs;
using namespace std::chrono_literals;

namespace {

constexpr std::int64_t sample_rate = 48000;
constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter; // 4/4

// The first frame, counted from tick 0 with the transport running from there
// at a steady tempo, whose position is at or after tick t (TR-6): a frame is
// h * 80 640 / (6 000 * r) ticks at h hundredths of a BPM and rate r.
std::uint64_t frame_of(Tick t, std::int32_t hundredths_of_bpm = 24'000)
{
    const std::int64_t numerator = t * 6'000 * sample_rate;
    const std::int64_t denominator = std::int64_t{hundredths_of_bpm} * ticks_per_quarter_note;
    return static_cast<std::uint64_t>((numerator + denominator - 1) / denominator);
}

MidiNote note(int pitch, Tick start, Tick length, int velocity = 100)
{
    return MidiNote{.pitch = static_cast<std::uint8_t>(pitch),
                    .start = start,
                    .length = length,
                    .velocity = static_cast<std::uint8_t>(velocity)};
}

PluginInfo recorder(tp::Format format = tp::Format::clap)
{
    return found_plugin(tp::Kind::recorder_instrument, format);
}
PluginInfo other_instrument() { return found_plugin(tp::Kind::crash); }
// Hosting with the test plugins installed, waiting `wait` at most per block.
PluginHosting hosting(std::chrono::nanoseconds wait = 10s)
{
    return PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                         .plugins = {recorder(), other_instrument(), recorder_effect(),
                                     recorder(tp::Format::vst3)},
                         .wait = wait,
                         .loading = PluginLoading::blocking};
}

// A note event a plugin received, placed in device frames.
struct Heard {
    std::uint64_t frame = 0;
    bool on = false;
    std::int64_t key = 0;
    std::int64_t velocity = 0; // 0 for an off
    std::int64_t id = -1;
    std::int64_t channel = 0; // from 0, as plugins count them
};

// The same without the id, to compare.
struct Ev {
    std::uint64_t frame = 0;
    bool on = false;
    std::int64_t key = 0;
    std::int64_t velocity = 0;
    friend auto operator<=>(const Ev&, const Ev&) = default;
};

std::ostream& operator<<(std::ostream& out, const Ev& ev)
{
    return out << "{frame " << ev.frame << (ev.on ? " on " : " off ") << ev.key << " vel "
               << ev.velocity << "}";
}

Ev on(std::uint64_t frame, int key, int velocity = 100) { return Ev{frame, true, key, velocity}; }
Ev off(std::uint64_t frame, int key) { return Ev{frame, false, key, 0}; }

// A Project with one MIDI Track playing the recorder instrument at 240 BPM,
// launches at once, and an engine run block by block, with blocks of the given
// sizes in turn.
struct Rig {
    tp::ScopedLog log; // before the Sandbox starts
    TempFolder folder;
    Project project{folder.path(), 4};
    TrackId track = project.add_midi_track("Notes");
    Engine engine;
    std::vector<std::uint32_t> sizes;
    std::size_t next_size = 0;
    std::uint32_t largest = 0;
    std::uint64_t frames_run = 0;
    // The device frame each call of a plugin's process starts on.
    std::vector<std::uint64_t> call_starts;
    std::vector<std::vector<float>> storage;
    std::vector<float*> outputs;
    MidiBuffer port;
    MidiBuffer keys; // comes in with the next block
    // What the engine played since the Rig was made.
    std::vector<float> left;
    std::vector<float> right;
    // Tracks share the Instrument, each on a channel of its own (TRK-26).
    bool shared = false;

    explicit Rig(std::vector<std::uint32_t> block_sizes = {64}, std::int32_t hundredths = 24'000,
                 tp::Format format = tp::Format::clap)
        : sizes(std::move(block_sizes)), largest(*std::ranges::max_element(sizes)),
          storage(2, std::vector<float>(largest))
    {
        for (auto& channel : storage) {
            outputs.push_back(channel.data());
        }
        project.set_launch_quantization(LaunchQuantization::none());
        (void)project.set_instrument(track, recorder(format));
        set_midi_outputs(engine, {{"Synth"}});
        set_midi_inputs(engine, {{.name = "Keys"}});
        engine.plugins().set_hosting(hosting());
        engine.transport().set_tempo(Tempo::from_hundredths_of_bpm(hundredths));
        engine.prepare(AudioFormat{.sample_rate = static_cast<double>(sample_rate),
                                   .max_block_frames = largest,
                                   .output_channels = 2,
                                   .midi_output_ports = 1,
                                   .midi_input_ports = 1});
    }
    ~Rig() { engine.release(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void update() { engine.update(project); }

    ClipId clip(std::size_t scene, const std::vector<MidiNote>& notes)
    {
        const ClipId id = project.create_midi_clip(track, scene).id;
        for (const MidiNote& n : notes) {
            project.add_midi_note(project.clip_at(track, scene), n);
        }
        return id;
    }

    void run_block(std::uint32_t frames)
    {
        // A block longer than a Sandbox takes goes to it in parts.
        const std::uint32_t part = std::min(largest, Sandbox::max_block_frames);
        for (std::uint32_t done = 0; done < frames; done += part) {
            call_starts.push_back(frames_run + done);
        }
        MidiBuffer* ports[] = {&port};
        const MidiBuffer* const inputs[] = {&keys};
        engine.process(AudioBlock{.inputs = {},
                                  .outputs = outputs,
                                  .frames = frames,
                                  .midi_outputs = ports,
                                  .midi_inputs = inputs});
        keys.clear();
        left.insert(left.end(), storage[0].begin(), storage[0].begin() + frames);
        right.insert(right.end(), storage[1].begin(), storage[1].begin() + frames);
        frames_run += frames;
    }
    // Runs up to device frame `frame`.
    void run_to(std::uint64_t frame)
    {
        while (frames_run < frame) {
            const std::uint32_t size = sizes[next_size++ % sizes.size()];
            run_block(static_cast<std::uint32_t>(
                std::min<std::uint64_t>(size, frame - frames_run)));
        }
    }
    void run(std::uint64_t frames) { run_to(frames_run + frames); }

    [[nodiscard]] std::vector<tp::LoggedEvent> logged() const
    {
        return tp::read_recorder_log(log.path());
    }
    // The notes the recorder instrument received, in order.
    [[nodiscard]] std::vector<Heard> heard(tp::Kind kind = tp::Kind::recorder_instrument) const
    {
        std::vector<Heard> result;
        for (const tp::LoggedEvent& event : logged()) {
            if ((event.kind != "note_on" && event.kind != "note_off")
                || event.text("plugin") != tp::spec_for(kind).clap_id) {
                continue;
            }
            const bool is_on = event.kind == "note_on";
            CHECK(event.integer("port") == 0);
            CHECK((shared || event.integer("channel") == 0));
            CHECK(event.integer("offset") < event.integer("frames"));
            const double velocity = event.real("velocity");
            CHECK(velocity >= 0.0);
            CHECK(velocity <= 1.0);
            result.push_back(Heard{
                .frame = call_starts.at(static_cast<std::size_t>(event.integer("block")))
                         + static_cast<std::uint64_t>(event.integer("offset")),
                .on = is_on,
                .key = event.integer("key"),
                .velocity = is_on ? std::llround(velocity * 127.0) : 0,
                .id = event.integer("note_id"),
                .channel = event.integer("channel")});
        }
        return result;
    }
};

std::vector<Ev> without_ids(const std::vector<Heard>& heard)
{
    std::vector<Ev> events;
    for (const Heard& h : heard) {
        events.push_back(Ev{h.frame, h.on, h.key, h.velocity});
    }
    return events;
}

// Checks that every on has an id of its own, that every off carries the id of
// the note of its pitch that sounds, and that no pitch starts twice without
// ending. Returns the pitches left sounding.
std::set<std::int64_t> check_note_ids(const std::vector<Heard>& heard)
{
    std::set<std::int64_t> used;
    std::map<std::int64_t, std::int64_t> sounding; // pitch to id
    for (const Heard& h : heard) {
        CAPTURE(h.frame, h.on, h.key, h.id);
        if (h.on) {
            CHECK(h.id >= 0);
            CHECK(used.insert(h.id).second);
            CHECK(sounding.emplace(h.key, h.id).second);
        } else {
            const auto found = sounding.find(h.key);
            REQUIRE(found != sounding.end());
            CHECK(found->second == h.id);
            sounding.erase(found);
        }
    }
    std::set<std::int64_t> left;
    for (const auto& [key, id] : sounding) {
        left.insert(key);
    }
    return left;
}

// The recorder instrument's sound `n` frames into a note: a sine.
double sine(int key, int velocity, std::uint64_t n)
{
    const double frequency = 440.0 * std::pow(2.0, (key - 69) / 12.0);
    return 0.1 * (velocity / 127.0)
           * std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(n)
                      / static_cast<double>(sample_rate));
}

std::int64_t sandbox_process(const Rig& rig)
{
    const auto opened = tp::events_of_kind(rig.logged(), "open");
    REQUIRE_FALSE(opened.empty());
    return opened.back().integer("pid");
}

} // namespace

TEST_CASE("An instrument on a MIDI Track receives every note at its sample offset",
          "[engine][PLG-24][PLG-4][TR-6][MID-11][RT-1][test_plugins][TEST-5]")
{
    // Blocks of one size, longer than a Sandbox takes at a time, and changing.
    const auto sizes = GENERATE(std::vector<std::uint32_t>{64}, std::vector<std::uint32_t>{512},
                                std::vector<std::uint32_t>{37}, std::vector<std::uint32_t>{4096},
                                std::vector<std::uint32_t>{10'000},
                                std::vector<std::uint32_t>{1, 480, 37, 1024, 100, 7, 512});
    const std::int32_t hundredths = GENERATE(24'000, 27'337);
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const bool vst3 = format == tp::Format::vst3;
    CAPTURE(sizes, hundredths, vst3);
    Rig rig(sizes, hundredths, format);

    // A bar that loops: a chord from the first frame, triplets that follow
    // each other without a gap, a note that starts where another of its pitch
    // ends, and one that runs into the loop point.
    const Tick third = quarter / 3;
    const std::vector<MidiNote> notes = {
        note(60, 0, quarter, 100),
        note(64, 0, quarter / 2, 1),
        note(67, 0, 2 * quarter, 127),
        note(72, quarter, third, 90),
        note(74, quarter + third, third, 80),
        note(76, quarter + 2 * third, third, 70),
        note(60, quarter, quarter, 64),
        note(48, 3 * quarter + 1, 2 * quarter, 55),
    };
    const ClipId clip = rig.clip(0, notes);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    const Tick end = 2 * bar + quarter / 2;
    rig.run_to(frame_of(end, hundredths) + 1);

    std::vector<Ev> expected;
    for (Tick pass = 0; pass < 3; ++pass) {
        for (const MidiNote& n : notes) {
            const Tick start = pass * bar + n.start;
            const Tick stop = pass * bar + std::min(n.end(), bar);
            if (start <= end) {
                expected.push_back(on(frame_of(start, hundredths), n.pitch, n.velocity));
            }
            if (stop <= end) {
                expected.push_back(off(frame_of(stop, hundredths), n.pitch));
            }
        }
    }
    const auto heard = rig.heard();
    // In order of time as received, offs before ons on one frame, and the ids
    // in order; then the same notes, whatever the order within a frame.
    CHECK(std::ranges::is_sorted(heard, {}, [](const Heard& h) {
        return std::pair{h.frame, h.on};
    }));
    CHECK(check_note_ids(heard) == std::set<std::int64_t>{60, 67});
    auto got = without_ids(heard);
    std::ranges::sort(got);
    std::ranges::sort(expected);
    CHECK(got == expected);

    // It ran in the Sandbox, once, and nothing was reported.
    const auto opened = tp::events_of_kind(rig.logged(), "open");
    REQUIRE(opened.size() == 1);
    CHECK(opened[0].text("format") == (vst3 ? "vst3" : "clap"));
    CHECK(opened[0].integer("pid") != ipc::current_process_id());
    CHECK(problems_of(rig.engine).empty());
}

TEST_CASE("Clear sound ends an instrument's held note, and the clip's next one is heard",
          "[engine][SIG-6][test_plugins][TEST-5]")
{
    Rig rig; // 240 BPM: 12 000 frames to the quarter note
    const ClipId clip = rig.clip(0, {{.pitch = 60, .start = 0, .length = 80'640},
                                     {.pitch = 64, .start = 2 * 80'640, .length = 80'640}});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(6'400);
    REQUIRE_FALSE(silent(rig.left, 3'200, 6'400));
    REQUIRE(rig.engine.clear_sound(rig.track));
    rig.run(960); // 20 ms
    const std::uint64_t quiet = rig.frames_run;
    rig.run_to(23'000);
    CHECK(silent(rig.left, quiet, 23'000));
    rig.run_to(30'000);
    CHECK_FALSE(silent(rig.left, 25'000, 30'000));
    CHECK(rig.engine.playback(rig.track).clip == clip);
}

TEST_CASE("Stop all sound ends an instrument's held note, and it stays silent",
          "[engine][TR-14][test_plugins][TEST-5]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {{.pitch = 60, .start = 0, .length = 240'000, .velocity = 100}});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(6'400);
    REQUIRE_FALSE(silent(rig.left, 3'200, 6'400));
    rig.engine.stop_all_sound();
    rig.run(960); // 20 ms
    const std::uint64_t quiet = rig.frames_run;
    rig.run(48'000);
    REQUIRE(rig.engine.transport().play());
    rig.run(48'000);
    CHECK(silent(rig.left, quiet, rig.frames_run));
    CHECK(silent(rig.right, quiet, rig.frames_run));
    CHECK(check_note_ids(rig.heard()).empty());
}

TEST_CASE("A clip imported from a MIDI file plays an instrument, each note at its offset",
          "[engine][MID-2][PLG-24][PLG-4][test_plugins][TEST-5][acceptance][scenario-3]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const bool vst3 = format == tp::Format::vst3;
    CAPTURE(vst3);
    // 96 ticks to the quarter note: three triplets and a half note.
    MidiTrackBytes file_track;
    file_track.note_on(0, 0, 60, 100)
        .note_off(32, 0, 60)
        .note_on(0, 0, 62, 90)
        .note_off(32, 0, 62)
        .note_on(0, 0, 64, 80)
        .note_off(32, 0, 64)
        .note_on(0, 0, 67, 70)
        .note_off(192, 0, 67)
        .end();
    TempFolder sources;
    const auto file = sources.write("tune.mid", midi_file_bytes(0, 96, {file_track}));
    constexpr std::int32_t hundredths = 13'337;
    Rig rig({480}, hundredths, format);
    const ClipId clip = rig.project.import_midi_file(rig.track, 0, file).at(0);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run_to(frame_of(bar, hundredths) - 1);

    const Tick third = quarter / 3;
    const auto at = [](Tick tick) { return frame_of(tick, hundredths); };
    CHECK(without_ids(rig.heard())
          == std::vector<Ev>{on(at(0), 60, 100), off(at(third), 60), on(at(third), 62, 90),
                             off(at(2 * third), 62), on(at(2 * third), 64, 80),
                             off(at(quarter), 64), on(at(quarter), 67, 70),
                             off(at(3 * quarter), 67)});
}

TEST_CASE("An instrument that takes notes only as MIDI gets them so",
          "[engine][PLG-24][test_plugins][TEST-5]")
{
    struct MidiNotes {
        MidiNotes() { tp::set_environment("EVENFLOW_TEST_PLUGIN_NOTES", "midi"); }
        ~MidiNotes() { tp::clear_environment("EVENFLOW_TEST_PLUGIN_NOTES"); }
        MidiNotes(const MidiNotes&) = delete;
        MidiNotes& operator=(const MidiNotes&) = delete;
    } const midi_notes;
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 100, quarter, 1), note(64, quarter, quarter, 127)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run_to(frame_of(quarter + 100) + 1);

    CHECK(rig.heard().empty());
    const auto messages = tp::events_of_kind(rig.logged(), "midi");
    const struct {
        Tick tick;
        std::int64_t status, pitch, velocity;
    } expected[] = {{100, 0x90, 60, 1}, {quarter, 0x90, 64, 127}, {quarter + 100, 0x80, 60, 64}};
    REQUIRE(messages.size() == std::size(expected));
    for (std::size_t n = 0; n < messages.size(); ++n) {
        CAPTURE(n);
        CHECK(static_cast<std::uint64_t>(messages[n].integer("block") * 64
                                         + messages[n].integer("offset"))
              == frame_of(expected[n].tick));
        CHECK(messages[n].integer("port") == 0);
        CHECK(messages[n].integer("status") == expected[n].status);
        CHECK(messages[n].integer("data1") == expected[n].pitch);
        CHECK(messages[n].integer("data2") == expected[n].velocity);
    }
}

TEST_CASE("An Instrument's sound is its track's, through the strip and the meter",
          "[engine][PLG-24][TRK-1][MIX-1][MIX-2][MIX-3][MIX-5][test_plugins][TEST-5]")
{
    Rig rig({128});
    rig.project.set_track_pan(rig.track, -1.0);
    rig.project.set_track_volume(rig.track, -6.0);
    const ClipId clip = rig.clip(0, {note(69, quarter, quarter, 127)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    const std::uint64_t begin = frame_of(quarter);
    const std::uint64_t end = frame_of(2 * quarter);
    rig.run_to(end - 64);
    const LevelReading level = rig.engine.track_level(rig.track);
    rig.run_to(end + 1000);

    // Not a sample early or late (PLG-11): hard left at unity, 6 dB down.
    const double gain = std::pow(10.0, -6.0 / 20.0);
    CHECK(silent(rig.left, 0, begin));
    CHECK(silent(rig.left, end, rig.frames_run));
    CHECK(silent(rig.right, 0, rig.frames_run));
    bool as_played = true;
    for (std::uint64_t n = 0; n < end - begin; ++n) {
        as_played = as_played
                    && std::abs(static_cast<double>(rig.left[begin + n]) - gain * sine(69, 127, n))
                           < 1e-6;
    }
    CHECK(as_played);
    CHECK(level.peak_left == Catch::Approx(0.1 * gain).epsilon(0.01));
    CHECK(level.peak_right == 0.0);

    // Muted, the track plays on unheard.
    rig.project.set_track_mute(rig.track, true);
    rig.engine.update_mixer(rig.project);
    rig.run(1000);
    const std::uint64_t muted = rig.frames_run;
    rig.run_to(frame_of(bar + 2 * quarter) + 1000);
    CHECK(silent(rig.left, muted, rig.frames_run));
    CHECK(rig.heard().size() == 4);
}

TEST_CASE("Effects on a MIDI Track follow its Instrument, and do not run without one",
          "[engine][PLG-11][TRK-1][TRK-2][test_plugins][TEST-5]")
{
    std::vector<float> alone;
    for (const bool with_effect : {false, true}) {
        Rig rig;
        if (with_effect) {
            (void)rig.project.add_plugin_effect(rig.track, recorder_effect());
        }
        const ClipId clip = rig.clip(0, {note(60, 0, quarter)});
        rig.update();
        REQUIRE(rig.engine.launch_clip(rig.track, clip));
        rig.run_to(frame_of(quarter));
        if (with_effect) {
            // At 0 dB the effect changes nothing.
            CHECK(rig.left == alone);
            CHECK(tp::events_of_kind(rig.logged(), "open").size() == 2);
            // Notes go to the Instrument only.
            CHECK(rig.heard(tp::Kind::recorder_effect).empty());
            CHECK(rig.heard().size() == 1);
        } else {
            alone = rig.left;
            CHECK_FALSE(silent(alone, 0, alone.size()));
        }
    }

    Rig rig;
    rig.project.remove_instrument(rig.track);
    (void)rig.project.add_plugin_effect(rig.track, recorder_effect());
    const ClipId clip = rig.clip(0, {note(60, 0, quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run_to(frame_of(quarter));
    CHECK(silent(rig.left, 0, rig.frames_run));
    CHECK(rig.logged().empty());
    CHECK(problems_of(rig.engine).empty());
}

TEST_CASE("Whatever ends a clip ends its notes in the Instrument",
          "[engine][PLG-24][MID-11][TR-2][test_plugins][TEST-5]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, bar), note(64, 0, bar)});
    const ClipId second = rig.clip(1, {note(62, 0, bar)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(1000);
    REQUIRE(check_note_ids(rig.heard()) == std::set<std::int64_t>{60, 64});
    const std::uint64_t at = rig.frames_run;

    SECTION("stopping the transport")
    {
        REQUIRE(rig.engine.transport().stop());
        rig.run(64);
    }
    SECTION("stopping the track")
    {
        REQUIRE(rig.engine.stop_track(rig.track));
        rig.run(64);
    }
    SECTION("deleting the clip")
    {
        rig.project.remove_clip(rig.track, 0);
        rig.update();
        rig.run(64);
    }
    SECTION("making the clip inactive")
    {
        rig.project.set_clip_active(rig.project.clip_at(rig.track, 0), false);
        rig.update();
        rig.run(64);
    }
    SECTION("launching another clip")
    {
        REQUIRE(rig.engine.launch_clip(rig.track, second));
        rig.run(64);
    }
    SECTION("the engine stopping, in the first block once it runs again")
    {
        rig.engine.release();
        MidiBuffer* ports[] = {&rig.port};
        rig.engine.process(AudioBlock{
            .inputs = {}, .outputs = rig.outputs, .frames = 64, .midi_outputs = ports});
        rig.engine.prepare(AudioFormat{.sample_rate = static_cast<double>(sample_rate),
                                       .max_block_frames = 64,
                                       .output_channels = 2,
                                       .midi_output_ports = 1});
        rig.run(64);
    }

    const auto heard = rig.heard();
    const auto left = check_note_ids(heard);
    std::vector<Ev> ended;
    for (const Ev& ev : without_ids(heard)) {
        if (!ev.on) {
            ended.push_back(ev);
        }
    }
    CHECK(ended == std::vector<Ev>{off(at, 60), off(at, 64)});
    CHECK((left.empty() || left == std::set<std::int64_t>{62}));
}

TEST_CASE("An edit leaves the notes an Instrument is playing alone",
          "[engine][PLG-24][RT-2][test_plugins][TEST-5]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(1000);
    for (int edit = 0; edit < 3; ++edit) {
        (void)rig.project.add_audio_track("another");
        rig.update();
        rig.run(1000);
    }
    rig.run_to(frame_of(quarter) + 1);
    const auto heard = rig.heard();
    CHECK(without_ids(heard) == std::vector<Ev>{on(0, 60), off(frame_of(quarter), 60)});
    CHECK(check_note_ids(heard).empty());
    // The edits did not touch the sound either.
    bool as_played = true;
    for (std::uint64_t n = 0; n < frame_of(quarter); ++n) {
        as_played = as_played
                    && std::abs(static_cast<double>(rig.left[n])
                                - std::sqrt(0.5) * sine(60, 100, n))
                           < 1e-6;
    }
    CHECK(as_played);
    const auto events = rig.logged();
    CHECK(tp::events_of_kind(events, "open").size() == 1);
    CHECK(tp::events_of_kind(events, "activate").size() == 1);
}

TEST_CASE("Taking an Instrument away mid-note fades its sound out",
          "[engine][PLG-4][PLG-13][RT-2][test_plugins][TEST-5]")
{
    Rig rig;
    const ClipId clip = rig.clip(0, {note(60, 0, bar)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(1024);
    const std::uint64_t at = rig.frames_run;

    bool replaced = false;
    SECTION("removed") { rig.project.remove_instrument(rig.track); }
    SECTION("replaced")
    {
        replaced = true;
        (void)rig.project.set_instrument(rig.track, other_instrument());
    }
    SECTION("its track deleted") { rig.project.remove_track(rig.track); }
    rig.update();
    rig.run(1024);

    // It plays on, getting quieter in a straight line, for the length of a
    // fade; nothing jumps.
    const auto fade = static_cast<std::uint64_t>(std::llround(Engine::fade_seconds * sample_rate));
    bool fades = true;
    for (std::uint64_t n = 0; n < fade; ++n) {
        const double gain = 1.0 - static_cast<double>(n + 1) / static_cast<double>(fade);
        fades = fades
                && std::abs(static_cast<double>(rig.left[at + n])
                            - std::sqrt(0.5) * gain * sine(60, 100, at + n))
                       < 1e-6;
    }
    CHECK(fades);
    CHECK(silent(rig.left, at + fade, rig.frames_run));

    // It is unloaded once the audio thread is done with it.
    rig.engine.reclaim();
    CHECK(tp::events_of_kind(rig.logged(), "close").size() == 1);
    // A new one hears nothing of the old one's note, and plays the next.
    CHECK(rig.heard(tp::Kind::crash).empty());
    if (replaced) {
        rig.call_starts.erase(rig.call_starts.begin(), rig.call_starts.begin()
                                                           + static_cast<std::ptrdiff_t>(at / 64));
        rig.run_to(frame_of(2 * bar));
        CHECK(without_ids(rig.heard(tp::Kind::crash))
              == std::vector<Ev>{on(frame_of(bar), 60)});
    }
    CHECK(problems_of(rig.engine).empty());
}

TEST_CASE("A MIDI Track with an Instrument plays that, not its MIDI output",
          "[engine][TRK-12][PLG-4][test_plugins][TEST-5]")
{
    Rig rig;
    rig.project.set_track_midi_output(rig.track, MidiOutputTarget{.port = "Synth", .channel = 3});
    const ClipId clip = rig.clip(0, {note(60, 0, bar), note(64, quarter, quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    std::size_t sent = 0;
    while (rig.frames_run <= frame_of(2 * quarter)) {
        rig.run(64);
        sent += rig.port.size();
    }
    CHECK(sent == 0);
    CHECK(rig.heard().size() == 3); // up to the second one's end

    // Without the Instrument, the notes from then on go out of the port, and
    // nothing of the Instrument's does.
    rig.project.remove_instrument(rig.track);
    rig.update();
    std::vector<MidiMessage> messages;
    while (rig.frames_run < frame_of(bar + quarter / 2)) {
        rig.run(64);
        for (const MidiEvent& event : rig.port.events()) {
            messages.push_back(event.message);
        }
    }
    CHECK(messages == std::vector<MidiMessage>{MidiMessage::note_on(2, 60, 100)});
    CHECK(problems_of(rig.engine).empty());

    // An Instrument put in its place ends on the port what sounds there.
    (void)rig.project.set_instrument(rig.track, recorder());
    rig.update();
    rig.run(64);
    REQUIRE(rig.port.size() == 1);
    CHECK(rig.port.events()[0].message == MidiMessage::note_off(2, 60));
}

TEST_CASE("An Instrument that is not installed plays silence and is reported",
          "[engine][PLG-4][PLG-50][test_plugins][TEST-5]")
{
    Rig rig;
    rig.project.set_track_midi_output(rig.track, MidiOutputTarget{.port = "Synth", .channel = 1});
    const ClipId clip = rig.clip(0, {note(60, 0, bar)});
    rig.engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                   .plugins = {},
                                                   .wait = 10s,
                                                   .loading = PluginLoading::blocking});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(64);
    CHECK(rig.port.size() == 0);
    rig.run(1000);
    CHECK(silent(rig.left, 0, rig.frames_run));
    const auto problems = problems_of(rig.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::missing_plugin);
    CHECK(problems[0].subject
          == static_cast<std::uint32_t>(rig.project.track(rig.track).instrument()->id));

    // Once it is found, the notes that start from then on play.
    const std::uint64_t at = rig.frames_run;
    rig.engine.plugins().set_hosting(hosting());
    (void)rig.engine.poll_plugins();
    rig.run_to(frame_of(bar) + 64);
    rig.call_starts.erase(rig.call_starts.begin(),
                          rig.call_starts.begin()
                              + std::ranges::count_if(rig.call_starts,
                                                      [&](auto start) { return start < at; }));
    CHECK(without_ids(rig.heard()) == std::vector<Ev>{on(frame_of(bar), 60)});
}

TEST_CASE("More notes than an Instrument takes in a block are left out whole, never just their ends",
          "[engine][PLG-24][MID-11][test_plugins][TEST-5]")
{
    Rig rig({256});
    std::vector<MidiNote> notes;
    Tick loop = 0;
    SECTION("every pitch, again on every tick")
    {
        loop = 1;
        for (int pitch = 0; pitch <= 127; ++pitch) {
            notes.push_back(note(pitch, 0, 1));
        }
    }
    SECTION("short notes while others are held from block to block")
    {
        loop = 4096;
        for (int pitch = 100; pitch <= 127; ++pitch) {
            notes.push_back(note(pitch, 0, loop));
        }
        for (Tick start = 1; start + 64 <= loop; start += 64) {
            for (int pitch = 0; pitch < 24; ++pitch) {
                notes.push_back(note(pitch, start, 64));
            }
        }
    }
    const ClipId clip = rig.clip(0, notes);
    rig.project.set_midi_clip_loop(rig.project.clip_at(rig.track, 0), true, 0, loop);
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(16 * 256);
    REQUIRE(rig.engine.transport().stop());
    rig.run(256);

    const auto heard = rig.heard();
    CHECK(check_note_ids(heard).empty());
    // It really was more than fits: every note would be far more events.
    std::map<std::uint64_t, std::size_t> events;
    for (const Heard& h : heard) {
        ++events[h.frame / 256];
    }
    std::size_t most = 0;
    for (const auto& [block, count] : events) {
        most = std::max(most, count);
    }
    CHECK(most > 300);
    CHECK(most <= Sandbox::event_capacity);
}

TEST_CASE("A Sandbox that dies leaves the Instrument's track silent, and the rest playing",
          "[engine][PLG-12][test_plugins][TEST-5]")
{
    Rig rig;
    TempFolder sources;
    const auto file = sources.write(
        "clip.wav", evenflow::test::float_wav_file(48000, {std::vector<float>(48000, 0.5f)}));
    const TrackId audio = rig.project.add_audio_track("Audio");
    const ClipId steady = rig.project.import_audio_clip(audio, 0, file).id;
    rig.project.set_track_pan(audio, -1.0);
    rig.project.set_track_pan(rig.track, 1.0);
    const ClipId clip = rig.clip(0, {note(60, 0, quarter), note(64, quarter, quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    REQUIRE(rig.engine.launch_clip(audio, steady));
    rig.run(1024);
    CHECK_FALSE(silent(rig.right, 0, rig.frames_run));

    rig.engine.plugins().set_hosting(hosting(30ms));
    (void)rig.engine.poll_plugins();
    kill_process(sandbox_process(rig));
    const std::uint64_t at = rig.frames_run;
    rig.run_to(frame_of(2 * quarter));
    CHECK(silent(rig.right, at, rig.frames_run));
    CHECK(std::ranges::all_of(rig.left, [](float s) { return s == 0.5f; }));
    const auto problems = problems_of(rig.engine);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].kind == ProblemKind::sandbox_late);
}

#ifndef _WIN32
TEST_CASE("A note that ends while the Sandbox is late ends once it has caught up",
          "[engine][PLG-12][PLG-24][MID-11][test_plugins][TEST-5]")
{
    Rig rig;
    // One note is sounding when the Sandbox stops and ends while it is
    // stopped; another comes and goes meanwhile; the clip then ends.
    const ClipId clip =
        rig.clip(0, {note(60, 0, quarter), note(64, 2 * quarter, quarter / 2)});
    rig.project.set_midi_clip_loop(rig.project.clip_at(rig.track, 0), false);
    const ClipId later = rig.clip(1, {note(60, 0, quarter)});
    rig.update();
    REQUIRE(rig.engine.launch_clip(rig.track, clip));
    rig.run(1024);
    REQUIRE(check_note_ids(rig.heard()) == std::set<std::int64_t>{60});

    rig.engine.plugins().set_hosting(hosting(20ms));
    (void)rig.engine.poll_plugins();
    const std::int64_t process = sandbox_process(rig);
    evenflow::test::stop_process(process);
    rig.run_to(frame_of(bar) + 64);
    CHECK(rig.heard().size() == 1);

    // Going again: blocks are refused until it has caught up with the late
    // one, so run them until the plugin has heard the end of its note.
    rig.engine.plugins().set_hosting(hosting(10s));
    (void)rig.engine.poll_plugins();
    evenflow::test::resume_process(process);
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (rig.logged().size() < 4 && std::chrono::steady_clock::now() < deadline) {
        rig.run(64);
        std::this_thread::sleep_for(1ms);
    }
    const auto events = rig.logged();
    const auto ons = tp::events_of_kind(events, "note_on");
    const auto offs = tp::events_of_kind(events, "note_off");
    REQUIRE(ons.size() == 1);
    REQUIRE(offs.size() == 1);
    CHECK(offs[0].integer("note_id") == ons[0].integer("note_id"));
    CHECK(offs[0].integer("key") == 60);
    CHECK(offs[0].integer("offset") == 0);

    // And it plays the next clip's notes, with new ids.
    REQUIRE(rig.engine.launch_clip(rig.track, later));
    rig.run(frame_of(quarter) + 64);
    const auto after = rig.logged();
    const auto more = tp::events_of_kind(after, "note_on");
    REQUIRE(more.size() == 2);
    CHECK(more[1].integer("note_id") != ons[0].integer("note_id"));
    const auto ends = tp::events_of_kind(after, "note_off");
    REQUIRE(ends.size() == 2);
    CHECK(ends[1].integer("note_id") == more[1].integer("note_id"));
}
#endif

// ---- What controllers send (MID-41) ----------------------------------------------

TEST_CASE("Bend, pressure and controllers reach an Instrument on their frames",
          "[engine][MID-41][MID-42][PLG-24][RT-1][test_plugins][TEST-5]")
{
    const bool vst3 = GENERATE(false, true);
    CAPTURE(vst3);
    Rig rig({64}, 24'000, vst3 ? tp::Format::vst3 : tp::Format::clap);
    rig.project.set_track_midi_input(rig.track, MidiInputSource{.monitor = InputMonitor::on});
    rig.update();
    rig.run(128);
    // On another channel than its notes play on, which is the track's first.
    rig.keys.push(3, MidiMessage::note_on(7, 60, 100));
    rig.keys.push(5, MidiMessage::pitch_bend(7, 16'383));
    rig.keys.push(6, MidiMessage::pitch_bend(7, MidiMessage::no_bend));
    rig.keys.push(9, MidiMessage::control_change(7, 1, 127));
    rig.keys.push(11, MidiMessage::channel_pressure(7, 44));
    rig.keys.push(13, MidiMessage::control_change(7, 64, 127));
    rig.keys.push(20, MidiMessage::program_change(7, 2));
    rig.run(64);
    CHECK(tp::events_of_kind(rig.logged(), "note_on").size() == 1);
    if (!vst3) {
        const auto heard = tp::events_of_kind(rig.logged(), "midi");
        const std::int64_t expected[][4] = {{5, 0xE0, 127, 127}, {6, 0xE0, 0, 64}, {9, 0xB0, 1, 127},
                                            {11, 0xD0, 44, 0},   {13, 0xB0, 64, 127},
                                            {20, 0xC0, 2, 0}};
        REQUIRE(heard.size() == std::size(expected));
        for (std::size_t n = 0; n < heard.size(); ++n) {
            CAPTURE(n);
            CHECK(heard[n].integer("block") == 2);
            CHECK(heard[n].integer("offset") == expected[n][0]);
            CHECK(heard[n].integer("status") == expected[n][1]);
            CHECK(heard[n].integer("data1") == expected[n][2]);
            CHECK(heard[n].integer("data2") == expected[n][3]);
        }
        return;
    }
    // By the parameters the plugin has for them; for pressure and the pedal it has none.
    struct Moved {
        std::int64_t offset, param;
        double value;
        auto operator<=>(const Moved&) const = default;
    };
    std::vector<Moved> moved;
    for (const auto& event : tp::events_of_kind(rig.logged(), "param_value")) {
        if (event.integer("block") == 2) {
            moved.push_back({event.integer("offset"), event.integer("param"), event.real("value")});
        }
    }
    std::ranges::sort(moved);
    REQUIRE(moved.size() == 4);
    CHECK(moved[0] == Moved{5, tp::param_gain, 1.0});
    CHECK(moved[1] == Moved{6, tp::param_gain, 0.5});
    CHECK(moved[2] == Moved{9, tp::param_tone, 1.0});
    CHECK(moved[3].param == tp::param_mode);
    CHECK(moved[3].value == Catch::Approx(2.0 / 3.0));
}

#if !defined(_WIN32)
TEST_CASE("A wheel let go of while the Sandbox is late is at rest once it has caught up",
          "[engine][MID-41][PLG-12][test_plugins][TEST-5]")
{
    Rig rig;
    rig.project.set_track_midi_input(rig.track, MidiInputSource{.monitor = InputMonitor::on});
    rig.update();
    rig.keys.push(0, MidiMessage::pitch_bend(0, 16'383));
    rig.keys.push(1, MidiMessage::control_change(0, 64, 127));
    rig.run(256);
    REQUIRE(tp::events_of_kind(rig.logged(), "midi").size() == 2);

    rig.engine.plugins().set_hosting(hosting(20ms));
    (void)rig.engine.poll_plugins();
    const std::int64_t process = sandbox_process(rig);
    evenflow::test::stop_process(process);
    rig.run(256); // it is late from here on
    for (const int bend : {12'000, 9'000, MidiMessage::no_bend}) {
        rig.keys.push(7, MidiMessage::pitch_bend(0, bend));
        rig.run(64);
    }
    rig.keys.push(7, MidiMessage::control_change(0, 64, 0));
    rig.run(64);

    rig.engine.plugins().set_hosting(hosting(10s));
    (void)rig.engine.poll_plugins();
    evenflow::test::resume_process(process);
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (tp::events_of_kind(rig.logged(), "midi").size() < 4
           && std::chrono::steady_clock::now() < deadline) {
        rig.run(64);
        std::this_thread::sleep_for(1ms);
    }
    // The last of each, and nothing of what was between.
    const auto heard = tp::events_of_kind(rig.logged(), "midi");
    REQUIRE(heard.size() == 4);
    CHECK(heard[2].integer("status") == 0xE0);
    CHECK(heard[2].integer("data1") == 0);
    CHECK(heard[2].integer("data2") == 64);
    CHECK(heard[3].integer("data1") == 64);
    CHECK(heard[3].integer("data2") == 0);
}
#endif

// ---- Several tracks that play one Instrument (TRK-26) ---------------------------

namespace {

// The rig, with the tracks "Bass" and "Lead" sending to its track's Instrument on
// channels 2 and 16: one before it in the Grid, one after.
struct SharedRig : Rig {
    TrackId bass = project.add_midi_track("Bass");
    TrackId lead = project.add_midi_track("Lead");

    explicit SharedRig(std::vector<std::uint32_t> block_sizes = {64},
                       tp::Format format = tp::Format::clap)
        : Rig(std::move(block_sizes), 24'000, format)
    {
        shared = true;
        project.move_track(bass, 0);
        project.set_track_midi_output(bass, MidiOutputTarget::to_track(track, 2));
        project.set_track_midi_output(lead, MidiOutputTarget::to_track(track, 16));
        for (const TrackId each : {bass, track, lead}) {
            project.set_track_midi_input(each, MidiInputSource{.monitor = InputMonitor::off});
        }
    }
    // A clip on `on` that plays the notes once launched, which is before the next block.
    void launch(TrackId on, const std::vector<MidiNote>& notes)
    {
        const ClipId id = project.create_midi_clip(on, 0).id;
        for (const MidiNote& n : notes) {
            project.add_midi_note(project.clip_at(on, 0), n);
        }
        update();
        REQUIRE(engine.launch_clip(on, id));
    }
    [[nodiscard]] std::vector<Heard> on_channel(std::int64_t channel) const
    {
        std::vector<Heard> result = heard();
        std::erase_if(result, [&](const Heard& h) { return h.channel != channel; });
        return result;
    }
};

} // namespace

TEST_CASE("Tracks that share an Instrument play it on channels of their own, every note in place",
          "[engine][TRK-26][PLG-24][RT-1][test_plugins][TEST-5]")
{
    const auto sizes = GENERATE(std::vector<std::uint32_t>{64}, std::vector<std::uint32_t>{37},
                                std::vector<std::uint32_t>{4096},
                                std::vector<std::uint32_t>{1, 480, 37, 1024});
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    const bool vst3 = format == tp::Format::vst3;
    CAPTURE(sizes, vst3);
    SharedRig rig(sizes, format);
    // The same pitch at once on every channel, and notes that overlap across them.
    rig.launch(rig.track, {note(60, 0, quarter, 100), note(72, 2 * quarter, quarter, 50)});
    rig.launch(rig.bass, {note(60, 0, 2 * quarter, 90), note(36, quarter, quarter / 3, 80)});
    rig.launch(rig.lead, {note(60, 0, quarter / 2, 70), note(84, quarter + 1, 2 * quarter, 60)});
    rig.run_to(frame_of(bar) - 1);

    CHECK(problems_of(rig.engine).empty());
    CHECK(check_note_ids(rig.on_channel(0)).empty());
    CHECK(check_note_ids(rig.on_channel(1)).empty());
    CHECK(check_note_ids(rig.on_channel(15)).empty());
    CHECK(without_ids(rig.on_channel(0))
          == std::vector<Ev>{on(0, 60, 100), off(frame_of(quarter), 60),
                             on(frame_of(2 * quarter), 72, 50), off(frame_of(3 * quarter), 72)});
    CHECK(without_ids(rig.on_channel(1))
          == std::vector<Ev>{on(0, 60, 90), on(frame_of(quarter), 36, 80),
                             off(frame_of(quarter + quarter / 3), 36),
                             off(frame_of(2 * quarter), 60)});
    CHECK(without_ids(rig.on_channel(15))
          == std::vector<Ev>{on(0, 60, 70), off(frame_of(quarter / 2), 60),
                             on(frame_of(quarter + 1), 84, 60),
                             off(frame_of(3 * quarter + 1), 84)});
    CHECK(rig.heard().size() == 12);
}

TEST_CASE("A note held on a shared Instrument ends when the routing changes",
          "[engine][TRK-26][MID-11][test_plugins][TEST-5]")
{
    SharedRig rig;
    rig.launch(rig.bass, {note(40, 0, bar)});
    rig.launch(rig.lead, {note(80, 0, bar)});
    rig.run(640);
    REQUIRE(rig.heard().size() == 2);

    bool ends = true;
    SECTION("to nowhere") { rig.project.set_track_midi_output(rig.bass, std::nullopt); }
    SECTION("to a port")
    {
        rig.project.set_track_midi_output(rig.bass,
                                          MidiOutputTarget{.port = "Synth", .channel = 2});
    }
    SECTION("to another channel")
    {
        rig.project.set_track_midi_output(rig.bass, MidiOutputTarget::to_track(rig.track, 3));
    }
    SECTION("the track deleted") { rig.project.remove_track(rig.bass); }
    SECTION("an Instrument of its own")
    {
        (void)rig.project.set_instrument(rig.bass, other_instrument());
    }
    SECTION("something else")
    {
        rig.project.set_track_volume(rig.lead, -6.0);
        ends = false;
    }
    rig.update();
    rig.run(640);
    CHECK(without_ids(rig.on_channel(1))
          == (ends ? std::vector<Ev>{on(0, 40), off(640, 40)} : std::vector<Ev>{on(0, 40)}));
    // The other track's plays on.
    CHECK(without_ids(rig.on_channel(15)) == std::vector<Ev>{on(0, 80)});
}

TEST_CASE("A pitch that two tracks play on one channel sounds once, and ends with the last",
          "[engine][TRK-26][PLG-24][test_plugins][TEST-5]")
{
    SharedRig rig;
    rig.project.set_track_midi_output(rig.lead, MidiOutputTarget::to_track(rig.track, 2));
    rig.launch(rig.bass, {note(60, 0, quarter)});
    rig.launch(rig.lead, {note(60, quarter / 2, quarter, 50)});
    rig.run_to(frame_of(2 * quarter));
    const std::vector<Heard> heard = rig.on_channel(1);
    CHECK(check_note_ids(heard).empty());
    REQUIRE_FALSE(heard.empty());
    CHECK(Ev{heard.back().frame, heard.back().on, heard.back().key, heard.back().velocity}
          == off(frame_of(quarter + quarter / 2), 60));
}

TEST_CASE("A track that sends to one with no Instrument is silent until it has one",
          "[engine][TRK-26][test_plugins][TEST-5]")
{
    SharedRig rig;
    rig.project.remove_instrument(rig.track);
    rig.launch(rig.bass, {note(40, 0, quarter), note(41, quarter, quarter)});
    rig.run_to(frame_of(quarter / 2));
    CHECK(rig.heard().empty());
    (void)rig.project.set_instrument(rig.track, recorder());
    rig.update();
    rig.call_starts.clear(); // the new plugin counts its blocks from 0
    rig.run_to(frame_of(2 * quarter) + 1);
    CHECK(without_ids(rig.on_channel(1))
          == std::vector<Ev>{on(frame_of(quarter), 41), off(frame_of(2 * quarter), 41)});
}

TEST_CASE("A soloed track is heard through the Instrument it shares",
          "[engine][TRK-26][MIX-4][test_plugins][TEST-5]")
{
    SharedRig rig;
    rig.launch(rig.bass, {note(57, 0, 2 * bar)});
    rig.run(4'800);
    REQUIRE_FALSE(silent(rig.left, 2'400, 4'800));
    rig.project.set_track_solo(rig.bass, true);
    rig.update();
    rig.run(9'600);
    CHECK_FALSE(silent(rig.left, 9'600, 14'400));
}
