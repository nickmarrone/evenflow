// SPDX-License-Identifier: AGPL-3.0-or-later

// What a pitch and gate device's voices put out as Modulation Sources, and their
// pitch as a Destination, in the document (CV-17): editing, undo (PRJ-30) and
// saving (PRJ-2, PRJ-3).

#include "device_helpers.hpp"
#include "wav_writer.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::mappings_of;

namespace {

// A MIDI Track whose pitch and gate device has three voices, and an Audio Track
// with a CV level device and an LFO.
struct Document {
    Document()
        : bass(project.add_midi_track("Bass")), audio(project.add_audio_track("Audio")),
          device(project.add_device(
              bass, PitchGateDevice{.voices = std::vector<PitchGateVoiceOutputs>(3)})),
          level(project.add_device(audio, CvLevelDevice{})), lfo(project.add_lfo(audio))
    {
    }

    [[nodiscard]] VoiceSource source(std::size_t voice, VoiceOutput output) const
    {
        return {.device = device, .voice = voice, .output = output};
    }
    void set_voices(std::size_t count)
    {
        set_pitch_gate(project, bass, &PitchGateDevice::voices,
                       std::vector<PitchGateVoiceOutputs>(count));
    }

    TempFolder folder;
    Project project{folder.path(), 0};
    TrackId bass;
    TrackId audio;
    DeviceId device;
    DeviceId level;
    ModulatorId lfo;
};

} // namespace

TEST_CASE("A voice's outputs are Sources and its pitch a Destination", "[engine][CV-17][MOD-10]")
{
    Document document;
    Project& project = document.project;
    const AmountId vibrato =
        project.add_offset(document.lfo, VoicePitchDestination{document.device, 1}, 0.1);
    (void)project.add_offset(document.source(2, VoiceOutput::velocity),
                             CvLevelDestination{document.level}, 0.5);
    // A voice may move its own pitch, and an Amount.
    (void)project.add_offset(document.source(1, VoiceOutput::gate),
                             VoicePitchDestination{document.device, 1}, 1.0);
    (void)project.add_offset(document.source(0, VoiceOutput::pitch), AmountDestination{vibrato},
                             -0.5);
    REQUIRE(mappings_of(project).size() == 4);
    CHECK(mappings_of(project)[0].source == ModulationSource{document.lfo});
    CHECK(mappings_of(project)[1].source
          == ModulationSource{document.source(2, VoiceOutput::velocity)});

    // There is no fourth voice, nor does another kind of Device have any.
    CHECK_THROWS_AS(project.add_offset(document.source(3, VoiceOutput::gate),
                                       TrackVolumeDestination{document.audio}, 0.5),
                    std::out_of_range);
    CHECK_THROWS_AS(
        project.add_offset(document.lfo, VoicePitchDestination{document.device, 3}, 0.5),
        std::out_of_range);
    CHECK_THROWS_AS(project.add_offset(document.lfo, VoicePitchDestination{document.level, 0}, 0.5),
                    std::out_of_range);
    CHECK_THROWS_AS(project.add_offset(VoiceSource{.device = DeviceId{999}},
                                       TrackVolumeDestination{document.audio}, 0.5),
                    std::out_of_range);
    CHECK(mappings_of(project).size() == 4);
}

TEST_CASE("A Range mapping of a voice's pitch stays within an octave either way",
          "[engine][CV-17][MOD-3]")
{
    Document document;
    Project& project = document.project;
    const AmountId amount =
        project.add_offset(document.lfo, VoicePitchDestination{document.device, 0}, 0.1);
    project.set_amount_range(amount, 12.0, -12.0);
    CHECK(mappings_of(project)[0].minimum == 12.0);
    CHECK(mappings_of(project)[0].maximum == -12.0);
    CHECK_THROWS_AS(project.set_amount_range(amount, 0.0, 12.5), std::invalid_argument);
    CHECK_THROWS_AS(
        project.set_amount_range(amount, std::numeric_limits<double>::quiet_NaN(), 1.0),
        std::invalid_argument);
    CHECK(mappings_of(project)[0].maximum == -12.0);
}

TEST_CASE("Voices and the device take the Amounts from and to them along", "[engine][CV-17][MOD-12]")
{
    Document document;
    Project& project = document.project;
    (void)project.add_offset(document.lfo, VoicePitchDestination{document.device, 2}, 0.1);
    const AmountId loose = project.add_offset(document.source(1, VoiceOutput::gate),
                                              TrackVolumeDestination{document.audio}, 0.2);
    (void)project.add_offset(document.lfo, AmountDestination{loose}, 0.3);
    const AmountId stays = project.add_offset(document.source(0, VoiceOutput::gate),
                                              TrackVolumeDestination{document.audio}, 0.4);
    const ProjectSnapshot before = project.snapshot();

    document.set_voices(2);
    CHECK(mappings_of(project).size() == 3);
    document.set_voices(1);
    REQUIRE(mappings_of(project).size() == 1);
    CHECK(mappings_of(project)[0].id == stays);
    // More voices again are new ones.
    document.set_voices(3);
    CHECK(mappings_of(project).size() == 1);

    project.remove_device(document.bass, document.device);
    CHECK(mappings_of(project).empty());

    project.restore(before);
    CHECK(mappings_of(project).size() == 4);
}

