// SPDX-License-Identifier: AGPL-3.0-or-later

// The tuner with simulated oscillators in the loopback (TEST-22): each hears its pitch
// output and its gate, and is off, bent, noisy, drifting or dead in its own way. All of them
// are heard on one input.

#include "../engine/device_helpers.hpp"
#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/app/tuner_model.hpp>
#include <evenflow/app/voice_tuner.hpp>
#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <numbers>
#include <random>
#include <string>
#include <utility>
#include <vector>

using evenflow::app::TunerModel;
using evenflow::app::VoiceTuner;
using evenflow::engine::AudioBlock;
using evenflow::engine::AudioCallback;
using evenflow::engine::AudioFormat;
using evenflow::engine::CvOutput;
using evenflow::engine::Engine;
using evenflow::engine::LoopbackDevice;
using evenflow::engine::PitchGateDevice;
using evenflow::engine::PitchGateVoiceOutputs;
using evenflow::engine::PitchTable;
using evenflow::engine::Project;
using evenflow::test::TempFolder;
using evenflow::test::set_cv_outputs;
using Step = VoiceTuner::Step;
using Trouble = VoiceTuner::Trouble;

namespace {

constexpr double rate = 48'000.0;
constexpr std::uint32_t block_frames = 256;
constexpr std::size_t voice_count = 4;
// Main on 0 and 1, then for each voice its pitch and its gate.
constexpr std::size_t channels = 2 + 2 * voice_count;
constexpr double middle_c = 261.6255653005986;
const AudioFormat format{.sample_rate = rate,
                         .max_block_frames = block_frames,
                         .input_channels = channels,
                         .output_channels = channels};

struct Oscillator {
    // Octaves above middle C at a voltage. This one is right.
    std::function<double(double volts)> octaves = [](double volts) { return volts; };
    double vibrato_cents = 0.0;
    double cents_a_minute = 0.0; // it warms up
    double level = 0.2;
    double noise = 0.0;

    double phase = 0.0;
    double open = 0.0;
};

// The gear between the device and the engine: what the engine sends plays the oscillators,
// which are all heard on input 0 one block later.
class Gear final : public AudioCallback {
public:
    explicit Gear(Engine& engine) : engine_(engine) {}

    void prepare(const AudioFormat& stream) override { engine_.prepare(stream); }
    void release() noexcept override { engine_.release(); }
    void process(const AudioBlock& block) noexcept override
    {
        std::vector<float> sound(block.frames);
        for (std::size_t n = 0; n < block.frames; ++n) {
            double sum = 0.0;
            for (std::size_t v = 0; v < voices.size(); ++v) {
                sum += play(voices[v], static_cast<double>(block.inputs[2 + 2 * v][n]) * 10.0,
                            static_cast<double>(block.inputs[3 + 2 * v][n]) * 10.0);
            }
            sound[n] = static_cast<float>(sum);
            seconds += 1.0 / rate;
        }
        std::vector<const float*> inputs(block.inputs.begin(), block.inputs.end());
        inputs[0] = sound.data();
        engine_.process({.inputs = inputs,
                         .outputs = block.outputs,
                         .frames = block.frames,
                         .midi_outputs = block.midi_outputs,
                         .midi_inputs = block.midi_inputs});
    }

