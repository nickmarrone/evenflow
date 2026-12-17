// SPDX-License-Identifier: AGPL-3.0-or-later

// The plugins' own editors, each in a floating window (PLG-30), under X11 on Linux
// (PLG-31), and how the engine follows what the user does in them (PLG-22). What
// the test plugins' editors do is in common/test_editor.hpp.

#include "../engine/wav_writer.hpp"
#include "playback_support.hpp"
#include "process_support.hpp"
#include "test_desktop.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/sandbox.hpp>

#include "common/plugin_spec.hpp"
#include "common/recorder_log.hpp"
#include "common/test_editor.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test::TestDesktop;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t block = 512;
const AudioFormat stereo{
    .sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

// An Audio Track with two recorder effects, whose editors do as `editor` says.
struct Session {
    TestDesktop desktop;
    tp::ScopedLog log;
    tp::ScopedEnvironment editor;
    TempFolder folder;
    Project project{folder.path(), 1};
    tp::Format format;
    TrackId track = project.add_audio_track("Bass");
    DeviceId first;
    DeviceId second;
    Engine engine;
    OfflineRenderer renderer{engine, stereo};
    std::vector<DevicePluginEdit> taken;

    Session(tp::Format of, const std::string& does)
        : editor(tp::editor_env, does), format(of),
          first(project.add_plugin_effect(track, found_plugin(tp::Kind::recorder_effect, of))),
          second(project.add_plugin_effect(track, found_plugin(tp::Kind::recorder_effect, of)))
    {
        engine.plugins().set_hosting(
            PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                          .plugins = {found_plugin(tp::Kind::recorder_effect, of)},
                          .wait = 10s,
                          .loading = PluginLoading::blocking});
        engine.update(project);
    }

    // Renders until `done`, or for too long.
    bool until(const std::function<bool()>& done)
    {
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (!done()) {
            if (std::chrono::steady_clock::now() > deadline) {
                return false;
            }
            (void)renderer.render(block);
            for (const DevicePluginEdit& each : engine.plugins().take_edits()) {
                taken.push_back(each);
            }
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }

    // What the plugins' hosts did with their editors, in order.
    [[nodiscard]] std::vector<tp::LoggedEvent> told(const std::string& what) const
    {
        std::vector<tp::LoggedEvent> found;
        for (const tp::LoggedEvent& event :
             tp::events_of_kind(tp::read_recorder_log(log.path()), "editor")) {
            if (event.text("what") == what) {
                found.push_back(event);
            }
        }
        return found;
    }
    bool until_told(const std::string& what, std::size_t times = 1)
    {
        return until([&] { return told(what).size() >= times; });
    }
    [[nodiscard]] PluginEditorState state(DeviceId device) const
    {
        return engine.plugins().editor_state(device);
    }
};

using State = PluginEditorState;

} // namespace

TEST_CASE("A plugin's editor opens in a window with the title it is given",
          "[engine][PLG-30][PLG-31][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format, "plain");
    CHECK(session.state(session.first) == State::closed);
    CHECK(session.engine.plugins().editors().empty());

    session.engine.plugins().open_editor(session.first, "Bass – Équaliser");
    CHECK(session.state(session.first) == State::shown);
    CHECK(session.state(session.second) == State::closed);
    CHECK(session.engine.plugins().editors() == std::vector{session.first});
    REQUIRE(session.told("open").size() == 1);
    CHECK(session.told("open")[0].integer("a") != 0);
#ifdef __linux__
    // It stays in the window made for it, and the plugin's timers and files are
    // looked after.
    const TestDesktop::Window window = session.desktop.find("Bass – Équaliser");
    CHECK(window.mapped);
    CHECK(window.id == static_cast<std::uint64_t>(session.told("open")[0].integer("a")));
    CHECK(window.width == tp::editor_size.width);
    CHECK(window.height == tp::editor_size.height);
    CHECK(session.until_told("file"));
    CHECK(session.told("wrong_timer").empty());
#endif

    // Opening it again only brings it to the front, with the title of now.
    session.engine.plugins().open_editor(session.first, "Lead – Équaliser");
    session.engine.plugins().title_editor(session.second, "Nobody");
    CHECK(session.told("open").size() == 1);
#ifdef __linux__
    CHECK(session.desktop.find("Lead – Équaliser").id == window.id);
    session.engine.plugins().title_editor(session.first, "Drums – Équaliser");
    CHECK(session.desktop.find("Drums – Équaliser").id == window.id);
#endif

    session.engine.plugins().close_editor(session.first);
    CHECK(session.state(session.first) == State::closed);
    CHECK(session.told("close").size() == 1);
#ifdef __linux__
    CHECK(session.desktop.find("Drums – Équaliser").id == 0);
#endif

    session.engine.plugins().open_editor(session.first, "Again");
    CHECK(session.state(session.first) == State::shown);
    CHECK(session.told("open").size() == 2);
}

