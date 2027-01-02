// SPDX-License-Identifier: AGPL-3.0-or-later

// The rest of the chain area (UI-4): CV level devices, CLAP effects and a MIDI
// Track's output, the edits that make them (TRK-1, TRK-12, PLG-4, CV-20), and
// that what they make is heard, sent and saved. Sound is observed through the
// offline renderer and the loopback device, never real hardware.

#include "../plugins/process_support.hpp"
#include "plugin_test_support.hpp"

#include "module_views.hpp"

#include <evenflow/app/audio_settings.hpp>
#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/control_model.hpp>
#include <evenflow/app/parameter_panel_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"
#include "../support/device.hpp"
#include "../support/mappings.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::found_plugin;
using evenflow::test::kill_process;
using evenflow::test::TempFolder;
using evenflow::test_plugins::Kind;
using Catch::Approx;
namespace tp = evenflow::test_plugins;
using namespace std::chrono_literals;
using evenflow::test::mappings_of;
using evenflow::test::set_cv_outputs;
using evenflow::test::set_midi_outputs;
namespace engine = evenflow::engine;


namespace {

constexpr std::uint32_t block = 64;
// Main on outputs 0 and 1, then the CV outputs "Pitch" (10 V span) on 2 and
// "Mod" (1 V span) on 3, and two MIDI ports.
const AudioFormat format{.sample_rate = 48000.0,
                         .max_block_frames = block,
                         .output_channels = 4,
                         .midi_output_ports = 2};

PluginChoice choice_of(Kind kind)
{
    const auto plugin = found_plugin(kind);
    return {plugin.format, plugin.id, plugin.name, plugin.vendor};
}

struct Rig {
    TempFolder scratch;
    TempFolder elsewhere;
    TempFolder sources;
    Engine engine;
    std::chrono::steady_clock::time_point now{};
    ProjectSession session{engine, scratch.path() / "Untitled", {}, [this] { return now; }};
    PluginCatalog catalog;
    DevicePorts ports{{{"Pitch", 10.0}, {"Mod", 1.0}}, {"Synth", "Drums"}, {"Keys", "Pads"}};
    // Makes the device's answer fail, as anything under an edit might.
    bool ports_fail = false;
    ChainModel chain{session, engine, catalog,
                     [this] {
                         if (ports_fail) {
                             throw std::runtime_error("the device went away");
                         }
                         return ports;
                     }};
    std::size_t audio = 0; // positions in the Grid
    std::size_t midi = 0;

    Rig()
    {
        set_cv_outputs(engine, {{"Pitch", 2, 10.0}, {"Mod", 3, 1.0}});
        set_midi_outputs(engine, {{"Synth"}, {"Drums"}});
        PluginScanResult result;
        result.report.plugins = {found_plugin(Kind::recorder_instrument), found_plugin(Kind::crash),
                                 found_plugin(Kind::recorder_effect)};
        catalog.scan_done(result);
        session.project().set_launch_quantization(LaunchQuantization::none());
        midi = session.grid().add_midi_track();
        session.save_as(elsewhere.path() / "Baseline");
        REQUIRE_FALSE(session.has_unsaved_changes());
        select_audio();
    }

    ChainModel::Target select_audio()
    {
        session.grid().select_track(audio);
        return chain.view().target;
    }
    ChainModel::Target select_midi()
    {
        session.grid().select_track(midi);
        return chain.view().target;
    }
    const Track& audio_track() { return session.project().tracks().at(audio); }
    const Track& midi_track() { return session.project().tracks().at(midi); }
    [[nodiscard]] bool changed() const { return session.has_unsaved_changes(); }
    // A level set once the last hand-over is long past, so that the engine has it.
    std::string level(const ChainModel::Target& target, DeviceId device, double volts)
    {
        now += 1s;
        return chain.set_cv_level(target, device, volts);
    }
    void save_baseline() { session.save(); }
};

// What output channel `c` carries once the engine has what it was last given.
float voltage_of(Engine& engine, std::size_t channel)
{
    OfflineRenderer renderer(engine, format);
    const RenderedChannels out = renderer.render(2 * block);
    return out[channel].back();
}

} // namespace

TEST_CASE("The device settings give the chain its CV outputs and MIDI ports",
          "[app][CV-1][CV-2][TRK-10][TRK-12]")
{
    AudioSettings settings;
    settings.outputs = ChannelLayout("Out", 6);
    REQUIRE(settings.outputs.mark_cv(4, 5.0));
    REQUIRE(settings.outputs.mark_cv(5));
    settings.midi_outputs = {"Synth", "Drums"};
    settings.midi_inputs = {"Keys"};

    const DevicePorts ports = device_ports_of(settings);

    REQUIRE(ports.cv.size() == 2);
    CHECK(ports.cv[0] == CvOutputChoice{"Out 5", 5.0});
    CHECK(ports.cv[1] == CvOutputChoice{"Out 6", default_cv_span_volts});
    CHECK(ports.midi_outputs == std::vector<std::string>{"Synth", "Drums"});
    CHECK(ports.midi_inputs == std::vector<std::string>{"Keys"});
}

// ---- CV level devices (CV-20) ---------------------------------------------------

TEST_CASE("A CV level device is added, sent to an output, set in volts and removed",
          "[app][CV-20][CV-21][UI-4]")
{
    Rig rig;
    const auto target = rig.select_audio();
    rig.save_baseline();

    CHECK(rig.chain.add_cv_level_device(target).empty());

    REQUIRE(rig.audio_track().devices_of<CvLevelDevice>().size() == 1);
    // On the first CV output there is, at 0 V.
    CHECK(rig.audio_track().devices_of<CvLevelDevice>()[0]->output == "Pitch");
    CHECK(rig.audio_track().devices_of<CvLevelDevice>()[0]->level_volts == 0.0);
    CHECK(rig.changed());
    auto view = rig.chain.view();
    REQUIRE(view.cv_devices.size() == 1);
    const auto device = view.cv_devices[0].id;
    CHECK(view.cv_devices[0].output.name == "Pitch");
    CHECK(view.cv_devices[0].output.found);
    CHECK(view.cv_devices[0].output.span_volts == 10.0);

    // Its voltage reaches the output: 2.5 V of a 10 V span is a quarter.
    CHECK(rig.level(target, device, 2.5).empty());
    CHECK(rig.audio_track().devices_of<CvLevelDevice>()[0]->level_volts == 2.5);
    CHECK(voltage_of(rig.engine, 2) == 0.25f);
    CHECK(voltage_of(rig.engine, 3) == 0.0f);

    // Sent to another output it leaves the first: 0.5 V of a 1 V span.
    CHECK(rig.level(target, device, 0.5).empty());
    CHECK(rig.chain.set_cv_output(target, device, "Mod").empty());
    CHECK(rig.chain.view().cv_devices[0].output.span_volts == 1.0);
    CHECK(voltage_of(rig.engine, 2) == 0.0f);
    CHECK(voltage_of(rig.engine, 3) == 0.5f);

    // Sent nowhere it sends nothing, and keeps its level.
    CHECK(rig.chain.set_cv_output(target, device, std::nullopt).empty());
    CHECK_FALSE(rig.audio_track().devices_of<CvLevelDevice>()[0]->output.has_value());
    CHECK(voltage_of(rig.engine, 3) == 0.0f);
    CHECK(rig.audio_track().devices_of<CvLevelDevice>()[0]->level_volts == 0.5);

    CHECK(rig.chain.set_cv_output(target, device, "Pitch").empty());
    CHECK(rig.chain.remove_cv_level_device(target, device).empty());
    CHECK(rig.audio_track().devices_of<CvLevelDevice>().empty());
    CHECK(rig.chain.view().cv_devices.empty());
    CHECK(voltage_of(rig.engine, 2) == 0.0f);
}

TEST_CASE("A MIDI Track takes a CV level device too, and the device passes the track through",
          "[app][CV-20][CV-21]")
{
    Rig rig;
    const auto target = rig.select_midi();
    CHECK(rig.chain.add_cv_level_device(target).empty());
    const auto device = rig.chain.view().cv_devices.at(0).id;
    CHECK(rig.level(target, device, -5.0).empty());
    REQUIRE(rig.midi_track().devices_of<CvLevelDevice>().size() == 1);
    CHECK(voltage_of(rig.engine, 2) == -0.5f);
}

TEST_CASE("With no CV output marked a new device sends nowhere, and says which outputs there are",
          "[app][CV-20][CV-1]")
{
    Rig rig;
    rig.ports.cv.clear();
    const auto target = rig.select_audio();

    CHECK(rig.chain.add_cv_level_device(target).empty());

    REQUIRE(rig.audio_track().devices_of<CvLevelDevice>().size() == 1);
    CHECK_FALSE(rig.audio_track().devices_of<CvLevelDevice>()[0]->output.has_value());
    const auto view = rig.chain.view();
    CHECK(view.cv_outputs.empty());
    CHECK(view.cv_devices.at(0).output.found); // sending nowhere is not a missing output
    CHECK(view.cv_devices.at(0).output.span_volts == default_cv_span_volts);
}

TEST_CASE("A device whose CV output is gone keeps the name and says it is not found",
          "[app][CV-20][CV-3]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_cv_level_device(target).empty());
    rig.ports.cv = {{"Mod", 1.0}}; // "Pitch" was unmarked

    const auto view = rig.chain.view();

    REQUIRE(view.cv_devices.size() == 1);
    CHECK(view.cv_devices[0].output.name == "Pitch");
    CHECK_FALSE(view.cv_devices[0].output.found);
    CHECK(rig.audio_track().devices_of<CvLevelDevice>()[0]->output == "Pitch");
}

TEST_CASE("The level control runs from minus to plus the span, 0 V by default",
          "[app][CV-20][UI-21]")
{
    const ControlSpec spec = ChainModel::cv_level_control(10.0);
    CHECK(spec.min == -10.0);
    CHECK(spec.max == 10.0);
    CHECK(spec.default_value == 0.0);
    CHECK(spec.unit == "V");

    ControlModel control(spec);
    CHECK(control.set_text("2.5 V"));
    CHECK(control.value() == 2.5);
    CHECK(control.set_text("500 mV"));
    CHECK(control.value() == Approx(0.5));
    CHECK(control.set_text("-99"));
    CHECK(control.value() == -10.0);
    control.reset();
    CHECK(control.value() == 0.0);
    CHECK(control.display(2.5) == "2.50 V");
    CHECK(ChainModel::cv_level_control(1.0).max == 1.0);

    // The view carries the control of the output it sends to.
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_cv_level_device(target).empty());
    CHECK(rig.chain.view().cv_devices.at(0).control.max == 10.0);
}

