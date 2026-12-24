// SPDX-License-Identifier: AGPL-3.0-or-later

// Audio from one track to another, as the Project holds it, saves it and takes it
// back: an Audio Track's input (TRK-23, TRK-24, TRK-25), an output to an Audio Track
// (TRK-20), and the loops neither may close (TRK-27). How it plays is in
// tests/engine/track_input_playback_test.cpp.

#include "../support/arrange.hpp"
#include "reopened.hpp"

#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using evenflow::test::set_track_group;
using evenflow::test::reopened;

namespace {

// kick, bass, Drums {snare}, echo (a Return)
struct Tracks {
    Project project{std::filesystem::temp_directory_path(), 2};
    TrackId kick = project.add_audio_track("kick");
    TrackId bass = project.add_audio_track("bass");
    TrackId drums = project.add_group("Drums");
    TrackId snare = project.add_midi_track("snare");
    TrackId echo = project.add_return("echo");

    Tracks() { set_track_group(project, snare, drums); }
};

} // namespace

TEST_CASE("An Audio Track's input takes another track at a tap point",
          "[engine][TRK-23][TRK-24][TRK-25][PRJ-2]")
{
    Tracks tracks;
    Project& project = tracks.project;
    for (const Track& track : project.tracks()) {
        CHECK(track.audio_input == AudioInput{});
        CHECK_FALSE(track.audio_input.track);
        CHECK(track.audio_input.tap == TapPoint::after_effects);
        CHECK(track.audio_input.monitor == InputMonitor::on);
    }
    CHECK_THAT(project_document(project), !ContainsSubstring("audio_input"));

    // Any track but itself, at any of the three points.
    project.set_track_input(tracks.bass, tracks.snare, TapPoint::before_effects);
    project.set_track_input(tracks.kick, tracks.drums);
    CHECK(project.track(tracks.bass).audio_input
          == AudioInput{.track = tracks.snare, .tap = TapPoint::before_effects, .monitor = InputMonitor::on});
    CHECK(project.track(tracks.kick).audio_input.tap == TapPoint::after_effects);
    project.set_input_monitor(tracks.kick, InputMonitor::off);
    CHECK(project.track(tracks.kick).audio_input.monitor == InputMonitor::off);
    const Project opened = reopened(project);
    for (const Track& track : project.tracks()) {
        CHECK(opened.track(track.id).audio_input == track.audio_input);
    }
    CHECK(project_document(opened) == project_document(project));
    project.set_track_input(tracks.bass, tracks.echo, TapPoint::after_strip);
    CHECK(reopened(project).track(tracks.bass).audio_input.tap == TapPoint::after_strip);
    const TrackId copy = project.duplicate_track(tracks.bass);
    CHECK(project.track(copy).audio_input == project.track(tracks.bass).audio_input);

    // None again; the monitor stays as it was set.
    project.set_track_input(tracks.kick, std::nullopt);
    CHECK(project.track(tracks.kick).audio_input
          == AudioInput{.track = std::nullopt, .tap = TapPoint::after_effects, .monitor = InputMonitor::off});

    CHECK_THROWS_AS(project.set_track_input(tracks.snare, tracks.kick), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_input(tracks.drums, tracks.kick), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_input(tracks.echo, tracks.kick), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_input(tracks.kick, tracks.kick), std::invalid_argument);
    CHECK_THROWS_AS(project.set_input_monitor(tracks.snare, InputMonitor::off), std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_input(tracks.kick, TrackId{999}), std::out_of_range);
    CHECK_THROWS_AS(project.set_track_input(TrackId{999}, tracks.kick), std::out_of_range);
    CHECK_FALSE(project.track(tracks.kick).audio_input.track);
}

