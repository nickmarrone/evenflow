// SPDX-License-Identifier: AGPL-3.0-or-later

// The card of a Hardware Instrument and the audio input of the pitch and gate device: their cables,
// what is missing of them, and Measure (HWD-1, HWD-2, HWD-8, HWD-10, HWD-11).

#include "../engine/wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/hardware_cables.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/loopback_device.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using Catch::Matchers::WithinAbs;
using evenflow::test::TempFolder;
using evenflow::test::set_hardware_inputs;
using evenflow::test::set_midi_outputs;
using evenflow::test::set_outboards;
using evenflow::test::set_outputs;
using Setting = engine::HardwareInstrumentSetting;

namespace {

// The gear: while a note is held it sends a voltage on channel 3, 480 frames later.
struct Gear final : engine::AudioCallback {
    explicit Gear(engine::Engine& to) : plays(to) {}
    void prepare(const engine::AudioFormat& format) override { plays.prepare(format); }
    void process(const engine::AudioBlock& block) noexcept override
    {
        plays.process(block);
        for (const engine::MidiEvent& event : block.midi_outputs[0]->events()) {
            held += event.message.is_note_on() ? 1 : event.message.is_note_off() ? -1 : 0;
        }
        for (std::uint32_t n = 0; n < block.frames; ++n) {
            line.push_back(!answers  ? 0.0F
                           : delays  ? block.outputs[3][n]
                           : held > 0 ? 0.5F
                                      : 0.0F);
            block.outputs[3][n] = line.size() > 480 ? line[line.size() - 481] : 0.0F;
        }
    }
    void release() noexcept override { plays.release(); }
    engine::Engine& plays;
    std::vector<float> line;
    int held = 0;
    bool answers = true;
    bool delays = false; // what it gets on that channel, instead
};

struct Rig {
    Rig()
    {
        join(true);
        device.start();
        session.grid().select_track(session.grid().add_midi_track());
        device.step(640);
    }
    ~Rig() { device.stop(); }
    void join(bool there)
    {
        std::vector<engine::HardwareOutput> outputs{{.name = "Main pair", .left = 0, .right = 1}};
        if (there) {
            outputs.push_back({.name = "To gear", .left = 3, .right = {}});
        }
        set_outputs(plays, {}, {{"Gate", 2, 10.0}}, std::move(outputs));
        set_midi_outputs(plays,
            {{.name = there ? "Synth" : "Another", .sync = false, .offset_ms = 0.0}});
        std::vector<engine::HardwareInput> inputs{
            {.name = "Voice", .left = 1, .right = {}, .trip_frames = 128}};
        if (there) {
            inputs.push_back({.name = "Synth in", .left = 3, .right = {}, .trip_frames = 128});
        }
        set_hardware_inputs(plays, std::move(inputs));
    }
    [[nodiscard]] ChainModel::Target target() const { return chain.view().target; }
    [[nodiscard]] ChainModel::HardwareView hardware() const { return chain.view().hardware.value(); }

    TempFolder scratch;
    engine::Engine plays;
    ProjectSession session{plays, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, plays, catalog};
    Gear gear{plays};
    engine::LoopbackDevice device{gear,
                                  {.sample_rate = 48'000.0,
                                   .max_block_frames = 64,
                                   .input_channels = 4,
                                   .output_channels = 4,
                                   .midi_output_ports = 1},
                                  128};
};

} // namespace