TEST_CASE("Several editors are open at once, and all hide and show together",
          "[engine][PLG-30][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format, "plain");
    session.engine.plugins().open_editor(session.first, "One");
    session.engine.plugins().open_editor(session.second, "Two");
    CHECK(session.engine.plugins().editors() == std::vector{session.first, session.second});

    session.engine.plugins().show_editors(false);
    CHECK(session.state(session.first) == State::hidden);
    CHECK(session.state(session.second) == State::hidden);
    CHECK(session.engine.plugins().editors().size() == 2);
#ifdef __linux__
    CHECK(session.desktop.find("One").id != 0);
    CHECK_FALSE(session.desktop.find("One").mapped);
    CHECK_FALSE(session.desktop.find("Two").mapped);
#endif

    // Opening one that is hidden shows that one.
    session.engine.plugins().open_editor(session.second, "Two");
    CHECK(session.state(session.first) == State::hidden);
    CHECK(session.state(session.second) == State::shown);

    session.engine.plugins().show_editors(true);
    CHECK(session.state(session.first) == State::shown);
    CHECK(session.state(session.second) == State::shown);
    CHECK(session.told("open").size() == 2);
#ifdef __linux__
    CHECK(session.desktop.find("One").mapped);
    CHECK(session.desktop.find("Two").mapped);
#endif
}

TEST_CASE("A control moved in the plugin's editor moves in the engine, and the reverse",
          "[engine][PLG-22][PLG-30][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    const auto value_of = [&](double plain) {
        return format == tp::Format::clap
                   ? plain
                   : tp::normalized_from_plain(tp::param_spec(tp::param_gain), plain);
    };
    Session session(format, "edits");
    session.engine.plugins().open_editor(session.second, "Bass");
    REQUIRE(session.until([&] {
        return !session.taken.empty() && session.taken.back().edit.kind == PluginEdit::Kind::end;
    }));
    for (const DevicePluginEdit& each : session.taken) {
        CHECK(each.device == session.second);
        CHECK(each.edit.parameter == tp::param_gain);
    }
    CHECK(session.taken.front().edit.kind == PluginEdit::Kind::begin);
    const auto now = session.engine.plugins().parameter(session.second, tp::param_gain);
    REQUIRE(now);
    CHECK(now->value == Approx(value_of(-24.0)));

    const double set = value_of(-3.0);
    REQUIRE(session.engine.plugins().set_parameter(session.second, tp::param_gain, set));
    CHECK(session.until([&] {
        // The editor of a CLAP plugin has what the plugin has.
        const auto events = tp::events_of_kind(tp::read_recorder_log(session.log.path()),
                                               format == tp::Format::clap ? "param_value"
                                                                          : "editor_value");
        return !events.empty() && events.back().integer("param") == tp::param_gain
               && events.back().real("value") == Approx(set);
    }));
}

TEST_CASE("A plugin gets the room it asks for its editor", "[engine][PLG-30][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format, "grows");
    session.engine.plugins().open_editor(session.first, "Grows");
    REQUIRE(session.until_told("size"));
    CHECK(session.told("size")[0].integer("a") == tp::grown_editor_size.width);
    CHECK(session.told("size")[0].integer("b") == tp::grown_editor_size.height);
#ifdef __linux__
    CHECK(session.until([&] {
        const TestDesktop::Window window = session.desktop.find("Grows");
        return window.width == tp::grown_editor_size.width
               && window.height == tp::grown_editor_size.height;
    }));
#endif
}

TEST_CASE("The engine knows when a plugin with a window of its own has closed it",
          "[engine][PLG-30][test_plugins][TEST-5]")
{
    Session session(tp::Format::clap, "floating edits closes");
    session.engine.plugins().open_editor(session.first, "Floats", 1234);
    CHECK(session.state(session.first) == State::shown);
    CHECK(session.told("open").empty());
    CHECK(session.told("title").size() == 1);
    CHECK(session.told("shown").size() == 1);
#ifdef __linux__
    REQUIRE(session.told("transient").size() == 1);
    CHECK(session.told("transient")[0].integer("a") == 1234);
#endif
    CHECK(session.until([&] { return session.state(session.first) == State::closed; }));
    CHECK(session.until_told("close"));
    CHECK_FALSE(session.taken.empty());
}