TEST_CASE("A level beyond the output's span is shown as clipping", "[app][CV-4][CV-20]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_cv_level_device(target).empty());
    const auto device = rig.chain.view().cv_devices.at(0).id;

    REQUIRE(rig.level(target, device, 10.0).empty());
    CHECK_FALSE(rig.chain.view().cv_devices.at(0).clipping);
    REQUIRE(rig.level(target, device, 12.0).empty());
    CHECK(rig.chain.view().cv_devices.at(0).clipping);
    // The output holds what it can make.
    CHECK(voltage_of(rig.engine, 2) == 1.0f);
}

TEST_CASE("A modulated level is marked, shows its value moving, and shows when it clips",
          "[app][MOD-6][CV-4][CV-20][MOD-13]")
{
    Rig rig;
    auto& project = rig.session.project();
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_cv_level_device(target).empty());
    REQUIRE(rig.chain.add_cv_level_device(target).empty());
    const auto device = rig.chain.view().cv_devices.at(0).id;
    REQUIRE(rig.level(target, device, 4.0).empty());
    CHECK_FALSE(rig.chain.view().cv_devices.at(0).modulation.modulated);
    CHECK_FALSE(rig.chain.view().cv_devices.at(0).modulation.now);

    const auto lfo = project.add_lfo(rig.audio_track().id);
    project.set_lfo_rate(lfo, 1.0);
    const auto amount = project.add_offset(lfo, CvLevelDestination{device}, 0.1); // 2 V
    rig.engine.update(project);
    OfflineRenderer renderer(rig.engine, format);
    (void)renderer.render(3200);
    const auto before = rig.chain.view().cv_devices.at(0);
    (void)renderer.render(3200);
    const auto after = rig.chain.view().cv_devices.at(0);
    CHECK(after.modulation.modulated);
    CHECK(after.level_volts == 4.0); // the Base Value, which the slider sets
    REQUIRE(before.modulation.now);
    REQUIRE(after.modulation.now);
    CHECK(*before.modulation.now > 4.0);
    CHECK(*after.modulation.now > *before.modulation.now);
    CHECK(*after.modulation.now <= 6.0);
    CHECK_FALSE(after.clipping);
    CHECK_FALSE(rig.chain.view().cv_devices.at(1).modulation.modulated);

    // 10 V more at the top of the swing than 4 V, of an output that gives 10 V.
    project.set_amount_strength(amount, 0.5);
    rig.engine.update(project);
    (void)renderer.render(9600);
    CHECK(rig.chain.view().cv_devices.at(0).clipping);
}

TEST_CASE("A level with a Range mapping is shown as driven, and moving it takes it over",
          "[app][MOD-5][MOD-6][MOD-24][CV-4][CV-20]")
{
    Rig rig;
    auto& project = rig.session.project();
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_cv_level_device(target).empty());
    const auto device = rig.chain.view().cv_devices.at(0).id;
    REQUIRE(rig.level(target, device, 12.0).empty()); // beyond the span
    CHECK(rig.chain.view().cv_devices.at(0).clipping);

    const auto amount =
        project.add_offset(project.add_lfo(rig.audio_track().id), CvLevelDestination{device}, 0.1);
    project.set_amount_range(amount, 1.0, 1.0);
    rig.engine.update(project);
    OfflineRenderer renderer(rig.engine, format);
    (void)renderer.render(48000); // until the mark of what clipped before is gone
    const auto driven = rig.chain.view().cv_devices.at(0);
    CHECK(driven.modulation.driven);
    CHECK_FALSE(driven.modulation.modulated);
    CHECK_FALSE(driven.clipping); // the control's own level plays no part
    REQUIRE(driven.modulation.now);
    CHECK(*driven.modulation.now == Approx(1.0));
    CHECK(rig.level(target, device, 3.0).empty());
    CHECK(rig.chain.view().cv_devices.at(0).level_volts == 12.0);
    CHECK(rig.chain.view().cv_devices.at(0).modulation.shown(12.0) == 3.0);
    (void)renderer.render(4800);
    CHECK(rig.chain.view().cv_devices.at(0).modulation.now.value() == Approx(3.0));

    project.remove_amount(amount);
    CHECK(rig.level(target, device, 3.0).empty());
    CHECK_FALSE(rig.chain.view().cv_devices.at(0).modulation.driven);
}

TEST_CASE("The level slider reaches the output at once, then at most every interval",
          "[app][CV-20][UI-21]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_cv_level_device(target).empty());
    const auto device = rig.chain.view().cv_devices.at(0).id;
    OfflineRenderer renderer(rig.engine, format);
    const auto heard = [&] { return renderer.render(2 * block)[2].back(); };

    // The first move is heard at once.
    rig.now += 1s;
    CHECK(rig.chain.set_cv_level(target, device, 1.0).empty());
    CHECK(heard() == Approx(0.1));
    // Those just after are in the Project but held back from the engine...
    rig.now += ChainModel::level_interval / 2;
    CHECK(rig.chain.set_cv_level(target, device, 2.0).empty());
    CHECK(rig.chain.set_cv_level(target, device, 3.0).empty());
    CHECK(rig.audio_track().devices_of<CvLevelDevice>()[0]->level_volts == 3.0);
    rig.session.editor().poll();
    CHECK(heard() == Approx(0.1));
    // ...until the interval is over, and the last of them is never lost.
    rig.now += ChainModel::level_interval;
    rig.session.editor().poll();
    CHECK(heard() == Approx(0.3));
    // Nothing is left to hand over.
    rig.session.editor().poll();
    CHECK(heard() == Approx(0.3));
}

TEST_CASE("Another edit hands over a level that was held back", "[app][CV-20]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_cv_level_device(target).empty());
    const auto device = rig.chain.view().cv_devices.at(0).id;
    rig.now += 1s;
    REQUIRE(rig.chain.set_cv_level(target, device, 1.0).empty());
    REQUIRE(rig.chain.set_cv_level(target, device, 4.0).empty()); // held back

    CHECK(rig.chain.add_cv_level_device(target).empty());

    CHECK(voltage_of(rig.engine, 2) == Approx(0.4));
}

TEST_CASE("A CV edit that is refused changes nothing", "[app][CV-20]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_cv_level_device(target).empty());
    const auto device = rig.chain.view().cv_devices.at(0).id;
    rig.save_baseline();

    CHECK_FALSE(rig.chain.set_cv_output(target, device, "Not an output").empty());
    CHECK_FALSE(rig.chain.set_cv_level(target, device, std::numeric_limits<double>::quiet_NaN()).empty());
    CHECK_FALSE(rig.chain.set_cv_level(target, device, std::numeric_limits<double>::infinity()).empty());
    CHECK_FALSE(rig.chain.set_cv_level(target, DeviceId{9999}, 1.0).empty());
    CHECK_FALSE(rig.chain.set_cv_output(target, DeviceId{9999}, "Mod").empty());
    CHECK_FALSE(rig.chain.remove_cv_level_device(target, DeviceId{9999}).empty());

    CHECK(rig.audio_track().devices_of<CvLevelDevice>()[0]->output == "Pitch");
    CHECK(rig.audio_track().devices_of<CvLevelDevice>()[0]->level_volts == 0.0);
    CHECK_FALSE(rig.changed());
}

TEST_CASE("An edit that fails inside never throws, it says so and changes nothing", "[app][UI-4][UI-22]")
{
    Rig rig;
    const auto audio = rig.select_audio();
    const auto midi = rig.select_midi();
    REQUIRE(rig.chain.add_cv_level_device(audio).empty());
    const DeviceId cv = rig.audio_track().devices_of<CvLevelDevice>().at(0)->id;
    rig.save_baseline();

    rig.ports_fail = true;
    // Each of these asks the device what it has, which throws.
    CHECK_FALSE(rig.chain.add_cv_level_device(audio).empty());
    CHECK_FALSE(rig.chain.set_cv_output(audio, cv, "Mod").empty());
    CHECK_FALSE(rig.chain.set_midi_port(midi, "Synth").empty());
    rig.ports_fail = false;

    CHECK(rig.audio_track().devices_of<CvLevelDevice>().size() == 1);
    CHECK(rig.audio_track().devices_of<CvLevelDevice>()[0]->output == "Pitch");
    CHECK_FALSE(rig.midi_track().midi_output.has_value());
    CHECK_FALSE(rig.changed());
}

TEST_CASE("Every kind of edit to the chain is an unsaved change", "[app][UI-20][UI-4]")
{
    Rig rig;
    const auto audio = rig.select_audio();
    const auto midi = rig.select_midi();

    const auto after = [&](auto&& edit) {
        rig.save_baseline();
        REQUIRE_FALSE(rig.changed());
        edit();
        CHECK(rig.changed());
    };
    after([&] { REQUIRE(rig.chain.add_cv_level_device(audio).empty()); });
    const DeviceId cv = rig.audio_track().devices_of<CvLevelDevice>().at(0)->id;
    after([&] { REQUIRE(rig.chain.set_cv_level(audio, cv, 1.5).empty()); });
    after([&] { REQUIRE(rig.chain.set_cv_output(audio, cv, "Mod").empty()); });
    after([&] { REQUIRE(rig.chain.remove_cv_level_device(audio, cv).empty()); });
    after([&] { REQUIRE(rig.chain.add_effect(audio, choice_of(Kind::recorder_effect)).empty()); });
    const DeviceId effect = rig.audio_track().effects().at(0)->id;
    after([&] { REQUIRE(rig.chain.remove_effect(audio, effect).empty()); });
    after([&] { REQUIRE(rig.chain.set_midi_port(midi, "Drums").empty()); });
    after([&] { REQUIRE(rig.chain.set_midi_channel(midi, 10).empty()); });
    after([&] { REQUIRE(rig.chain.set_midi_port(midi, std::nullopt).empty()); });
}

// ---- Which track an edit is for -------------------------------------------------

TEST_CASE("An edit made after the selection moved goes to the track it was opened for",
          "[app][UI-4]")
{
    Rig rig;
    const auto opened_for = rig.select_audio();
    rig.session.grid().select_track(rig.midi); // the menu is still open

    CHECK(rig.chain.add_cv_level_device(opened_for).empty());
    CHECK(rig.chain.add_effect(opened_for, choice_of(Kind::recorder_effect)).empty());

    CHECK(rig.audio_track().devices_of<CvLevelDevice>().size() == 1);
    CHECK(rig.audio_track().effects().size() == 1);
    CHECK(rig.midi_track().devices_of<CvLevelDevice>().empty());
    CHECK(rig.midi_track().effects().empty());
}