TEST_CASE("A Hardware Instrument is chosen and joined to the gear", "[app][HWD-1][HWD-12]")
{
    Rig rig;
    REQUIRE(rig.chain.choose_hardware_instrument(rig.target()).empty());
    auto view = rig.chain.view();
    REQUIRE(view.instrument);
    CHECK(view.instrument->text == "Hardware Instrument");
    CHECK(view.takes_effects);
    CHECK(view.effects.empty());
    REQUIRE(view.hardware);
    const engine::DeviceId id = view.hardware->id;
    CHECK(view.instrument_device == id);
    CHECK(view.hardware->midi_port == "Synth"); // the first there is
    CHECK_FALSE(view.hardware->input);
    CHECK(view.hardware->inputs == std::vector<std::string>{"Voice", "Synth in"});

    REQUIRE(rig.chain.set_hardware_channel(rig.target(), id, 10).empty());
    CHECK_FALSE(rig.chain.set_hardware_channel(rig.target(), id, 17).empty());
    REQUIRE(rig.chain.set_hardware_input(rig.target(), id, "Synth in").empty());
    CHECK(rig.hardware().channel == 10);
    CHECK(rig.hardware().input == "Synth in");

    // Its Time is a latency that the engine has at once.
    REQUIRE(rig.chain.set_effect_setting(rig.target(), id, Setting::time, 10.0).empty());
    CHECK(rig.plays.compensated_latency() == 128 + 480);
    CHECK_THAT(rig.hardware().settings[Setting::time].control.per_sample,
               WithinAbs(1000.0 / 48'000.0, 1e-12));
    REQUIRE(rig.chain.switch_state(rig.target(), id).empty());
    CHECK(rig.chain.view().instrument_in_b);
    REQUIRE(rig.chain.set_device_enabled(rig.target(), id, false).empty());
    CHECK_FALSE(rig.chain.view().instrument_enabled);

    REQUIRE(rig.chain.remove_instrument(rig.target()).empty());
    CHECK_FALSE(rig.chain.view().hardware);
    CHECK(rig.plays.compensated_latency() == 0);
}

TEST_CASE("The pitch and gate device takes an audio input", "[app][HWD-2]")
{
    Rig rig;
    REQUIRE(rig.chain.choose_pitch_gate_device(rig.target()).empty());
    CHECK_FALSE(rig.chain.view().takes_effects);
    const auto cables = rig.hardware();
    CHECK_FALSE(cables.sends_midi);
    REQUIRE(rig.chain.set_hardware_input(rig.target(), cables.id, "Voice").empty());
    CHECK(rig.chain.view().takes_effects); // there is a sound for them
    REQUIRE(rig.chain.set_effect_setting(rig.target(), cables.id, Setting::gain, 6.0).empty());
    REQUIRE(rig.chain.set_effect_setting(rig.target(), cables.id, Setting::time, 1.0).empty());
    CHECK_THAT(rig.hardware().settings[Setting::gain].value, WithinAbs(6.0, 1e-9));
    CHECK_THAT(rig.hardware().settings[Setting::time].value, WithinAbs(1.0, 1e-9));
    rig.plays.update(rig.session.project());
    CHECK(rig.plays.compensated_latency() == 128 + 48);
}

TEST_CASE("Measure sets Time to what the gear takes, as one step",
          "[app][HWD-8][HWD-10][PRJ-30]")
{
    Rig rig;
    REQUIRE(rig.chain.choose_hardware_instrument(rig.target()).empty());
    const engine::DeviceId id = rig.hardware().id;
    CHECK_FALSE(rig.chain.measure_time(rig.target(), id).empty()); // it has no input
    REQUIRE(rig.chain.set_hardware_input(rig.target(), id, "Synth in").empty());
    rig.device.step(640);
    const auto time = [&rig] { return rig.hardware().settings[Setting::time].value; };

    REQUIRE(rig.chain.measure_time(rig.target(), id).empty());
    CHECK(rig.hardware().measures);
    rig.device.step(1000);
    CHECK_FALSE(rig.chain.poll_measured());
    rig.device.step(72'000);
    CHECK(rig.chain.poll_measured() == "The gear takes 10.0 ms.");
    CHECK_FALSE(rig.chain.poll_measured());
    CHECK_THAT(time(), WithinAbs(10.0, 1e-6));
    REQUIRE(rig.session.undo());
    CHECK(time() == 0.0);

    rig.gear.answers = false;
    REQUIRE(rig.chain.measure_time(rig.target(), id).empty());
    rig.device.step(72'000);
    CHECK(rig.chain.poll_measured().value().starts_with("Nothing came back"));
    CHECK(time() == 0.0);

    // In an Outboard it is that one's time that counts.
    set_outboards(rig.plays, {{.name = "Rack", .midi_outputs = {"Synth"}, .trip_frames = 300}});
    CHECK(rig.hardware().outboard == "Rack");
    CHECK(rig.chain.measure_time(rig.target(), id).find("Rack") != std::string::npos);
}

TEST_CASE("What a Hardware Device misses is told on its card and in the list, until it is back",
          "[app][HWD-11][UI-58]")
{
    Rig rig;
    StatusModel status;
    const auto sync = [&] {
        return status.sync_hardware(rig.session.project(), hardware_there(rig.plays));
    };
    REQUIRE(rig.chain.choose_hardware_instrument(rig.target()).empty());
    REQUIRE(rig.chain.set_hardware_input(rig.target(), rig.hardware().id, "Synth in").empty());
    CHECK_FALSE(sync());
    CHECK(status.entries().empty());

    rig.join(false);
    CHECK(rig.hardware().missing == "MIDI port \"Synth\" is missing, input \"Synth in\" is missing");
    CHECK(rig.chain.view().instrument->state == InstrumentStatus::State::not_found);
    CHECK_FALSE(rig.chain.measure_time(rig.target(), rig.hardware().id).empty());
    CHECK(sync());
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries().front().message.find("Synth in") != std::string::npos);
    status.dismiss(status.entries().front().id);
    CHECK_FALSE(sync()); // it stays dismissed
    CHECK(status.entries().empty());

    rig.join(true);
    (void)sync();
    CHECK(rig.hardware().missing.empty());
    rig.join(false);
    CHECK(sync());
    CHECK(status.entries().size() == 1);
}

TEST_CASE("A Hardware Effect is joined to an output that nothing else uses",
          "[app][HWD-4][HWD-5][HWD-12][UI-151]")
{
    Rig rig;
    rig.session.grid().select_track(rig.session.grid().add_audio_track());
    const auto effect = [&rig](std::size_t n = 0) { return rig.chain.view().effects.at(n); };
    REQUIRE(rig.chain.add_effect(rig.target(), engine::EffectKind::hardware_effect).empty());
    const engine::DeviceId id = effect().id;
    CHECK_FALSE(rig.chain.view().hardware); // it is no Instrument
    REQUIRE(effect().hardware);
    CHECK(effect().hardware->sends_sound);
    CHECK_FALSE(effect().hardware->sends_midi);
    CHECK(effect().hardware->outputs == std::vector<std::string>{"Main pair", "To gear"});
    CHECK(effect().hardware->output_users == std::vector<std::string>{"Main", ""});
    CHECK_FALSE(rig.chain.set_hardware_output(rig.target(), id, "Main pair").empty());
    CHECK_FALSE(rig.chain.set_hardware_output(rig.target(), id, "Gate").empty()); // a CV output
    REQUIRE(rig.chain.set_hardware_output(rig.target(), id, "To gear").empty());
    REQUIRE(rig.chain.set_hardware_input(rig.target(), id, "Synth in").empty());
    CHECK(effect().hardware->output == "To gear");
    REQUIRE(effect().hardware->trip_ms);
    CHECK_THAT(*effect().hardware->trip_ms, WithinAbs(128.0 / 48.0, 1e-9));
    CHECK(effect().hardware->shared.empty());
    CHECK(rig.plays.compensated_latency() == 128);

    // A copy uses the same, and both say so.
    rig.chain.select_device(id, false);
    REQUIRE(rig.chain.duplicate_selected(rig.target()).empty());
    CHECK(effect(1).hardware->output == "To gear");
    CHECK(effect(1).hardware->shared.find("To gear is also used by Hardware Effect on")
          != std::string::npos);
    CHECK_FALSE(effect(0).hardware->shared.empty());
    REQUIRE(rig.chain.remove_effect(rig.target(), effect(1).id).empty());

    // A track that goes to it, and the metronome.
    engine::Project project = rig.session.project();
    const auto users = [&] { return output_users(project, rig.plays, id); };
    CHECK(users() == std::vector<std::string>{"Main", ""});
    rig.plays.metronome().set_output(3);
    CHECK(users() == std::vector<std::string>{"Main", "Metronome"});
    rig.plays.metronome().set_output(-1);
    const engine::TrackId track = project.add_audio_track("Guitar");
    project.set_track_output(track, engine::AudioOutput::to_hardware("To gear"));
    CHECK(users() == std::vector<std::string>{"Main", "Guitar"});
}

TEST_CASE("Measure sends a click through a Hardware Effect, on Main too", "[app][HWD-8]")
{
    Rig rig;
    rig.gear.delays = true;
    rig.session.grid().select_main();
    REQUIRE(rig.chain.add_effect(rig.target(), engine::EffectKind::hardware_effect).empty());
    const auto effect = [&rig] { return rig.chain.view().effects.at(0); };
    const engine::DeviceId id = effect().id;
    CHECK_FALSE(rig.chain.measure_time(rig.target(), id).empty()); // it sends nowhere
    REQUIRE(rig.chain.set_hardware_output(rig.target(), id, "To gear").empty());
    REQUIRE(rig.chain.set_hardware_input(rig.target(), id, "Synth in").empty());
    rig.device.step(640);
    (void)rig.chain.gear_levels(id);
    REQUIRE(rig.chain.measure_time(rig.target(), id).empty());
    rig.device.step(72'000);
    CHECK(rig.chain.poll_measured() == "The gear takes 10.0 ms.");
    CHECK_THAT(effect().settings[engine::HardwareEffectSetting::time].value,
               WithinAbs(10.0, 1e-6));
    CHECK(rig.chain.gear_levels(id).in > 0.1); // the click came in

    // Its output goes: the card and the list say so, and it is on Main.
    rig.join(false);
    CHECK(effect().hardware->missing.starts_with("output \"To gear\" is missing"));
    CHECK(effect().status.state == InstrumentStatus::State::not_found);
    StatusModel status;
    CHECK(status.sync_hardware(rig.session.project(), hardware_there(rig.plays)));
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries().front().message.ends_with("is passed by"));
}
