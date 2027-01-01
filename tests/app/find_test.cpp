// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/find.hpp>

#include "../engine/wav_writer.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace evenflow;
using app::find_in;
using app::Found;

namespace {

std::vector<std::string> names(const std::vector<Found>& found)
{
    std::vector<std::string> names;
    for (const Found& each : found) {
        names.push_back(each.name);
    }
    return names;
}

using Names = std::vector<std::string>;

} // namespace

TEST_CASE("Part of a name finds what has it, without regard to case", "[app][UI-77]")
{
    const evenflow::test::TempFolder folder;
    engine::Project project{folder.path()};
    const auto kick = project.add_audio_track("Kick drum");
    const auto drums = project.group_tracks({kick}, "Drums");
    const auto bass = project.add_midi_track("Bass");
    project.add_return("Drum room");
    project.create_midi_clip(bass, 1);
    project.set_clip_name(project.clip_at(bass, 1), "Conundrum");
    project.rename_scene(2, "Big drums");

    CHECK(find_in(project, "").empty());
    CHECK(find_in(project, "   ").empty());
    CHECK(find_in(project, "no such name").empty());
    // Those that begin with it, those with a word that does, and the others.
    CHECK(names(find_in(project, " DRUM "))
          == Names{"Drums", "Drum room", "Kick drum", "Big drums", "Conundrum"});

    const auto found = find_in(project, "drum");
    CHECK(found[0].track == drums);
    CHECK(found[0].what == "Group");
    CHECK(found[1].what == "Return");
    CHECK(found[2].where == "Drums");
    CHECK(found[2].what == "Audio Track");
    CHECK(found[3].kind == Found::Kind::scene);
    CHECK(found[3].where == "Scene 3");
    CHECK(found[4].kind == Found::Kind::clip);
    CHECK(found[4].track == bass);
    CHECK(found[4].where == "Bass, Scene 2");
    CHECK(find_in(project, "main").front().track == engine::main_track);
}

TEST_CASE("A clip on the Timeline is found with its bar", "[app][UI-134]")
{
    const evenflow::test::TempFolder folder;
    engine::Project project{folder.path()};
    const auto bass = project.add_midi_track("Bass");
    constexpr engine::Tick quarter = engine::ticks_per_quarter_note;
    project.set_signature_changes({{.tick = 0, .signature = {4, 4}},
                                   {.tick = 8 * quarter, .signature = {3, 4}}});
    const auto clip = project.create_midi_clip_at(bass, 11 * quarter, 3 * quarter);
    project.set_clip_name(clip, "Fill");
    const auto found = find_in(project, "fill");
    REQUIRE(found.size() == 1);
    CHECK(found[0].where == "Bass, bar 4");
    CHECK(found[0].clip == clip);
    CHECK(found[0].position == 11 * quarter);
}

TEST_CASE("Letters with accents and other alphabets are found without regard to case",
          "[app][UI-77]")
{
    const evenflow::test::TempFolder folder;
    engine::Project project{folder.path()};
    project.add_audio_track("\u00c9tude \u00dcber");
    project.add_audio_track("\u0411\u0430\u0441");
    CHECK(find_in(project, "\u00e9TUDE \u00fcb").size() == 1);
    CHECK(find_in(project, "\u0431\u0410\u0421").size() == 1);
}

TEST_CASE("Devices are found, those in Stacks too, with the way to them", "[app][UI-77]")
{
    const evenflow::test::TempFolder folder;
    engine::Project project{folder.path()};
    const auto track = project.add_audio_track("Pad");
    project.add_device(track, engine::EffectDevice::of(engine::EffectKind::filter));
    auto rack = engine::StackDevice::of(engine::StackRole::effect);
    rack.name = "Space";
    const auto stack = project.add_device(track, rack);
    const auto layer = project.add_layer(track, stack);
    const auto inner = project.add_device_to_layer(
        layer, engine::EffectDevice::of(engine::EffectKind::filter));
    project.add_device(engine::main_track,
                       engine::EffectDevice::of(engine::EffectKind::filter));

    const auto found = find_in(project, "filter");
    REQUIRE(found.size() == 3);
    CHECK(found[0].where == "Pad");
    CHECK(found[1].where == "Pad > Space: " + project.layer(layer)->name);
    CHECK(found[1].device == inner);
    CHECK(found[1].track == track);
    CHECK(found[2].where == "Main");
    CHECK(found[2].track == engine::main_track);
    const auto space = find_in(project, "space");
    REQUIRE(space.size() == 1);
    CHECK(space[0].what == "Stack");
    CHECK(space[0].device == stack);
}

