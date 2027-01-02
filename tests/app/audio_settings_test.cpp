// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/audio_settings.hpp>
#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/main_outputs.hpp>
#include <evenflow/engine/metronome.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using evenflow::app::AudioSettings;
using evenflow::app::ChannelLayout;
using evenflow::app::StereoPair;
using evenflow::engine::MainOutputs;
using evenflow::engine::Metronome;

namespace {

// A fresh directory under the system's temporary one, removed on scope exit.
class TempDir {
public:
    TempDir()
    {
        std::random_device random;
        path_ = std::filesystem::temp_directory_path()
                / ("evenflow-settings-test-" + std::to_string(random()));
        std::filesystem::create_directories(path_);
    }
    ~TempDir()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    [[nodiscard]] const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

AudioSettings customised()
{
    AudioSettings settings;
    settings.device = "hw:CARD=USB,DEV=0";
    settings.sample_rate = 96000.0;
    settings.buffer_frames = 128;
    settings.inputs.set_count(4, "In");
    REQUIRE(settings.inputs.rename_channel(0, "Mic"));
    REQUIRE(settings.inputs.rename_channel(1, "Guitar"));
    REQUIRE(settings.inputs.make_pair(2, 3, "Synth"));
    settings.outputs.set_count(4, "Out");
    REQUIRE(settings.outputs.rename_channel(2, "Cue\tleft\\"));
    REQUIRE(settings.outputs.rename_channel(3, "Cue right"));
    REQUIRE(settings.outputs.make_pair(2, 3, "Cue\nmix"));
    return settings;
}

} // namespace

TEST_CASE("Channels have unique, non-empty names", "[app][IO-4]")
{
    ChannelLayout layout("In", 3);
    CHECK(layout.names() == std::vector<std::string>{"In 1", "In 2", "In 3"});

    CHECK(layout.rename_channel(0, "  Mic  "));
    CHECK(layout.names()[0] == "Mic");
    CHECK_FALSE(layout.rename_channel(1, ""));
    CHECK_FALSE(layout.rename_channel(1, "   "));
    CHECK_FALSE(layout.rename_channel(1, "Mic"));
    CHECK_FALSE(layout.rename_channel(9, "Nowhere"));
    CHECK(layout.names()[1] == "In 2");
    // Keeping its own name is fine.
    CHECK(layout.rename_channel(0, "Mic"));
}

TEST_CASE("Channels pair into stereo channels that tracks can choose", "[app][IO-4]")
{
    ChannelLayout layout("Out", 4);
    REQUIRE(layout.make_pair(0, 1, "Main"));
    REQUIRE(layout.pairs().size() == 1);
    CHECK(layout.pairs()[0].name == "Main");
    CHECK(layout.is_paired(0));
    CHECK(layout.is_paired(1));
    CHECK_FALSE(layout.is_paired(2));

    // Tracks choose the pair, not its halves.
    CHECK(layout.selectable_names() == std::vector<std::string>{"Main", "Out 3", "Out 4"});

    // A channel is in one pair only, a pair needs two channels, names stay unique.
    CHECK_FALSE(layout.make_pair(1, 2, "Overlap"));
    CHECK_FALSE(layout.make_pair(2, 2, "Same"));
    CHECK_FALSE(layout.make_pair(2, 9, "Missing"));
    CHECK_FALSE(layout.make_pair(2, 3, "Main"));
    CHECK_FALSE(layout.make_pair(2, 3, "Out 3"));
    CHECK(layout.make_pair(3, 2, "Cue"));
    CHECK(layout.selectable_names() == std::vector<std::string>{"Main", "Cue"});

    CHECK(layout.rename_pair(1, "Phones"));
    CHECK_FALSE(layout.rename_pair(1, "Main"));
    CHECK_FALSE(layout.rename_pair(5, "x"));

    // Unpairing gives the channels back under their own names.
    layout.remove_pair(0);
    CHECK(layout.selectable_names() == std::vector<std::string>{"Out 1", "Out 2", "Phones"});
    CHECK_FALSE(layout.problem());
}

TEST_CASE("Changing the channel count keeps names and drops broken pairs", "[app][IO-4]")
{
    ChannelLayout layout("Out", 4);
    REQUIRE(layout.rename_channel(0, "Out 5"));
    REQUIRE(layout.make_pair(2, 3, "Cue"));

    layout.set_count(6, "Out");
    CHECK(layout.count() == 6);
    CHECK(layout.names()[0] == "Out 5");
    // New names skip the ones taken.
    CHECK(layout.names()[4] != "Out 5");
    CHECK(layout.names()[5] != layout.names()[4]);
    CHECK_FALSE(layout.problem());

    layout.set_count(3, "Out");
    CHECK(layout.count() == 3);
    CHECK(layout.pairs().empty());
    CHECK_FALSE(layout.problem());
}

TEST_CASE("Output channels are marked as CV outputs with a span", "[app][CV-1][CV-2][IO-4]")
{
    ChannelLayout layout("Out", 4);
    CHECK_FALSE(layout.is_cv(2));
    CHECK_FALSE(layout.cv_span(2));

    // The span defaults to 10 V (CV-2).
    REQUIRE(layout.mark_cv(2));
    CHECK(layout.is_cv(2));
    CHECK(layout.cv_span(2) == 10.0);
    // The UltraLite's line outputs need about 1 V.
    REQUIRE(layout.mark_cv(3, 1.0));
    CHECK(layout.cv_span(3) == 1.0);
    // Marking again changes the span.
    REQUIRE(layout.mark_cv(3, 2.5));
    CHECK(layout.cv_span(3) == 2.5);
    CHECK(layout.cv_marks().size() == 2);

    CHECK_FALSE(layout.mark_cv(9));
    CHECK_FALSE(layout.mark_cv(0, 0.0));
    CHECK_FALSE(layout.mark_cv(0, -1.0));
    CHECK_FALSE(layout.mark_cv(0, std::numeric_limits<double>::infinity()));
    CHECK_FALSE(layout.mark_cv(0, std::numeric_limits<double>::quiet_NaN()));
    CHECK_FALSE(layout.is_cv(0));

    // Projects refer to a CV output by its name (CV-3), which the engine gets.
    REQUIRE(layout.rename_channel(2, "Pitch"));
    const std::vector<evenflow::engine::CvOutput> expected = {{"Pitch", 2, 10.0},
                                                              {"Out 4", 3, 2.5}};
    CHECK(layout.cv_outputs() == expected);

    layout.clear_cv(2);
    CHECK_FALSE(layout.is_cv(2));
    CHECK(layout.cv_marks().size() == 1);
    CHECK_FALSE(layout.problem());
}

TEST_CASE("A CV output cannot be chosen as a track's audio output", "[app][CV-1][IO-4]")
{
    ChannelLayout layout("Out", 6);
    REQUIRE(layout.make_pair(0, 1, "Main"));
    REQUIRE(layout.mark_cv(4));
    CHECK(layout.selectable_names()
          == std::vector<std::string>{"Main", "Out 3", "Out 4", "Out 6"});

    // It cannot be paired into a stereo audio output either, and a paired
    // channel cannot become CV.
    CHECK_FALSE(layout.make_pair(4, 5, "Nope"));
    CHECK_FALSE(layout.make_pair(3, 4, "Nope"));
    CHECK_FALSE(layout.mark_cv(1));
    CHECK(layout.pairs().size() == 1);
    layout.remove_pair(0);
    REQUIRE(layout.mark_cv(1));
    CHECK(layout.selectable_names()
          == std::vector<std::string>{"Out 1", "Out 3", "Out 4", "Out 6"});

    // Unmarking gives it back as an audio output.
    layout.clear_cv(4);
    CHECK(layout.selectable_names()
          == std::vector<std::string>{"Out 1", "Out 3", "Out 4", "Out 5", "Out 6"});
}

TEST_CASE("A track's audio output may be any channel or pair but a CV output",
          "[app][TRK-20][CV-1][IO-4]")
{
    ChannelLayout layout("Out", 6);
    REQUIRE(layout.make_pair(0, 1, "Main"));
    REQUIRE(layout.make_pair(3, 2, "Cue"));
    REQUIRE(layout.mark_cv(4));
    REQUIRE(layout.rename_channel(5, "Sub"));
    const std::vector<evenflow::engine::HardwareOutput> expected = {
        {.name = "Main", .left = 0, .right = 1},
        {.name = "Cue", .left = 3, .right = 2},
        {.name = "Sub", .left = 5, .right = {}},
    };
    CHECK(layout.hardware_channels() == expected);

    AudioSettings settings;
    settings.outputs = layout;
    CHECK(settings.hardware_outputs() == expected);
    // The inputs a track may take (TRK-31) are named in the same way.
    settings.inputs = ChannelLayout("In", 3);
    REQUIRE(settings.inputs.make_pair(0, 1, "Field"));
    CHECK(settings.hardware_inputs()
          == std::vector<evenflow::engine::HardwareInput>{
              {.name = "Field", .left = 0, .right = 1}, {.name = "In 3", .left = 2, .right = {}}});
}

TEST_CASE("Removing channels drops their CV marks", "[app][CV-1]")
{
    ChannelLayout layout("Out", 6);
    REQUIRE(layout.mark_cv(1));
    REQUIRE(layout.mark_cv(5, 1.0));
    layout.set_count(4, "Out");
    CHECK(layout.is_cv(1));
    CHECK(layout.cv_marks().size() == 1);
    CHECK_FALSE(layout.problem());
}

TEST_CASE("CV marks and spans persist in the user's settings, not a Project",
          "[app][CV-1][CV-2][PRJ-5]")
{
    AudioSettings settings = customised();
    settings.outputs.set_count(6, "Out");
    REQUIRE(settings.outputs.mark_cv(4));
    REQUIRE(settings.outputs.mark_cv(5, 0.1 + 0.2));
    REQUIRE(settings.outputs.rename_channel(4, "Pitch"));

    const auto loaded = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(loaded);
    CHECK(*loaded == settings);
    CHECK(loaded->outputs.cv_span(4) == 10.0);
    // A span that is not a round number comes back exactly.
    CHECK(loaded->outputs.cv_span(5) == 0.1 + 0.2);
    CHECK(loaded->outputs.selectable_names()
          == std::vector<std::string>{"Main", "Cue\nmix"});

    // Settings without CV marks, and settings from before them, load unmarked.
    CHECK(AudioSettings{}.outputs.cv_marks().empty());
    const auto old = evenflow::app::audio_settings_from_text("evenflow-audio-settings\t1\n");
    REQUIRE(old);
    CHECK(old->outputs.cv_marks().empty());
}

TEST_CASE("Main's outputs cannot be CV outputs", "[app][CV-1]")
{
    AudioSettings settings;
    settings.outputs.set_count(4, "Out");
    settings.outputs.remove_pair(0);
    REQUIRE(settings.outputs.mark_cv(2));
    CHECK_FALSE(settings.problem());
    REQUIRE(settings.outputs.mark_cv(1));
    CHECK(settings.problem());
    settings.outputs.clear_cv(1);
    CHECK_FALSE(settings.problem());
}

TEST_CASE("Main goes to the first two outputs or to a stereo pair", "[app][TRK-13][IO-4]")
{
    AudioSettings settings;
    CHECK(settings.main_outputs() == MainOutputs{0, 1});
    CHECK(settings.main_output_choices() == std::vector<StereoPair>{{"Main", 0, 1}});

    settings.outputs.set_count(6, "Out");
    REQUIRE(settings.outputs.make_pair(4, 5, "Phones"));
    CHECK(settings.main_output_choices()
          == std::vector<StereoPair>{{"Main", 0, 1}, {"Phones", 4, 5}});
    settings.main_output = {4, 5};
    CHECK(settings.main_outputs() == MainOutputs{4, 5});

    // The first two are a choice without being a pair.
    settings.outputs.remove_pair(0);
    CHECK(settings.main_output_choices()
          == std::vector<StereoPair>{{"Main L + Main R", 0, 1}, {"Phones", 4, 5}});

    // Without its pair, Main is back on the first two, until the pair is back.
    settings.outputs.remove_pair(0);
    CHECK(settings.main_outputs() == MainOutputs{0, 1});
    REQUIRE(settings.outputs.make_pair(4, 5, "Phones"));
    CHECK(settings.main_outputs() == MainOutputs{4, 5});

    // A device with one output plays Main's left side there.
    settings.outputs.set_count(1, "Out");
    CHECK(settings.main_outputs() == MainOutputs{0, 1});
    CHECK(settings.main_output_choices() == std::vector<StereoPair>{{"Main L", 0, 1}});
}

TEST_CASE("The first outputs can be CV while Main goes to another pair", "[app][TRK-13][CV-1]")
{
    AudioSettings settings;
    settings.outputs.set_count(4, "Out");
    settings.outputs.remove_pair(0);
    REQUIRE(settings.outputs.make_pair(2, 3, "Speakers"));
    settings.main_output = {2, 3};
    REQUIRE(settings.outputs.mark_cv(0));
    REQUIRE(settings.outputs.mark_cv(1));
    CHECK_FALSE(settings.problem());
    // They are no choice for Main any more.
    CHECK(settings.main_output_choices() == std::vector<StereoPair>{{"Speakers", 2, 3}});

    settings.outputs.remove_pair(0);
    const auto problem = settings.problem();
    REQUIRE(problem);
    CHECK(problem->find("\"Main L\"") != std::string::npos);
}

TEST_CASE("The metronome goes to Main or to an audio output of its own", "[app][TR-7]")
{
    AudioSettings settings;
    settings.outputs.set_count(4, "Out");
    CHECK(settings.metronome_channel() == Metronome::main_output);
    settings.metronome_output = 3;
    CHECK(settings.metronome_channel() == 3);
    // An output that is gone, or is CV now, carries no clicks: Main does.
    REQUIRE(settings.outputs.mark_cv(3));
    CHECK(settings.metronome_channel() == Metronome::main_output);
    settings.outputs.clear_cv(3);
    settings.outputs.set_count(3, "Out");
    CHECK(settings.metronome_channel() == Metronome::main_output);
}

TEST_CASE("The headphones go to a pair that Main does not go to", "[app][CUE-1][CUE-3]")
{
    AudioSettings settings;
    CHECK(settings.cue_output_choices().empty());
    CHECK_FALSE(settings.cue_outputs());

    settings.outputs.set_count(6, "Out");
    REQUIRE(settings.outputs.make_pair(2, 3, "Speakers"));
    REQUIRE(settings.outputs.make_pair(4, 5, "Phones"));
    CHECK(settings.cue_output_choices()
          == std::vector<StereoPair>{{"Speakers", 2, 3}, {"Phones", 4, 5}});
    settings.metronome_to_cue = true;
    CHECK(settings.metronome_channel() == Metronome::main_output);
    settings.cue_output = {4, 5};
    CHECK(settings.cue_outputs() == MainOutputs{4, 5});
    CHECK(settings.metronome_channel() == Metronome::cue_output);
    CHECK(evenflow::app::audio_settings_from_text(to_text(settings)) == settings);

    // Main takes it over, and it comes back when Main leaves.
    settings.main_output = {4, 5};
    CHECK_FALSE(settings.cue_outputs());
    CHECK(settings.metronome_channel() == Metronome::main_output);
    CHECK(settings.cue_output_choices()
          == std::vector<StereoPair>{{"Main", 0, 1}, {"Speakers", 2, 3}});
    settings.main_output = {0, 1};
    CHECK(settings.cue_outputs());
    settings.outputs.set_count(5, "Out");
    CHECK_FALSE(settings.cue_outputs());
    CHECK_FALSE(settings.problem());

    for (const char* broken : {"cue_output\t2\n", "cue_output\t2\t2\n", "cue_output\t2\tx\n"}) {
        CHECK_FALSE(evenflow::app::audio_settings_from_text(
            std::string("evenflow-audio-settings\t1\noutput\tA\noutput\tB\n") + broken));
    }
}

TEST_CASE("Main's and the metronome's outputs persist in the user's settings, not a Project",
          "[app][TRK-13][TR-7][PRJ-5]")
{
    AudioSettings settings = customised();
    settings.main_output = {2, 3};
    settings.metronome_output = 1;
    const auto loaded = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(loaded);
    CHECK(*loaded == settings);

    // A file from before the choice keeps Main where it was.
    const std::string before = "evenflow-audio-settings\t1\noutput\tA\noutput\tB\n";
    const auto old = evenflow::app::audio_settings_from_text(before);
    REQUIRE(old);
    CHECK(old->main_outputs() == MainOutputs{0, 1});
    CHECK(old->metronome_channel() == Metronome::main_output);

    for (const char* broken : {"main_output\t2\n", "main_output\t2\tthree\n",
                               "main_output\t2\t2\n", "metronome_output\tlast\n"}) {
        CHECK_FALSE(evenflow::app::audio_settings_from_text(before + broken));
    }
}

TEST_CASE("Settings text with a broken CV mark is rejected", "[app][CV-1][CV-2]")
{
    const std::string head = "evenflow-audio-settings\t1\noutput\tA\noutput\tB\noutput\tC\n";
    CHECK(evenflow::app::audio_settings_from_text(head + "output_cv\t2\t10\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "output_cv\t7\t10\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "output_cv\t2\t0\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "output_cv\t2\tmany\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "output_cv\t2\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(
        head + "output_cv\t2\t10\noutput_cv\t2\t5\n"));
    // A CV channel in a pair would be an audio output as well.
    CHECK_FALSE(evenflow::app::audio_settings_from_text(
        head + "output_pair\t1\t2\tP\noutput_cv\t2\t10\n"));
}

TEST_CASE("The default settings are usable", "[app][IO-3][IO-4]")
{
    const AudioSettings settings;
    CHECK_FALSE(settings.problem());
    CHECK(settings.outputs.count() == 2);
    // A stereo Main pair is there from the start, so a track has somewhere to go.
    CHECK(settings.outputs.selectable_names() == std::vector<std::string>{"Main"});
}

TEST_CASE("Only supported sample rates and buffer sizes are accepted", "[app][IO-3]")
{
    for (const double rate : {44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0}) {
        CHECK(evenflow::app::is_supported_sample_rate(rate));
    }
    CHECK_FALSE(evenflow::app::is_supported_sample_rate(22050.0));
    CHECK_FALSE(evenflow::app::is_supported_sample_rate(47999.0));

    CHECK(evenflow::app::is_supported_buffer_size(16));
    CHECK(evenflow::app::is_supported_buffer_size(4096));
    CHECK(evenflow::app::is_supported_buffer_size(100));
    CHECK_FALSE(evenflow::app::is_supported_buffer_size(15));
    CHECK_FALSE(evenflow::app::is_supported_buffer_size(4097));

    AudioSettings settings;
    settings.sample_rate = 22050.0;
    CHECK(settings.problem());
    settings.sample_rate = 48000.0;
    settings.buffer_frames = 8;
    CHECK(settings.problem());

    const std::vector<double> offered = {96000, 8000, 44100, 44100, 12345, 192000};
    CHECK(evenflow::app::supported_rates_among(offered)
          == std::vector<double>{44100, 96000, 192000});
    const std::vector<std::uint32_t> sizes = {512, 8, 64, 8192, 64};
    CHECK(evenflow::app::supported_buffer_sizes_among(sizes)
          == std::vector<std::uint32_t>{64, 512});
}

TEST_CASE("Settings survive a round trip through their text", "[app][IO-4]")
{
    const AudioSettings settings = customised();
    std::string error;
    const auto loaded = evenflow::app::audio_settings_from_text(to_text(settings), &error);
    REQUIRE(loaded);
    CHECK(error.empty());
    CHECK(*loaded == settings);
}

TEST_CASE("The render thread count is kept in the settings, the default unless lowered",
          "[app][RT-3]")
{
    // The default: as many as the engine starts by itself.
    AudioSettings settings;
    CHECK(settings.render_threads == 0);
    settings.render_threads = 3;
    const auto loaded = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(loaded);
    CHECK(loaded->render_threads == 3);

    // A file from before the setting existed loads with the default.
    std::string text = to_text(settings);
    const auto line = text.find("render_threads\t3\n");
    REQUIRE(line != std::string::npos);
    text.erase(line, std::string_view("render_threads\t3\n").size());
    CHECK(evenflow::app::audio_settings_from_text(text)->render_threads == 0);

    // Not a count: refused.
    std::string error;
    text += "render_threads\tmany\n";
    CHECK_FALSE(evenflow::app::audio_settings_from_text(text, &error));
    CHECK(error.find("render thread") != std::string::npos);
    // More than the engine can start is a problem.
    settings.render_threads = evenflow::engine::WorkerPool::max_threads + 1;
    CHECK(settings.problem());
}

TEST_CASE("Channel names and stereo pairs persist in the user's settings file",
          "[app][IO-4]")
{
    const TempDir dir;
    const auto file = dir.path() / "config" / "audio.conf";
    const AudioSettings settings = customised();

    std::string error;
    REQUIRE(evenflow::app::save_audio_settings(file, settings, &error));
    CHECK(error.empty());
    CHECK(std::filesystem::exists(file));

    const auto loaded = evenflow::app::load_audio_settings(file, &error);
    REQUIRE(loaded);
    CHECK(*loaded == settings);
    CHECK(loaded->inputs.selectable_names()
          == std::vector<std::string>{"Mic", "Guitar", "Synth"});
    CHECK(loaded->outputs.pairs().at(1).name == "Cue\nmix");

    // Saving again replaces the file, and leaves no temporary file behind.
    AudioSettings changed = settings;
    changed.buffer_frames = 512;
    REQUIRE(evenflow::app::save_audio_settings(file, changed));
    CHECK(evenflow::app::load_audio_settings(file)->buffer_frames == 512);
    std::size_t files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(file.parent_path())) {
        (void)entry;
        ++files;
    }
    CHECK(files == 1);
}