TEST_CASE("A track's output may be an Audio Track", "[engine][TRK-20][TRK-23]")
{
    Tracks tracks;
    Project& project = tracks.project;
    project.set_track_output(tracks.kick, AudioOutput::to_track(tracks.bass));
    project.set_track_output(tracks.drums, AudioOutput::to_track(tracks.bass));
    project.set_track_output(tracks.echo, AudioOutput::to_track(tracks.kick));
    CHECK(project.track(tracks.kick).audio_output.kind == AudioOutput::Kind::track);
    CHECK(project.track(tracks.kick).audio_output.track == tracks.bass);
    const Project opened = reopened(project);
    for (const Track& track : project.tracks()) {
        CHECK(opened.track(track.id).audio_output == track.audio_output);
    }
    CHECK(project_document(opened) == project_document(project));

    // Only an Audio Track has an input, and none is its own.
    for (const TrackId to : {tracks.snare, tracks.drums, tracks.echo}) {
        CHECK_THROWS_AS(project.set_track_output(tracks.bass, AudioOutput::to_track(to)),
                        std::invalid_argument);
    }
    CHECK_THROWS_AS(project.set_track_output(tracks.bass, AudioOutput::to_track(tracks.bass)),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_output(tracks.bass, AudioOutput::to_track(TrackId{999})),
                    std::out_of_range);
    CHECK(project.track(tracks.bass).audio_output == AudioOutput{});
}

TEST_CASE("An input or output that would close a loop is refused, and says why",
          "[engine][TRK-27]")
{
    Tracks tracks;
    Project& project = tracks.project;
    project.set_track_output(tracks.kick, AudioOutput::to_track(tracks.bass));
    CHECK(project.loop_of_output(tracks.kick, AudioOutput::to_track(tracks.bass)).empty());
    CHECK(project.loop_of_input(tracks.kick, tracks.drums).empty());

    // kick goes to bass, so bass cannot go to kick, nor be kick's input.
    CHECK(project.loop_of_output(tracks.bass, AudioOutput::to_track(tracks.kick))
          == std::vector{tracks.bass, tracks.kick});
    CHECK(project.loop_of_input(tracks.kick, tracks.bass)
          == std::vector{tracks.bass, tracks.kick});
    CHECK_THROWS_AS(project.set_track_output(tracks.bass, AudioOutput::to_track(tracks.kick)),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_input(tracks.kick, tracks.bass), std::invalid_argument);
    CHECK(project.track(tracks.bass).audio_output == AudioOutput{});
    CHECK(project.track(tracks.kick).audio_input == AudioInput{});

    // A Group's sound is what it holds: what goes into it cannot take it in.
    project.set_track_output(tracks.kick, AudioOutput{});
    project.set_track_input(tracks.bass, tracks.drums);
    CHECK_THROWS_AS(set_track_group(project, tracks.bass, tracks.drums), std::invalid_argument);
    // A new Group goes where the first track is, in Drums.
    const TrackId pad = project.add_audio_track("pad");
    project.set_track_input(pad, tracks.drums);
    CHECK_THROWS_AS(project.group_tracks({tracks.snare, pad}, "All"), std::invalid_argument);
    CHECK_FALSE(project.track(pad).group);
    CHECK(project.track(tracks.snare).group == tracks.drums);
    CHECK(project.tracks().size() == 6);
    // Where the first track is not in a Group, nor is the new Group.
    CHECK(project.track(project.group_tracks({tracks.bass, pad}, "Both")).group == std::nullopt);
    project.ungroup(project.track(tracks.bass).group.value());
    project.remove_track(pad);
    set_track_group(project, tracks.kick, tracks.drums);
    CHECK(project.loop_of_output(tracks.bass, AudioOutput::to_track(tracks.kick))
          == std::vector{tracks.bass, tracks.kick, tracks.drums});
    CHECK_THROWS_AS(project.set_track_output(tracks.bass, AudioOutput::to_track(tracks.kick)),
                    std::invalid_argument);
    // One with an output of its own adds nothing to its Group.
    project.set_track_output(tracks.kick, AudioOutput::sends_only());
    project.set_track_output(tracks.bass, AudioOutput::to_track(tracks.kick));
    CHECK(project.loop_of_output(tracks.kick, AudioOutput{})
          == std::vector{tracks.kick, tracks.drums, tracks.bass});
    CHECK_THROWS_AS(project.set_track_output(tracks.kick, AudioOutput{}), std::invalid_argument);

    // Sends may close loops (SEND-6).
    project.set_send_level(tracks.kick, tracks.echo, -6.0);
    CHECK(project.loop_of_output(tracks.echo, AudioOutput::to_track(tracks.kick)).empty());
    project.set_track_output(tracks.echo, AudioOutput::to_track(tracks.kick));
    CHECK(project.loop_of_input(tracks.kick, tracks.echo).empty());

    CHECK_THROWS_AS((void)project.loop_of_input(tracks.bass, TrackId{999}), std::out_of_range);
}