TEST_CASE("An edit for a track that was deleted changes nothing", "[app][UI-4]")
{
    Rig rig;
    const auto opened_for = rig.select_midi();
    REQUIRE(rig.chain.add_cv_level_device(opened_for).empty());
    const auto device = rig.chain.view().cv_devices.at(0).id;
    rig.session.grid().remove_track(rig.midi);
    (void)rig.session.grid().add_midi_track(); // another track in its place
    rig.save_baseline();

    CHECK_FALSE(rig.chain.add_cv_level_device(opened_for).empty());
    CHECK_FALSE(rig.chain.remove_cv_level_device(opened_for, device).empty());
    CHECK_FALSE(rig.chain.set_cv_level(opened_for, device, 1.0).empty());
    CHECK_FALSE(rig.chain.set_cv_output(opened_for, device, "Mod").empty());
    CHECK_FALSE(rig.chain.add_effect(opened_for, choice_of(Kind::recorder_effect)).empty());
    CHECK_FALSE(rig.chain.remove_effect(opened_for, DeviceId{1}).empty());
    CHECK_FALSE(rig.chain.set_midi_port(opened_for, "Drums").empty());
    CHECK_FALSE(rig.chain.set_midi_channel(opened_for, 2).empty());

    for (const auto& track : rig.session.project().tracks()) {
        CHECK(track.devices_of<CvLevelDevice>().empty());
        CHECK(track.effects().empty());
        CHECK_FALSE(track.midi_output.has_value());
    }
    CHECK_FALSE(rig.changed());
}

TEST_CASE("An edit made after another Project was opened changes nothing", "[app][UI-4]")
{
    Rig rig;
    const auto opened_for = rig.select_audio();
    // The same Project again: new in the session, with the same track ids.
    rig.session.open(rig.elsewhere.path() / "Baseline");
    REQUIRE(rig.session.project().tracks().at(rig.audio).id == opened_for.track);

    CHECK_FALSE(rig.chain.add_cv_level_device(opened_for).empty());
    CHECK_FALSE(rig.chain.add_effect(opened_for, choice_of(Kind::recorder_effect)).empty());

    CHECK(rig.audio_track().devices_of<CvLevelDevice>().empty());
    CHECK(rig.audio_track().effects().empty());
    CHECK_FALSE(rig.changed());
}

// ---- Audio effects (TRK-1, PLG-4) -----------------------------------------------

TEST_CASE("An audio effect is added to an Audio Track, in order, and removed",
          "[app][TRK-1][PLG-4][UI-4]")
{
    Rig rig;
    const auto target = rig.select_audio();
    rig.save_baseline();
    CHECK(rig.chain.view().takes_effects);

    CHECK(rig.chain.add_effect(target, choice_of(Kind::recorder_effect)).empty());
    CHECK(rig.chain.add_effect(target, choice_of(Kind::recorder_effect)).empty());

    REQUIRE(rig.audio_track().effects().size() == 2);
    CHECK(rig.audio_track().effects()[0]->plugin_id == "org.evenflow.test.recorder-effect");
    CHECK(rig.changed());
    auto view = rig.chain.view();
    REQUIRE(view.effects.size() == 2);
    CHECK(view.effects[0].status.state == InstrumentStatus::State::no_audio);
    CHECK(view.effects[0].status.text
          == "Evenflow Test Recorder Effect (not loaded: there is no audio device)");
    CHECK(view.effects[0].id != view.effects[1].id);

    const auto first = view.effects[0].id;
    const auto second = view.effects[1].id;
    CHECK(rig.chain.remove_effect(target, first).empty());
    REQUIRE(rig.audio_track().effects().size() == 1);
    CHECK(rig.audio_track().effects()[0]->id == second);
    CHECK(rig.chain.remove_effect(target, second).empty());
    CHECK(rig.chain.view().effects.empty());
    // Taking away what is not there is refused with a reason, and changes nothing.
    CHECK_FALSE(rig.chain.remove_effect(target, second).empty());
}

TEST_CASE("Only audio effects are offered to the effect chain", "[app][PLG-4]")
{
    Rig rig;
    const auto target = rig.select_audio();
    rig.save_baseline();

    CHECK_FALSE(rig.chain.add_effect(target, choice_of(Kind::recorder_instrument)).empty());
    CHECK_FALSE(rig.chain.add_effect(target, choice_of(Kind::crash)).empty());
    // A plugin the scan no longer finds.
    CHECK_FALSE(rig.chain.add_effect(
                       target, PluginChoice{PluginFormat::clap, "org.example.gone", "Gone", ""})
                    .empty());

    CHECK(rig.audio_track().effects().empty());
    CHECK_FALSE(rig.changed());
}

TEST_CASE("A MIDI Track takes audio effects after its Instrument", "[app][TRK-1]")
{
    Rig rig;
    const auto target = rig.select_midi();
    CHECK_FALSE(rig.chain.view().takes_effects);

    // Without an Instrument there is no audio to put an effect on.
    CHECK_FALSE(rig.chain.add_effect(target, choice_of(Kind::recorder_effect)).empty());
    CHECK(rig.midi_track().effects().empty());

    REQUIRE(rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument)).empty());
    CHECK(rig.chain.view().takes_effects);
    CHECK(rig.chain.add_effect(target, choice_of(Kind::recorder_effect)).empty());
    CHECK(rig.midi_track().effects().size() == 1);
}

TEST_CASE("An effect that is not installed stays in the Project and is shown as not found",
          "[app][PLG-50]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_effect(target, choice_of(Kind::recorder_effect)).empty());
    PluginCatalog without_it;
    PluginScanResult result;
    result.report.plugins = {found_plugin(Kind::crash)};
    without_it.scan_done(result);
    ChainModel chain(rig.session, rig.engine, without_it);

    const auto view = chain.view();

    REQUIRE(view.effects.size() == 1);
    CHECK(view.effects[0].status.state == InstrumentStatus::State::not_found);
    CHECK(view.effects[0].status.text.find("Evenflow Test Recorder Effect") != std::string::npos);
    REQUIRE(rig.audio_track().effects().size() == 1);
    CHECK(chain.remove_effect(view.target, view.effects[0].id).empty());
}

// ---- A MIDI Track's input (TRK-10, TRK-11) --------------------------------------

TEST_CASE("A MIDI Track chooses the port, channel and monitor of its input",
          "[app][TRK-10][TRK-11][MID-40]")
{
    Rig rig;
    const auto target = rig.select_midi();
    rig.save_baseline();

    // Every port and channel, heard while the track is selected.
    auto view = rig.chain.view();
    CHECK(view.midi_input.shown);
    CHECK(view.midi_input.source == MidiInputSource{});
    CHECK(view.midi_input.port_found);
    CHECK(view.midi_input_ports == std::vector<std::string>{"Keys", "Pads"});

    CHECK(rig.chain.set_midi_input_port(target, "Pads").empty());
    CHECK(rig.chain.set_midi_input_channel(target, 16).empty());
    CHECK(rig.chain.set_midi_monitor(target, InputMonitor::on).empty());
    const MidiInputSource chosen{.port = "Pads", .channel = 16, .monitor = InputMonitor::on};
    CHECK(rig.midi_track().midi_input == chosen);
    CHECK(rig.chain.view().midi_input.source == chosen);
    CHECK(rig.changed());

    // Each is a step of its own.
    CHECK(rig.session.editor().history().undo_name() == "Change MIDI Monitor");
    REQUIRE(rig.session.undo());
    CHECK(rig.session.editor().history().undo_name() == "Change MIDI Input Channel");
    REQUIRE(rig.session.undo());
    CHECK(rig.session.editor().history().undo_name() == "Change MIDI Input Port");
    CHECK(rig.midi_track().midi_input == MidiInputSource{.port = "Pads"});

    // Back to all of them.
    CHECK(rig.chain.set_midi_input_channel(target, 2).empty());
    CHECK(rig.chain.set_midi_input_port(target, std::nullopt).empty());
    CHECK(rig.chain.set_midi_input_channel(target, std::nullopt).empty());
    CHECK(rig.midi_track().midi_input == MidiInputSource{});
}

TEST_CASE("A MIDI input that is not valid is refused", "[app][TRK-10]")
{
    Rig rig;
    const auto midi = rig.select_midi();
    CHECK_FALSE(rig.chain.set_midi_input_port(midi, "Synth").empty());
    CHECK_FALSE(rig.chain.set_midi_input_channel(midi, 0).empty());
    CHECK_FALSE(rig.chain.set_midi_input_channel(midi, 17).empty());
    CHECK(rig.midi_track().midi_input == MidiInputSource{});

    const auto audio = rig.select_audio();
    CHECK_FALSE(rig.chain.view().midi_input.shown);
    CHECK_FALSE(rig.chain.set_midi_input_port(audio, "Keys").empty());
    CHECK_FALSE(rig.chain.set_midi_monitor(audio, InputMonitor::on).empty());
    CHECK_FALSE(rig.changed());
}

TEST_CASE("A MIDI input port the device no longer has is kept and shown as missing",
          "[app][TRK-10][PRJ-5]")
{
    Rig rig;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.set_midi_input_port(target, "Pads").empty());
    rig.ports.midi_inputs = {"Keys"};
    CHECK_FALSE(rig.chain.view().midi_input.port_found);
    // Its other settings can still be changed.
    CHECK(rig.chain.set_midi_input_channel(target, 3).empty());
    CHECK(rig.midi_track().midi_input.port == "Pads");
}

// ---- A MIDI Track's output (TRK-12) ---------------------------------------------

TEST_CASE("A MIDI Track with no Instrument chooses its MIDI port and channel",
          "[app][TRK-12][UI-4]")
{
    Rig rig;
    const auto target = rig.select_midi();
    rig.save_baseline();

    auto view = rig.chain.view();
    CHECK(view.midi_output.shown);
    CHECK(view.midi_output.in_use);
    CHECK_FALSE(view.midi_output.target.has_value());
    CHECK(view.midi_output_ports == std::vector<std::string>{"Synth", "Drums"});

    // A port, on the first channel until one is chosen.
    CHECK(rig.chain.set_midi_port(target, "Drums").empty());
    REQUIRE(rig.midi_track().midi_output.has_value());
    CHECK(rig.midi_track().midi_output->port == "Drums");
    CHECK(rig.midi_track().midi_output->channel == 1);
    CHECK(rig.changed());

    CHECK(rig.chain.set_midi_channel(target, 10).empty());
    CHECK(rig.midi_track().midi_output->channel == 10);
    // Another port keeps the channel.
    CHECK(rig.chain.set_midi_port(target, "Synth").empty());
    CHECK(rig.midi_track().midi_output == MidiOutputTarget{"Synth", 10});
    view = rig.chain.view();
    REQUIRE(view.midi_output.target.has_value());
    CHECK(view.midi_output.port_found);

    // None sends nowhere.
    CHECK(rig.chain.set_midi_port(target, std::nullopt).empty());
    CHECK_FALSE(rig.midi_track().midi_output.has_value());
}

TEST_CASE("A MIDI port or channel that is not valid is refused", "[app][TRK-12]")
{
    Rig rig;
    const auto target = rig.select_midi();
    // A channel needs a port first.
    CHECK_FALSE(rig.chain.set_midi_channel(target, 3).empty());
    REQUIRE(rig.chain.set_midi_port(target, "Synth").empty());
    rig.save_baseline();

    CHECK_FALSE(rig.chain.set_midi_port(target, "Not a port").empty());
    CHECK_FALSE(rig.chain.set_midi_channel(target, 0).empty());
    CHECK_FALSE(rig.chain.set_midi_channel(target, 17).empty());

    CHECK(rig.midi_track().midi_output == MidiOutputTarget{"Synth", 1});
    CHECK_FALSE(rig.changed());
}

