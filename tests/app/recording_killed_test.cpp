// SPDX-License-Identifier: AGPL-3.0-or-later

// Kill tests (TEST-20): this program again, that records and is killed at a random moment. What
// it leaves is opened and compared with what was played (REC-34). EVENFLOW_KILLS says how often.

#include "../support/device.hpp"
#include "../support/processes.hpp"
#include "recording_bench.hpp"

#include <evenflow/engine/recording_list.hpp>

#include <catch2/catch_test_macros.hpp>

#include <fcntl.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <vector>

using evenflow::test::set_midi_inputs;

using namespace evenflow::test;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

constexpr float step = 1.0F / 1'048'576.0F; // from one sample to the next, exactly
constexpr double most_lost = 5.0;           // seconds (REC-34)

std::string environment(const char* name)
{
    const char* const value = std::getenv(name);
    return value != nullptr ? value : "";
}

// What the program says of itself, as it is at any moment.
struct Told {
    std::uint64_t frames = 0; // that were played since the start
    std::uint64_t notes = 0;  // pressed and let go
};

} // namespace

TEST_CASE("Records until it is killed", "[.][records-until-killed]")
{
    const fs::path here = environment("EVENFLOW_KILL_FOLDER");
    REQUIRE_FALSE(here.empty());
    Bench bench;
    // The song says on each sample which one it is.
    std::vector<float> ramp(12 * second);
    for (std::size_t n = 0; n < ramp.size(); ++n) {
        ramp[n] = static_cast<float>(n) * step;
    }
    write_file(bench.folder.path() / "ramp.wav", float_wav_file(48'000, {ramp}));
    TrackId keys{};
    set_midi_inputs(bench.engine, {{.name = "Keyboard"}});
    (void)bench.session->editor().edit("Set up", [&] {
        TimelineClip clip = bench.project().read_audio_clip(bench.folder.path() / "ramp.wav", false,
                                                            MediaStorage::copy);
        clip.clip.audio()->declick = false;
        (void)bench.project().place_clip(bench.song, std::move(clip), 0);
        keys = bench.project().add_midi_track("Keys");
        bench.project().set_track_midi_input(keys, MidiInputSource{.port = "Keyboard"});
    });
    (void)bench.armed("Voice", "Mic");
    bench.engine.recorder().arm(keys, true);
    if (environment("EVENFLOW_KILL_SAVED") == "1") {
        bench.session->save_as(bench.folder.path() / "Saved");
    }
    std::ofstream(here / "where") << bench.project().folder().string();
    const int file = ::open((here / "told").c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    REQUIRE(file >= 0);
    bench.start();

    Told told;
    const auto begun = Clock::now();
    auto saved = begun;
    std::uint64_t pressed = 0;
    while (told.frames < 11 * second) {
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        const std::chrono::duration<double> since = Clock::now() - begun;
        while (static_cast<double>(told.frames) < since.count() * 48'000.0) {
            // Ten notes a second, each with another value of the wheel.
            const std::uint64_t now = bench.device->frames_run();
            if (told.frames >= pressed * 4'800) {
                const auto pitch = static_cast<std::uint8_t>(40 + pressed % 40);
                bench.device->send_midi(0, now + 256, MidiMessage::note_on(0, pitch, 90));
                bench.device->send_midi(0, now + 2'656, MidiMessage::note_off(0, pitch));
                bench.device->send_midi(
                    0, now + 256,
                    MidiMessage::control_change(0, 1, static_cast<std::uint8_t>(1 + pressed % 120)));
                ++pressed;
            }
            bench.run(256);
            told.frames = bench.device->frames_run() - bench.started;
            told.notes = told.frames / 4'800;
        }
        REQUIRE(::pwrite(file, &told, sizeof(told), 0) == sizeof(told));
        if (Clock::now() - saved >= std::chrono::seconds(1)) { // as often as the app
            saved = Clock::now();
            bench.session->poll_autosave();
        }
    }
    ::close(file);
}

namespace {

struct Killed {
    support::TempFolder folder{"kill"};
    bool saved = false;
    double after = 0.0; // seconds
    std::unique_ptr<support::ChildProcess> program;
    Clock::time_point begun{};
    bool plays = false;

    Killed(bool in_saved, double seconds) : saved(in_saved), after(seconds)
    {
        std::vector<std::string> variables = support::clean_environment();
        std::erase_if(variables, [](const std::string& each) { return each.starts_with("TMPDIR="); });
        variables.push_back("TMPDIR=" + folder.path().string());
        variables.push_back("EVENFLOW_KILL_FOLDER=" + folder.path().string());
        variables.push_back(std::string("EVENFLOW_KILL_SAVED=") + (saved ? "1" : "0"));
        program = std::make_unique<support::ChildProcess>(support::ChildProcess::Spec{
            .program = fs::read_symlink("/proc/self/exe"),
            .args = {"[records-until-killed]"},
            .working_folder = folder.path(),
            .environment = std::move(variables),
            .log = folder.path() / "log"});
    }
    [[nodiscard]] Told told() const
    {
        Told said;
        std::ifstream in(folder.path() / "told", std::ios::binary);
        in.read(reinterpret_cast<char*>(&said), sizeof(said));
        return in ? said : Told{};
    }
    // Kills it if it is time; whether it is over.
    bool look()
    {
        if (!plays) {
            plays = told().frames > 0;
            begun = Clock::now();
        } else if (std::chrono::duration<double>(Clock::now() - begun).count() >= after) {
            program->kill_now();
            return true;
        }
        return !program->running();
    }
};

const evenflow::engine::Track* named(const Project& project, const std::string& name)
{
    const auto& tracks = project.tracks();
    const auto found = std::ranges::find(tracks, name, &evenflow::engine::Track::name);
    return found != tracks.end() ? &*found : nullptr;
}

// How many seconds of what was played were lost, the most of the sound, the notes and the wheel.
double check(const Killed& killed)
{
    const Told told = killed.told();
    const double sent = static_cast<double>(told.frames) / 48'000.0;
    CAPTURE(killed.saved, killed.after, sent, killed.program->log_tail());
    REQUIRE(told.frames > 0);
    std::string where;
    std::getline(std::ifstream(killed.folder.path() / "where"), where);
    const fs::path folder = where;
    if (!ProjectSession::has_recovery(folder)) {
        CHECK(sent <= most_lost);
        return sent;
    }
    Engine engine;
    ProjectSession session(engine, killed.folder.path() / "other");
    if (killed.saved) {
        session.open_recovered(folder);
    } else {
        session.open_unsaved(folder);
        CHECK(session.untitled());
    }
    CHECK(session.has_unsaved_changes());
    CHECK(session.found_recordings().empty());
    const TempoMap& song = session.project().tempo_map();
    const evenflow::engine::Track* const voice = named(session.project(), "Voice");
    REQUIRE(voice != nullptr);
    double sound = 0.0;
    if (!voice->timeline.empty()) {
        REQUIRE(voice->timeline.size() == 1);
        const TimelineClip& clip = voice->timeline.front();
        constexpr double ticks_a_second = 2.0 * static_cast<double>(beat);
        sound = static_cast<double>(clip.end(song)) / ticks_a_second;
        const AudioClip& of = audio(clip);
        const auto samples = of.audio->channel(0);
        const std::size_t first = of.anchors.front().sample;
        const auto from = static_cast<std::size_t>(
            std::llround(static_cast<double>(clip.position) / ticks_a_second * 48'000.0));
        const std::size_t last = std::min(of.anchors.back().sample, samples.size());
        std::size_t wrong = 0;
        for (std::size_t n = first; n < last; ++n) {
            wrong += samples[n] == static_cast<float>(from + n - first) * step ? 0U : 1U;
        }
        CHECK(wrong == 0);
        CHECK(static_cast<double>(last - first) / 48'000.0 > sound - 0.01);
    }
    const evenflow::engine::Track* const keys = named(session.project(), "Keys");
    REQUIRE(keys != nullptr);
    std::size_t notes = 0;
    std::size_t turns = 0; // of the wheel
    for (const TimelineClip& clip : keys->timeline) {
        notes += clip.clip.midi()->notes.size();
        for (const ControllerCurve& each : clip.clip.midi()->controllers) {
            turns += each.points().size();
        }
    }
    const double lost = std::max(sent - sound,
                                 (static_cast<double>(told.notes) - static_cast<double>(std::min(notes, turns)))
                                     / 10.0);
    CHECK(lost <= most_lost);

    // In the document that was saved, the file is found.
    if (killed.saved) {
        session.open(folder);
        CHECK(session.found_recordings().size() == 1);
    }
    CHECK(fs::exists(folder / "media" / "Voice 1.wav"));
    return lost;
}

} // namespace

TEST_CASE("Killed at any moment, a recording has lost at most five seconds",
          "[app][REC-28][REC-34][PRJ-50][TEST-20][serial][scenario-51]")
{
    const std::string wanted = environment("EVENFLOW_KILLS");
    const int many = wanted.empty() ? 16 : std::stoi(wanted);
    constexpr std::size_t at_once = 8;
    std::mt19937 random(std::random_device{}());
    std::uniform_real_distribution<double> moment(0.1, 8.0);
    std::vector<std::unique_ptr<Killed>> all;
    double worst = 0.0;
    for (int begun = 0; begun < many || !all.empty();) {
        while (begun < many && all.size() < at_once) {
            all.push_back(std::make_unique<Killed>(begun % 2 == 0, moment(random)));
            ++begun;
        }
        for (auto each = all.begin(); each != all.end();) {
            if ((*each)->look()) {
                worst = std::max(worst, check(**each));
                each = all.erase(each);
            } else {
                ++each;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    INFO("The most that was lost: " << worst << " s");
    CHECK(worst <= most_lost);
    if (!wanted.empty()) {
        WARN("Killed " << many << " times; the most that was lost: " << worst << " s");
    }
}