TEST_CASE("What is removed is taken out of the outputs and inputs it was in",
          "[engine][TRK-20][TRK-23][GRP-2]")
{
    Tracks tracks;
    Project& project = tracks.project;
    project.set_track_output(tracks.kick, AudioOutput::to_track(tracks.bass));
    project.set_track_input(tracks.kick, tracks.snare, TapPoint::before_effects);
    project.remove_track(tracks.bass);
    CHECK(project.track(tracks.kick).audio_output == AudioOutput{});
    CHECK(project.track(tracks.kick).audio_input.track == tracks.snare);
    project.remove_track(tracks.drums); // and snare in it
    CHECK_FALSE(project.track(tracks.kick).audio_input.track);
    CHECK(project.track(tracks.kick).audio_input.tap == TapPoint::before_effects);

    Tracks again;
    again.project.set_track_input(again.kick, again.drums);
    again.project.ungroup(again.drums);
    CHECK_FALSE(again.project.track(again.kick).audio_input.track);
}

TEST_CASE("An Audio Track's input takes a further output of a plugin",
          "[engine][PLG-60][TRK-23][TRK-27][PRJ-2][PRJ-30]")
{
    Tracks tracks;
    Project& project = tracks.project;
    PluginInfo drums;
    drums.format = PluginFormat::vst3;
    drums.id = "drums";
    drums.name = "Drums";
    drums.features = {"Instrument"};
    const DeviceId plugin = project.set_instrument(tracks.snare, drums);
    const DeviceId effect =
        project.add_device(tracks.snare, EffectDevice::of(EffectKind::utility));
    project.set_input_monitor(tracks.kick, InputMonitor::off);
    const ProjectSnapshot before = project.snapshot();
    project.set_track_input(tracks.kick, tracks.snare, PluginOutput{.device = plugin, .number = 2});
    const AudioInput taken{.track = tracks.snare,
                           .tap = TapPoint::after_effects,
                           .monitor = InputMonitor::off,
                           .output = PluginOutput{.device = plugin, .number = 2}};
    CHECK(project.track(tracks.kick).audio_input == taken);
    const Project opened = reopened(project);
    CHECK(opened.track(tracks.kick).audio_input == taken);
    CHECK(project_document(opened) == project_document(project));
    CHECK(project.track(project.duplicate_track(tracks.kick)).audio_input == taken);

    const std::string document = project_document(project);
    const auto refused = [&](const std::string& from, const std::string& to,
                             const std::string& why) {
        std::string changed = document;
        const std::size_t at = changed.find(from);
        REQUIRE(at != std::string::npos);
        changed.replace(at, from.size(), to);
        CHECK_THROWS_MATCHES(read_project_document(changed, project.folder()), std::runtime_error,
                             MessageMatches(ContainsSubstring(why)));
    };
    refused(R"("output": 2)", R"("output": 0)", "count from 1");
    const auto number = [](auto id) { return std::to_string(static_cast<std::uint64_t>(id)); };
    refused(R"("device": )" + number(plugin) + R"(, "output")",
            R"("device": )" + number(effect) + R"(, "output")", "no such plugin");

    // Only of a plugin on that track, and not where the sound would come back.
    CHECK_THROWS_AS(project.set_track_input(tracks.bass, tracks.snare, {effect, 1}),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_input(tracks.bass, tracks.snare, {plugin, 0}),
                    std::invalid_argument);
    CHECK_THROWS_AS(project.set_track_input(tracks.bass, tracks.kick, {plugin, 1}),
                    std::out_of_range);
    CHECK_THROWS_AS(project.set_track_input(tracks.echo, tracks.snare, {plugin, 1}),
                    std::invalid_argument);
    project.set_track_output(tracks.bass, AudioOutput::to_track(tracks.kick));
    drums.features = {"Fx"};
    const DeviceId on_kick = project.add_plugin_effect(tracks.kick, drums);
    CHECK_THROWS_AS(project.set_track_input(tracks.bass, tracks.kick, {on_kick, 1}),
                    std::invalid_argument);
    CHECK(project.track(tracks.bass).audio_input == AudioInput{});

    // Without the plugin there is no input (TRK-23), and undo brings both back.
    const ProjectSnapshot with = project.snapshot(&before);
    SECTION("removed") { project.remove_device(tracks.snare, plugin); }
    SECTION("removed as the Instrument") { project.remove_instrument(tracks.snare); }
    SECTION("replaced")
    {
        drums.features = {"Instrument"};
        (void)project.set_instrument(tracks.snare, drums);
    }
    SECTION("removed with its track") { project.remove_track(tracks.snare); }
    CHECK(project.track(tracks.kick).audio_input == AudioInput{.monitor = InputMonitor::off});
    project.restore(with);
    CHECK(project.track(tracks.kick).audio_input == taken);

    // Another choice takes its place.
    project.set_track_input(tracks.kick, tracks.snare, TapPoint::after_strip);
    CHECK_FALSE(project.track(tracks.kick).audio_input.output);
}