TEST_CASE("An Audio Track has no MIDI output", "[app][TRK-12]")
{
    Rig rig;
    const auto target = rig.select_audio();
    CHECK_FALSE(rig.chain.view().midi_output.shown);

    CHECK_FALSE(rig.chain.set_midi_port(target, "Synth").empty());
    CHECK_FALSE(rig.audio_track().midi_output.has_value());
}

TEST_CASE("A MIDI output is not in use while the track has an Instrument, and is kept for when it goes",
          "[app][TRK-12][TRK-1]")
{
    Rig rig;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.set_midi_port(target, "Drums").empty());
    REQUIRE(rig.chain.set_midi_channel(target, 4).empty());

    REQUIRE(rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument)).empty());
    auto view = rig.chain.view();
    CHECK(view.midi_output.shown);
    CHECK_FALSE(view.midi_output.in_use);
    CHECK(view.midi_output.target == MidiOutputTarget{"Drums", 4});

    REQUIRE(rig.chain.remove_instrument(target).empty());
    view = rig.chain.view();
    CHECK(view.midi_output.in_use);
    CHECK(view.midi_output.target == MidiOutputTarget{"Drums", 4});
}

TEST_CASE("A MIDI port the device no longer has is shown as not found and kept", "[app][TRK-12]")
{
    Rig rig;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.set_midi_port(target, "Drums").empty());
    rig.ports.midi_outputs = {"Synth"};

    const auto view = rig.chain.view();

    CHECK_FALSE(view.midi_output.port_found);
    CHECK(rig.midi_track().midi_output->port == "Drums");
    // The channel can still be changed without choosing a port again.
    CHECK(rig.chain.set_midi_channel(target, 2).empty());
}

TEST_CASE("A MIDI Track takes the notes of another, or a port's", "[app][TRK-26][TRK-27]")
{
    Rig rig;
    const TrackId first = rig.midi_track().id;
    (void)rig.session.grid().add_midi_track();
    const Track* other = nullptr;
    for (const Track& track : rig.session.project().tracks()) {
        if (track.kind == TrackKind::midi && track.id != first) {
            other = &track;
        }
    }
    REQUIRE(other != nullptr);
    const TrackId second = other->id;
    const std::string name = other->name;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.set_midi_input_channel(target, 4).empty());
    REQUIRE(rig.chain.set_midi_monitor(target, InputMonitor::on).empty());

    auto offered = rig.chain.midi_input_tracks(target);
    REQUIRE(offered.size() == 1); // neither itself nor the Audio Track
    CHECK(offered[0].id == second);
    CHECK(offered[0].loop.empty());
    CHECK(rig.chain.set_midi_input_track(target, second).empty());
    CHECK(rig.midi_track().midi_input
          == MidiInputSource{.monitor = InputMonitor::on, .track = second});
    CHECK(rig.session.editor().history().undo_name() == "Change MIDI Input Track");
    CHECK(rig.chain.view().midi_input.track == name);
    CHECK_FALSE(rig.chain.set_midi_input_channel(target, 3).empty());

    // The other way round it would close a loop: listed, but refused.
    const ChainModel::Target back{.project = target.project, .track = second};
    offered = rig.chain.midi_input_tracks(back);
    REQUIRE(offered.size() == 1);
    CHECK_FALSE(offered[0].loop.empty());
    CHECK_FALSE(rig.chain.set_midi_input_track(back, first).empty());

    // A port takes its place.
    CHECK(rig.chain.set_midi_input_port(target, std::nullopt).empty());
    CHECK(rig.midi_track().midi_input == MidiInputSource{.monitor = InputMonitor::on});
}

TEST_CASE("A MIDI Track plays the Instrument of another on a channel", "[app][TRK-26]")
{
    Rig rig;
    (void)rig.session.grid().add_midi_track();
    const auto target = rig.select_midi();
    TrackId second{};
    for (const Track& track : rig.session.project().tracks()) {
        if (track.kind == TrackKind::midi && track.id != target.track) {
            second = track.id;
        }
    }
    const ChainModel::Target other{.project = target.project, .track = second};
    CHECK(rig.chain.midi_output_tracks(target).empty()); // it has no Instrument yet
    CHECK_FALSE(rig.chain.set_midi_output_track(target, second).empty());
    REQUIRE(rig.chain.choose_instrument(other, choice_of(Kind::recorder_instrument)).empty());

    REQUIRE(rig.chain.midi_output_tracks(target).size() == 1);
    CHECK(rig.chain.set_midi_output_track(target, second).empty());
    CHECK(rig.chain.set_midi_channel(target, 7).empty());
    CHECK(rig.midi_track().midi_output == MidiOutputTarget::to_track(second, 7));
    CHECK(rig.chain.view().midi_output.port_found);
    CHECK(rig.chain.view().midi_output.track == rig.session.project().track(second).name);

    // It is offered as long as it is chosen; a port keeps the channel.
    REQUIRE(rig.chain.remove_instrument(other).empty());
    CHECK(rig.chain.midi_output_tracks(target).size() == 1);
    CHECK(rig.chain.set_midi_port(target, "Drums").empty());
    CHECK(rig.midi_track().midi_output == MidiOutputTarget{"Drums", 7});
    CHECK(rig.chain.midi_output_tracks(target).empty());
}

TEST_CASE("The notes of a MIDI Track reach the MIDI port and channel chosen for it",
          "[app][TRK-12][SYNC-6]")
{
    Rig rig;
    const auto target = rig.select_midi();
    const TrackId track = target.track;
    REQUIRE(rig.session.grid().create_midi_clip(rig.midi, 0).empty());
    rig.session.project().add_midi_note(rig.session.project().clip_at(track, 0),
        MidiNote{.pitch = 64, .start = 0, .length = ticks_per_quarter_note, .velocity = 90});
    REQUIRE(rig.chain.set_midi_port(target, "Drums").empty());
    REQUIRE(rig.chain.set_midi_channel(target, 10).empty());
    rig.engine.update(rig.session.project());

    LoopbackDevice device(rig.engine, format);
    const ClipId clip = rig.midi_track().slots.at(0).clip.midi()->id;
    REQUIRE(rig.engine.launch_clip(track, clip));
    device.step(48000 / 2); // a quarter note is half a second at 120 BPM
    // Another port and channel, between runs.
    REQUIRE(rig.chain.set_midi_port(target, "Synth").empty());
    REQUIRE(rig.chain.set_midi_channel(target, 3).empty());

    std::vector<MidiMessage> drums;
    for (const auto& record : device.midi_events(1)) {
        drums.push_back(record.message);
    }
    REQUIRE_FALSE(drums.empty());
    CHECK(drums.front() == MidiMessage::note_on(9, 64, 90)); // channel 10 is 9 on the wire
    CHECK(std::ranges::all_of(drums, [](const MidiMessage& m) { return m.channel() == 9; }));

    // From now on the notes go to the port and channel chosen after.
    device.clear_midi_events();
    device.step(48000 * 2); // the clip loops
    CHECK(std::ranges::none_of(device.midi_events(1), [](const LoopbackDevice::MidiRecord& record) {
        return record.message.is_note_on();
    }));
    const auto& synth = device.midi_events(0);
    REQUIRE_FALSE(synth.empty());
    CHECK(synth.front().message == MidiMessage::note_on(2, 64, 90));
    device.stop();
}

// ---- A CLAP effect is heard (PLG-11) --------------------------------------------

namespace {

// Audio Track 0 plays a constant clip, with the repo's recorder effect installed
// and hosted in the real Sandbox.
struct EffectRig {
    EffectRig()
    {
        file = rig.sources.write("tone.wav",
                                 evenflow::test::float_wav_file(
                                     48000, {std::vector<float>(48000, 0.5f), std::vector<float>(48000, 0.5f)}));
        // Tape, so the clip is the tone as stored: Smooth, the default
        // (AUD-31), fades its stretcher in and out of the file's own sound.
        rig.session.grid().set_default_stretch_mode(evenflow::engine::StretchMode::repitch);
        REQUIRE(rig.session.grid().import_file(rig.audio, 0, file).empty());
        rig.engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                       .plugins =
                                                           {found_plugin(Kind::recorder_effect)},
                                                       .wait = 10s,
                                                       .loading = PluginLoading::blocking});
        target = rig.select_audio();
    }

    Rig rig;
    std::filesystem::path file;
    ChainModel::Target target;
    const tp::ScopedLog log;
};

bool silent(const std::vector<float>& samples)
{
    return std::ranges::all_of(samples, [](float s) { return s == 0.0f; });
}

} // namespace

TEST_CASE("A CLAP effect added in the chain is heard, and gone when removed",
          "[app][PLG-11][TRK-1][test_plugins][TEST-5]")
{
    EffectRig fixture;
    Rig& rig = fixture.rig;
    OfflineRenderer renderer(rig.engine, format);
    const ClipId clip = rig.audio_track().slots.at(0).clip->id;
    REQUIRE(rig.engine.launch_clip(fixture.target.track, clip));
    const RenderedChannels dry = renderer.render(4 * block);
    REQUIRE_FALSE(silent(dry[0]));

    REQUIRE(rig.chain.add_effect(fixture.target, choice_of(Kind::recorder_effect)).empty());
    REQUIRE(rig.engine.plugins().missing().empty());
    const RenderedChannels wet = renderer.render(4 * block);

    // The audio passes through it to the bit, and the plugin ran in the Sandbox.
    CHECK(wet[0].back() == dry[0].back());
    CHECK(wet[1].back() == dry[1].back());
    auto events = tp::read_recorder_log(fixture.log.path());
    CHECK(tp::events_of_kind(events, "open").size() == 1);
    CHECK(tp::events_of_kind(events, "activate").size() == 1);
    CHECK(tp::events_of_kind(events, "close").empty());
    CHECK_FALSE(rig.engine.pop_problem().has_value());

    // Taking it away unloads it, and the track plays on without it.
    const DeviceId device = rig.chain.view().effects.at(0).id;
    REQUIRE(rig.chain.remove_effect(fixture.target, device).empty());
    const RenderedChannels after = renderer.render(4 * block);
    rig.engine.reclaim();
    CHECK(after[0].back() == dry[0].back());
    CHECK(rig.chain.view().effects.empty());
    events = tp::read_recorder_log(fixture.log.path());
    CHECK(tp::events_of_kind(events, "close").size() == 1);
}