TEST_CASE("A duplicated track's voices stand in for the original's", "[engine][CV-17][MOD-11]")
{
    Document document;
    Project& project = document.project;
    // Its own voice on its own volume, the other track's LFO on a voice of its,
    // and its voice on the other track.
    (void)project.add_offset(document.source(1, VoiceOutput::velocity),
                             TrackVolumeDestination{document.bass}, 0.1);
    (void)project.add_offset(document.lfo, VoicePitchDestination{document.device, 2}, 0.2);
    (void)project.add_offset(document.source(0, VoiceOutput::gate),
                             CvLevelDestination{document.level}, 0.3);

    const TrackId copy = project.duplicate_track(document.bass);
    const DeviceId copied = pitch_gate_id(project, copy);
    REQUIRE(copied != document.device);
    std::vector<ModulationAmount> amounts = mappings_of(project);
    REQUIRE(amounts.size() == 5);
    CHECK(amounts[3].source
          == ModulationSource{
              VoiceSource{.device = copied, .voice = 1, .output = VoiceOutput::velocity}});
    CHECK(amounts[3].destination == ModulationDestination{TrackVolumeDestination{copy}});
    CHECK(amounts[4].source == ModulationSource{document.lfo});
    CHECK(amounts[4].destination == ModulationDestination{VoicePitchDestination{copied, 2}});

    // A copy of the other track goes on following the voice that the original does.
    (void)project.duplicate_track(document.audio);
    amounts = mappings_of(project);
    REQUIRE(amounts.size() == 6);
    CHECK(amounts[5].source == ModulationSource{document.source(0, VoiceOutput::gate)});
}

TEST_CASE("Voices as Sources and Destinations are saved and opened", "[engine][CV-17][PRJ-3]")
{
    Document document;
    Project& project = document.project;
    const auto device = std::to_string(static_cast<std::uint64_t>(document.device));
    const ModulationDestination pitch = VoicePitchDestination{document.device, 2};
    (void)project.add_offset(document.source(0, VoiceOutput::pitch), pitch, 0.5);
    (void)project.add_offset(document.source(1, VoiceOutput::gate), pitch, 0.25);
    project.set_amount_range(
        project.add_offset(document.source(2, VoiceOutput::velocity), pitch, 0.5), -0.5, 7.0);
    const std::string written = project_document(project);
    const auto source = [&](const std::string& kind, int voice) {
        return R"("source": {"kind": ")" + kind + R"(", "device": )" + device + R"(, "voice": )"
               + std::to_string(voice) + "}";
    };
    CHECK_THAT(written, ContainsSubstring(source("voice_pitch", 1)));
    CHECK_THAT(written, ContainsSubstring(source("voice_gate", 2)));
    CHECK_THAT(written,
               ContainsSubstring(source("voice_velocity", 3)
                                 + R"(, "destination": {"kind": "voice_pitch", "device": )" + device
                                 + R"(, "voice": 3}, "mode": "range", "minimum": -0.5, "maximum": 7})"));

    const Project opened = read_project_document(written, document.folder.path());
    CHECK(opened.amounts() == project.amounts());
    CHECK(project_document(opened) == written);

    const auto refused = [&](std::string_view from, std::string_view to) {
        INFO(from << " as " << to);
        std::string broken = written;
        const auto at = broken.find(from);
        REQUIRE(at != std::string::npos);
        broken.replace(at, from.size(), to);
        CHECK_THROWS_AS(read_project_document(broken, document.folder.path()), ProjectFileError);
    };
    refused(R"("kind": "voice_gate")", R"("kind": "voice_colour")");
    refused(source("voice_gate", 2), source("voice_gate", 0));
    refused(source("voice_gate", 2), source("voice_gate", 4));  // it has three
    refused(source("voice_gate", 2), source("voice_gate", 17)); // none has
    refused(source("voice_gate", 2), R"("source": {"kind": "voice_gate", "device": 999, "voice": 1})");
    refused(R"("voice": 3}, "mode": "offset")", R"("voice": 4}, "mode": "offset")");
    refused(R"("maximum": 7)", R"("maximum": 12.5)");
}
