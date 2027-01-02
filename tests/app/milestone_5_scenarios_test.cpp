// SPDX-License-Identifier: AGPL-3.0-or-later

// Acceptance scenarios of milestone 5 that go through the app's models. The others are with what
// they are about: docs/spec/m5/coverage.md says where.

#include "recording_bench.hpp"
#include "../support/device.hpp"

#include <evenflow/app/browser_library.hpp>
#include <evenflow/app/browser_model.hpp>
#include <evenflow/app/browser_preview.hpp>
#include <evenflow/app/command_mappings.hpp>
#include <evenflow/app/controller_answers.hpp>
#include <evenflow/app/export_model.hpp>
#include <evenflow/app/freezer.hpp>
#include <evenflow/app/midi_port_settings.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/project_models.hpp>
#include <evenflow/app/voltage_model.hpp>

#include <evenflow/engine/audio_file.hpp>
#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/controller_mapping.hpp>
#include <evenflow/engine/destination_kinds.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/envelope.hpp>
#include <evenflow/engine/groove.hpp>
#include <evenflow/engine/launch_mode.hpp>
#include <evenflow/engine/note_curves.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/tuning.hpp>
#include <evenflow/engine/unused_media.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::test;
using Catch::Approx;

namespace {

constexpr Tick bar = 4 * beat;
constexpr double ticks_per_frame = static_cast<double>(beat) / 24'000.0; // at 120 BPM

// The bench with all models of the window, and a controller on its MIDI ports.
struct Stage {
    Bench bench;
    TempFolder settings;
    PluginCatalog catalog;
    ProjectModels models{*bench.session, bench.engine, catalog, settings.path()};
    OpenProjectModels& open = models.open();

    Stage() { plug(true); }
    void plug(bool in)
    {
        DeviceConnections connections = bench.engine.connections();
        connections.midi_inputs.clear();
        connections.midi_outputs.clear();
        if (in) {
            connections.midi_inputs = {{.name = "Desk", .remote = true}};
            connections.midi_outputs = {{"Desk"}};
        }
        bench.engine.connect(std::move(connections));
        bench.run(512);
    }
    template <typename Body>
    void edit(const Body& body)
    {
        REQUIRE(bench.session->editor().edit("Set up", body).empty());
        bench.run(512);
    }
    void send(const MidiMessage& message, std::size_t frames)
    {
        bench.device->send_midi(0, bench.device->frames_run(), message);
        bench.run(frames);
        open.perform.follow_controllers();
        bench.session->editor().poll();
    }
    void turn(std::uint8_t knob, std::uint8_t to, std::size_t frames = 960)
    {
        send(MidiMessage::control_change(0, knob, to), frames);
    }
};

// A song that is only heard, on a device with an output for headphones.
struct Song {
    TempFolder folder;
    Engine engine;
    ProjectSession session{engine, folder.path() / "song", {}, {}, LaunchQuantization::none()};
    PluginCatalog catalog;
    ProjectModels models{session, engine, catalog, folder.path() / "settings"};
    OpenProjectModels& open = models.open();
    OfflineRenderer renderer{
        engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 4}};