TEST_CASE("A value changed in the parameter panel reaches the effect as a parameter event",
          "[app][PLG-20][test_plugins][TEST-5]")
{
    EffectRig fixture;
    Rig& rig = fixture.rig;
    OfflineRenderer renderer(rig.engine, format);
    REQUIRE(rig.chain.add_effect(fixture.target, choice_of(Kind::recorder_effect)).empty());
    const DeviceId device = rig.chain.view().effects.at(0).id;
    (void)renderer.render(2 * block);

    ParameterPanelModel panel(parameters_of(rig.engine.plugins()));
    panel.open(device, "Effect");

    // The recorder effect publishes five parameters; one is hidden and one
    // read-only, and neither is listed.
    auto view = panel.view();
    REQUIRE(view.rows.size() == 3);
    CHECK(view.rows[0].name == "Gain");
    CHECK(view.rows[1].name == "Tone");
    CHECK(view.rows[2].name == "Mode");
    CHECK(view.rows[2].stepped);
    CHECK(view.rows[0].value == 0.0);
    CHECK(view.rows[1].value == 0.5);
    panel.set_search("ton");
    REQUIRE(panel.view().rows.size() == 1);
    CHECK(panel.view().rows[0].id == tp::param_tone);
    panel.set_search("hidden");
    CHECK(panel.view().rows.empty());
    panel.set_search("");

    // Changing a value sends it; the plugin has it as an event, and says so.
    CHECK(panel.set_value(tp::param_gain, -9.0).empty());
    CHECK(panel.set_value(tp::param_mode, 2.0).empty());
    CHECK_FALSE(panel.set_value(tp::param_hidden, 1.0).empty());
    CHECK_FALSE(panel.set_value(tp::param_meter, 1.0).empty());
    (void)renderer.render(2 * block);
    const auto values =
        tp::events_of_kind(tp::read_recorder_log(fixture.log.path()), "param_value");
    REQUIRE(values.size() == 2);
    CHECK(values[0].integer("param") == tp::param_gain);
    CHECK(values[0].real("value") == -9.0);
    CHECK(values[0].integer("offset") == 0);
    CHECK(values[1].integer("param") == tp::param_mode);
    CHECK(values[1].real("value") == 2.0);

    // Read again, the panel has what the plugin has now.
    panel.refresh();
    view = panel.view();
    CHECK(view.rows[0].value == -9.0);
    CHECK(view.rows[2].value == 2.0);
    CHECK(view.rows[1].value == 0.5);

    // An effect taken away leaves the panel with nothing to send to.
    REQUIRE(rig.chain.remove_effect(fixture.target, device).empty());
    CHECK_FALSE(panel.set_value(tp::param_gain, -3.0).empty());
    panel.refresh();
    CHECK(panel.view().rows.empty());
    CHECK_FALSE(rig.engine.pop_problem().has_value());
}

TEST_CASE("A value changed in the parameter panel reaches an Instrument as a parameter event",
          "[app][PLG-20][test_plugins][TEST-5]")
{
    Rig rig;
    const tp::ScopedLog log;
    rig.engine.plugins().set_hosting(
        PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                      .plugins = {found_plugin(Kind::recorder_instrument)},
                      .wait = 10s,
                      .loading = PluginLoading::blocking});
    const auto target = rig.select_midi();
    OfflineRenderer renderer(rig.engine, format);
    REQUIRE(rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument)).empty());
    REQUIRE(rig.engine.plugins().missing().empty());
    (void)renderer.render(2 * block);

    ParameterPanelModel panel(parameters_of(rig.engine.plugins()));
    panel.open(rig.chain.view().instrument_device, "Instrument");
    REQUIRE(panel.view().rows.size() == 3);
    CHECK(panel.set_value(tp::param_tone, 0.125).empty());
    (void)renderer.render(2 * block);

    const auto values = tp::events_of_kind(tp::read_recorder_log(log.path()), "param_value");
    REQUIRE(values.size() == 1);
    CHECK(values[0].integer("param") == tp::param_tone);
    CHECK(values[0].real("value") == 0.125);
}

TEST_CASE("Clicking a parameter in the panel maps the LFO picked to it, and the panel shows it move",
          "[app][PLG-20][PLG-23][MOD-6][MOD-10][test_plugins][TEST-5]")
{
    EffectRig fixture;
    Rig& rig = fixture.rig;
    OfflineRenderer renderer(rig.engine, format);
    REQUIRE(rig.chain.add_effect(fixture.target, choice_of(Kind::recorder_effect)).empty());
    const DeviceId device = rig.chain.view().effects.at(0).id;
    ModulationModel modulation(rig.session, rig.engine);
    ParameterPanelModel panel(modulation.parameter_source());
    panel.open(device, "Effect");
    // The panel's rows: Gain, Tone and Mode.
    const auto row = [&panel](std::size_t n) { return panel.view().rows.at(n); };
    CHECK_FALSE(row(1).mappable);
    CHECK_FALSE(panel.map(tp::param_tone).empty()); // no Source is picked

    const ModulationModel::Target target{rig.session.generation(), fixture.target.track};
    REQUIRE(modulation.add_module(target, engine::Lfo{}).empty());
    const auto lfo = *modulation.view().selected;
    modulation.start_mapping(lfo);
    CHECK(row(0).mappable);
    CHECK(row(1).mappable);
    CHECK(row(2).mappable);
    REQUIRE(panel.map(tp::param_tone).empty());
    CHECK_FALSE(modulation.mapping()); // one click maps once
    CHECK_FALSE(row(1).mappable);
    const auto amounts = [&rig] { return mappings_of(rig.session.project()); };
    REQUIRE(amounts().size() == 1);
    CHECK(amounts()[0].destination
          == ModulationDestination{
              PluginParameterDestination{device, tp::param_tone}});

    (void)renderer.render(2 * block);
    CHECK(row(1).modulation.modulated);
    CHECK_FALSE(row(1).modulation.driven);
    REQUIRE(row(1).modulation.now);
    CHECK(*row(1).modulation.now > 0.5);
    CHECK(row(1).value == 0.5);
    CHECK_FALSE(row(0).modulation.modulated);
    CHECK_FALSE(row(0).modulation.now);

    // As a Range mapping it covers what it covered, in the plugin's units, and a hand on
    // the control takes it over (MOD-24), which is no edit of the Project.
    const std::string named =
        rig.audio_track().name + ": Tone (" + choice_of(Kind::recorder_effect).name + ")";
    CHECK(modulation.view().amounts.at(0).destination == named);
    const auto amount = amounts()[0].id;
    REQUIRE(modulation.set_mode(amount, ModulationMode::range).empty());
    CHECK(modulation.view().amounts.at(0).minimum == 0.25);
    CHECK(modulation.view().amounts.at(0).maximum == 0.75);
    CHECK(modulation.view().amounts.at(0).minimum_control.max == 1.0);
    REQUIRE(modulation.set_maximum(amount, 7.0).empty());
    CHECK(amounts()[0].maximum == 1.0);
    CHECK(row(1).modulation.driven);
    CHECK_FALSE(row(1).modulation.held);
    const auto edits = rig.session.history().undo_name();
    REQUIRE(panel.set_value(tp::param_tone, 0.1).empty());
    CHECK(row(1).modulation.held);
    CHECK(row(1).modulation.base == 0.1);
    CHECK(rig.session.history().undo_name() == edits);
    modulation.release(PluginParameterDestination{device, tp::param_tone});
    CHECK_FALSE(row(1).modulation.held);

    // A parameter that the plugin hides, and one there is not.
    for (const std::uint32_t parameter : {tp::param_hidden, std::uint32_t{999}}) {
        modulation.start_mapping(lfo);
        CHECK_FALSE(modulation.click_plugin_parameter(device, parameter).empty());
        CHECK_FALSE(modulation.mapping());
    }
    CHECK(amounts().size() == 1);

    // It goes with the effect.
    REQUIRE(rig.chain.remove_effect(fixture.target, device).empty());
    CHECK(amounts().empty());
    modulation.start_mapping(lfo);
    CHECK_FALSE(modulation.click_plugin_parameter(device, tp::param_tone).empty());
}

TEST_CASE("The mapping of a plugin that is not loaded is listed, and its range is left alone",
          "[app][PLG-20][MOD-10][UI-5]")
{
    Rig rig;
    const auto target = rig.select_audio();
    auto& project = rig.session.project();
    const DeviceId device = project.add_device(
        target.track, PluginDevice{.role = PluginRole::effect,
                                                     .plugin_id = "gone",
                                                     .name = "Gone"});
    ModulationModel modulation(rig.session, rig.engine);
    REQUIRE(modulation.add_module({rig.session.generation(), target.track}, engine::Lfo{}).empty());
    const auto lfo = *modulation.view().selected;
    const auto amount = project.add_offset(
        lfo, PluginParameterDestination{device, 7}, 0.5);
    CHECK(modulation.view().amounts.at(0).destination
          == rig.audio_track().name + ": Parameter 7 (Gone)");
    CHECK_FALSE(modulation.set_mode(amount, ModulationMode::range).empty());
    CHECK(modulation.set_strength(amount, 0.25).empty());

    project.set_amount_range(amount, 20.0, 300.0);
    const auto shown = modulation.view().amounts.at(0);
    CHECK(shown.minimum == 20.0);
    CHECK(shown.maximum == 300.0);
    CHECK(shown.maximum_control.max == 300.0);
    CHECK_FALSE(modulation.set_minimum(amount, 30.0).empty());
    CHECK(mappings_of(project).at(0).minimum == 20.0);

    modulation.start_mapping(lfo);
    CHECK_FALSE(modulation.click_plugin_parameter(device, 8).empty());
    CHECK(mappings_of(project).size() == 1);
}

TEST_CASE("The track's audio goes through its effect in the Sandbox: a lost Sandbox is silence",
          "[app][PLG-11][PLG-12][test_plugins][TEST-5]")
{
    EffectRig fixture;
    Rig& rig = fixture.rig;
    OfflineRenderer renderer(rig.engine, format);
    const ClipId clip = rig.audio_track().slots.at(0).clip->id;
    REQUIRE(rig.engine.launch_clip(fixture.target.track, clip));
    REQUIRE(rig.chain.add_effect(fixture.target, choice_of(Kind::recorder_effect)).empty());
    REQUIRE_FALSE(silent(renderer.render(4 * block)[0]));

    // A short wait from now on; then the Sandbox dies.
    rig.engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                   .plugins = {found_plugin(Kind::recorder_effect)},
                                                   .wait = 30ms,
                                                   .loading = PluginLoading::blocking});
    const auto opened = tp::events_of_kind(tp::read_recorder_log(fixture.log.path()), "open");
    REQUIRE_FALSE(opened.empty());
    kill_process(opened.back().integer("pid"));

    CHECK(silent(renderer.render(4 * block)[0]));
    CHECK(silent(renderer.render(4 * block)[1]));
}

// ---- Save and open --------------------------------------------------------------