TEST_CASE("An Audio Track's input may be a hardware input, by its name",
          "[engine][TRK-31][TRK-32][TRK-34][PRJ-2]")
{
    Tracks tracks;
    Project& project = tracks.project;
    CHECK_FALSE(project.track(tracks.kick).can_record());
    CHECK(project.track(tracks.snare).can_record()); // a MIDI Track
    CHECK_FALSE(project.track(tracks.drums).can_record());
    CHECK_FALSE(project.track(tracks.echo).can_record());

    // Two may take the same one. It is heard while the track is armed.
    project.set_hardware_input(tracks.kick, "Mic \"A\" ü");
    project.set_hardware_input(tracks.bass, "Mic \"A\" ü");
    const AudioInput taken{.monitor = InputMonitor::automatic, .hardware = "Mic \"A\" ü"};
    CHECK(project.track(tracks.kick).audio_input == taken);
    CHECK(project.track(tracks.bass).audio_input == taken);
    CHECK(project.track(tracks.kick).can_record());
    CHECK(reopened(project).track(tracks.kick).audio_input == taken);
    CHECK(project_document(reopened(project)) == project_document(project));

    // Another hardware input keeps the monitor; another kind of input begins with its own.
    project.set_input_monitor(tracks.kick, InputMonitor::off);
    project.set_hardware_input(tracks.kick, "Line");
    CHECK(project.track(tracks.kick).audio_input
          == AudioInput{.monitor = InputMonitor::off, .hardware = "Line"});
    CHECK(reopened(project).track(tracks.kick).audio_input
          == project.track(tracks.kick).audio_input);
    project.set_track_input(tracks.kick, tracks.snare);
    CHECK(project.track(tracks.kick).audio_input == AudioInput{.track = tracks.snare});
    project.set_input_monitor(tracks.kick, InputMonitor::off);
    project.set_hardware_input(tracks.kick, "Line");
    CHECK(project.track(tracks.kick).audio_input
          == AudioInput{.monitor = InputMonitor::automatic, .hardware = "Line"});
    project.set_track_input(tracks.kick, std::nullopt);
    CHECK(project.track(tracks.kick).audio_input == AudioInput{});

    CHECK_THROWS_AS(project.set_hardware_input(tracks.kick, ""), std::invalid_argument);
    CHECK_THROWS_AS(project.set_hardware_input(tracks.snare, "Line"), std::invalid_argument);
    CHECK_THROWS_AS(project.set_hardware_input(tracks.echo, "Line"), std::invalid_argument);
    CHECK_THROWS_AS(project.set_hardware_input(TrackId{999}, "Line"), std::out_of_range);
}

