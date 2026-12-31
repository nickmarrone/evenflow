// SPDX-License-Identifier: AGPL-3.0-or-later

// The export window without a window (UI-136, EXP-1, EXP-8, EXP-12, EXP-15, EXP-16, PRJ-44).

#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/app/export_model.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <algorithm>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::set_hardware_inputs;
using evenflow::test::set_outputs;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;

struct Rig {
    TempFolder folder;
    TempFolder out;
    Engine engine;
    ProjectSession session{engine, folder.path() / "scratch", {}, {}, LaunchQuantization::none()};
    OfflineRenderer renderer{
        engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};
    ExportModel model{session, engine, folder.path() / "export.conf"};
    TrackId audio{};
    TrackId inside{};
    TrackId group{};
    TrackId bass{};

    Rig()
    {
        const auto file =
            folder.write("loud.wav", float_wav_file(48'000, {std::vector<float>(96'000, 0.9F)}));
        (void)session.editor().edit("Set up", [&] {
            Project& project = session.project();
            audio = project.add_audio_track("Break: 1/2");
            project.set_track_volume(audio, 6.0);
            const ClipId clip = project.import_audio_clip(audio, 0, file).id;
            const TimelineClip placed = project.as_on_timeline(clip);
            project.place_clip(audio, placed, 0);
            inside = project.add_audio_track("Inside");
            project.place_clip(inside, placed, bar);
            group = project.group_tracks({inside}, "Group");
            bass = project.add_midi_track("Bass");
            project.set_track_midi_output(bass, MidiOutputTarget{.port = "Synth"});
            project.create_midi_clip_at(bass, 0, 3 * bar);
        });
        (void)renderer.render(480);
        change([&](ExportChoices& choices) { choices.folder = out.path(); });
    }
    template <typename Change> void change(Change&& make)
    {
        ExportChoices choices = model.choices();
        make(choices);
        model.choose(choices);
    }
    [[nodiscard]] std::vector<std::string> names() const
    {
        std::vector<std::string> found;
        for (const auto& file : model.files()) {
            found.push_back(file.name);
        }
        return found;
    }
    void finish()
    {
        while (!model.poll()) {
            (void)renderer.render(480);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
};

} // namespace