TEST_CASE("The CV levels, effects and MIDI output are there after saving and opening the Project",
          "[app][PRJ-2][CV-20][TRK-1][TRK-12]")
{
    Rig rig;
    const auto audio = rig.select_audio();
    REQUIRE(rig.chain.add_cv_level_device(audio).empty());
    const auto cv = rig.chain.view().cv_devices.at(0).id;
    REQUIRE(rig.chain.set_cv_output(audio, cv, "Mod").empty());
    REQUIRE(rig.chain.set_cv_level(audio, cv, -0.25).empty());
    REQUIRE(rig.chain.add_effect(audio, choice_of(Kind::recorder_effect)).empty());
    const auto midi = rig.select_midi();
    REQUIRE(rig.chain.set_midi_port(midi, "Drums").empty());
    REQUIRE(rig.chain.set_midi_channel(midi, 12).empty());
    REQUIRE(rig.chain.add_cv_level_device(midi).empty());
    rig.session.save_as(rig.elsewhere.path() / "Song");
    CHECK_FALSE(rig.session.has_unsaved_changes());

    rig.session.open(rig.elsewhere.path() / "Song");

    rig.select_audio();
    auto view = rig.chain.view();
    REQUIRE(view.cv_devices.size() == 1);
    CHECK(view.cv_devices[0].output.name == "Mod");
    CHECK(view.cv_devices[0].level_volts == -0.25);
    REQUIRE(view.effects.size() == 1);
    CHECK(view.effects[0].status.state == InstrumentStatus::State::no_audio);
    CHECK(view.effects[0].status.text.starts_with("Evenflow Test Recorder Effect"));
    rig.select_midi();
    view = rig.chain.view();
    CHECK(view.midi_output.target == MidiOutputTarget{"Drums", 12});
    REQUIRE(view.cv_devices.size() == 1);
    CHECK(view.cv_devices[0].output.name == "Pitch");
    CHECK_FALSE(rig.session.has_unsaved_changes());
    // And it plays: the opened Project's voltage is at the output.
    CHECK(voltage_of(rig.engine, 3) == Approx(-0.25));
}

// ---- The pitch and gate device (CV-10..CV-14) -----------------------------------

TEST_CASE("A voice whose pitch is modulated is marked and shows what is added",
          "[app][CV-17][MOD-6]")
{
    Rig rig;
    auto& project = rig.session.project();
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    REQUIRE(rig.chain.set_pitch_gate_voices(target, 2).empty());
    const auto device = rig.midi_track().pitch_gate()->id;
    CHECK_FALSE(rig.chain.view().pitch_gate->voices.at(1).pitch_modulation.any());

    const auto amount = project.add_offset(project.add_lfo(rig.midi_track().id),
                                           VoicePitchDestination{device, 1}, 0.1);
    project.set_amount_range(amount, 7.0, 7.0);
    rig.engine.update(project);
    CHECK(rig.chain.view().pitch_gate->voices.at(1).pitch_modulation.any());
    OfflineRenderer renderer(rig.engine, format);
    (void)renderer.render(3200);
    const auto voices = rig.chain.view().pitch_gate->voices;
    REQUIRE(voices.at(1).pitch_modulation.now);
    CHECK(*voices.at(1).pitch_modulation.now == Approx(7.0));
    CHECK_FALSE(voices.at(0).pitch_modulation.any());
    CHECK_FALSE(voices.at(0).pitch_modulation.now);
}

TEST_CASE("A MIDI Track chooses the pitch and gate device as its Instrument, and removes it",
          "[app][CV-10][PLG-4][UI-4]")
{
    Rig rig;
    const auto target = rig.select_midi();
    rig.save_baseline();
    CHECK_FALSE(rig.chain.view().pitch_gate.has_value());

    CHECK(rig.chain.choose_pitch_gate_device(target).empty());

    REQUIRE(rig.midi_track().pitch_gate() != nullptr);
    CHECK(rig.midi_track().instrument() == nullptr);
    CHECK(rig.changed());
    auto view = rig.chain.view();
    REQUIRE(view.pitch_gate.has_value());
    // The first two CV outputs there are take the pitch and the gate; velocity
    // is sent nowhere until it is chosen.
    CHECK(view.pitch_gate->voices.at(0).pitch.name == "Pitch");
    CHECK(view.pitch_gate->voices.at(0).gate.name == "Mod");
    CHECK_FALSE(view.pitch_gate->voices.at(0).velocity.name.has_value());
    CHECK(view.pitch_gate->voices.at(0).pitch.found);
    CHECK(view.pitch_gate->reference_note == 60.0);
    CHECK(view.pitch_gate->transpose == 0.0);
    CHECK(view.pitch_gate->bend_range == 2.0);
    CHECK(view.pitch_gate->gate_volts == 5.0);
    CHECK(view.pitch_gate->retrigger_ms == 2.0);
    CHECK(view.pitch_gate->velocity_max_volts == 5.0);
    // No plugin plays, so there is no audio for an effect, and the notes go
    // to the device and not to a MIDI port.
    CHECK_FALSE(view.instrument.has_value());
    CHECK_FALSE(view.takes_effects);
    CHECK_FALSE(view.midi_output.in_use);
    CHECK_FALSE(rig.chain.add_effect(target, choice_of(Kind::recorder_effect)).empty());
    CHECK(rig.midi_track().effects().empty());

    // Choosing it again changes nothing, and so adds no step.
    const std::size_t steps = rig.session.history().size();
    const DeviceId device = rig.midi_track().pitch_gate()->id;
    CHECK(rig.chain.choose_pitch_gate_device(target).empty());
    CHECK(rig.midi_track().pitch_gate()->id == device);
    CHECK(rig.session.history().size() == steps);

    CHECK(rig.chain.remove_pitch_gate_device(target).empty());
    CHECK(rig.midi_track().pitch_gate() == nullptr);
    CHECK_FALSE(rig.chain.view().pitch_gate.has_value());
    CHECK(rig.chain.view().midi_output.in_use);
    // Nothing to take away is no change either.
    const std::size_t after = rig.session.history().size();
    CHECK(rig.chain.remove_pitch_gate_device(target).empty());
    CHECK(rig.session.history().size() == after);
}

TEST_CASE("The pitch and gate device and a plugin Instrument take each other's place",
          "[app][CV-10][PLG-4]")
{
    Rig rig;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument)).empty());
    REQUIRE(rig.chain.add_effect(target, choice_of(Kind::recorder_effect)).empty());

    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    CHECK(rig.midi_track().instrument() == nullptr);
    CHECK(rig.midi_track().pitch_gate() != nullptr);
    // The effect stays in the Project for when an Instrument is back.
    CHECK(rig.midi_track().effects().size() == 1);

    REQUIRE(rig.chain.choose_instrument(target, choice_of(Kind::recorder_instrument)).empty());
    CHECK(rig.midi_track().instrument() != nullptr);
    CHECK(rig.midi_track().pitch_gate() == nullptr);
    CHECK(rig.chain.view().takes_effects);
}

TEST_CASE("An Audio Track has no Instrument position for the pitch and gate device",
          "[app][CV-10]")
{
    Rig rig;
    const auto target = rig.select_audio();
    CHECK_FALSE(rig.chain.choose_pitch_gate_device(target).empty());
    CHECK(rig.audio_track().pitch_gate() == nullptr);
    CHECK_FALSE(rig.chain.view().pitch_gate.has_value());
}

TEST_CASE("With no CV output marked a new pitch and gate device sends nowhere",
          "[app][CV-10][CV-1]")
{
    Rig rig;
    rig.ports.cv.clear();
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    const auto view = rig.chain.view();
    REQUIRE(view.pitch_gate.has_value());
    CHECK_FALSE(view.pitch_gate->voices.at(0).pitch.name.has_value());
    CHECK_FALSE(view.pitch_gate->voices.at(0).gate.name.has_value());
    CHECK(view.pitch_gate->voices.at(0).pitch.found); // sending nowhere is not a missing output
}

TEST_CASE("Each output of the pitch and gate device is sent to a CV output, or nowhere",
          "[app][CV-10]")
{
    Rig rig;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    rig.save_baseline();

    CHECK(rig.chain.set_pitch_gate_output(target, 0, &PitchGateVoiceOutputs::velocity,
                                          "Mod").empty());
    CHECK(rig.chain.set_pitch_gate_output(target, 0, &PitchGateVoiceOutputs::gate,
                                          "Pitch").empty());
    CHECK(rig.chain.set_pitch_gate_output(target, 0, &PitchGateVoiceOutputs::pitch,
                                          std::nullopt).empty());
    CHECK(rig.changed());
    const PitchGateVoiceOutputs& outputs = rig.midi_track().pitch_gate()->voices.at(0);
    CHECK(outputs.velocity == "Mod");
    CHECK(outputs.gate == "Pitch");
    CHECK_FALSE(outputs.pitch.has_value());

    // An output the device does not have is refused; the same one again is
    // no change.
    CHECK_FALSE(rig.chain.set_pitch_gate_output(target, 0, &PitchGateVoiceOutputs::pitch,
                                                "Nowhere").empty());
    CHECK_FALSE(rig.midi_track().pitch_gate()->voices.at(0).pitch.has_value());
    const std::size_t steps = rig.session.history().size();
    CHECK(rig.chain.set_pitch_gate_output(target, 0, &PitchGateVoiceOutputs::gate,
                                          "Pitch").empty());
    CHECK(rig.session.history().size() == steps);

    // One that was unmarked since is kept, and shown as not found.
    rig.ports.cv = {{"Pitch", 10.0}};
    const auto view = rig.chain.view();
    CHECK(view.pitch_gate->voices.at(0).gate.found);
    CHECK_FALSE(view.pitch_gate->voices.at(0).velocity.found);
    CHECK(rig.midi_track().pitch_gate()->voices.at(0).velocity == "Mod");
}

TEST_CASE("A voice uses a pitch table of its pitch output, and says when it is not there",
          "[app][TUN-10]")
{
    Rig rig;
    rig.ports.cv = {{"Pitch", 10.0, {"Osc left", "Osc right"}}, {"Mod", 10.0}};
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    const auto voice = [&rig] { return rig.chain.view().pitch_gate->voices.at(0); };
    CHECK_FALSE(voice().table);
    CHECK(voice().table_found);
    CHECK(voice().tables == std::vector<std::string>{"Osc left", "Osc right"});

    CHECK(rig.chain.set_pitch_table(target, 0, "Osc right").empty());
    CHECK(rig.midi_track().pitch_gate()->voices.at(0).pitch_table == "Osc right");
    CHECK(voice().table_found);
    CHECK_FALSE(rig.chain.set_pitch_table(target, 0, "Elsewhere").empty());
    CHECK_FALSE(rig.chain.set_pitch_table(target, 1, "Osc right").empty());

    // On another computer: the Project keeps the name.
    rig.ports.cv = {{"Pitch", 10.0}};
    CHECK(voice().table == "Osc right");
    CHECK_FALSE(voice().table_found);
    CHECK(rig.chain.set_pitch_table(target, 0, std::nullopt).empty());
    CHECK(voice().table_found);
}