    std::vector<Oscillator> voices = std::vector<Oscillator>(voice_count);
    double seconds = 0.0;

private:
    double play(Oscillator& voice, double pitch_volts, double gate_volts)
    {
        const double cents =
            voice.vibrato_cents * std::sin(2.0 * std::numbers::pi * 5.0 * seconds)
            + voice.cents_a_minute * seconds / 60.0;
        voice.phase += middle_c * std::exp2(voice.octaves(pitch_volts) + cents / 1'200.0) / rate;
        voice.phase -= std::floor(voice.phase);
        // Its VCA takes a few milliseconds.
        voice.open += ((gate_volts > 1.0 ? 1.0 : 0.0) - voice.open) * 0.01;
        double wave = 0.0;
        for (int harmonic = 1; harmonic <= 4; ++harmonic) {
            wave += std::sin(2.0 * std::numbers::pi * harmonic * voice.phase) / harmonic;
        }
        return voice.level * voice.open * wave + voice.noise * noise_(random_);
    }

    Engine& engine_;
    std::minstd_rand random_{11};
    std::normal_distribution<double> noise_{0.0, 1.0};
};

std::string output_name(const char* what, std::size_t voice)
{
    return std::string(what) + " " + std::to_string(voice + 1);
}

struct Rig {
    Rig() : project(folder.path(), 1), track(project.add_midi_track("Voices"))
    {
        std::vector<CvOutput> outputs;
        std::vector<PitchGateVoiceOutputs> voices;
        for (std::size_t v = 0; v < voice_count; ++v) {
            const auto channel = static_cast<std::uint32_t>(2 + 2 * v);
            outputs.emplace_back(output_name("Pitch", v), channel, 10.0);
            outputs.emplace_back(output_name("Gate", v), channel + 1, 10.0);
            voices.push_back({.pitch = output_name("Pitch", v), .gate = output_name("Gate", v)});
        }
        set_cv_outputs(engine, outputs);
        (void)project.add_device(track, PitchGateDevice{});
        set_pitch_gate(project, track, &PitchGateDevice::voices, voices);
        engine.update(project);
        device.start();
        settings = {.voices = {0},
                    .lowest = 36,
                    .highest = 72,
                    .round_trip_frames = block_frames};
    }
    ~Rig() { device.stop(); }