TEST_CASE("The export window lists the files to come", "[app][EXP-1][EXP-4][EXP-6][UI-136]")
{
    Rig rig;
    CHECK(rig.names() == std::vector<std::string>{"Untitled Main.wav"});
    CHECK(rig.model.range() == std::pair{Tick{0}, 3 * bar});
    CHECK(rig.model.seconds() == Catch::Approx(6.0));
    CHECK(rig.model.files()[0].bytes == 6 * 48'000 * 6);
    CHECK(rig.model.refusal().empty());

    // Tracks by names that every system takes; not the one that plays only hardware.
    rig.change([](ExportChoices& choices) {
        choices.what = ExportChoices::What::all_tracks;
        choices.kind = AudioFileKind::flac;
    });
    CHECK(rig.names()
          == std::vector<std::string>{"Untitled Audio 1.flac", "Untitled Break_ 1_2.flac",
                                    "Untitled Group.flac"});
    rig.change([](ExportChoices& choices) { choices.inside_groups = true; });
    CHECK(rig.names().size() == 4);
    rig.change([](ExportChoices& choices) { choices.what = ExportChoices::What::chosen_tracks; });
    CHECK(rig.model.refusal() == "No track is chosen.");
    rig.model.choose(rig.inside, true);
    CHECK(rig.names() == std::vector<std::string>{"Untitled Inside.flac"});

    // The loop range, or what is selected.
    rig.session.project().set_loop_range({bar, 2 * bar});
    rig.change([](ExportChoices& choices) { choices.range = ExportChoices::Range::loop; });
    CHECK(rig.model.range() == std::pair{bar, 2 * bar});
    rig.change([](ExportChoices& choices) { choices.range = ExportChoices::Range::selection; });
    CHECK(rig.model.refusal() == "No time is selected on the Timeline.");
    rig.model.begin({.time = std::pair{quarter, bar}, .tracks = {rig.audio}});
    CHECK(rig.model.refusal().empty());
    CHECK(rig.model.range() == std::pair{quarter, bar});
    CHECK(rig.names() == std::vector<std::string>{"Untitled Break_ 1_2.flac"});
}

TEST_CASE("Dither follows the bits, and the choices are kept", "[app][EXP-7][PRJ-44]")
{
    Rig rig;
    CHECK(rig.model.choices().bits == 24);
    CHECK_FALSE(rig.model.choices().dither);
    rig.change([](ExportChoices& choices) { choices.bits = 16; });
    CHECK(rig.model.choices().dither);
    rig.change([](ExportChoices& choices) { choices.dither = false; });
    CHECK_FALSE(rig.model.choices().dither);
    rig.change([](ExportChoices& choices) { choices.bits = 32; });
    CHECK_FALSE(rig.model.choices().dither);
    rig.change([](ExportChoices& choices) { choices.kind = AudioFileKind::flac; });
    CHECK(rig.model.choices().bits == 24);

    ExportChoices all{.what = ExportChoices::What::chosen_tracks,
                      .range = ExportChoices::Range::loop,
                      .kind = AudioFileKind::aiff,
                      .bits = 32,
                      .sample_rate = 96'000,
                      .dither = true,
                      .tail = false,
                      .tail_seconds = 7,
                      .as_loop = true,
                      .inside_groups = true,
                      .folder = "a\tb"};
    CHECK(export_choices_from_text(to_text(all)) == all);
    CHECK_FALSE(export_choices_from_text("something else"));
    CHECK(export_choices_from_text("evenflow-export\t1\nbits\t20\nformat\tflac\nnew\tthing\n")
          == ExportChoices{.kind = AudioFileKind::flac});
}

TEST_CASE("An export says what will be missing from it", "[app][EXP-15][EXP-16]")
{
    Rig rig;
    REQUIRE(rig.model.warnings()
            == std::vector<std::string>{"Bass plays only hardware: it is not in the files."});
    Project& project = rig.session.project();
    PluginInfo gone;
    gone.name = "Gone";
    gone.id = "org.example.gone";
    gone.features = {"audio-effect"};
    (void)rig.session.editor().edit("Add", [&] {
        project.add_device(rig.audio, PluginDevice{.plugin_id = "org.example.gone", .name = "Gone"});
    });
    (void)rig.renderer.render(480);
    const auto warnings = rig.model.warnings();
    REQUIRE(warnings.size() == 2);
    CHECK(warnings[1] == "Break: 1/2: Gone is missing. What it does will not be heard.");
}

TEST_CASE("An export rests the engine, writes its files and gives all back as it was",
          "[app][EXP-8][EXP-11][EXP-12][PRJ-44]")
{
    Rig rig;
    const std::size_t steps = rig.session.history().position();
    REQUIRE(rig.engine.transport().play());
    (void)rig.renderer.render(4800);
    rig.change([](ExportChoices& choices) { choices.tail = false; });
    REQUIRE(rig.model.start().empty());
    CHECK(rig.model.running());
    CHECK(rig.model.start() == "An export runs already.");
    rig.finish();
    CHECK_FALSE(rig.model.running());
    REQUIRE(rig.model.result());
    CHECK(rig.model.result()->state == TimelineExport::State::done);
    CHECK(rig.model.result()->failure.empty());
    REQUIRE(rig.model.result()->files.size() == 1);
    const auto file = rig.model.result()->files[0];
    CHECK(file.clipped > 0);
    CHECK(file.over_db > 0.0);
    CHECK(read_audio_file(rig.out.path() / file.name).frames() == 288'000);
    CHECK(rig.session.history().position() == steps);
    CHECK_FALSE(rig.engine.transport().state().playing);

    // It would be replaced now, and another window opens with the same choices.
    CHECK(rig.model.files()[0].replaces);
    const ExportModel again(rig.session, rig.engine, rig.folder.path() / "export.conf");
    CHECK(again.choices() == rig.model.choices());

    // Cancelled, the file from before is there still.
    const auto before = std::filesystem::last_write_time(rig.out.path() / file.name);
    rig.change([](ExportChoices& choices) { choices.sample_rate = 192'000; });
    REQUIRE(rig.model.start().empty());
    rig.model.cancel();
    rig.finish();
    CHECK(rig.model.result()->state == TimelineExport::State::cancelled);
    // The brackets keep Catch2 from printing the times: on macOS they count in 128 bits.
    CHECK((std::filesystem::last_write_time(rig.out.path() / file.name) == before));
    (void)rig.renderer.render(4800);
    REQUIRE(rig.engine.transport().play());
    (void)rig.renderer.render(480);
    CHECK(rig.engine.transport().state().playing); // it rests no more
}

TEST_CASE("With hardware in it an export is offered in real time, and plays it once",
          "[app][EXP-17][EXP-18][EXP-19][EXP-20][EXP-12]")
{
    Rig rig;
    CHECK_FALSE(rig.model.offers_real_time());
    CHECK_FALSE(rig.model.in_real_time());
    (void)rig.session.editor().edit("Set up", [&] {
        EffectDevice gear = EffectDevice::of(EffectKind::hardware_effect);
        gear.cables.output = "To gear";
        gear.cables.input = "From gear";
        rig.session.project().add_device(rig.audio, gear);
    });
    CHECK(rig.model.from_hardware() == std::vector<std::string>{"Break: 1/2"});
    set_outputs(rig.engine, {}, {}, {{.name = "To gear", .left = 2, .right = 3}});
    set_hardware_inputs(rig.engine,
        {{.name = "From gear", .left = 2, .right = 3, .trip_frames = 480}});
    const auto says = [&](const std::string& words) {
        return std::ranges::any_of(rig.model.warnings(), [&](const std::string& each) {
            return each.find(words) != std::string::npos;
        });
    };

    LoopbackDevice device{rig.engine,
                          {.sample_rate = 48'000.0,
                           .max_block_frames = 480,
                           .input_channels = 4,
                           .output_channels = 4},
                          480};
    device.start();
    device.step(4800);
    REQUIRE(rig.model.offers_real_time());
    CHECK(rig.model.in_real_time());
    CHECK_FALSE(says("sound from hardware"));
    rig.change([](ExportChoices& choices) {
        choices.sample_rate = 44'100;
        choices.live_tail_seconds = 1;
    });
    CHECK(rig.model.sample_rate() == 48'000);
    CHECK(export_choices_from_text(to_text(rig.model.choices())) == rig.model.choices());
    rig.change([](ExportChoices& choices) { choices.in_real_time = false; });
    CHECK(says("Break: 1/2 has sound from hardware"));
    CHECK(rig.model.sample_rate() == 44'100);
    rig.change([](ExportChoices& choices) { choices.in_real_time = true; });

    REQUIRE(rig.engine.transport().locate(bar));
    device.step(480);
    REQUIRE(rig.model.start().empty());
    bool told = false;
    while (!rig.model.poll()) {
        device.step(480);
        std::this_thread::sleep_for(std::chrono::microseconds(500));
        const ExportModel::Progress progress = rig.model.progress();
        CHECK(progress.in_real_time);
        if (progress.done > 0.5 && !told) {
            told = true;
            rig.engine.performance().report_xrun();
        }
    }
    const ExportModel::Result& result = rig.model.result().value();
    INFO(result.failure);
    REQUIRE(result.state == TimelineExport::State::done);
    REQUIRE_FALSE(result.spoilt.empty());
    CHECK(result.spoilt.front().starts_with("The sound was interrupted in bar"));
    device.step(4800);
    CHECK(rig.engine.transport().state().tick == bar); // it stands where it stood
    device.stop();
}

TEST_CASE("Each stretch between places gets its file", "[app][TLN-16][TLN-17][EXP-3]")
{
    Rig rig;
    (void)rig.session.editor().edit("Places", [&] {
        Project& project = rig.session.project();
        project.set_place_stops(project.add_place(bar, "Verse"), true);
        project.add_place(2 * bar, {});
        project.add_place(9 * bar, "After the end");
    });
    CHECK(rig.model.offers_places());
    CHECK(rig.names() == std::vector<std::string>{"Untitled Main.wav"});
    rig.change([](ExportChoices& choices) {
        choices.at_places = true;
        choices.tail = false;
    });
    CHECK(export_choices_from_text(to_text(rig.model.choices())) == rig.model.choices());
    CHECK(rig.names()
          == std::vector<std::string>{"Untitled 1 Start Main.wav", "Untitled 2 Verse Main.wav",
                                      "Untitled 3 Place 2 Main.wav"});
    REQUIRE(rig.model.start().empty());
    rig.finish();
    REQUIRE(rig.model.result());
    CHECK(rig.model.result()->state == TimelineExport::State::done);
    REQUIRE(rig.model.result()->files.size() == 3);
    for (const std::string& name : rig.names()) {
        INFO(name);
        const auto read = read_audio_file(rig.out.path() / name);
        CHECK(read.frames() == 96'000); // a bar
    }

    // Within the loop range only those that are in it.
    (void)rig.session.editor().edit("Range", [&] {
        rig.session.project().set_loop_range({.start = bar + bar / 2, .end = 3 * bar});
    });
    rig.change([](ExportChoices& choices) { choices.range = ExportChoices::Range::loop; });
    CHECK(rig.model.stretches()
          == std::vector<ExportModel::Stretch>{{bar + bar / 2, 2 * bar, "Verse"},
                                               {2 * bar, 3 * bar, "Place 2"}});
}