TEST_CASE("Modulators are found by their name or their tag, wherever they are", "[app][UI-77]")
{
    const evenflow::test::TempFolder folder;
    engine::Project project{folder.path()};
    const auto pad = project.add_audio_track("Pad");
    const auto bass = project.add_audio_track("Bass");
    const auto on_pad = project.add_lfo(pad);
    const auto on_bass = project.add_lfo(bass);
    const auto stack =
        project.add_device(bass, engine::StackDevice::of(engine::StackRole::effect));
    const auto in_stack = project.add_lfo(stack);
    const auto of_project = project.add_lfo();

    const auto found = find_in(project, "lfo");
    REQUIRE(found.size() == 4);
    CHECK(found[0].kind == Found::Kind::source);
    CHECK(found[0].modulator == on_pad);
    CHECK(found[0].what == "CV L1");
    CHECK(found[0].where == "Pad");
    CHECK(found[0].track == pad);
    CHECK(found[1].modulator == on_bass);
    CHECK(found[2].modulator == in_stack);
    CHECK(found[2].where == "Bass > Effect Stack");
    CHECK(find_in(project, "project lfo").front().modulator == of_project);
    CHECK(find_in(project, "project lfo").front().where == "Project");

    // The tag is taken as a whole, so that a letter does not list them all.
    const auto second = find_in(project, "l2");
    REQUIRE(second.size() == 1);
    CHECK(second[0].modulator == on_bass);
    CHECK(find_in(project, "L9").empty());

    // The automatic names are short, but the whole word finds them.
    const auto envelope = project.add_envelope(pad);
    REQUIRE(find_in(project, "envel").size() == 1);
    CHECK(find_in(project, "envel")[0].name == "ENV 1");
    CHECK(find_in(project, "env").size() == 1);
    engine::Modulator named = project.modulator(envelope);
    named.name = "Swell";
    project.set_modulator(named);
    CHECK(find_in(project, "envel").empty());
}

TEST_CASE("Takes are found, and Outboards by the tracks that hear them", "[app][UI-155]")
{
    const evenflow::test::TempFolder folder;
    engine::Project project{folder.path()};
    const auto voice = project.add_audio_track("Voice");
    const auto synth = project.add_audio_track("Synth");
    const auto bass = project.add_midi_track("Bass");
    const auto file = folder.write(
        "Verse.wav", evenflow::test::float_wav_file(48'000, {std::vector<float>(48'000, 0.1F)}));
    engine::TimelineClip take = project.read_audio_clip(file, false, engine::MediaStorage::copy);
    take.clip->name = "Verse again";
    take.position = 8 * engine::ticks_per_quarter_note;
    const engine::ClipId id = project.add_takes(voice, {take}).front();
    const auto takes = find_in(project, "again");
    REQUIRE(takes.size() == 1);
    CHECK(takes[0].kind == Found::Kind::take);
    CHECK(takes[0].what == "Take");
    CHECK(takes[0].where == "Voice, bar 3");
    CHECK(takes[0].clip == id);
    CHECK(takes[0].position == take.position);

    project.set_hardware_input(synth, "Rack left");
    engine::EffectDevice gear = engine::EffectDevice::of(engine::EffectKind::hardware_effect);
    gear.cables.output = "To rack";
    project.add_device(engine::main_track, gear);
    const std::vector<engine::Outboard> outboards{{.name = "Desk", .inputs = {0}},
                                                  {.name = "Rack", .outputs = {4}, .inputs = {2}}};
    const std::vector<engine::HardwareInput> inputs{{.name = "Rack left", .left = 2, .right = {}}};
    const std::vector<engine::HardwareOutput> outputs{{.name = "To rack", .left = 4, .right = {}}};
    const auto racks = find_in(project, "rack",
                               {.outboards = outboards, .inputs = inputs, .outputs = outputs});
    REQUIRE(racks.size() == 2);
    CHECK(racks[0].kind == Found::Kind::outboard);
    CHECK(racks[0].what == "Outboard");
    CHECK(racks[0].where == "Synth");
    CHECK(racks[0].track == synth);
    CHECK(racks[1].where == "Main");
    CHECK(find_in(project, "desk", {.outboards = outboards, .inputs = inputs}).empty());
    CHECK(project.track(bass).audio_input.hardware.empty());
}

TEST_CASE("A MIDI effect is found, and said to be one", "[app][UI-169]")
{
    const evenflow::test::TempFolder folder;
    engine::Project project{folder.path()};
    const auto keys = project.add_midi_track("Keys");
    const auto effect =
        project.add_device(keys, engine::EffectDevice::of(engine::EffectKind::arpeggiator));
    const auto found = find_in(project, "arp");
    REQUIRE(found.size() == 1);
    CHECK(found[0].kind == Found::Kind::device);
    CHECK(found[0].what == "MIDI effect");
    CHECK(found[0].where == "Keys");
    CHECK(found[0].device == effect);
}