    [[nodiscard]] PitchGateDevice pitch_gate() const { return *project.track(track).pitch_gate(); }
    // Lets it go on until it is at one of `steps`, or `most` seconds are over.
    void until(VoiceTuner& tuner, const std::vector<Step>& steps, double most = 120.0)
    {
        const double end = gear.seconds + most;
        while (std::ranges::find(steps, tuner.step()) == steps.end() && gear.seconds < end) {
            device.step(1'024);
            (void)tuner.poll();
        }
    }
    // Tunes, and expects no trouble.
    [[nodiscard]] std::vector<VoiceTuner::Voice> tuned()
    {
        VoiceTuner tuner(engine, pitch_gate(), settings);
        device.step(9'600);
        (void)tuner.poll();
        tuner.go_on();
        until(tuner, {Step::done, Step::trouble, Step::stopped});
        INFO("trouble " << static_cast<int>(tuner.trouble()) << " at note " << tuner.note()
                        << ", moves " << tuner.moves_cents());
        REQUIRE(tuner.step() == Step::done);
        return tuner.voices();
    }

    // How far a note is off with a table, truly.
    [[nodiscard]] double cents_off(std::size_t voice, int note, const PitchTable& table) const
    {
        const double asked = (note - 60) / 12.0;
        return 1'200.0
               * (gear.voices[voice].octaves(asked + table.added_at(asked)) - asked);
    }

    TempFolder folder;
    Project project;
    evenflow::engine::TrackId track;
    Engine engine;
    Gear gear{engine};
    LoopbackDevice device{gear, format};
    VoiceTuner::Settings settings;
};

// Off by a scale, and by a bow of so many cents at two and a half octaves either way.
std::function<double(double)> off_by(double cents, double scale, double bow_cents)
{
    return [=](double volts) {
        return cents / 1'200.0 + scale * volts + bow_cents / 1'200.0 * volts * volts / 6.25;
    };
}

} // namespace

TEST_CASE("Acceptance scenario 57: four oscillators are tuned one after another through one input",
          "[app][TUN-3][TUN-6][TUN-9][TEST-22][acceptance][scenario-57]")
{
    Rig rig;
    rig.settings.voices = {0, 1, 2, 3};
    rig.settings.lowest = 30;
    rig.settings.highest = 90; // five octaves
    rig.gear.voices[0].octaves = off_by(15.0, 1.05, 0.0);
    rig.gear.voices[1].octaves = off_by(-60.0, 0.95, 30.0);
    rig.gear.voices[2].octaves = off_by(5.0, 1.01, -30.0);
    rig.gear.voices[2].noise = 0.002;
    rig.gear.voices[3].octaves = off_by(0.0, 0.98, 20.0);
    rig.gear.voices[3].cents_a_minute = 0.5;
    const auto voices = rig.tuned();
    REQUIRE(voices.size() == voice_count);
    for (std::size_t v = 0; v < voice_count; ++v) {
        INFO("voice " << v + 1);
        const PitchTable table = voices[v].table();
        CHECK(table.points.size() == 21);
        CHECK(voices[v].was_cents() > 20.0);
        CHECK(voices[v].left_cents < 2.0);
        for (int note = 30; note <= 90; ++note) {
            INFO("note " << note);
            CHECK(std::abs(rig.cents_off(v, note, table)) < 2.0);
        }
        for (const VoiceTuner::Point& point : voices[v].points) {
            INFO("point " << point.note);
            REQUIRE(point.is_cents);
            CHECK(std::abs(*point.is_cents) < 1.0);
            CHECK(std::abs(rig.cents_off(v, point.note, table)) < 1.0);
        }
    }
}

TEST_CASE("Three octaves at every third semitone take less than 15 s", "[app][TUN-5]")
{
    Rig rig;
    rig.settings.lowest = 24;
    rig.settings.highest = 60;
    rig.gear.voices[0].octaves = off_by(-18.0, 0.96, 25.0);
    const auto voices = rig.tuned();
    REQUIRE(voices[0].points.size() == 13);
    CHECK(rig.gear.seconds < 15.0);
    // How far off each note was and is.
    for (const VoiceTuner::Point& point : voices[0].points) {
        INFO(point.note);
        REQUIRE(point.was_cents);
        CHECK(std::abs(*point.was_cents - rig.cents_off(0, point.note, {})) < 2.0);
        REQUIRE(point.is_cents);
        CHECK(std::abs(*point.is_cents) <= VoiceTuner::right_cents);
    }
}

TEST_CASE("By hand the voice is at 0 V, and what is heard is told several times a second",
          "[app][TUN-2]")
{
    Rig rig;
    rig.gear.voices[0].octaves = off_by(32.0, 1.0, 0.0);
    VoiceTuner tuner(rig.engine, rig.pitch_gate(), rig.settings);
    CHECK(tuner.step() == Step::by_hand);
    CHECK(std::abs(tuner.wanted_hz() - middle_c) < 1e-9);
    int told = 0;
    for (double from = rig.gear.seconds; rig.gear.seconds < from + 1.3;) {
        rig.device.step(1'024);
        told += tuner.poll() ? 1 : 0;
    }
    CHECK(told >= 5);
    REQUIRE(tuner.heard());
    CHECK(std::abs(evenflow::engine::cents_above(tuner.heard()->hz, tuner.wanted_hz()) - 32.0)
          < 0.5);
    // The user turns it.
    rig.gear.voices[0].octaves = off_by(0.0, 1.0, 0.0);
    rig.device.step(9'600);
    (void)tuner.poll();
    CHECK(std::abs(evenflow::engine::cents_above(tuner.heard()->hz, tuner.wanted_hz())) < 0.5);
}

TEST_CASE("Each thing that can be wrong with an oscillator is told at its note",
          "[app][TUN-12][TEST-22]")
{
    Rig rig;
    Trouble trouble = Trouble::nothing_heard;
    int note = 36;
    auto& voice = rig.gear.voices[0];
    SECTION("nothing is heard") { voice.level = 0.0; }
    SECTION("only noise is heard")
    {
        voice.level = 0.0;
        voice.noise = 0.05;
    }
    SECTION("it wobbles")
    {
        voice.vibrato_cents = 14.0;
        trouble = Trouble::not_steady;
    }
    SECTION("it does not hear the voltage")
    {
        voice.octaves = [](double) { return 0.3; };
        trouble = Trouble::does_not_move;
    }
    SECTION("it does not hear it, and plays the first note")
    {
        voice.octaves = [](double) { return -2.0; };
        trouble = Trouble::does_not_move;
        note = 39;
    }
    SECTION("it goes the wrong way")
    {
        voice.octaves = [](double volts) { return -volts; };
        trouble = Trouble::wrong_way;
    }
    SECTION("it is two octaves too high")
    {
        voice.octaves = [](double volts) { return volts + 2.0; };
        trouble = Trouble::octave_off;
    }
    VoiceTuner tuner(rig.engine, rig.pitch_gate(), rig.settings);
    tuner.go_on();
    rig.until(tuner, {Step::trouble, Step::done, Step::stopped});
    REQUIRE(tuner.step() == Step::trouble);
    CHECK(tuner.trouble() == trouble);
    CHECK(tuner.note() == note);
    if (trouble == Trouble::not_steady) {
        CHECK(tuner.moves_cents() > 5.0);
        CHECK(tuner.moves_cents() < 30.0);
    }

    // Put right, the note is tried again.
    voice = Oscillator{};
    tuner.try_again();
    rig.until(tuner, {Step::trouble, Step::done, Step::stopped});
    CHECK(tuner.step() == Step::done);
    CHECK(tuner.voices().at(0).table().points.size() == 13);
}

TEST_CASE("A voltage beyond the span is told, and its note can be skipped", "[app][TUN-12]")
{
    Rig rig;
    set_cv_outputs(rig.engine, {{"Pitch 1", 2, 5.0}, {"Gate 1", 3, 10.0}});
    // It plays C2 at -2 V, but needs more than 5 V for the third octave above middle C.
    rig.gear.voices[0].octaves = [](double tens) {
        const double volts = tens / 2.0; // the gear takes full scale for 10 V
        return volts < 0.0 ? volts : 0.55 * volts;
    };
    rig.settings.highest = 108;
    rig.settings.step = 12;
    VoiceTuner tuner(rig.engine, rig.pitch_gate(), rig.settings);
    tuner.go_on();
    rig.until(tuner, {Step::trouble, Step::done, Step::stopped});
    REQUIRE(tuner.step() == Step::trouble);
    CHECK(tuner.trouble() == Trouble::beyond_span);
    CHECK(tuner.note() == 60 + 3 * 12);
    while (tuner.step() == Step::trouble) {
        tuner.skip();
        rig.until(tuner, {Step::trouble, Step::done, Step::stopped});
    }
    CHECK(tuner.step() == Step::done);
    CHECK_FALSE(tuner.voices().at(0).points.back().is_cents);
    CHECK(tuner.voices().at(0).table().points.size() == 5);
}

TEST_CASE("A table with fewer than two notes is none", "[app][TUN-12]")
{
    VoiceTuner::Voice voice;
    voice.points = {{.note = 36, .asked_volts = -2.0, .is_cents = 0.1, .added = 0.01},
                    {.note = 39, .asked_volts = -1.75}};
    PitchTable table = voice.table();
    table.name = "Oscillator";
    CHECK_FALSE(is_valid(table));
    voice.points[1].is_cents = 0.2;
    table = voice.table();
    table.name = "Oscillator";
    CHECK(is_valid(table));
}

TEST_CASE("While a voice is tuned the device plays no notes, and afterwards it does",
          "[app][TUN-13][TUN-6]")
{
    Rig rig;
    const auto volts = [&rig](std::size_t channel) {
        // The device feeds back what was sent a block ago: read it through the meter.
        return rig.engine.input_meters().take_peak(static_cast<std::uint32_t>(channel));
    };
    rig.settings.voices = {1};
    auto tuner = std::make_unique<VoiceTuner>(rig.engine, rig.pitch_gate(), rig.settings);
    REQUIRE(rig.engine.preview_note(rig.track, 72, 100));
    rig.device.step(2'048);
    (void)volts(3);
    (void)volts(5);
    rig.device.step(2'048);
    CHECK(volts(3) == 0.0); // the gate of voice 1, which the note would open
    CHECK(volts(5) == 0.5); // that of voice 2, which is tuned

    // Stopped at any time, all is as it was.
    tuner->stop();
    CHECK(tuner->step() == Step::stopped);
    CHECK(tuner->voices().empty());
    rig.device.step(2'048);
    CHECK_FALSE(rig.engine.oscillator_link().running());
    (void)volts(5);
    rig.device.step(2'048);
    CHECK(volts(5) == 0.0);
    // And another can begin at once after one that is gone.
    tuner = std::make_unique<VoiceTuner>(rig.engine, rig.pitch_gate(), rig.settings);
    tuner = std::make_unique<VoiceTuner>(rig.engine, rig.pitch_gate(), rig.settings);
    rig.device.step(2'048);
    (void)tuner->poll();
    CHECK(tuner->step() == Step::by_hand);
    CHECK(rig.engine.oscillator_link().running());
}

TEST_CASE("The tuner stops with the device, and with Stop all sound", "[app][TUN-13][CV-7]")
{
    Rig rig;
    VoiceTuner tuner(rig.engine, rig.pitch_gate(), rig.settings);
    tuner.go_on();
    rig.until(tuner, {Step::done}, 2.0);
    REQUIRE(tuner.step() == Step::measuring);
    SECTION("the device goes away") { rig.device.stop(); }
    SECTION("the user stops all sound")
    {
        rig.engine.stop_all_sound();
        rig.device.step(1'024);
    }
    SECTION("the outputs change") { set_cv_outputs(rig.engine, {}); }
    CHECK(tuner.poll());
    CHECK(tuner.step() == Step::stopped);
    CHECK(tuner.voices().empty());
}

TEST_CASE("A table is compared with the oscillator, and moved if all is off by the same",
          "[app][TUN-11]")
{
    Rig rig;
    rig.settings.voices = {0, 1};
    rig.gear.voices[0].octaves = off_by(5.0, 1.02, 10.0);
    rig.gear.voices[1].octaves = off_by(-7.0, 0.99, 0.0);
    const auto made = rig.tuned();
    std::vector<PitchTable> tables{made[0].table(), made[1].table()};
    const auto compare = [&] {
        VoiceTuner tuner(rig.engine, rig.pitch_gate(), rig.settings);
        tuner.compare(tables);
        const double from = rig.gear.seconds;
        rig.until(tuner, {Step::compared, Step::trouble, Step::stopped});
        REQUIRE(tuner.step() == Step::compared);
        CHECK(rig.gear.seconds - from < 4.0); // 2 s a voice
        return tuner.drifts();
    };
    auto drifts = compare();
    REQUIRE(drifts.size() == 2);
    CHECK(drifts[0].cents.size() == 3);
    CHECK(drifts[0].in_tune());
    CHECK(drifts[1].in_tune());

    // It got warmer; and someone turned the scale of the other.
    rig.gear.voices[0].octaves = off_by(14.0, 1.02, 10.0);
    rig.gear.voices[1].octaves = off_by(-7.0, 1.0, 0.0);
    drifts = compare();
    CHECK_FALSE(drifts[0].in_tune());
    REQUIRE(drifts[0].all_by());
    CHECK(std::abs(*drifts[0].all_by() - 9.0) < 0.5);
    CHECK_FALSE(drifts[1].in_tune());
    CHECK_FALSE(drifts[1].all_by());
    tables[0] = VoiceTuner::moved(tables[0], *drifts[0].all_by());
    CHECK(compare()[0].in_tune());
}

TEST_CASE("One button goes through the tuning, and says what it does next",
          "[app][TUN-1][TUN-7][TUN-11][CV-35]")
{
    using Press = TunerModel::Press;
    Rig rig;
    rig.gear.voices[0].octaves = off_by(12.0, 1.02, 10.0);
    rig.gear.voices[1].octaves = off_by(-7.0, 0.99, 0.0);
    std::vector<TunerModel::Kept> kept;
    std::string trouble_keeping;
    TunerModel model(rig.engine,
                     {.device = [&] { return std::optional(rig.pitch_gate()); },
                      .round_trip = [](std::uint32_t) { return block_frames; },
                      .keep = [&](const std::vector<TunerModel::Kept>& tables) {
                          kept = tables;
                          return trouble_keeping;
                      }});
    // Goes on until the bright button is this one.
    const auto until = [&](const std::string& button) {
        const double end = rig.gear.seconds + 120.0;
        while ((model.bright().text != button || !model.bright().enabled)
               && rig.gear.seconds < end) {
            rig.device.step(1'024);
            (void)model.poll();
        }
        INFO(model.headline() << " " << model.advice() << " " << model.text());
        REQUIRE(model.bright().text == button);
    };
    const auto press = [&] { model.press(model.bright().press); };
    const auto others = [&] {
        std::string names;
        for (const TunerModel::Button& button : model.others()) {
            names += button.text + ". ";
        }
        return names;
    };

    // All of its voices, over what the outputs reach.
    CHECK(model.voice_count() == voice_count);
    for (std::size_t voice = 0; voice < voice_count; ++voice) {
        CHECK(model.is_chosen(voice));
        model.choose(voice, voice < 2);
    }
    CHECK(model.lowest() == 24);
    CHECK(model.highest() == 96);
    CHECK(model.set_lowest("C2"));
    CHECK(model.set_highest("C5"));
    CHECK_FALSE(model.set_highest("nothing"));
    CHECK(model.highest() == 72);
    CHECK_FALSE(model.bright().enabled); // nothing is heard yet
    CHECK(others() == "Cancel. ");
    until("Go on");
    CHECK(model.headline() == "Voice 1 is at 0 V");
    CHECK(model.text().find("It should be C4, 261.63 Hz. Within 20 cents will do.") == 0);
    CHECK(model.text().find("is not calibrated") != std::string::npos);
    REQUIRE(model.cents());
    CHECK(std::abs(*model.cents() - 12.0) < 1.0);
    CHECK(model.large() == "+12");
    CHECK(model.heard_text().find("C4, 263.") == 0);

    // Unsteady: it says so, and goes on where it was.
    press();
    CHECK(model.stage() == TunerModel::Stage::measures);
    CHECK(model.bright().text == "Stop");
    while (model.tuner()->point() < 3) {
        rig.device.step(1'024);
        (void)model.poll();
    }
    rig.gear.voices[0].vibrato_cents = 40.0;
    until("Try again");
    CHECK(model.headline() == "The pitch is not steady");
    CHECK(model.progress_text() == "Voice 1 of 2");
    CHECK(others() == "Stop. Skip this note. ");
    rig.gear.voices[0].vibrato_cents = 0.0;
    press();
    until("Keep");
    CHECK(model.asks_for_name());
    CHECK(std::stod(model.large()) < 2.0);
    CHECK(others() == "Cancel. Check. ");

    // Checked, and then kept, with its name.
    model.set_name("Left");
    model.press(Press::check);
    until("Keep");
    CHECK(model.text() == "Voice 1 is in tune.\nVoice 2 is in tune.");
    trouble_keeping = "The disk is full.";
    press();
    CHECK(model.has_trouble());
    CHECK(model.advice() == "The disk is full.");
    trouble_keeping.clear();
    press();
    CHECK_FALSE(model.has_trouble());

    REQUIRE(kept.size() == 2);
    CHECK(kept[1].voice == 1);
    CHECK(kept[1].table.name == "Left");
    CHECK(std::abs(rig.cents_off(0, 65, kept[0].table)) < 2.0);
    CHECK(std::abs(rig.cents_off(1, 41, kept[1].table)) < 2.0);

    // Off by as much on every note, a table is moved; by more here than there, nothing but
    // to tune again helps.
    rig.gear.voices[0].octaves = off_by(32.0, 1.02, 10.0);
    model.press(Press::check);
    until("Move the table");
    rig.gear.voices[0].octaves = off_by(32.0, 1.10, 10.0);
    model.press(Press::check);
    until("Tune again");
    model.close();
}

TEST_CASE("What cannot be tuned is said before", "[app][TUN-1]")
{
    Rig rig;
    PitchGateDevice device = rig.pitch_gate();
    const auto problem = [&] { return VoiceTuner::problem(device, rig.settings); };
    CHECK(problem().empty());
    rig.settings.voices = {};
    CHECK_FALSE(problem().empty());
    rig.settings.voices = {0, 1};
    CHECK(problem().empty());
    device.voices[1].pitch = device.voices[0].pitch;
    CHECK(problem() == "Voice 2 has the same pitch output as voice 1.");
    device.voices[1].pitch.reset();
    CHECK(problem() == "Voice 2 has no pitch output.");
    rig.settings.voices = {0};
    rig.settings.highest = rig.settings.lowest;
    CHECK_FALSE(problem().empty());
    rig.settings.highest = 109;
    CHECK(problem() == "Choose notes from C0 to C8: the pitch of others cannot be heard.");

    // What the output reaches, at most C1 to C7.
    CHECK(VoiceTuner::notes_within({"Pitch", 2, 10.0}, device).lowest == 24);
    CHECK(VoiceTuner::notes_within({"Pitch", 2, 10.0}, device).highest == 96);
    CHECK(VoiceTuner::notes_within({"Pitch", 2, 1.0}, device).lowest == 60 - 11);
    CHECK(VoiceTuner::notes_within({"Pitch", 2, 1.0}, device).highest == 60 + 11);
}