TEST_CASE("Undo puts a track's input back", "[engine][TRK-23][PRJ-30]")
{
    Tracks tracks;
    Project& project = tracks.project;
    const ProjectSnapshot before = project.snapshot();
    project.set_track_input(tracks.kick, tracks.bass, TapPoint::after_strip);
    project.set_input_monitor(tracks.kick, InputMonitor::off);
    const ProjectSnapshot after = project.snapshot(&before);
    project.restore(before);
    CHECK(project.track(tracks.kick).audio_input == AudioInput{});
    project.restore(after);
    CHECK(project.track(tracks.kick).audio_input
          == AudioInput{.track = tracks.bass, .tap = TapPoint::after_strip, .monitor = InputMonitor::off});
}

TEST_CASE("A document with an input or output that makes no sense is refused",
          "[engine][TRK-20][TRK-23][TRK-27]")
{
    Tracks tracks;
    Project& project = tracks.project;
    project.set_track_input(tracks.kick, tracks.bass, TapPoint::after_strip);
    const std::string document = project_document(project);
    const std::string written =
        R"("audio_input": {"track": )" + std::to_string(static_cast<std::uint64_t>(tracks.bass))
        + R"(, "tap": "after_strip", "monitor": "on"})";
    const std::size_t at = document.find(written);
    REQUIRE(at != std::string::npos);
    const auto with = [&](const std::string& routes) {
        std::string changed = document;
        changed.replace(at, written.size(), routes);
        return changed;
    };
    const auto refused = [&](const std::string& routes, const std::string& why) {
        CHECK_THROWS_MATCHES(read_project_document(with(routes), project.folder()),
                             std::runtime_error, MessageMatches(ContainsSubstring(why)));
    };
    const std::string bass = std::to_string(static_cast<std::uint64_t>(tracks.bass));
    const std::string kick = std::to_string(static_cast<std::uint64_t>(tracks.kick));
    const std::string snare = std::to_string(static_cast<std::uint64_t>(tracks.snare));
    refused(R"("audio_input": {"track": 999, "tap": "after_strip", "monitor": "on"})",
            "there is no track 999");
    refused(R"("audio_input": {"track": )" + kick + R"(, "tap": "after_strip", "monitor": "on"})",
            "an input takes another track");
    refused(R"("audio_input": {"track": )" + bass + R"(, "tap": "later", "monitor": "on"})",
            R"("before_effects", "after_effects" or "after_strip")");
    refused(R"("audio_input": {"track": )" + bass + R"(, "tap": "after_strip", "monitor": true})",
            "monitor");
    refused(R"("audio_input": {"hardware": "", "tap": "after_strip", "monitor": "on"})",
            "names a hardware input");
    refused(R"("audio_input": {"track": )" + bass
                + R"(, "hardware": "Line", "tap": "after_strip", "monitor": "on"})",
            "not both");
    refused(R"("audio_output": {"to": "track", "track": )" + snare + "}",
            "an output to a track goes to an Audio Track");
    refused(R"("audio_output": {"to": "track", "track": )" + kick + "}",
            "an output to a track goes to an Audio Track");
    refused(R"("audio_output": {"to": "track", "track": )" + bass
                + R"(}, "audio_input": {"track": )" + bass
                + R"(, "tap": "after_strip", "monitor": "on"})",
            "closes a loop");
    CHECK(reopened(project).track(tracks.kick).audio_input
          == project.track(tracks.kick).audio_input);
}
