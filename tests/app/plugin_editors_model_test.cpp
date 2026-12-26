// SPDX-License-Identifier: AGPL-3.0-or-later

// The app's side of the plugins' own editors (PLG-30): what their windows are
// called, the command that hides or shows them all, and the generic panel and an
// editor following each other (PLG-22), and the parameter touched in an editor
// (PLG-21). The windows themselves are in
// tests/plugins/plugin_editor_test.cpp.

#include "../plugins/test_desktop.hpp"
#include "plugin_test_support.hpp"

#include "module_views.hpp"

#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/parameter_panel_model.hpp>
#include <evenflow/app/plugin_editors_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/app/upkeep.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include "common/plugin_spec.hpp"
#include "common/recorder_log.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test::TestDesktop;
using evenflow::test::wait_until;
namespace engine = evenflow::engine;


namespace {

constexpr AudioFormat stereo{.sample_rate = 48000.0, .max_block_frames = 64, .output_channels = 2};

// A track with two effects whose editors do as `editor` says.
struct Rig {
    TestDesktop desktop;
    tp::ScopedLog log;
    tp::ScopedEnvironment editor;
    TempFolder files;
    Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    StatusModel status;
    Upkeep upkeep{engine, session, status};
    PluginEditorsModel editors{session, engine.plugins()};
    OfflineRenderer renderer{engine, stereo};
    TrackId track = session.project().add_audio_track("Bass");
    DeviceId first;
    DeviceId second;

    Rig(tp::Format format, const std::string& does)
        : editor(tp::editor_env, does),
          first(session.project().add_plugin_effect(
              track, found_plugin(tp::Kind::recorder_effect, format))),
          second(session.project().add_plugin_effect(
              track, found_plugin(tp::Kind::recorder_effect, format)))
    {
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {found_plugin(tp::Kind::recorder_effect, format)},
                                      .wait = std::chrono::seconds(10),
                                      .loading = PluginLoading::blocking});
        engine.update(session.project());
    }

    [[nodiscard]] std::string plugin_name()
    {
        return session.project().track(track).device<PluginDevice>(first)->name;
    }
    // What the app does regularly, with audio running.
    void tick()
    {
        (void)renderer.render(640);
        upkeep.tick();
        editors.follow();
    }
    [[nodiscard]] std::vector<tp::LoggedEvent> told(const std::string& kind) const
    {
        return tp::events_of_kind(tp::read_recorder_log(log.path()), kind);
    }
};

} // namespace

TEST_CASE("An editor's window is titled with its track and plugin, whatever they are renamed to",
          "[app][PLG-30][test_plugins][TEST-5]")
{
    Rig rig(tp::Format::clap, "plain");
    const std::string plugin = rig.plugin_name();
    REQUIRE_FALSE(plugin.empty());
    CHECK_FALSE(rig.editors.any_open());
    CHECK(rig.editors.open(rig.first) == "");
    CHECK(rig.editors.any_open());
    CHECK(rig.editors.any_shown());
#ifdef __linux__
    const std::uint64_t window = rig.desktop.find("Bass – " + plugin).id;
    CHECK(window != 0);
#endif
    rig.session.project().rename_track(rig.track, "Lead");
    rig.tick();
#ifdef __linux__
    CHECK(rig.desktop.find("Lead – " + plugin).id == window);
#endif
}

TEST_CASE("An editor's window belongs to the app's", "[app][PLG-30][test_plugins][TEST-5]")
{
#ifdef __linux__
    Rig rig(tp::Format::clap, "plain");
    const std::string plugin = rig.plugin_name();
    const std::uint64_t main = rig.desktop.make_window();
    rig.editors.owner = [main] { return main; };
    CHECK(rig.editors.open(rig.first) == "");
    CHECK(rig.desktop.find("Bass – " + plugin).above == main);
#else
    SKIP("The test cannot see the windows here");
#endif
}

TEST_CASE("One command hides all the editors, and shows them again",
          "[app][PLG-30][test_plugins][TEST-5]")
{
    Rig rig(tp::Format::vst3, "plain");
    CHECK(rig.editors.hide_or_show() == ""); // none is open: nothing to do
    CHECK_FALSE(rig.editors.any_open());
    REQUIRE(rig.editors.open(rig.first) == "");
    REQUIRE(rig.editors.open(rig.second) == "");

    CHECK(rig.editors.hide_or_show() == "");
    CHECK(rig.editors.any_open());
    CHECK_FALSE(rig.editors.any_shown());
    // With one of them shown again, the command hides that one too.
    REQUIRE(rig.editors.open(rig.second) == "");
    CHECK(rig.editors.any_shown());
    CHECK(rig.editors.hide_or_show() == "");
    CHECK_FALSE(rig.editors.any_shown());

    CHECK(rig.editors.hide_or_show() == "");
    CHECK(rig.engine.plugins().editor_state(rig.first) == PluginEditorState::shown);
    CHECK(rig.engine.plugins().editor_state(rig.second) == PluginEditorState::shown);
}

TEST_CASE("An editor that cannot be opened says why", "[app][PLG-30][test_plugins][TEST-5]")
{
    Rig rig(tp::Format::clap, ""); // the plugin has none
    CHECK_THAT(rig.editors.open(rig.first), ContainsSubstring("Could not open"));
    CHECK_FALSE(rig.editors.any_open());
    CHECK_THAT(rig.editors.open(DeviceId{9999}), ContainsSubstring("no longer in the chain"));
}