TEST_CASE("The voices that use a pitch table follow its new name", "[app][DEV-10][TUN-10]")
{
    Rig rig;
    rig.ports.cv = {{"Pitch", 10.0, {"Osc"}}, {"Mod", 10.0, {"Osc"}}};
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    REQUIRE(rig.chain.set_pitch_table(target, 0, "Osc").empty());
    const auto table = [&rig] { return rig.midi_track().pitch_gate()->voices.at(0).pitch_table; };

    REQUIRE(rig.chain.follow_pitch_table("Mod", "Osc", "Other").empty());
    CHECK(table() == "Osc"); // that of another output
    const std::size_t steps = rig.session.history().size();
    REQUIRE(rig.chain.follow_pitch_table("Pitch", "Osc", "Left").empty());
    CHECK(table() == "Left");
    CHECK(rig.session.history().size() == steps + 1);
}

TEST_CASE("The pitch and gate device has 1 to 16 voices, each with outputs of its own",
          "[app][CV-10]")
{
    Rig rig;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    REQUIRE(rig.chain.view().pitch_gate->voices.size() == 1);

    CHECK(rig.chain.set_pitch_gate_voices(target, 3).empty());
    CHECK(rig.chain.set_pitch_gate_output(target, 2, &PitchGateVoiceOutputs::gate, "Mod").empty());
    const auto view = rig.chain.view();
    REQUIRE(view.pitch_gate->voices.size() == 3);
    // The first voice is as it was, and those added send nothing until told to.
    CHECK(view.pitch_gate->voices[0].pitch.name == "Pitch");
    CHECK_FALSE(view.pitch_gate->voices[1].pitch.name.has_value());
    CHECK_FALSE(view.pitch_gate->voices[1].gate.name.has_value());
    CHECK(view.pitch_gate->voices[2].gate.name == "Mod");

    CHECK_FALSE(rig.chain.set_pitch_gate_output(target, 3, &PitchGateVoiceOutputs::gate, "Mod")
                    .empty());
    CHECK_FALSE(rig.chain.set_pitch_gate_voices(target, 0).empty());
    CHECK_FALSE(rig.chain.set_pitch_gate_voices(target, 17).empty());
    CHECK(rig.midi_track().pitch_gate()->voices.size() == 3);
    CHECK(rig.chain.set_pitch_gate_voices(target, 16).empty());

    // Fewer takes the last ones away, and undo brings them back with their outputs.
    CHECK(rig.chain.set_pitch_gate_voices(target, 1).empty());
    CHECK(rig.midi_track().pitch_gate()->voices.size() == 1);
    (void)rig.session.undo();
    REQUIRE(rig.midi_track().pitch_gate()->voices.size() == 16);
    CHECK(rig.midi_track().pitch_gate()->voices[2].gate == "Mod");
}

TEST_CASE("The pitch and gate device's voice allocation is chosen", "[app][CV-15]")
{
    using evenflow::engine::VoiceAllocation;
    Rig rig;
    const auto target = rig.select_midi();
    CHECK_FALSE(rig.chain.set_voice_allocation(target, VoiceAllocation::lowest).empty());
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    CHECK(rig.chain.view().pitch_gate->allocation == VoiceAllocation::rotate);
    CHECK(rig.chain.set_voice_allocation(target, VoiceAllocation::reuse).empty());
    CHECK(rig.chain.view().pitch_gate->allocation == VoiceAllocation::reuse);
    CHECK(rig.midi_track().pitch_gate()->allocation == VoiceAllocation::reuse);
}

TEST_CASE("The settings of the pitch and gate device are set within their limits",
          "[app][CV-11][CV-12][CV-13][CV-14]")
{
    Rig rig;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    rig.now += 1s;
    using Setting = PitchGateSetting;

    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::reference_note, 48.0).empty());
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::transpose, -7.0).empty());
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::fine_tune, 33.5).empty());
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::bend_range, 12.0).empty());
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::gate_volts, 8.0).empty());
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::retrigger_ms, 0.0).empty());
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::velocity_max_volts, 2.5).empty());
    const PitchGateDevice& device = *rig.midi_track().pitch_gate();
    CHECK(device.reference_note == 48);
    CHECK(device.transpose == -7);
    CHECK(device.fine_tune_cents == 33.5);
    CHECK(device.bend_range == 12.0);
    CHECK(device.gate_volts == 8.0);
    CHECK(device.retrigger_ms == 0.0);
    CHECK(device.velocity_max_volts == 2.5);

    // The whole-number settings round, and a value beyond a limit is held to it
    // as a slider holds it.
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::transpose, 3.4).empty());
    CHECK(rig.midi_track().pitch_gate()->transpose == 3);
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::transpose, 99.0).empty());
    CHECK(rig.midi_track().pitch_gate()->transpose == 48);
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::reference_note, -3.0).empty());
    CHECK(rig.midi_track().pitch_gate()->reference_note == 0);
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::fine_tune, 500.0).empty());
    CHECK(rig.midi_track().pitch_gate()->fine_tune_cents == 100.0);
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::gate_volts, 0.0).empty());
    CHECK(rig.midi_track().pitch_gate()->gate_volts == 1.0);
    CHECK(rig.chain.set_pitch_gate_setting(target, Setting::velocity_max_volts, 0.0).empty());
    CHECK(rig.midi_track().pitch_gate()->velocity_max_volts == 0.1);

    // Not a number is refused, and changes nothing.
    const PitchGateDevice before = *rig.midi_track().pitch_gate();
    CHECK_FALSE(rig.chain.set_pitch_gate_setting(target, Setting::bend_range,
                                                 std::numeric_limits<double>::quiet_NaN())
                    .empty());
    CHECK_FALSE(rig.chain.set_pitch_gate_setting(target, Setting::bend_range,
                                                 std::numeric_limits<double>::infinity())
                    .empty());
    CHECK(*rig.midi_track().pitch_gate() == before);

    // The view shows them, and the control of each runs over its limits.
    const auto view = rig.chain.view();
    CHECK(view.pitch_gate->transpose == 48.0);
    CHECK(view.pitch_gate->velocity_max_volts == 0.1);
    for (const Setting setting : {Setting::reference_note, Setting::transpose, Setting::fine_tune,
                                  Setting::bend_range, Setting::gate_volts, Setting::retrigger_ms,
                                  Setting::velocity_max_volts}) {
        const ControlSpec spec = ChainModel::pitch_gate_control(setting);
        CHECK(spec.min < spec.max);
        CHECK(spec.default_value >= spec.min);
        CHECK(spec.default_value <= spec.max);
        CHECK((!spec.unit.empty() || setting == Setting::reference_note));
    }
    CHECK(ChainModel::pitch_gate_control(Setting::transpose).min == -48.0);
    CHECK(ChainModel::pitch_gate_control(Setting::transpose).max == 48.0);
    CHECK(ChainModel::pitch_gate_control(Setting::fine_tune).max == 100.0);
    CHECK(ChainModel::pitch_gate_control(Setting::gate_volts).min == 1.0);
    CHECK(ChainModel::pitch_gate_control(Setting::gate_volts).max == 10.0);
    CHECK(ChainModel::pitch_gate_control(Setting::gate_volts).default_value == 5.0);
    CHECK(ChainModel::pitch_gate_control(Setting::bend_range).default_value == 2.0);
    CHECK(ChainModel::pitch_gate_control(Setting::reference_note).default_value == 60.0);
    CHECK(ChainModel::pitch_gate_control(Setting::retrigger_ms).default_value == 2.0);
    ControlModel control(ChainModel::pitch_gate_control(Setting::transpose));
    CHECK(control.set_text("-12 st"));
    CHECK(control.value() == -12.0);
}

TEST_CASE("The pitch and gate device's settings reach the engine, at most every interval",
          "[app][CV-10][CV-11][CV-12][UI-21]")
{
    Rig rig;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    // Pitch to "Pitch" (10 V span) and the gate to "Mod" (1 V); with no note
    // the pitch is that of the reference note, offset by transpose.
    OfflineRenderer renderer(rig.engine, format);
    const auto pitch = [&] { return renderer.render(2 * block)[2].back(); };
    CHECK(pitch() == 0.0f);

    rig.now += 1s;
    CHECK(rig.chain.set_pitch_gate_setting(target, PitchGateSetting::transpose, 12.0).empty());
    CHECK(pitch() == 0.1f); // +1 V of 10
    // Those just after are in the Project but held back, the last never lost.
    rig.now += ChainModel::level_interval / 2;
    CHECK(rig.chain.set_pitch_gate_setting(target, PitchGateSetting::transpose, 24.0).empty());
    CHECK(rig.midi_track().pitch_gate()->transpose == 24);
    rig.session.editor().poll();
    CHECK(pitch() == 0.1f);
    rig.now += ChainModel::level_interval;
    rig.session.editor().poll();
    CHECK(pitch() == 0.2f);
    // Another edit hands over what was held back.
    rig.now += 1s;
    REQUIRE(rig.chain.set_pitch_gate_setting(target, PitchGateSetting::transpose, 36.0).empty());
    REQUIRE(rig.chain.set_pitch_gate_setting(target, PitchGateSetting::transpose, 48.0).empty());
    REQUIRE(rig.chain.set_pitch_gate_output(target, 0, &PitchGateVoiceOutputs::velocity,
                                            "Mod").empty());
    CHECK(pitch() == 0.4f);
}

TEST_CASE("A note played through the chosen device sounds as its voltages", "[app][CV-10][MID-28]")
{
    Rig rig;
    const auto target = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(target).empty());
    REQUIRE(rig.chain.set_pitch_gate_output(target, 0, &PitchGateVoiceOutputs::pitch,
                                            "Mod").empty());
    REQUIRE(rig.chain.set_pitch_gate_output(target, 0, &PitchGateVoiceOutputs::gate,
                                            "Pitch").empty());
    rig.now += 1s;
    REQUIRE(rig.chain.set_pitch_gate_setting(target, PitchGateSetting::gate_volts, 8.0).empty());
    REQUIRE(rig.engine.preview_note(rig.midi_track().id, 66, 100));

    OfflineRenderer renderer(rig.engine, format);
    const RenderedChannels out = renderer.render(4 * block);
    // The gate is 8 V of a 10 V span, and the pitch 6 semitones above the
    // reference: +0.5 V of a 1 V span.
    CHECK(out[2].back() == 0.8f);
    CHECK(out[3].back() == 0.5f);
}