TEST_CASE("A plugin goes with its editor open", "[engine][PLG-30][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format, "edits");
    session.engine.plugins().open_editor(session.first, "Goes");
    session.engine.plugins().open_editor(session.second, "Stays");
    session.project.remove_device(session.track, session.first);
    session.engine.update(session.project);
    // It goes once nothing plays it any more.
    CHECK(session.until_told("close"));
    CHECK(session.state(session.first) == State::closed);
    CHECK(session.engine.plugins().editors() == std::vector{session.second});

    // As one does whose Sandbox ends.
    for (const std::int64_t process : session.engine.plugins().sandbox_processes()) {
        evenflow::test::kill_process(process);
    }
    CHECK(session.until([&] {
        (void)session.engine.poll_plugins();
        return session.state(session.second) == State::closed;
    }));
    CHECK(session.engine.plugins().editors().empty());
}

TEST_CASE("An editor that cannot open says why", "[engine][PLG-30][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format, "");
    CHECK_THROWS_WITH(session.engine.plugins().open_editor(session.first, "None"),
                      ContainsSubstring("has no editor of its own"));
    CHECK_THROWS_WITH(session.engine.plugins().open_editor(DeviceId{999}, "None"),
                      ContainsSubstring("not loaded"));
    CHECK(session.state(session.first) == State::closed);
    // Nothing to do, so nothing to say.
    CHECK_NOTHROW(session.engine.plugins().close_editor(session.first));
    CHECK_NOTHROW(session.engine.plugins().show_editors(true));
}

#ifdef __linux__

TEST_CASE("The user closes an editor's window", "[engine][PLG-30][PLG-31][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format, "plain");
    const std::uint64_t owner = session.desktop.make_window();
    session.engine.plugins().open_editor(session.first, "One", owner);
    session.engine.plugins().open_editor(session.second, "Two", owner);
    CHECK(session.desktop.find("One").above == owner);

    session.desktop.ask_to_close(session.desktop.find("One").id);
    CHECK(session.until([&] { return session.state(session.first) == State::closed; }));
    CHECK(session.desktop.find("One").id == 0);
    CHECK(session.told("close").size() == 1);
    CHECK(session.state(session.second) == State::shown);
}

TEST_CASE("The user resizes an editor as far as the plugin lets them",
          "[engine][PLG-30][PLG-31][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    Session session(format, "resizable");
    session.engine.plugins().open_editor(session.first, "Wide");
    const TestDesktop::Window window = session.desktop.find("Wide");
    session.desktop.resize(window.id, 500, 400);
    CHECK(session.until([&] {
        const TestDesktop::Window now = session.desktop.find("Wide");
        return now.width == 500 && now.height == tp::max_editor_height;
    }));
    REQUIRE(session.until_told("size"));
    CHECK(session.told("size").back().integer("a") == 500);
    CHECK(session.told("size").back().integer("b") == tp::max_editor_height);
}

TEST_CASE("Without a desktop a plugin plays and its editor says there is none",
          "[engine][PLG-30][PLG-31][test_plugins][TEST-5]")
{
    const tp::Format format = GENERATE(tp::Format::clap, tp::Format::vst3);
    INFO((format == tp::Format::clap ? "CLAP" : "VST3"));
    const TestDesktop desktop;
    const tp::ScopedEnvironment editor(tp::editor_env, "plain");
    const std::string display = std::getenv("DISPLAY");
    tp::clear_environment("DISPLAY");
    Sandbox sandbox(SandboxOptions{.executable = EVENFLOW_SANDBOX});
    const SandboxSlot slot = sandbox.load(
        format == tp::Format::clap ? PluginFormat::clap : PluginFormat::vst3,
        tp::plugin_bundle(format, tp::spec_for(tp::Kind::recorder_effect).slug),
        tp::plugin_id(format, tp::Kind::recorder_effect), 48000.0, 64);
    tp::set_environment("DISPLAY", display);
    CHECK_THROWS_WITH(sandbox.open_editor(slot, "None"),
                      ContainsSubstring("there is no X11 display"));
    CHECK(sandbox.editor_state(slot) == State::closed);
}

#endif