TEST_CASE("The parameter panel and the plugin's editor follow each other",
          "[app][PLG-22][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Rig rig(format, "edits");
    ParameterPanelModel panel(parameters_of(rig.engine.plugins()));
    panel.open(rig.first, "Recorder");
    const auto shown = [&] {
        for (const ParameterPanelModel::Row& row : panel.view().rows) {
            if (row.id == tp::param_gain) {
                return row.value;
            }
        }
        return -1000.0;
    };
    const auto value_of = [&](double plain) {
        return format == tp::Format::clap
                   ? plain
                   : tp::normalized_from_plain(tp::param_spec(tp::param_gain), plain);
    };
    const double before = shown();
    REQUIRE(before != Approx(value_of(-24.0)));

    // The test plugin's editor moves its Gain by itself once it is open.
    REQUIRE(rig.editors.open(rig.first) == "");
    CHECK(wait_until([&] {
        rig.tick();
        return shown() == Approx(value_of(-24.0));
    }, std::chrono::seconds(10)));

    // The reverse: what the panel sets, the editor shows. That of a CLAP plugin has
    // what the plugin has.
    REQUIRE(panel.set_value(tp::param_gain, value_of(-3.0)) == "");
    CHECK(shown() == Approx(value_of(-3.0)));
    CHECK(wait_until([&] {
        rig.tick();
        const auto values =
            rig.told(format == tp::Format::clap ? "param_value" : "editor_value");
        return !values.empty() && values.back().integer("param") == tp::param_gain
               && values.back().real("value") == Approx(value_of(-3.0));
    }, std::chrono::seconds(10)));
    CHECK(shown() == Approx(value_of(-3.0)));
}

TEST_CASE("The parameter touched in an editor is ready to map",
          "[app][PLG-21][MOD-10][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Rig rig(format, "edits");
    const std::string name = "Bass: "
                             + std::string(tp::param_spec(tp::param_gain).name) + " ("
                             + rig.plugin_name() + ")";
    ModulationModel modulation(rig.session, rig.engine);
    const auto touch = [&] {
        // The test plugin's editor takes hold of its Gain once it is open.
        REQUIRE(rig.editors.open(rig.second) == "");
        REQUIRE(wait_until([&] {
            rig.tick();
            return rig.session.touched().has_value();
        }, std::chrono::seconds(10)));
    };

    // A value the panel sets touches nothing.
    REQUIRE(rig.engine.plugins().set_parameter(rig.first, tp::param_gain, 0.5));
    rig.tick();
    CHECK_FALSE(modulation.view().touched);

    touch();
    auto touched = modulation.view().touched;
    REQUIRE(touched);
    CHECK(touched->destination
          == PluginParameterDestination{rig.second, tp::param_gain});
    CHECK(touched->name == name);
    CHECK(touched->mappable);

    REQUIRE(modulation.add_module(modulation.view().project, engine::Lfo{}) == "");
    modulation.start_mapping(*modulation.view().selected);
    touched = modulation.view().touched;
    REQUIRE(touched);
    CHECK(touched->mappable);
    CHECK(modulation.click_plugin_parameter(touched->destination.device,
                                            touched->destination.parameter)
          == "");
    REQUIRE(modulation.view().amounts.size() == 1);
    CHECK(modulation.view().amounts[0].destination == name);
    CHECK_FALSE(modulation.view().mapping);

    // It goes with its device.
    rig.session.project().remove_device(rig.track, rig.second);
    CHECK_FALSE(modulation.view().touched);
}

TEST_CASE("Of several parameters touched, the last one counts, until another Project is opened",
          "[app][PLG-21]")
{
    TempFolder files;
    Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    const TrackId track = session.project().add_audio_track("Bass");
    const DeviceId device = session.project().add_plugin_effect(
        track, found_plugin(tp::Kind::recorder_effect, tp::Format::clap));
    CHECK_FALSE(session.touched());
    session.touch({device, 1});
    session.touch({device, 2});
    CHECK(session.touched() == PluginParameterDestination{device, 2});
    session.touch({DeviceId{9999}, 1}); // a device that is gone
    CHECK_FALSE(session.touched());

    session.touch({device, 2});
    session.save_as(files.path() / "Song");
    CHECK(session.touched()); // the same Project
    session.open(files.path() / "Song");
    CHECK_FALSE(session.touched());
}

TEST_CASE("A drag in the plugin's editor is one undo step, which goes back in the plugin",
          "[app][PRJ-30][PLG-22][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Rig rig(format, "edits");
    const auto gain = [&] {
        return rig.engine.plugins().parameter(rig.first, tp::param_gain)->value;
    };
    const double before = gain();
    // The devices were added behind the history's back.
    rig.session.history().record("Add");
    const std::size_t steps = rig.session.history().size();
    REQUIRE(rig.editors.open(rig.first) == "");
    REQUIRE(wait_until([&] {
        rig.tick();
        return rig.session.history().size() > steps;
    }, std::chrono::seconds(10)));
    for (int n = 0; n < 40; ++n) {
        rig.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const double after = gain();
    CHECK(after != Approx(before));
    CHECK(rig.session.history().size() == steps + 1);
    CHECK(rig.session.history().undo_name() == "Change Gain");
    CHECK(rig.session.has_unsaved_changes());

    // Whatever the plugin says to being sent the old value, there is still a redo.
    REQUIRE(rig.session.undo());
    for (int n = 0; n < 40; ++n) {
        rig.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(gain() == Approx(before));
    REQUIRE(rig.session.history().can_redo());
    REQUIRE(rig.session.redo());
    rig.tick();
    CHECK(gain() == Approx(after));
}