TEST_CASE("The pitch and gate device is there after saving and opening the Project",
          "[app][CV-10][PRJ-2]")
{
    Rig rig;
    const auto midi = rig.select_midi();
    REQUIRE(rig.chain.choose_pitch_gate_device(midi).empty());
    REQUIRE(rig.chain.set_pitch_gate_output(midi, 0, &PitchGateVoiceOutputs::velocity,
                                            "Mod").empty());
    REQUIRE(rig.chain.set_pitch_gate_setting(midi, PitchGateSetting::transpose, 12.0).empty());
    REQUIRE(rig.chain.set_pitch_gate_setting(midi, PitchGateSetting::gate_volts, 7.5).empty());
    const PitchGateDevice device = *rig.midi_track().pitch_gate();
    rig.session.save_as(rig.elsewhere.path() / "Song");

    rig.session.open(rig.elsewhere.path() / "Song");

    rig.select_midi();
    const auto view = rig.chain.view();
    REQUIRE(view.pitch_gate.has_value());
    CHECK(*rig.midi_track().pitch_gate() == device);
    CHECK(view.pitch_gate->voices.at(0).velocity.name == "Mod");
    CHECK(view.pitch_gate->transpose == 12.0);
    CHECK(view.pitch_gate->gate_volts == 7.5);
    CHECK_FALSE(rig.session.has_unsaved_changes());
    // It plays: with no note, the pitch is the reference note's plus 12 semitones.
    CHECK(voltage_of(rig.engine, 2) == 0.1f);
}

TEST_CASE("The chain shows a device as loading until the engine has it, and switching it off stops its blocks",
          "[app][PLG-13][TRK-3][test_plugins][TEST-5]")
{
    struct Environment {
        Environment()
        {
            tp::set_environment(tp::load_delay_env, "150");
            tp::set_environment(tp::recorder_log_process_env, "1");
        }
        ~Environment()
        {
            tp::clear_environment(tp::load_delay_env);
            tp::clear_environment(tp::recorder_log_process_env);
        }
    };
    Rig rig;
    const tp::ScopedLog log;
    const Environment environment;
    rig.engine.plugins().set_hosting(PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                   .plugins = {found_plugin(Kind::recorder_effect)},
                                                   .wait = 10s});
    const auto target = rig.select_audio();
    OfflineRenderer renderer(rig.engine, format);
    REQUIRE(rig.chain.add_effect(target, choice_of(Kind::recorder_effect)).empty());
    const DeviceId device = rig.chain.view().effects.at(0).id;
    const auto processed = [&] {
        return tp::events_of_kind(tp::read_recorder_log(log.path()), "process").size();
    };

    // Still loading, in the background: the view says so, and audio runs.
    CHECK(rig.chain.view().effects.at(0).status.state == InstrumentStatus::State::loading);
    CHECK(rig.chain.view().effects.at(0).enabled);
    (void)renderer.render(2 * block);
    REQUIRE(rig.engine.wait_for_plugin_loads(10s));
    CHECK(rig.chain.view().effects.at(0).status.state == InstrumentStatus::State::ready);
    (void)renderer.render(4 * block);
    const std::size_t on = processed();
    CHECK(on > 0);

    REQUIRE(rig.chain.set_device_enabled(target, device, false).empty());
    CHECK_FALSE(rig.chain.view().effects.at(0).enabled);
    (void)renderer.render(4 * block);
    CHECK(processed() == on); // not run while it is off

    REQUIRE(rig.chain.set_device_enabled(target, device, true).empty());
    (void)renderer.render(4 * block);
    CHECK(processed() > on);
    CHECK(rig.engine.plugins().missing().empty());
}

// ---- Clock output devices (CV-30, CV-31) ----------------------------------------

TEST_CASE("A clock device is added, sent to an output, set and removed on any track",
          "[app][CV-30][CV-31]")
{
    Rig rig;
    const auto target = rig.select_audio();

    CHECK(rig.chain.add_clock_device(target).empty());
    REQUIRE(rig.audio_track().devices_of<ClockDevice>().size() == 1);
    // The first CV output, 4 pulses per quarter note at 50 %.
    const ClockDevice& device = *rig.audio_track().devices_of<ClockDevice>()[0];
    CHECK(device.output == "Pitch");
    CHECK(device.pulses_per_quarter == 4);
    CHECK(device.width_mode == ClockWidthMode::percent);
    CHECK(device.width_percent == 50.0);
    CHECK(rig.changed());

    auto view = rig.chain.view();
    REQUIRE(view.clock_devices.size() == 1);
    const DeviceId id = view.clock_devices[0].id;
    CHECK(view.clock_devices[0].output.found);
    CHECK(view.clock_devices[0].output.span_volts == 10.0);
    CHECK_FALSE(view.clock_devices[0].clipping);
    CHECK(view.clock_devices[0].width_control.unit == "%");

    // A percentage is whole, as the control shows it.
    CHECK(rig.chain.set_clock_width(target, id, 33.4).empty());
    CHECK(rig.audio_track().devices_of<ClockDevice>()[0]->width_percent == 33.0);
    CHECK(rig.chain.set_clock_width(target, id, 50.0).empty());
    CHECK(rig.chain.set_clock_rate(target, id, 24).empty());
    CHECK(rig.chain.set_clock_width_mode(target, id, ClockWidthMode::milliseconds).empty());
    CHECK(rig.chain.set_clock_width(target, id, 12.5).empty());
    CHECK(rig.audio_track().devices_of<ClockDevice>()[0]->pulses_per_quarter == 24);
    CHECK(rig.audio_track().devices_of<ClockDevice>()[0]->width_mode
          == ClockWidthMode::milliseconds);
    CHECK(rig.audio_track().devices_of<ClockDevice>()[0]->width_ms == 12.5);
    CHECK(rig.audio_track().devices_of<ClockDevice>()[0]->width_percent == 50.0); // kept
    view = rig.chain.view();
    CHECK(view.clock_devices[0].width_control.unit == "ms");

    // A value beyond the control is held to its range.
    CHECK(rig.chain.set_clock_width(target, id, 5000.0).empty());
    CHECK(rig.audio_track().devices_of<ClockDevice>()[0]->width_ms == ClockDevice::max_width_ms);

    // Output "Mod" has a 1 V span: the 5 V pulse clips there (CV-4).
    CHECK(rig.chain.set_clock_output(target, id, &ClockDevice::output, "Mod").empty());
    CHECK(rig.chain.view().clock_devices[0].clipping);
    CHECK(rig.chain.set_clock_output(target, id, &ClockDevice::output, std::nullopt).empty());
    CHECK_FALSE(rig.audio_track().devices_of<ClockDevice>()[0]->output.has_value());

    CHECK(rig.chain.remove_clock_device(target, id).empty());
    CHECK(rig.audio_track().devices_of<ClockDevice>().empty());

    // A MIDI Track takes one too.
    const auto midi = rig.select_midi();
    CHECK(rig.chain.add_clock_device(midi).empty());
    CHECK(rig.midi_track().devices_of<ClockDevice>().size() == 1);
}

TEST_CASE("The clock device's edits refuse what it cannot do, saying why",
          "[app][CV-30][CV-31]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_clock_device(target).empty());
    const DeviceId id = rig.chain.view().clock_devices.at(0).id;

    CHECK_FALSE(rig.chain.set_clock_rate(target, id, 5).empty());
    CHECK_FALSE(rig.chain.set_clock_output(target, id, &ClockDevice::output, "Nowhere").empty());
    CHECK_FALSE(rig.chain.set_clock_width(target, id, std::nan("")).empty());
    CHECK_FALSE(rig.chain.set_clock_rate(target, DeviceId{999}, 4).empty());
    CHECK_FALSE(rig.chain.remove_clock_device(target, DeviceId{999}).empty());
    CHECK(rig.audio_track().devices_of<ClockDevice>()[0]->pulses_per_quarter == 4);
    CHECK(rig.audio_track().devices_of<ClockDevice>()[0]->output == "Pitch");
    // Setting what is already set is no change.
    rig.save_baseline();
    CHECK(rig.chain.set_clock_rate(target, id, 4).empty());
    CHECK_FALSE(rig.changed());
}

TEST_CASE("The clock width controls run over the limits of each mode", "[app][CV-31][UI-21]")
{
    const ControlSpec percent = ChainModel::clock_width_control(ClockWidthMode::percent);
    CHECK(percent.min == ClockDevice::min_width_percent);
    CHECK(percent.max == ClockDevice::max_width_percent);
    CHECK(percent.default_value == 50.0);
    const ControlSpec ms = ChainModel::clock_width_control(ClockWidthMode::milliseconds);
    CHECK(ms.min == ClockDevice::min_width_ms);
    CHECK(ms.max == ClockDevice::max_width_ms);
    CHECK(ms.default_value == 5.0);
}

TEST_CASE("A clock device's reset and run outputs are chosen and the reset width set",
          "[app][CV-32]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_clock_device(target).empty());
    const ClockDevice& device = *rig.audio_track().devices_of<ClockDevice>()[0];
    const DeviceId id = device.id;

    // Both are optional: a new device sends neither.
    auto view = rig.chain.view();
    CHECK_FALSE(view.clock_devices[0].reset.name.has_value());
    CHECK_FALSE(view.clock_devices[0].run.name.has_value());
    CHECK(view.clock_devices[0].reset_width_ms == 10.0);
    CHECK_FALSE(view.clock_devices[0].reset_or_run_clipping);

    REQUIRE(rig.chain.set_clock_output(target, id, &ClockDevice::output, std::nullopt).empty());
    CHECK(rig.chain.set_clock_output(target, id, &ClockDevice::reset_output, "Pitch").empty());
    CHECK(rig.chain.set_clock_output(target, id, &ClockDevice::run_output, "Mod").empty());
    CHECK(rig.chain.set_clock_reset_width(target, id, 2.5).empty());
    CHECK_FALSE(device.output.has_value());
    view = rig.chain.view();
    CHECK(view.clock_devices[0].reset.name == "Pitch");
    CHECK(view.clock_devices[0].run.name == "Mod");
    CHECK(view.clock_devices[0].reset_width_ms == 2.5);
    // "Mod" has a 1 V span: the run output's 5 V clips there (CV-4), the clock's not.
    CHECK(view.clock_devices[0].reset_or_run_clipping);
    CHECK_FALSE(view.clock_devices[0].clipping);

    // A width beyond the control is held to its range; an output that is not there
    // is refused.
    CHECK(rig.chain.set_clock_reset_width(target, id, 5000.0).empty());
    CHECK(device.reset_width_ms == ChainModel::clock_reset_width_control().max);
    CHECK_FALSE(rig.chain.set_clock_reset_width(target, id, std::nan("")).empty());
    CHECK_FALSE(
        rig.chain.set_clock_output(target, id, &ClockDevice::run_output, "Nowhere").empty());
    CHECK(device.run_output == "Mod");
    CHECK(rig.chain.set_clock_output(target, id, &ClockDevice::run_output, std::nullopt).empty());
    CHECK_FALSE(device.run_output.has_value());
}

TEST_CASE("A clock device edit reaches the engine as pulses", "[app][CV-30]")
{
    Rig rig;
    const auto target = rig.select_audio();
    REQUIRE(rig.chain.add_clock_device(target).empty());
    REQUIRE(rig.engine.transport().play());
    OfflineRenderer renderer(rig.engine, format);
    const RenderedChannels out = renderer.render(2 * block);
    // The pulse of the first frame is high on "Pitch" (channel 2).
    CHECK(out[2].front() == Approx(0.5f));
}
