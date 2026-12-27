// SPDX-License-Identifier: AGPL-3.0-or-later

// A Project that uses everything milestone 2 adds is saved, opened, autosaved, undone and
// redone as any other (PRJ-41).

#include "../engine/wav_writer.hpp"
#include "../support/arrange.hpp"
#include "../support/device.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::app::ProjectSession;
using evenflow::test::set_track_group;
using evenflow::test::float_wav_file;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;

namespace {

void use_everything(Project& project, const std::filesystem::path& file)
{
    // Tracks: Groups in a Group, Returns in a loop, and every way in and out.
    const TrackId drums = project.add_audio_track("All drums");
    const TrackId bass = project.add_audio_track("The bass");
    const TrackId keys = project.add_midi_track("Keys");
    const TrackId second = project.add_midi_track("More keys");
    const TrackId group = project.group_tracks({drums, bass}, "Band");
    const TrackId outer = project.add_group("Everything");
    set_track_group(project, group, outer);
    const TrackId hall = project.add_return("Hall");
    const TrackId echo = project.add_return("Echo");
    project.set_send_level(drums, hall, -6.0);
    project.set_send_level(group, echo, -9.0);
    project.set_send_pre_fader(group, echo, true);
    project.set_send_level(hall, echo, -12.0);
    project.set_send_level(echo, hall, -12.0);
    project.set_solo_safe(hall, true);
    project.set_track_output(second, AudioOutput::to_hardware("Out 3/4"));
    project.set_track_midi_input(second, MidiInputSource{.track = keys});
    const TrackId taken = project.add_audio_track("Taken in");
    project.set_track_input(taken, keys, TapPoint::before_effects);
    project.set_track_delay(taken, {.amount = -12.5});

    // Clips and Scenes.
    (void)project.import_audio_clip(drums, 0, file);
    (void)project.import_audio_clip(bass, 1, file);
    project.set_clip_launch_mode(project.clip_at(drums, 0), LaunchMode::toggle);
    project.set_clip_legato(project.clip_at(bass, 1), true);
    project.set_stop_mark(bass, 0, false);
    project.set_clip_next_action(project.clip_at(drums, 0),
        {.on = true, .a = {.what = NextChoice::again}, .b = {.what = NextChoice::stop},
         .chance = 80, .times = 3});
    (void)project.create_midi_clip(keys, 0);
    project.add_midi_note(project.clip_at(keys, 0),
        {.pitch = 60, .start = 0, .length = 40'000, .velocity = 90});
    project.set_scene_tempo(1, Tempo::from_bpm(90.0));
    project.set_scene_time_signature(1, TimeSignature{.numerator = 3, .denominator = 4});
    project.set_scene_next_action(0, {.on = true,
                                      .a = {.what = NextChoice::jump,
                                            .scene = project.scenes()[1].id},
                                      .fixed = true,
                                      .length = 8 * ticks_per_quarter_note});

    // Effects, one of which listens to another track, and one in its state B.
    DeviceId squeeze{};
    for (const EffectKind kind : {EffectKind::utility, EffectKind::eq, EffectKind::parametric_eq,
                                  EffectKind::filter, EffectKind::compressor}) {
        squeeze = project.add_device(bass, EffectDevice::of(kind));
    }
    project.set_device(bass, squeeze, &EffectDevice::sidechain,
                       Sidechain{.source = drums, .tap = TapPoint::before_effects});
    project.change_device<EffectDevice>(bass, squeeze, [](EffectDevice& device) {
        device.switch_state();
        device.values[CompressorSetting::threshold] = -30.0;
    });
    (void)project.add_device(hall, EffectDevice::of(EffectKind::reverb));
    (void)project.add_device(echo, EffectDevice::of(EffectKind::delay));

    // Stacks in a Stack, with zones, strips and Macros.
    const DeviceId stack = project.add_device(keys, StackDevice::of(StackRole::instrument));
    const LayerId low = project.add_layer(keys, stack);
    const LayerId high = project.add_layer(keys, stack);
    project.set_layer_zones(low, {.keys = {.low = 0, .high = 60, .fade_high = 5}});
    project.set_layer_zones(high, {.keys = {.low = 55, .high = 127},
                                   .velocities = {.low = 20, .high = 127}});
    const DeviceId voltages = project.add_device_to_layer(low, PitchGateDevice{});
    project.set_layer_strip(high, {.volume_db = -4.0, .pan = 0.3});
    const DeviceId inner = project.add_device_to_layer(high, StackDevice::of(StackRole::effect));
    const LayerId deep = project.add_layer(keys, inner);
    project.set_layer_selector_zone(deep, {.low = 10, .high = 90});
    const DeviceId filter =
        project.add_device_to_layer(deep, EffectDevice::of(EffectKind::filter));
    Macro turned = project.track(keys).device<StackDevice>(stack)->macros.front();
    turned.name = "Brightness";
    turned.value = 0.7;
    project.set_macro(turned);

    // Every kind of Modulator, of every owner, on every new kind of Destination.
    const ModulatorId envelope = project.add_envelope(keys);
    const ModulatorId follower = project.add_follower(bass);
    Modulator listens = project.modulator(follower);
    listens.follower()->source = drums;
    project.set_modulator(listens);
    const ModulatorId steps = project.add_step_sequencer(stack);
    const ModulatorId lfo = project.add_lfo();
    (void)project.add_offset(envelope, VoicePitchDestination{voltages, 0}, 0.1);
    (void)project.add_offset(follower, TrackPanDestination{bass}, -0.4);
    (void)project.add_offset(steps, LayerSelectorDestination{inner}, 0.5);
    (void)project.add_offset(lfo, SendLevelDestination{drums, hall}, 0.2);
    (void)project.add_offset(lfo, ModulatorSettingDestination{envelope, 0}, 0.2);
    (void)project.add_offset(turned.id,
                             EffectSettingDestination{filter, FilterSetting::frequency}, 0.6);
    (void)project.add_offset(NoteValueSource{.track = keys, .value = NoteValue::velocity},
                             LayerSettingDestination{low, LayerSetting::volume}, 0.3);
    project.set_next_actions(false);
}

RenderedChannels play(const Project& project)
{
    Engine engine;
    set_cv_outputs(engine, {{"CV", 2, 10.0}});
    engine.update(project);
    OfflineRenderer renderer(engine, {.sample_rate = 48'000.0,
                                      .max_block_frames = 256,
                                      .output_channels = 3});
    REQUIRE(engine.launch_scene(project.scenes().front().id));
    return renderer.render(24'000);
}

} // namespace

TEST_CASE("A Project with everything of milestone 2 in it is saved, undone and recovered",
          "[app][PRJ-41][acceptance][scenario-22]")
{
    using namespace std::chrono_literals;
    TempFolder scratch;
    TempFolder elsewhere;
    const auto file = scratch.write(
        "tone.wav", float_wav_file(48'000, {std::vector<float>(96'000, 0.25f)}));
    const std::filesystem::path folder = elsewhere.path() / "Song";
    Engine engine;
    Autosaver::Time now{};
    const auto clock = [&now] { return now; };

    std::string saved;
    std::string edited;
    RenderedChannels heard;
    {
        ProjectSession session(engine, scratch.path() / "Untitled", {}, clock);
        // Undone, there is nothing of it left, and redone it is all there.
        const std::string empty = project_document(session.project());
        const std::size_t tracks = session.project().tracks().size();
        const ProjectSnapshot before = session.project().snapshot();
        use_everything(session.project(), file);
        saved = project_document(session.project());
        const ProjectSnapshot after = session.project().snapshot(&before);
        CHECK(saved != empty);
        session.project().restore(before);
        CHECK(session.project().tracks().size() == tracks);
        session.project().restore(after);
        CHECK(project_document(session.project()) == saved);

        session.save_as(folder);
        heard = play(session.project());
        std::filesystem::last_write_time(folder / "project.json",
                                         std::filesystem::file_time_type::clock::now() - 30s);
        session.project().rename_scene(0, "After the save");
        edited = project_document(session.project());
        now += 120s;
        session.poll_autosave();
        session.finish_autosave();
        // It is killed here: nothing more is written.
    }
    ProjectSession next(engine, scratch.path() / "Untitled 2", {}, clock);
    REQUIRE(ProjectSession::has_recovery(folder));
    next.open(folder);
    CHECK(project_document(next.project()) == saved);
    const RenderedChannels again = play(next.project());
    CHECK(again == heard);
    CHECK(std::ranges::any_of(heard[0], [](float sample) { return sample != 0.0f; }));
    next.open_recovered(folder);
    CHECK(project_document(next.project()) == edited);
}

TEST_CASE("A Project from milestone 2 opens, sounds as before, and gets tags that it keeps",
          "[app][MOD-23][acceptance][scenario-28]")
{
    TempFolder scratch;
    TempFolder elsewhere;
    const auto file = scratch.write(
        "tone.wav", float_wav_file(48'000, {std::vector<float>(96'000, 0.25f)}));
    const std::filesystem::path folder = elsewhere.path() / "Song";
    Engine engine;
    ProjectSession made(engine, scratch.path() / "Untitled");
    use_everything(made.project(), file);
    made.save_as(folder);
    const RenderedChannels before = play(made.project());

    // The tags are all that the file has more than milestone 2 wrote.
    const std::filesystem::path document = folder / "project.json";
    const auto text_of = [&document] {
        std::ifstream in(document);
        return std::string{std::istreambuf_iterator<char>(in), {}};
    };
    const std::string old = std::regex_replace(text_of(), std::regex(R"("tag": \d+,?\s*)"), "");
    REQUIRE(old.find("\"tag\"") == std::string::npos);
    std::ofstream(document) << old;

    ProjectSession opened(engine, scratch.path() / "Untitled 2");
    opened.open(folder);
    CHECK(play(opened.project()) == before);
    // Each Modulator and Macro has one, and no two are the same.
    const auto tags = [](const Project& project) {
        std::vector<std::string> found;
        const auto add = [&](const std::vector<Modulator>& modulators) {
            for (const Modulator& modulator : modulators) {
                found.push_back(project.tag_of(modulator.id));
            }
        };
        add(project.modulators());
        for (const Track& track : project.tracks()) {
            add(track.modulators);
            for (const StackDevice* const stack : track.devices_of<StackDevice>()) {
                add(stack->modulators);
                for (const Macro& macro : stack->macros) {
                    found.push_back(project.tag_of(macro.id));
                }
            }
        }
        return found;
    };
    const std::vector<std::string> given = tags(opened.project());
    CHECK(given.size() == 4 + 2 * Macro::new_count);
    CHECK(std::ranges::find(given, "L1") != given.end());
    CHECK(std::ranges::find(given, "M16") != given.end());
    CHECK(std::set(given.begin(), given.end()).size() == given.size());

    opened.save_as(elsewhere.path() / "Song again");
    ProjectSession again(engine, scratch.path() / "Untitled 3");
    again.open(elsewhere.path() / "Song again");
    CHECK(tags(again.project()) == given);
    CHECK(play(again.project()) == before);
}