TEST_CASE("A missing settings file is not an error, a broken one is", "[app][IO-4]")
{
    const TempDir dir;
    std::string error = "stale";
    CHECK_FALSE(evenflow::app::load_audio_settings(dir.path() / "none.conf", &error));
    CHECK(error.empty());

    const auto broken = dir.path() / "broken.conf";
    std::ofstream(broken) << "this is not settings\n";
    CHECK_FALSE(evenflow::app::load_audio_settings(broken, &error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("Audio settings are saved so a crash leaves the old file or the new one",
          "[app][IO-4][CV-3]")
{
    const TempDir dir;
    const auto file = dir.path() / "audio.conf";
    // What a crash in an earlier save left: the same durable write replaces it.
    const auto left_over = evenflow::engine::temporary_name_for(file);
    std::ofstream(left_over) << "half a fi";

    std::string error = "left over";
    REQUIRE(evenflow::app::save_audio_settings(file, customised(), &error));

    CHECK(error.empty());
    CHECK_FALSE(std::filesystem::exists(left_over));
    CHECK(evenflow::app::load_audio_settings(file) == customised());
}

TEST_CASE("Audio settings that cannot be saved say why and leave nothing behind", "[app][IO-4]")
{
    const TempDir dir;
    // The settings "file" is a folder, so it cannot be replaced.
    const auto file = dir.path() / "audio.conf";
    std::filesystem::create_directory(file);

    std::string error;
    CHECK_FALSE(evenflow::app::save_audio_settings(file, AudioSettings{}, &error));

    CHECK(error.find("audio.conf") != std::string::npos);
    const std::filesystem::directory_iterator left(dir.path());
    CHECK(std::distance(begin(left), end(left)) == 1);
}

TEST_CASE("Settings text that breaks the rules is rejected", "[app][IO-3][IO-4]")
{
    std::string error;
    const std::string head = "evenflow-audio-settings\t1\n";
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "rate\t12345\n", &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "buffer\t4\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "rate\tfast\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "input\tA\ninput\tA\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(
        head + "output\tA\noutput\tB\noutput_pair\t0\t5\tP\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text("evenflow-audio-settings\t99\n"));
}

TEST_CASE("Unknown lines and missing keys are tolerated", "[app][IO-4]")
{
    const auto loaded = evenflow::app::audio_settings_from_text(
        "evenflow-audio-settings\t1\nfuture\tthing\nbuffer\t1024\n");
    REQUIRE(loaded);
    CHECK(loaded->buffer_frames == 1024);
    // Not stated, so the default.
    CHECK(loaded->sample_rate == 48000.0);
    CHECK(loaded->outputs == AudioSettings{}.outputs);
}

TEST_CASE("MIDI output ports persist in the user's settings, not a Project",
          "[app][TRK-12][PRJ-5]")
{
    // A fresh setup has one port, so a MIDI Track has somewhere to go.
    CHECK(AudioSettings{}.midi_outputs == std::vector<std::string>{"MIDI Out"});

    AudioSettings settings = customised();
    settings.midi_outputs = {"Synth", "Drums\tkit"};
    const auto loaded = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(loaded);
    CHECK(loaded->midi_outputs == settings.midi_outputs);

    // Saying there are none keeps none; settings from before MIDI keep the default.
    settings.midi_outputs.clear();
    const auto none = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(none);
    CHECK(none->midi_outputs.empty());
    const auto old = evenflow::app::audio_settings_from_text("evenflow-audio-settings\t1\n");
    REQUIRE(old);
    CHECK(old->midi_outputs == std::vector<std::string>{"MIDI Out"});
}

TEST_CASE("MIDI input ports persist in the user's settings too", "[app][TRK-10][PRJ-5]")
{
    // A fresh setup has one port to play into.
    CHECK(AudioSettings{}.midi_inputs == std::vector<std::string>{"MIDI In"});

    AudioSettings settings = customised();
    settings.midi_inputs = {"Keys", "Pads"};
    const auto loaded = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(loaded);
    CHECK(*loaded == settings);

    settings.midi_inputs.clear();
    const auto none = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(none);
    CHECK(none->midi_inputs.empty());
}

TEST_CASE("Settings from before MIDI inputs still load", "[app][TRK-10][IO-4]")
{
    const std::string head = "evenflow-audio-settings\t1\n";
    const auto old = evenflow::app::audio_settings_from_text(head + "midi_output\tSynth\n");
    REQUIRE(old);
    CHECK(old->midi_inputs == std::vector<std::string>{"MIDI In"});

    // The user's own port may already have the new default's name: it keeps it.
    const auto taken = evenflow::app::audio_settings_from_text(head + "midi_output\tMIDI In\n");
    REQUIRE(taken);
    CHECK(taken->midi_outputs == std::vector<std::string>{"MIDI In"});
    CHECK(taken->midi_inputs.empty());
}

TEST_CASE("MIDI input port names must be usable as port names", "[app][TRK-10][IO-4]")
{
    AudioSettings settings;
    settings.midi_inputs = {"A", "B"};
    CHECK_FALSE(settings.problem());
    for (const std::string name : {"A", "", " B", "Main L", "MIDI Out"}) {
        CAPTURE(name);
        settings.midi_inputs = {"A", name};
        CHECK(settings.problem());
    }
    // As many as the engine takes.
    settings.midi_inputs.clear();
    for (std::size_t n = 0; n < evenflow::engine::DeviceConnections::max_midi_inputs; ++n) {
        settings.midi_inputs.push_back("Port " + std::to_string(n));
    }
    CHECK_FALSE(settings.problem());
    settings.midi_inputs.emplace_back("One more");
    CHECK(settings.problem());
}

TEST_CASE("MIDI output port names must be usable as port names", "[app][TRK-12][IO-4]")
{
    AudioSettings settings;
    settings.midi_outputs = {"A", "B"};
    CHECK_FALSE(settings.problem());
    settings.midi_outputs = {"A", "A"};
    CHECK(settings.problem());
    settings.midi_outputs = {""};
    CHECK(settings.problem());
    settings.midi_outputs = {" A"};
    CHECK(settings.problem());
    // JACK port names are unique across the client, audio channels included.
    settings.midi_outputs = {"Main L"};
    CHECK(settings.problem());
    const std::string head = "evenflow-audio-settings\t1\n";
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "midi_output\tX\nmidi_output\tX\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "midi_output\n"));
}

TEST_CASE("A latency correction is kept by device, rate and buffer size", "[app][LAT-6][LAT-7]")
{
    AudioSettings settings;
    settings.device = "hw:\tUltra";
    CHECK_FALSE(settings.latency_correction(48000.0, 128));
    REQUIRE(settings.set_latency_correction(48000.0, 128, 0.6875));
    REQUIRE(settings.set_latency_correction(48000.0, 1024, 0.5));
    REQUIRE(settings.set_latency_correction(96000.0, 128, -100.0));

    CHECK(settings.latency_correction(48000.0, 128)->ms == 0.6875);
    // Never measured: the nearest, of the same rate if there is one.
    CHECK(settings.latency_correction(48000.0, 256)->buffer_frames == 128);
    CHECK(settings.latency_correction(48000.0, 4096)->buffer_frames == 1024);
    CHECK(settings.latency_correction(96000.0, 1024)->ms == -100.0);
    CHECK(settings.latency_correction(44100.0, 128)->ms == 0.6875);

    CHECK_FALSE(settings.set_latency_correction(48000.0, 128, 100.1));
    CHECK_FALSE(settings.set_latency_correction(48000.0, 128, std::nan("")));
    REQUIRE(settings.set_latency_correction(48000.0, 128, 0.75));
    CHECK(settings.latency_corrections.size() == 3);

    const auto loaded = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(loaded);
    CHECK(*loaded == settings);

    settings.device = "another";
    CHECK_FALSE(settings.latency_correction(48000.0, 128));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(
        to_text(settings) + "latency_correction\tanother\t48000\t128\t101\n"));
}

TEST_CASE("Calibration survives a restart, by device and channel name, and is not a Project's",
          "[app][CV-3][PRJ-5]")
{
    AudioSettings settings = customised();
    settings.outputs.set_count(6, "Out");
    REQUIRE(settings.outputs.mark_cv(4));
    REQUIRE(settings.outputs.mark_cv(5, 1.0));
    REQUIRE(settings.outputs.rename_channel(4, "Pitch\tCV"));
    REQUIRE(settings.outputs.rename_channel(5, "Mod"));

    // Uncalibrated until it is done; the engine gets the identity.
    CHECK(settings.cv_calibration("Pitch\tCV") == evenflow::engine::CvCalibration{});
    CHECK(settings.cv_outputs()[0].calibration == evenflow::engine::CvCalibration{});

    const evenflow::engine::CvCalibration pitch{0.1 + 0.2, 0.98};
    REQUIRE(settings.set_cv_calibration("Pitch\tCV", pitch));
    // Another device's calibration of the same name is kept apart.
    const std::string first_device = settings.device;
    settings.device = "other interface";
    REQUIRE(settings.set_cv_calibration("Pitch\tCV", {-0.5, 1.1}));
    CHECK(settings.cv_calibration("Mod") == evenflow::engine::CvCalibration{});
    settings.device = first_device;

    CHECK(settings.cv_calibration("Pitch\tCV") == pitch);
    const auto for_engine = settings.cv_outputs();
    REQUIRE(for_engine.size() == 2);
    CHECK(for_engine[0].name == "Pitch\tCV");
    CHECK(for_engine[0].calibration == pitch);
    CHECK(for_engine[1].calibration == evenflow::engine::CvCalibration{});

    // The round trip is exact.
    const auto loaded = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(loaded);
    CHECK(*loaded == settings);
    CHECK(loaded->cv_calibration("Pitch\tCV") == pitch);
    CHECK(loaded->cv_outputs()[0].calibration == pitch);

    // Calibrating again replaces.
    REQUIRE(settings.set_cv_calibration("Pitch\tCV", {0.0, 1.0}));
    CHECK(settings.cv_calibrations.size() == 2);

    // Settings from before calibration load uncalibrated.
    const auto old = evenflow::app::audio_settings_from_text("evenflow-audio-settings\t1\n");
    REQUIRE(old);
    CHECK(old->cv_calibrations.empty());
}

TEST_CASE("Pitch tables are kept by device, output and name", "[app][TUN-10][PRJ-5]")
{
    using evenflow::engine::PitchTable;
    AudioSettings settings = customised();
    settings.outputs.set_count(6, "Out");
    REQUIRE(settings.outputs.mark_cv(4));
    REQUIRE(settings.outputs.rename_channel(4, "Pitch\tCV"));
    const PitchTable left{.name = "Osc\tleft", .points = {{-1.0, 0.1 + 0.2}, {1.0, -0.01}}};
    const PitchTable right{.name = "Right", .points = {{0.0, 0.0}, {1.0, 0.02}, {2.0, 0.03}}};
    REQUIRE(settings.set_pitch_table("Pitch\tCV", left));
    REQUIRE(settings.set_pitch_table("Pitch\tCV", right));
    REQUIRE(settings.set_pitch_table("Other", left));
    const std::string first_device = settings.device;
    settings.device = "other interface";
    REQUIRE(settings.set_pitch_table("Pitch\tCV", left));
    settings.device = first_device;
    CHECK(settings.cv_outputs()[0].pitch_tables == std::vector{left, right});

    const auto loaded = evenflow::app::audio_settings_from_text(to_text(settings));
    REQUIRE(loaded);
    CHECK(*loaded == settings);

    // One of the same name is replaced.
    PitchTable again = left;
    again.points[0].added = 0.5;
    REQUIRE(settings.set_pitch_table("Pitch\tCV", again));
    CHECK(settings.pitch_tables_of("Pitch\tCV") == std::vector{again, right});
    CHECK_FALSE(settings.set_pitch_table("Pitch\tCV", {.name = "", .points = left.points}));

    const std::string head = "evenflow-audio-settings\t1\n";
    const std::string good = "pitch_table\td\tA\tOsc\t0\t0\t1\t0.1\n";
    CHECK(evenflow::app::audio_settings_from_text(head + good));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + good + good));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "pitch_table\td\tA\tOsc\t0\t0\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head
                                                        + "pitch_table\td\tA\tOsc\t0\t0\t1\n"));
}

