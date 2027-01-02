// SPDX-License-Identifier: AGPL-3.0-or-later

// What a plugin does to its own parameters, as when its user moves a control in
// its editor, and how the engine follows (PLG-22). The test plugins do it when
// their Mode parameter changes (scripted_edits() in plugin_spec.hpp).

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"

#include <evenflow/app/project_editor.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/plugin_parameters.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/recording.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "common/plugin_spec.hpp"
#include "common/recorder_log.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using namespace std::chrono_literals;

using Edit = PluginEdit::Kind;

namespace {

constexpr std::size_t block = 512;
const AudioFormat stereo{
    .sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

// The value the engine knows for the plain value `plain` of a continuous parameter.
double engine_value(tp::Format format, std::uint32_t id, double plain)
{
    return format == tp::Format::clap ? plain
                                      : tp::normalized_from_plain(tp::param_spec(id), plain);
}

// An Audio Track with a recorder effect that edits its own parameters.
struct Session {
    tp::ScopedLog log;
    tp::ScopedEnvironment edits{tp::edits_env, "1"};
    TempFolder folder;
    Project project{folder.path(), 1};
    tp::Format format;
    TrackId track = project.add_audio_track("Bass");
    DeviceId device;
    Engine engine;
    OfflineRenderer renderer{engine, stereo};
    std::vector<PluginEdit> taken;
    std::function<void(const DevicePluginEdit&)> follow;

    explicit Session(tp::Format of)
        : format(of),
          device(project.add_plugin_effect(track, found_plugin(tp::Kind::recorder_effect, of)))
    {
        engine.plugins().set_hosting(
            PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                          .plugins = {found_plugin(tp::Kind::recorder_effect, of)},
                          .wait = 10s,
                          .loading = PluginLoading::blocking});
        engine.update(project);
    }

    void set_mode(double mode)
    {
        REQUIRE(engine.plugins().set_parameter(device, tp::param_mode, mode));
    }

    // Renders, taking the plugin's edits, until `done` or for too long.
    bool render_until(const std::function<bool()>& done)
    {
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (!done()) {
            if (std::chrono::steady_clock::now() > deadline) {
                return false;
            }
            (void)renderer.render(block);
            for (const DevicePluginEdit& each : engine.plugins().take_edits()) {
                CHECK(each.device == device);
                taken.push_back(each.edit);
                if (follow) {
                    follow(each);
                }
            }
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }
    void render_for(std::chrono::milliseconds time)
    {
        const auto end = std::chrono::steady_clock::now() + time;
        (void)render_until([&] { return std::chrono::steady_clock::now() >= end; });
    }
    [[nodiscard]] bool took(Edit kind) const
    {
        for (const PluginEdit& each : taken) {
            if (each.kind == kind) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] double value(std::uint32_t id) const
    {
        const auto parameter = engine.plugins().parameter(device, id);
        REQUIRE(parameter);
        return parameter->value;
    }
    // The values the plugin was sent for a parameter.
    [[nodiscard]] std::vector<double> sent(std::uint32_t id) const
    {
        std::vector<double> values;
        for (const auto& event :
             tp::events_of_kind(tp::read_recorder_log(log.path()), "param_value")) {
            if (event.integer("param") == id) {
                values.push_back(event.real("value"));
            }
        }
        return values;
    }
};

PluginParameter continuous(std::uint32_t id, double value)
{
    PluginParameter parameter;
    parameter.id = id;
    parameter.name = "P" + std::to_string(id);
    parameter.min = 0.0;
    parameter.max = 1.0;
    parameter.value = value;
    return parameter;
}

PluginEdit edit(Edit kind, std::uint32_t parameter, double value = 0.0)
{
    return {.kind = kind, .parameter = parameter, .value = value};
}

} // namespace

TEST_CASE("The engine follows a control the user drags in a plugin's editor",
          "[engine][PLG-22][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format);
    session.set_mode(1.0);
    REQUIRE(session.render_until([&] { return session.took(Edit::end); }));

    REQUIRE(session.taken.size() == 4);
    const double last = engine_value(format, tp::param_gain, -24.0);
    CHECK(session.taken[0] == edit(Edit::begin, tp::param_gain));
    CHECK(session.taken[1].kind == Edit::value);
    CHECK(session.taken[1].parameter == tp::param_gain);
    CHECK(session.taken[1].value == Approx(engine_value(format, tp::param_gain, -6.0)));
    CHECK(session.taken[2].value == Approx(last));
    CHECK(session.taken[3] == edit(Edit::end, tp::param_gain));
    CHECK(session.value(tp::param_gain) == Approx(last));

    // A CLAP plugin has it already. The host of a VST3 plugin passes it from its
    // editor to the part that plays, and not again.
    session.render_for(250ms);
    const std::vector<double> sent = session.sent(tp::param_gain);
    if (format == tp::Format::clap) {
        CHECK(sent.empty());
    } else {
        REQUIRE_FALSE(sent.empty());
        CHECK(sent.size() <= 2);
        CHECK(sent.back() == Approx(last));
    }
    CHECK(session.taken.size() == 4);

    // A value set here after that counts again.
    const double set = engine_value(format, tp::param_gain, -3.0);
    REQUIRE(session.engine.plugins().set_parameter(session.device, tp::param_gain, set));
    session.render_for(250ms);
    CHECK(session.value(tp::param_gain) == Approx(set));
    CHECK(session.sent(tp::param_gain).back() == Approx(set));
    for (const PluginParameter& each : session.engine.plugins().parameters(session.device)) {
        if (each.id == tp::param_gain) {
            CHECK(each.value == Approx(set));
        }
    }
}

TEST_CASE("The engine follows values that a plugin only says have changed",
          "[engine][PLG-22][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format);
    session.set_mode(2.0);
    REQUIRE(session.render_until([&] { return session.taken.size() >= 2; }));
    session.render_for(250ms);

    // Only the two that changed are news.
    CHECK(session.taken.size() == 2);
    CHECK(session.value(tp::param_gain) == Approx(engine_value(format, tp::param_gain, -12.0)));
    CHECK(session.value(tp::param_tone) == Approx(engine_value(format, tp::param_tone, 0.75)));
    CHECK(session.value(tp::param_mode) == 2.0);
}

TEST_CASE("Modulation goes around the value the user set in the plugin's editor",
          "[engine][PLG-22][PLG-23][MOD-2][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format);
    const ModulatorId lfo = session.project.add_lfo(session.track);
    session.project.set_lfo_rate(lfo, 20.0);
    (void)session.project.add_offset(
        lfo, PluginParameterDestination{session.device, tp::param_gain}, 0.0625);
    session.engine.update(session.project);

    // The user keeps hold of the control.
    session.set_mode(3.0);
    REQUIRE(session.render_until([&] { return session.taken.size() >= 2; }));
    session.render_for(100ms);
    const double base = engine_value(format, tp::param_gain, -36.0);
    CHECK(session.taken.size() == 2);
    CHECK(session.value(tp::param_gain) == Approx(base));
    const tp::ParamSpec& gain = tp::param_spec(tp::param_gain);
    const double reach =
        0.0625 * (format == tp::Format::clap ? gain.max - gain.min : 1.0) * 1.0001;
    const auto now = session.engine.modulated(PluginParameterDestination{session.device, tp::param_gain});
    REQUIRE(now);
    CHECK(*now >= base - reach);
    CHECK(*now <= base + reach);
}

TEST_CASE("A knob turned in a plugin's own window is recorded, and stays as it was itself",
          "[engine][app][PLG-22][REC-4][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format);
    evenflow::app::ProjectEditor editor(session.project, session.engine);
    const PluginParameterDestination gain{session.device, tp::param_gain};
    const double own = session.value(tp::param_gain);
    session.engine.recorder().set_on(true);
    REQUIRE(session.engine.transport().play());
    REQUIRE(session.render_until([&] { return session.engine.recorder().state().now; }));
    session.set_mode(1.0); // the plugin turns its knob
    session.follow = [&](const DevicePluginEdit& made) { editor.follow_plugin_edit(made); };
    REQUIRE(session.render_until([&] { return session.took(Edit::end); }));
    const double last = engine_value(format, tp::param_gain, -24.0);
    REQUIRE(session.engine.controllers().held(gain) != nullptr);
    CHECK(session.engine.controllers().held(gain)->value == Approx(last));
    CHECK(session.value(tp::param_gain) == Approx(own));
    CHECK(editor.history().position() == 0);

    session.render_for(100ms);
    session.engine.recorder().set_on(false);
    (void)session.renderer.render(2 * block);
    Recording recording;
    while (const auto event = session.engine.recorder().take_event()) {
        recording.take(*event, session.project);
    }
    REQUIRE(recording.ended());
    const DestinationSurroundings around{.plugins = &session.engine.plugins(), .cv_span = {}};
    CHECK(recording.write(session.project, around, 0).tracks == std::vector{session.track});
    REQUIRE(session.project.lane(gain) != nullptr);
    double lowest = own;
    for (const AutomationPoint& point : session.project.lane(gain)->points()) {
        lowest = std::min(lowest, point.value);
    }
    CHECK(lowest == Approx(last));
}

TEST_CASE("A value on its way to the plugin outlives what the plugin repeats, not what its user does",
          "[engine][PLG-22]")
{
    PluginParameters parameters({continuous(1, 0.5), continuous(2, 0.5)});

    CHECK(parameters.follow(edit(Edit::value, 1, 0.25)));
    CHECK(parameters.find(1)->value == 0.25);
    CHECK_FALSE(parameters.follow(edit(Edit::value, 1, 0.25)));
    CHECK_FALSE(parameters.follow(edit(Edit::value, 3, 0.25)));
    CHECK_FALSE(parameters.follow(edit(Edit::begin, 3)));

    REQUIRE(parameters.set(1, 0.75));
    CHECK_FALSE(parameters.follow(edit(Edit::value, 1, 0.5)));
    CHECK_FALSE(parameters.follow(edit(Edit::reported, 1, 0.5)));
    CHECK(parameters.find(1)->value == 0.75);

    CHECK(parameters.follow(edit(Edit::begin, 1)));
    CHECK_FALSE(parameters.follow(edit(Edit::reported, 1, 0.5)));
    CHECK(parameters.follow(edit(Edit::value, 1, 0.5)));
    CHECK(parameters.find(1)->value == 0.5);
    CHECK(parameters.follow(edit(Edit::end, 1)));
    CHECK(parameters.find(2)->value == 0.5);
}

TEST_CASE("Edits nobody takes for long keep the last value, and end with the plugin",
          "[engine][PLG-22][test_plugins][TEST-5]")
{
    const tp::ScopedEnvironment edits(tp::edits_env, "1");
    Sandbox sandbox(SandboxOptions{.executable = EVENFLOW_SANDBOX});
    const auto load = [&] {
        return sandbox.load(
            PluginFormat::clap,
            tp::plugin_bundle(tp::Format::clap, tp::spec_for(tp::Kind::recorder_effect).slug),
            tp::plugin_id(tp::Format::clap, tp::Kind::recorder_effect), 48000.0, 64);
    };
    const auto play_mode = [&](SandboxSlot slot, double mode) {
        REQUIRE(sandbox.begin_block(64));
        sandbox.add_to_block(slot, false);
        PluginEvent event;
        event.kind = PluginEvent::Kind::param_value;
        event.id = tp::param_mode;
        event.value = mode;
        REQUIRE(sandbox.add_event(slot, event));
        sandbox.submit();
        REQUIRE(sandbox.wait(10s));
    };

    const SandboxSlot slot = load();
    for (int n = 0; n < 2500; ++n) {
        play_mode(slot, 1.0);
        play_mode(slot, n == 2499 ? 3.0 : 0.0);
    }
    double last = 0.0;
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (last != -36.0 && std::chrono::steady_clock::now() < deadline) {
        for (const SandboxEdit& each : sandbox.take_edits()) {
            CHECK(each.slot == slot);
            if (each.edit.kind == Edit::value || each.edit.kind == Edit::reported) {
                last = each.edit.parameter == tp::param_gain ? each.edit.value : last;
            }
        }
        std::this_thread::sleep_for(1ms);
    }
    CHECK(last == -36.0);

    // Another plugin in the same slot has nothing to do with the edits before it.
    play_mode(slot, 1.0);
    std::this_thread::sleep_for(250ms);
    sandbox.unload(slot);
    const SandboxSlot next = load();
    CHECK(next == slot);
    std::this_thread::sleep_for(250ms);
    CHECK(sandbox.take_edits().empty());
}
