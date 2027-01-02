// SPDX-License-Identifier: AGPL-3.0-or-later

#include "wav_writer.hpp"

#include <evenflow/engine/decode_cache.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;

namespace {

PluginInfo plugin(std::string id, std::vector<std::string> features)
{
    PluginInfo info;
    info.format = PluginFormat::clap;
    info.file = "/plugins/" + id + ".clap";
    info.id = std::move(id);
    info.name = "Plugin";
    info.features = std::move(features);
    return info;
}

struct Fixture {
    TempFolder folder;
    TempFolder sources;
    TempFolder cache;
    Project project{folder.path(), 4,
                    MediaServices{.cache = std::make_shared<DecodeCache>(cache.path()),
                                  .worker = nullptr}};
};

// A Project with some of everything a document holds.
void fill(Fixture& f)
{
    Project& p = f.project;
    const TrackId audio = p.add_audio_track("Drums");
    const auto kick = f.sources.write("kick.wav", float_wav_file(48000, {std::vector<float>(64, 0.5f)}));
    (void)p.import_audio_clip(audio, 0, kick);
    p.set_clip_gain_db(p.clip_at(audio, 0), -3.0);
    p.set_track_volume(audio, -6.0);
    p.set_track_colour(audio, Colour{.red = 10, .green = 20, .blue = 30});
    (void)p.add_plugin_effect(audio, plugin("org.test.delay", {"audio-effect"}));

    const TrackId midi = p.add_midi_track("Keys");
    (void)p.create_midi_clip(midi, 1);
    for (int n = 0; n < 8; ++n) {
        p.add_midi_note(p.clip_at(midi, 1), MidiNote{.pitch = static_cast<std::uint8_t>(60 + n),
                                          .start = n * 960,
                                          .length = 480,
                                          .velocity = 90});
    }
    (void)p.set_instrument(midi, plugin("org.test.synth", {"instrument"}));
    (void)p.add_device(midi, CvLevelDevice{.output = std::string("CV 1"), .level_volts = 2.5});
    (void)p.add_device(midi, ClockDevice{.output = std::string("Clock 1")});

    p.rename_scene(2, "Chorus");
    p.set_tempo(Tempo::from_bpm(97.0));
    p.set_time_signature(TimeSignature{.numerator = 3, .denominator = 4});
    p.set_main_volume(-1.5);
}

} // namespace

TEST_CASE("Restoring a snapshot puts the document back as it was, with its ids",
          "[engine][PRJ-30]")
{
    Fixture f;
    fill(f);
    Project& p = f.project;
    const std::string before = project_document(p);
    const ProjectSnapshot shot = p.snapshot();

    const TrackId drums = p.tracks()[0].id;
    const TrackId keys = p.tracks()[1].id;
    p.remove_midi_note(p.clip_at(keys, 1), 3);
    p.move_clip(drums, 0, drums, 3);
    p.remove_track(drums);
    p.rename_track(keys, "Piano");
    p.remove_instrument(keys);
    (void)p.add_scene("Bridge", 0);
    p.remove_scene(3);
    (void)p.add_midi_track("More");
    p.set_tempo(Tempo::from_bpm(140.0));
    p.set_time_signature(TimeSignature{.numerator = 7, .denominator = 8});
    p.set_launch_quantization(LaunchQuantization::none());
    p.set_main_volume(3.0);
    REQUIRE(project_document(p) != before);

    p.restore(shot);
    CHECK(project_document(p) == before);
    CHECK(p.snapshot() == shot);
    CHECK(p.tracks()[0].id == drums);
    CHECK(p.folder() == f.folder.path());
}

TEST_CASE("An id made before a restore is never made again", "[engine][PRJ-30]")
{
    Fixture f;
    fill(f);
    Project& p = f.project;
    const std::string before = project_document(p);
    const ProjectSnapshot shot = p.snapshot();

    const TrackId undone = p.add_audio_track("Gone");
    p.restore(shot);
    // The document is as it was, its next id too...
    CHECK(project_document(p) == before);
    // ...but the id the undone edit made names nothing new: anything that
    // still holds it finds nothing.
    const TrackId next = p.add_audio_track("New");
    CHECK(next != undone);
    const ClipId clip = p.create_midi_clip(p.tracks()[1].id, 0).id;
    CHECK(static_cast<std::uint64_t>(clip) != static_cast<std::uint64_t>(undone));
}

TEST_CASE("Snapshots taken one after another share what did not change", "[engine][PRJ-31]")
{
    // Many clips and thousands of notes: a step of history must cost what the
    // edit changed, not the whole Project again.
    Fixture f;
    Project& p = f.project;
    for (int t = 0; t < 8; ++t) {
        const TrackId track = p.add_midi_track("MIDI " + std::to_string(t));
        for (std::size_t scene = 0; scene < p.scene_count(); ++scene) {
            (void)p.create_midi_clip(track, scene);
            p.set_midi_clip_length(p.clip_at(track, scene), 500 * 960);
            for (int n = 0; n < 500; ++n) {
                p.add_midi_note(p.clip_at(track, scene),
                                MidiNote{.pitch = 60, .start = n * 960, .length = 480,
                                         .velocity = 100});
            }
        }
    }
    const ProjectSnapshot first = p.snapshot();
    const std::size_t whole = p.snapshot().bytes_beyond(first);
    CHECK(whole > 16'000 * sizeof(MidiNote));

    // An unchanged document shares everything but its outline.
    const ProjectSnapshot same = p.snapshot(&first);
    CHECK(same == first);
    const std::size_t outline = same.bytes_beyond(first);
    CHECK(outline < 2'000);

    // One note in one clip: that clip, not the others, of 500 notes each. The rest is the
    // track's head and the outline, which grow with what a Track and a Scene hold.
    const TrackId track = p.tracks()[3].id;
    p.add_midi_note(p.clip_at(track, 2),
        MidiNote{.pitch = 64, .start = 0, .length = 240, .velocity = 80});
    const ProjectSnapshot note = p.snapshot(&same);
    CHECK_FALSE(note == same);
    CHECK(note.bytes_beyond(same) < 900 * sizeof(MidiNote));

    // A renamed track: none of its clips.
    p.rename_track(track, "Lead");
    const ProjectSnapshot renamed = p.snapshot(&note);
    CHECK(renamed.bytes_beyond(note) < 4'000);

    // A Scene added above the others moves every Slot down, but no clip changes.
    (void)p.add_scene("Intro", 0);
    const ProjectSnapshot moved = p.snapshot(&renamed);
    // The outline and each track's head and list of Slots are copied, so the cost grows with
    // what a Track holds (and with the standard library's sizes); one clip of
    // 500 notes copied would be far more than the slack.
    const std::size_t heads =
        outline
        + p.tracks().size()
        * (sizeof(Track) + p.scene_count() * sizeof(std::shared_ptr<const Slot>) + 1'200);
    INFO("outline and track heads allowed: " << heads);
    CHECK(moved.bytes_beyond(renamed) < heads);

    // Each restores its own document.
    const std::string now = project_document(p);
    p.restore(note);
    CHECK(p.track(track).name == "MIDI 3");
    CHECK(p.track(track).slots[2].clip.midi()->notes.size() == 501);
    p.restore(moved);
    CHECK(project_document(p) == now);
}