    Song()
    {
        DeviceConnections connections = engine.connections();
        connections.cue = MainOutputs{.left = 2, .right = 3};
        engine.connect(std::move(connections));
    }
    Project& project() { return session.project(); }
    template <typename Body>
    void edit(const Body& body)
    {
        REQUIRE(session.editor().edit("Set up", body).empty());
        (void)run(480);
    }
    RenderedChannels run(std::size_t frames)
    {
        session.editor().poll();
        RenderedChannels heard = renderer.render(frames);
        session.recorder().poll();
        return heard;
    }
    std::filesystem::path write(const std::string& name, const std::vector<float>& sound) const
    {
        const auto file = folder.path() / name;
        std::filesystem::create_directories(file.parent_path());
        write_audio_file(file, AudioData(48'000, {sound}));
        return file;
    }
};

std::vector<float> tone(std::size_t frames, double hz, float level)
{
    std::vector<float> sound(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        sound[n] = level
                   * static_cast<float>(
                       std::sin(2.0 * 3.14159265358979 * hz * static_cast<double>(n) / 48'000.0));
    }
    return sound;
}

} // namespace

TEST_CASE("Acceptance scenario 64: a knob is picked up, recorded and played back, and another "
          "without ends moves a Send",
          "[app][MAP-1][MAP-4][MAP-5][MAP-6][MAP-7][REC-1][acceptance][scenario-64]")
{
    constexpr std::uint8_t knob = 21;
    constexpr std::uint8_t endless = 22;
    Stage stage;
    Bench& bench = stage.bench;
    DeviceId filter{};
    TrackId room{};
    stage.edit([&] {
        Project& project = bench.project();
        filter = project.add_device(bench.song, EffectDevice::of(EffectKind::filter));
        project.set_effect_setting(bench.song, filter, FilterSetting::frequency, 400.0);
        room = project.add_return("Room");
        project.set_send_level(bench.song, room, -30.0);
        // Half of its travel, from 20 Hz to 20 kHz.
        (void)project.add_controller_mapping(
            {.port = "Desk",
             .control = {.number = knob},
             .destination = EffectSettingDestination{filter, FilterSetting::frequency},
             .minimum = 200.0,
             .maximum = 6'324.0,
             .pick_up = PickUpMode::wait});
        (void)project.add_controller_mapping({.port = "Desk",
                                              .control = {.number = endless},
                                              .destination = SendLevelDestination{bench.song, room},
                                              .minimum = -60.0,
                                              .maximum = 6.0,
                                              .steps = StepCoding::twos_complement,
                                              .step = 0.01});
    });
    (void)bench.noise(0, 20 * second);
    const ModulationDestination cutoff = EffectSettingDestination{filter, FilterSetting::frequency};
    const auto octaves = [](double a, double b) { return std::abs(std::log2(a / b)); };

    // It comes from the wrong end, and is where the filter is only on its way down.
    bench.start();
    std::vector<std::pair<Tick, double>> put;
    double before = 400.0;
    for (int at = 127; at >= 0; --at) {
        stage.turn(knob, static_cast<std::uint8_t>(at));
        if (const HeldControl* const held = bench.engine.controllers().held(cutoff)) {
            CHECK(octaves(held->value, before) < 0.1); // never a jump
            before = held->value;
            put.emplace_back(bench.engine.transport().state().tick, held->value);
        } else {
            CHECK(put.empty());
            CHECK(bench.engine.controllers().waiting().size() == 1);
        }
    }
    REQUIRE(put.size() > 20);
    CHECK(put.size() < 60);
    CHECK(put.back().second == Approx(200.0));
    CHECK(bench.stop().written);

    // The Lane plays it back.
    const AutomationLane* const lane = bench.project().lane(cutoff);
    REQUIRE(lane != nullptr);
    const auto range =
        destination_reach(bench.project(), {.plugins = nullptr, .cv_span = {}}, cutoff)->range;
    for (const auto& [tick, value] : put) {
        // It was heard later than it was turned, by less than two of its steps.
        CAPTURE(tick, value);
        double nearest = 99.0;
        for (Tick at = tick - 3'300 * 2; at <= tick + 3'300; at += 400) {
            nearest = std::min(nearest,
                               octaves(range.value_at(travel_at(lane->points(), range, at)), value));
        }
        CHECK(nearest < 0.02);
    }
    bench.engine.controllers().release(cutoff); // the knob holds it until then (MOD-26)
    bench.run(48'000);              // and it goes back in its time (MOD-25)
    REQUIRE(bench.engine.transport().locate(put[10].first));
    REQUIRE(bench.engine.transport().play());
    bench.run(480);
    const std::optional<double> plays = bench.engine.driven_base(cutoff);
    REQUIRE(plays);
    CHECK(octaves(*plays, put[10].second) < 0.1);
    bench.engine.transport().stop();
    bench.run(512);

    // One without ends moves on from wherever the Send is.
    const auto send = [&] {
        const auto& sends = bench.project().track(bench.song).sends;
        return std::ranges::find(sends, room, &Send::to)->level_db;
    };
    for (int n = 0; n < 10; ++n) {
        stage.turn(endless, 1);
    }
    const double louder = send();
    CHECK(louder > -30.0);

    // Without its controller nothing is lost, and with it again both work.
    stage.plug(false);
    CHECK(bench.project().controller_mappings().size() == 2);
    stage.plug(true);
    for (int n = 0; n < 5; ++n) {
        stage.turn(endless, 127);
    }
    CHECK(send() < louder);
    CHECK(send() > -30.0);
    stage.edit([&] { bench.project().set_automation(cutoff, {}); });
    for (int at = 0; at < 128; ++at) {
        stage.turn(knob, static_cast<std::uint8_t>(at));
    }
    bench.run(4'800);
    CHECK(bench.project().track(bench.song).device<EffectDevice>(filter)
              ->values[FilterSetting::frequency]
          == Approx(6'324.0).epsilon(0.001));
}

TEST_CASE("Acceptance scenario 65: pads launch a block of Slots and light up, and a pedal starts "
          "a recording",
          "[app][GRID-80][GRID-81][GRID-32][GRID-33][MAP-9][MAP-13][acceptance][scenario-65]")
{
    Stage stage;
    Bench& bench = stage.bench;
    const TrackId voice = bench.armed("Voice", "Mic");
    const auto file = bench.folder.path() / "level.wav";
    write_file(file, float_wav_file(48'000, {std::vector<float>(20 * second, 0.5F)}));
    ClipId gate{};
    ClipId toggle{};
    stage.edit([&] {
        Project& project = bench.project();
        project.set_launch_quantization(LaunchQuantization{.grid = QuantizationGrid::quarter_note});
        for (const std::size_t scene : {0U, 1U}) {
            const ClipId clip = project.import_audio_clip(bench.song, scene, file).id;
            project.set_clip_velocity_to_volume(clip, 1.0);
            (scene == 0 ? gate : toggle) = clip;
        }
        project.set_clip_launch_mode(gate, LaunchMode::gate);
        project.set_clip_launch_mode(toggle, LaunchMode::toggle);
        // Two rows of two: 36 and 37 in the first Scene, 38 and 39 in the second.
        (void)project.add_pad_mapping({.port = "Desk",
                                       .control = {.kind = ControlKind::note, .number = 36},
                                       .last = 39,
                                       .track = bench.song,
                                       .scene = project.scenes().at(0).id,
                                       .across = 2,
                                       .down = 2});
    });
    CommandMappings commands;
    REQUIRE(commands.add({.port = "Desk", .control = {.number = 64}, .command = record_command})
                .empty());
    DeviceConnections connections = bench.engine.connections();
    connections.triggers = commands.triggers();
    bench.engine.connect(std::move(connections));
    MidiPortSettings ports;
    REQUIRE(ports.set_choice(PortDirection::output, "Desk", {.remote = true}));
    ControllerAnswers answers(bench.engine);

    // As the window does, many times a second.
    std::map<int, std::vector<int>> lit; // what each pad was told, one after the other
    std::size_t read = 0;
    const auto run = [&](std::size_t frames) {
        for (std::size_t ran = 0; ran < frames; ran += 960) {
            bench.run(960);
            bench.session->grid().follow_pads();
            const auto is_on = [&](CommandId) { return false; };
            for (const CommandMappings::Run& each :
                 commands.runs(bench.engine.controllers().take_presses(), is_on)) {
                CHECK(each.command == record_command);
                bench.record().toggle();
            }
            answers.send(bench.project(), bench.session->grid(), commands, is_on,
                         [](const evenflow::engine::SwitchTarget&) { return false; }, ports);
            const auto& events = bench.device->midi_events(0);
            for (; read < events.size(); ++read) {
                if (events[read].message.is_note_on() || events[read].message.is_note_off()) {
                    lit[events[read].message.data1].push_back(events[read].message.data2);
                }
            }
        }
    };
    const auto pad = [&](std::uint8_t note, std::uint8_t velocity) {
        bench.device->send_midi(0, bench.device->frames_run(),
                                velocity > 0 ? MidiMessage::note_on(9, note, velocity)
                                             : MidiMessage::note_off(9, note));
    };
    const auto loudness = [&] { return std::abs(bench.sent.back()); };
    const PadAnswers light;
    REQUIRE(bench.engine.transport().play());
    run(2'880);
    CHECK(lit[36] == std::vector<int>{light.filled});
    CHECK(lit[39] == std::vector<int>{light.empty});

    // A clip that is held, loud, and let go.
    pad(36, 127);
    run(2 * second);
    CHECK(loudness() == Approx(0.5F).margin(0.001));
    pad(36, 0);
    run(2 * second);
    CHECK(loudness() == 0.0F);
    CHECK(lit[36]
          == std::vector<int>{light.filled, light.waiting, light.playing, light.waiting,
                              light.filled});
    // One that is pressed on and off, and softly.
    pad(38, 32);
    run(second / 5);
    pad(38, 0);
    run(2 * second);
    CHECK(loudness() == Approx(0.5 * 32.0 / 127.0).margin(0.001));
    pad(38, 100);
    run(second / 5);
    pad(38, 0);
    run(2 * second);
    CHECK(loudness() == 0.0F);
    CHECK(lit[38]
          == std::vector<int>{light.filled, light.waiting, light.playing, light.waiting,
                              light.filled});

    // An empty Slot of an armed track records.
    pad(39, 100);
    pad(39, 0);
    run(3 * second);
    CHECK(lit[39].back() == light.recording);
    pad(39, 100);
    pad(39, 0);
    run(2 * second);
    bench.run_until([&] { return !bench.session->slots().busy(); });
    run(960);
    CHECK_FALSE(bench.project().track(voice).slots[1].empty());
    CHECK(lit[39].back() != light.recording);

    // And the pedal into the Timeline.
    bench.engine.transport().stop();
    run(second / 2);
    bench.device->send_midi(0, bench.device->frames_run(), MidiMessage::control_change(0, 64, 127));
    run(second / 10);
    REQUIRE(bench.engine.transport().play());
    run(second);
    CHECK(bench.record().state() == State::records);
    CHECK(bench.stop().written);
}

TEST_CASE("Acceptance scenario 75: a sound is found, heard on the headphones, tried and placed "
          "while a song plays",
          "[app][BRW-3][BRW-5][BRW-6][BRW-7][BRW-8][CUE-1][acceptance][scenario-75]")
{
    Song song;
    const std::vector<float> plays = tone(40 * second, 110.0, 0.25F);
    const auto music = song.write("Music.wav", plays);
    TrackId first{};
    song.edit([&] {
        first = song.project().tracks().front().id;
        (void)song.project().place_clip(
            first, song.project().read_audio_clip(music, false, MediaStorage::copy), 0);
    });
    const TrackId loops = song.project().tracks().at(song.open.grid.add_audio_track()).id;
    const auto sounds = song.folder.path() / "Sounds";
    for (int n = 0; n < 300; ++n) {
        (void)song.write("Sounds/Pack " + std::to_string(n / 50) + "/Hit " + std::to_string(n)
                             + ".wav",
                         std::vector<float>(480 + static_cast<std::size_t>(n), 0.1F));
    }
    (void)song.write("Sounds/Pack 3/Dusty break.wav", std::vector<float>(96'000, 0.5F));
    (void)song.write("Sounds/Pack 4/Dusty piano.wav", std::vector<float>(96'000, 0.3F));

    // The list is made while it plays.
    BrowserLibrary library(song.folder.path() / "settings");
    BrowserModel browser(library, song.models);
    REQUIRE(song.engine.transport().play());
    REQUIRE(library.add_folder(sounds).empty());
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    RenderedChannels heard(4);
    const auto run = [&](std::size_t frames) {
        const RenderedChannels more = song.run(frames);
        for (std::size_t channel = 0; channel < heard.size(); ++channel) {
            heard[channel].insert(heard[channel].end(), more[channel].begin(), more[channel].end());
        }
    };
    while (library.sounds().folders().front().state != SoundIndex::State::ready) {
        REQUIRE(std::chrono::steady_clock::now() < until);
        (void)library.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    (void)browser.refresh();
    browser.show(BrowserModel::Section::sounds);
    CHECK(browser.size() == 302);
    browser.search("dusty bre");
    REQUIRE(browser.size() == 1);
    const BrowserModel::Item found = browser.item(0);
    CHECK(browser.set_tags(found, "opener").empty());
    browser.search("dusty opener");
    REQUIRE(browser.size() == 1);
    CHECK(browser.item(0).name == "Dusty break");
    browser.search("piano");
    REQUIRE(browser.size() == 1);
    const BrowserModel::Item piano = browser.item(0);

    // On the headphones, from a beat on, and not in Main.
    run(1'000);
    BrowserPreview preview(song.engine, song.folder.path() / "settings");
    CHECK(preview.set({.on = true, .in_time = true, .volume = 1.0}).empty());
    preview.play(sounds / "Pack 3" / "Dusty break.wav",
                 {song.project().tempo(), TimeSignature{}});
    while (!song.engine.sound_preview().busy()) {
        REQUIRE(std::chrono::steady_clock::now() < until);
        CHECK(preview.poll().empty());
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    run(48'000);
    const auto starts = std::ranges::find_if(heard[2], [](float each) { return each != 0.0F; });
    REQUIRE(starts != heard[2].end());
    const auto at = static_cast<std::size_t>(starts - heard[2].begin());
    CHECK(at > 1'000);
    CHECK(std::min(at % 24'000, 24'000 - at % 24'000) <= 2);
    preview.stop();

    // Placed in a Slot, another one is tried there, and the first one goes on the Timeline.
    const std::size_t track = *song.open.grid.track_position(loops);
    using At = BrowserModel::Place::Kind;
    REQUIRE(browser.put(piano, {.kind = At::slot, .track = track, .scene = 0}).empty());
    song.open.grid.select_slot(track, 0);
    browser.start_swap();
    REQUIRE(browser.swapping());
    CHECK(browser.try_item(found).empty());
    browser.end_swap();
    const auto* const tried = song.project().track(loops).slots[0].clip.audio();
    REQUIRE(tried != nullptr);
    CHECK(tried->file.stem() == "Dusty break");
    REQUIRE(browser.put(found, {.kind = At::timeline, .track = track, .at = 8 * bar}).empty());
    CHECK(song.project().track(loops).timeline.front().position == 8 * bar);
    run(48'000);

    // The song was there all the time, and only it.
    float most = 0.0F;
    const std::size_t lasts = heard[0].size();
    for (std::size_t n = 2'000; n < lasts; ++n) {
        most = std::max(most, std::abs(heard[0][n] - heard[0][n - 1]));
    }
    CHECK(most < 0.01F);
    CHECK(*std::ranges::max_element(heard[0]) > 0.1F);
}

TEST_CASE("Acceptance scenario 77: places are set while it plays, jumped to from a pad and "
          "exported part by part",
          "[app][TLN-14][TLN-15][TLN-16][MAP-9][EXP-3][acceptance][scenario-77]")
{
    Song song;
    const auto music = song.write("Music.wav", tone(16 * second, 110.0, 0.25F));
    song.edit([&] {
        const TrackId track = song.project().tracks().front().id;
        (void)song.project().place_clip(
            track, song.project().read_audio_clip(music, false, MediaStorage::copy), 0);
        song.project().set_launch_quantization(LaunchQuantization{}); // a bar
    });
    PlacesModel& places = song.open.places;
    REQUIRE(song.engine.transport().play());
    for (int n = 0; n < 2; ++n) {
        (void)song.run(2 * 96'000 - (n == 0 ? 480U : 0U)); // two bars
        CHECK(places.add_here().empty());
    }
    REQUIRE(places.places().size() == 2);
    // They are where they were heard, and put on their bars by hand.
    for (std::size_t n = 0; n < 2; ++n) {
        const PlacesModel::View place = places.places()[n];
        const Tick due = static_cast<Tick>(2 * (n + 1)) * bar;
        CHECK(std::abs(place.at - due) < beat / 8);
        CHECK(places.move(place.id, due) == due);
        CHECK(places.rename(place.id, n == 0 ? "Verse" : "Chorus").empty());
    }

    // A pad has the command that goes to the one before.
    CommandMappings commands;
    REQUIRE(commands.add({.port = "Desk",
                          .control = {.kind = ControlKind::note, .number = 40},
                          .command = previous_place_command})
                .empty());
    const std::vector<ControlPress> presses{{commands.entries()[0].id, true}};
    const auto runs = commands.runs(presses, [](CommandId) { return false; });
    REQUIRE(runs.size() == 1);
    REQUIRE(runs[0].command == previous_place_command);
    (void)song.run(48'000); // into the Chorus
    CHECK(places.go_to_previous());
    (void)song.run(480);
    const auto waiting = places.waiting();
    REQUIRE(waiting);
    const Tick before = song.engine.transport().state().tick;
    CHECK((before + waiting->left) % bar == 0);
    const auto until = static_cast<std::size_t>(static_cast<double>(waiting->left) / ticks_per_frame);
    (void)song.run(until + 480);
    const Tick after = song.engine.transport().state().tick;
    CHECK(after >= waiting->place.at);
    CHECK(after < waiting->place.at + beat / 4);
    REQUIRE(song.engine.transport().stop());
    (void)song.run(480);

    // A bar less before them, and each part in a file of its own.
    song.edit([&] { song.project().remove_time(bar / 2, bar / 2 + bar); });
    CHECK(places.places()[0].at == bar);
    CHECK(places.places()[1].at == 3 * bar);
    CHECK(places.places()[0].name == "Verse");
    ExportModel exported(song.session, song.engine);
    TempFolder out;
    ExportChoices choices = exported.choices();
    choices.folder = out.path();
    choices.at_places = true;
    choices.tail = false;
    exported.choose(choices);
    REQUIRE(exported.start().empty());
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (exported.running()) {
        REQUIRE(std::chrono::steady_clock::now() < end);
        exported.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(exported.result());
    REQUIRE(exported.result()->state == TimelineExport::State::done);
    std::set<std::string> names;
    std::size_t frames = 0;
    for (const auto& entry : std::filesystem::directory_iterator(out.path())) {
        names.insert(entry.path().filename().string());
        frames += static_cast<std::size_t>(read_audio_file(entry.path()).frames());
    }
    CHECK(names.size() == 3);
    CHECK(names.contains("Untitled 2 Verse Main.wav"));
    CHECK(names.contains("Untitled 3 Chorus Main.wav"));
    CHECK(frames == 16 * second - 96'000);
}

TEST_CASE("Acceptance scenario 78: the voltage of a chain of modules is recorded, and moves the "
          "filter without them",
          "[app][REC-40][REC-41][TOOL-74][acceptance][scenario-78]")
{
    Song song;
    TrackId keys{};
    DeviceId filter{};
    ModulatorId envelope{};
    ModulatorId level{};
    song.edit([&] {
        Project& project = song.project();
        keys = project.add_midi_track("Keys");
        // An envelope for each voice, through an attenuverter to the filter of another track.
        filter = project.add_device(project.tracks().front().id,
                                    EffectDevice::of(EffectKind::filter));
        project.set_effect_setting(project.tracks().front().id, filter, FilterSetting::frequency,
                                   300.0);
        envelope = project.add_module(Envelope{.attack_s = 0.05, .decay_s = 0.1, .release_s = 0.05,
                                               .sustain = 0.5},
                                      keys);
        Modulator each = project.modulator(envelope);
        each.per_voice = true;
        project.set_modulator(each);
        Attenuverter made;
        made.channels.assign(1, {.level = 0.8});
        level = project.add_module(made, keys);
        (void)project.add_offset(envelope,
                                 ModulatorSettingDestination{level, Attenuverter::channel}, 1.0);
        (void)project.add_offset(ModuleOutput(level, Attenuverter::mix),
                                 EffectSettingDestination{filter, FilterSetting::frequency}, 0.3);
        const ClipId clip = project.create_midi_clip_at(keys, 0, 2 * bar);
        for (int n = 0; n < 8; ++n) {
            project.add_midi_note(clip, {.pitch = static_cast<std::uint8_t>(50 + 2 * n),
                                         .start = n * beat,
                                         .length = beat / 2});
        }
    });
    song.open.grid.select_track(*song.open.grid.track_position(keys));
    const ModulationDestination cutoff = EffectSettingDestination{filter, FilterSetting::frequency};
    std::vector<std::pair<Tick, double>> played;
    VoltageModel voltage(song.session, song.open.modulation);
    voltage.open(ModuleOutput(level, Attenuverter::mix), {.track = keys});
    const auto record = [&](VoltageModel::As as) {
        voltage.set_as(as);
        // The track of its own first; into a clip it may go elsewhere too.
        REQUIRE(voltage.into().size() == (as == VoltageModel::As::clip ? 2 : 1));
        REQUIRE(voltage.chosen() == 0);
        REQUIRE(voltage.set_armed(true).empty());
        played.clear();
        song.session.recorder().toggle();
        REQUIRE(song.engine.transport().play());
        for (std::size_t n = 0; n < 380; ++n) { // almost two bars
            (void)song.run(480);
            if (const auto now = song.engine.modulated(cutoff)) {
                played.emplace_back(song.engine.transport().state().tick, *now);
            }
        }
        song.session.recorder().toggle();
        std::optional<RecordModel::Result> result;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!(result = song.session.recorder().take_result())) {
            REQUIRE(std::chrono::steady_clock::now() < end);
            (void)song.run(480);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        INFO(result->message);
        CHECK(result->message.starts_with("Recorded into"));
        (void)song.engine.transport().stop();
        (void)song.engine.transport().stop();
        (void)song.run(4'800);
        REQUIRE(song.engine.transport().locate(0));
        (void)song.run(480);
    };
    record(VoltageModel::As::clip);
    const auto& placed = song.project().track(keys).timeline;
    REQUIRE(placed.size() == 1);
    REQUIRE(placed.front().clip->curves.size() == 1);
    // The curve has the cables of what it was recorded from.
    const auto& moved = song.project().amounts();
    CHECK(std::ranges::any_of(moved, [&](const ModulationAmount& cable) {
        return cable.source == ModulationSource(placed.front().clip->curves.front().source)
               && cable.destination == cutoff;
    }));
    CHECK(placed.front().clip->curves.front().points->size() > 20);
    if (voltage.armed()) {
        REQUIRE(voltage.set_armed(false).empty());
    }

    // The same again into a lane, from the modules.
    CHECK(song.session.undo());
    (void)song.run(480);

    record(VoltageModel::As::lane);
    REQUIRE(played.size() > 300);
    song.edit([&] {
        song.project().remove_modulator(level);
        song.project().remove_modulator(envelope);
    });
    const AutomationLane* const lane = song.project().lane(cutoff);
    REQUIRE(lane != nullptr);
    const auto range =
        destination_reach(song.project(), {.plugins = nullptr, .cv_span = {}}, cutoff)->range;
    double low = 1e9;
    double high = 0.0;
    double apart = 0.0; // in octaves
    for (const auto& [tick, value] : played) {
        if (tick > 15 * bar / 8) {
            continue;
        }
        low = std::min(low, value);
        high = std::max(high, value);
        // The engine tells of the last frame of a block, a frame before that tick.
        const double is = range.value_at(travel_at(lane->points(), range, tick - 3));
        apart = std::max(apart, std::abs(std::log2(is / value)));
    }
    CHECK(high / low > 2.0);
    CHECK(apart < 0.05);
}

TEST_CASE("Acceptance scenario 79: a Project with all of this is saved, moved and opened without "
          "its controllers",
          "[app][PRJ-54][PRJ-55][MAP-4][acceptance][scenario-79]")
{
    Stage stage;
    Bench& bench = stage.bench;
    bench.clicks(0, 8);
    const auto file = bench.folder.path() / "level.wav";
    write_file(file, float_wav_file(48'000, {std::vector<float>(2 * second, 0.5F)}));
    TrackId keys{};
    TrackId drums{};
    DeviceId filter{};
    stage.edit([&] {
        Project& project = bench.project();
        keys = project.add_midi_track("Keys");
        drums = project.add_audio_track("Drums");
        (void)project.place_clip(
            drums, project.read_audio_clip(file, false, MediaStorage::copy), bar);
        (void)project.add_device(drums, EffectDevice::of(EffectKind::saturator));
        // Notes with odds and expression, a groove, a scale and a tuning.
        const ClipId clip = project.create_midi_clip(keys, 0).id;
        project.add_midi_note(clip, {.pitch = 60, .length = beat, .chance = 40, .repeats = 3});
        project.add_midi_note(
            clip, {.pitch = 64,
                   .start = beat,
                   .length = beat,
                   .group = 2,
                   .release = 9,
                   .curves = NoteCurves().with(NoteExpressionKind::bend,
                                               {{.tick = 0, .value = 0.0}, {.tick = beat, .value = 2.0}})});
        const GrooveId groove =
            project.add_groove({.name = "Mine", .steps = {{}, {.move = 4'000, .velocity = -9}}});
        project.set_clip_groove(clip, GrooveUse{.groove = groove});
        project.set_scale(Scale{.root = 2, .steps = 0b0101'1010'1101});
        project.set_tuning(ChosenTuning(TuningSettings{
            .scale = TuningSettings::File{"Fives", "Fives\n5\n240.\n480.\n720.\n960.\n2/1\n"}}));
        project.set_track_bend_range(keys, 2.0);
        for (const EffectKind kind : {EffectKind::chord, EffectKind::scale, EffectKind::arpeggiator}) {
            (void)project.add_device(keys, EffectDevice::of(kind));
        }
        for (const EffectKind kind : {EffectKind::gate, EffectKind::distortion, EffectKind::chorus,
                                      EffectKind::phaser, EffectKind::flanger, EffectKind::limiter}) {
            (void)project.add_device(bench.song, EffectDevice::of(kind));
        }
        filter = project.add_device(bench.song, EffectDevice::of(EffectKind::filter));
        // Mappings, the crossfader and places.
        (void)project.add_controller_mapping(
            {.port = "Desk",
             .control = {.number = 21},
             .destination = EffectSettingDestination{filter, FilterSetting::frequency},
             .minimum = 200.0,
             .maximum = 2'000.0});
        (void)project.add_pad_mapping({.port = "Desk",
                                       .control = {.kind = ControlKind::note, .number = 36},
                                       .last = 37,
                                       .track = bench.song,
                                       .scene = project.scenes().at(0).id,
                                       .across = 2});
        project.set_crossfade_side(drums, CrossfadeSide::b);
        project.set_crossfader(-0.25);
        (void)project.add_place(bar, "Verse");
        project.set_place_stops(project.add_place(3 * bar, "End"), true);
    });
    Freezer freezer(bench.session->editor(), bench.engine);
    REQUIRE(freezer.begin({drums}).empty());
    bench.run_until([&] {
        CHECK(freezer.poll().empty());
        return !freezer.running();
    });
    REQUIRE(bench.project().track(drums).frozen);

    // Of the computer's own there is nothing in it.
    const std::string before = project_document(bench.project());
    bench.engine.set_cued(drums, true);
    bench.engine.cue_output().set_mix(0.5);
    bench.run(512);
    CHECK(project_document(bench.project()) == before);

    // What is frozen is in use, whoever asks.
    MediaInUse used(bench.project().folder());
    used.add(bench.project());
    const auto unused = used.unused();
    CHECK(std::ranges::none_of(unused, [](const UnusedMedia& each) {
        return each.stored.string().find("frozen") != std::string::npos;
    }));

    bench.session->save_as(bench.folder.path() / "Saved");
    const std::string saved = project_document(bench.project());
    const Project again = open_project(bench.folder.path() / "Saved");
    CHECK(project_document(again) == saved);
    CHECK(again.tracks_to_freeze_again().empty());
    bench.session->save_as(bench.folder.path() / "Elsewhere");
    std::filesystem::rename(bench.folder.path() / "Elsewhere", bench.folder.path() / "Moved");

    // On a computer without the controller.
    Engine bare;
    TempFolder settings;
    ProjectSession there{bare, bench.folder.path() / "scratch"};
    there.open(bench.folder.path() / "Moved");
    const PluginCatalog catalog;
    ProjectModels models{there, bare, catalog, settings.path()};
    OpenProjectModels& open = models.open();
    CHECK(project_document(there.project()) == project_document(bench.project()));
    CHECK(there.project().tracks_to_freeze_again().empty());
    CHECK(there.project().track(drums).frozen);
    const auto rows = open.controllers.rows();
    REQUIRE(rows.size() == 2);
    for (const auto& row : rows) {
        CHECK(row.missing);
        CHECK(row.port.find("Desk") != std::string::npos);
    }
    // What was frozen comes back as it was.
    there.project().unfreeze(drums);
    CHECK(there.project().track(drums).devices.size() == 1);
}