TEST_CASE("A pitch table is renamed and taken away, on its own output and device",
          "[app][DEV-10][TUN-10]")
{
    AudioSettings settings = customised();
    const evenflow::engine::PitchTable left{.name = "Left", .points = {{0.0, 0.0}, {1.0, 0.1}}};
    const evenflow::engine::PitchTable right{.name = "Right", .points = {{0.0, 0.0}, {1.0, 0.2}}};
    REQUIRE(settings.set_pitch_table("A", left));
    REQUIRE(settings.set_pitch_table("A", right));
    REQUIRE(settings.set_pitch_table("B", left));
    evenflow::engine::PitchTable renamed = left;
    renamed.name = "Osc 1";

    REQUIRE(settings.rename_pitch_table("A", "Left", "Osc 1").empty());
    CHECK(settings.pitch_tables_of("A") == std::vector{renamed, right});
    CHECK(settings.pitch_tables_of("B") == std::vector{left});
    CHECK_FALSE(settings.rename_pitch_table("A", "Osc 1", "Right").empty());
    CHECK_FALSE(settings.rename_pitch_table("A", "Osc 1", "").empty());
    CHECK_FALSE(settings.rename_pitch_table("A", "Left", "Again").empty());
    CHECK(settings.rename_pitch_table("A", "Osc 1", "Osc 1").empty());

    REQUIRE(settings.remove_pitch_table("A", "Osc 1").empty());
    CHECK(settings.pitch_tables_of("A") == std::vector{right});
    CHECK_FALSE(settings.remove_pitch_table("A", "Left").empty());
    CHECK(settings.pitch_tables_of("B") == std::vector{left});
}

TEST_CASE("A calibration needs a positive gain and is given once", "[app][CV-3]")
{
    AudioSettings settings;
    CHECK_FALSE(settings.set_cv_calibration("A", {0.0, 0.0}));
    CHECK_FALSE(settings.set_cv_calibration("A", {0.0, -1.0}));
    CHECK_FALSE(settings.set_cv_calibration("A", {std::numeric_limits<double>::quiet_NaN(), 1.0}));
    CHECK(settings.cv_calibrations.empty());

    const std::string head = "evenflow-audio-settings\t1\n";
    CHECK(evenflow::app::audio_settings_from_text(head + "cv_calibration\td\tA\t0.1\t0.9\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "cv_calibration\td\tA\t0.1\t0\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "cv_calibration\td\tA\t0.1\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(head + "cv_calibration\td\tA\tx\t1\n"));
    CHECK_FALSE(evenflow::app::audio_settings_from_text(
        head + "cv_calibration\td\tA\t0\t1\ncv_calibration\td\tA\t1\t1\n"));
    // The same name on another device is not a duplicate.
    CHECK(evenflow::app::audio_settings_from_text(
        head + "cv_calibration\td\tA\t0\t1\ncv_calibration\te\tA\t1\t1\n"));
}
