// SPDX-License-Identifier: AGPL-3.0-or-later

// Plugins that crashed, as the app shows and reloads them (PLG-12, UI-22): on
// their track's chain and in the status area, with their state from the last
// save or autosave, whichever is the later (PRJ-13, PRJ-22). The Sandbox is the
// real program and the plugin the repo's recorder effect.

#include "plugin_test_support.hpp"
#include "../plugins/plugin_state_support.hpp"
#include "../plugins/process_support.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/plugin_catalog.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/app/upkeep.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::found_plugin;
using evenflow::test::kill_process;
using evenflow::test::TempFolder;
using evenflow::test::plugin_state::gain_of;
using evenflow::test::plugin_state::state_file;
using evenflow::test_plugins::Kind;
namespace tp = evenflow::test_plugins;
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using State = InstrumentStatus::State;

namespace {

constexpr std::size_t block = 64;
constexpr AudioFormat stereo{
    .sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2};

// The app's models over an engine, with recorder effects on the first track, all
// in one Sandbox.
struct Rig {
    TempFolder files;
    Engine engine;
    Autosaver::Time now{};
    ProjectSession session{engine, files.path() / "Untitled", {}, [this] { return now; }};
    StatusModel status;
    Upkeep upkeep{engine, session, status};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog, [] { return DevicePorts{}; }};
    OfflineRenderer renderer{hosted(), stereo};
    fs::path song = files.path() / "Song";

    Rig()
    {
        PluginScanResult result;
        result.report.plugins = {found_plugin(Kind::recorder_effect)};
        catalog.scan_done(result);
        session.grid().select_track(0);
    }

    DeviceId add_effect()
    {
        const PluginInfo plugin = found_plugin(Kind::recorder_effect);
        REQUIRE(chain.add_effect(chain.view().target, {plugin.format, plugin.id, plugin.name, {}})
                    .empty());
        return chain.view().effects.back().id;
    }
    void set_gain(DeviceId device, double value)
    {
        REQUIRE(engine.plugins().set_parameter(device, tp::param_gain, value));
        (void)renderer.render(block);
    }
    void autosave()
    {
        // Autosave writes when the document changed too.
        (void)session.project().add_audio_track("Another");
        now += 61s;
        session.poll_autosave();
    }
    // The Sandbox dies, and the app's regular work finds out.
    void crash()
    {
        const auto processes = engine.plugins().sandbox_processes();
        REQUIRE(processes.size() == 1);
        kill_process(processes.front());
        (void)renderer.render(2 * block);
        upkeep.tick();
    }
    [[nodiscard]] std::vector<StatusModel::Entry> listed(ProblemKind kind) const
    {
        std::vector<StatusModel::Entry> found;
        for (const StatusModel::Entry& entry : status.entries()) {
            if (entry.problem.kind == kind) {
                found.push_back(entry);
            }
        }
        return found;
    }

private:
    Engine& hosted()
    {
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {found_plugin(Kind::recorder_effect)},
                                      .wait = 250ms,
                                      .loading = PluginLoading::blocking});
        return engine;
    }
};

} // namespace

TEST_CASE("The chain shows a crashed plugin, and reloads that one",
          "[app][PLG-12][UI-22][test_plugins][acceptance][scenario-8]")
{
    Rig rig;
    const DeviceId one = rig.add_effect();
    const DeviceId two = rig.add_effect();
    rig.session.save_as(rig.song);
    const ChainModel::Target target = rig.chain.view().target;
    const auto state_of = [&](std::size_t n) {
        (void)rig.engine.poll_plugins();
        return rig.chain.view().effects.at(n).status.state;
    };
    CHECK(state_of(0) == State::ready);

    rig.crash();
    CHECK(state_of(0) == State::crashed);
    CHECK(state_of(1) == State::crashed);
    const std::string text = rig.chain.view().effects.at(0).status.text;
    CHECK(text.starts_with(found_plugin(Kind::recorder_effect).name));
    CHECK(text.find("crashed") != std::string::npos);

    const std::size_t steps = rig.session.history().position();
    CHECK(rig.chain.reload_plugin(target, one).empty());
    CHECK(state_of(0) == State::ready);
    CHECK(state_of(1) == State::crashed);
    // One that plays is left alone, and one that is gone is said to be.
    CHECK(rig.chain.reload_plugin(target, one).empty());
    CHECK_FALSE(rig.chain.reload_plugin(target, DeviceId{9999}).empty());
    CHECK(rig.chain.reload_plugin(target, two).empty());
    CHECK(state_of(1) == State::ready);

    // Nothing of the Project changed.
    CHECK(rig.session.history().position() == steps);
    CHECK_FALSE(rig.session.has_unsaved_changes());
}

TEST_CASE("The status lists crashed plugins once, until they are reloaded",
          "[app][PLG-12][UI-22][test_plugins]")
{
    Rig rig;
    const std::string name = found_plugin(Kind::recorder_effect).name;
    const DeviceId one = rig.add_effect();
    (void)rig.add_effect();
    rig.upkeep.tick();
    REQUIRE(rig.listed(ProblemKind::sandbox_crash).empty());

    rig.crash();
    for (int n = 0; n < 3; ++n) {
        (void)rig.renderer.render(block);
        rig.upkeep.tick();
    }
    // Two plugins of one Sandbox are one problem, and its lateness is no other.
    REQUIRE(rig.listed(ProblemKind::sandbox_crash).size() == 1);
    CHECK(rig.listed(ProblemKind::sandbox_crash)[0].message.starts_with("2 plugins crashed"));
    CHECK(rig.listed(ProblemKind::sandbox_crash)[0].count == 1);
    CHECK(rig.listed(ProblemKind::sandbox_late).empty());

    CHECK(rig.session.reload_plugins({one}));
    rig.upkeep.tick();
    REQUIRE(rig.listed(ProblemKind::sandbox_crash).size() == 1);
    CHECK(rig.listed(ProblemKind::sandbox_crash)[0].message.starts_with(name + " crashed"));

    CHECK(rig.session.reload_crashed_plugins());
    rig.upkeep.tick();
    CHECK(rig.listed(ProblemKind::sandbox_crash).empty());
    CHECK_FALSE(rig.session.reload_crashed_plugins());

    // Dismissed, it stays so while nothing changes; the next crash is listed.
    rig.crash();
    REQUIRE(rig.listed(ProblemKind::sandbox_crash).size() == 1);
    rig.status.dismiss(rig.listed(ProblemKind::sandbox_crash)[0].id);
    rig.upkeep.tick();
    CHECK(rig.listed(ProblemKind::sandbox_crash).empty());
    CHECK(rig.session.reload_crashed_plugins());
    rig.upkeep.tick();
    rig.crash();
    CHECK(rig.listed(ProblemKind::sandbox_crash).size() == 1);
}

TEST_CASE("A reload takes the plugin's state from the last save or autosave, whichever is later",
          "[app][PLG-12][PRJ-13][PRJ-22][test_plugins]")
{
    Rig rig;
    const DeviceId device = rig.add_effect();
    rig.set_gain(device, -9.0);

    SECTION("never saved: the plugin's defaults")
    {
        rig.crash();
        REQUIRE(rig.session.reload_crashed_plugins());
        (void)rig.engine.poll_plugins();
        CHECK(gain_of(rig.engine, device) == 0.0);
    }
    SECTION("the save")
    {
        rig.session.save_as(rig.song);
        rig.set_gain(device, -3.0);
        rig.crash();
        REQUIRE(rig.session.reload_crashed_plugins());
        (void)rig.engine.poll_plugins();
        CHECK(gain_of(rig.engine, device) == -9.0);
    }
    SECTION("an autosave after it")
    {
        rig.session.save_as(rig.song);
        rig.set_gain(device, -3.0);
        rig.autosave(); // still being written, maybe
        rig.set_gain(device, -1.0);
        rig.crash();
        REQUIRE(rig.session.reload_crashed_plugins());
        (void)rig.engine.poll_plugins();
        CHECK(gain_of(rig.engine, device) == -3.0);
    }
    SECTION("a save after that")
    {
        rig.session.save_as(rig.song);
        rig.set_gain(device, -3.0);
        rig.autosave();
        rig.set_gain(device, -1.0);
        rig.session.save();
        rig.crash();
        REQUIRE(rig.session.reload_crashed_plugins());
        (void)rig.engine.poll_plugins();
        CHECK(gain_of(rig.engine, device) == -1.0);
    }
    SECTION("not a recovery copy the user turned down")
    {
        rig.session.save_as(rig.song);
        rig.set_gain(device, -3.0);
        rig.autosave();
        rig.session.finish_autosave();
        rig.session.open(rig.song);
        (void)rig.renderer.render(block);
        rig.crash();
        REQUIRE(rig.session.reload_crashed_plugins());
        (void)rig.engine.poll_plugins();
        CHECK(gain_of(rig.engine, device) == -9.0);
    }
    SECTION("a recovery copy that was restored")
    {
        rig.session.save_as(rig.song);
        rig.set_gain(device, -3.0);
        rig.autosave();
        rig.session.finish_autosave();
        rig.session.open_recovered(rig.song);
        (void)rig.renderer.render(block);
        rig.crash();
        REQUIRE(rig.session.reload_crashed_plugins());
        (void)rig.engine.poll_plugins();
        CHECK(gain_of(rig.engine, device) == -3.0);
    }
}

TEST_CASE("Saving while a plugin has crashed keeps the latest state there is of it",
          "[app][PLG-12][PRJ-13][PRJ-22][test_plugins]")
{
    const bool autosaved = GENERATE(false, true);
    const bool elsewhere = GENERATE(false, true);
    CAPTURE(autosaved, elsewhere);
    Rig rig;
    const DeviceId device = rig.add_effect();
    rig.set_gain(device, -9.0);
    rig.session.save_as(rig.song);
    rig.set_gain(device, -3.0);
    if (autosaved) {
        rig.autosave();
    }
    rig.crash();
    const fs::path where = elsewhere ? rig.files.path() / "Copy" : rig.song;
    if (elsewhere) {
        rig.session.save_as(where);
    } else {
        rig.session.save();
    }
    rig.session.finish_autosave();
    CHECK_FALSE(fs::exists(autosave_state_folder(where)));
    CHECK(fs::is_regular_file(state_file(where, device)));
    REQUIRE(rig.session.reload_crashed_plugins());
    (void)rig.engine.poll_plugins();
    CHECK(gain_of(rig.engine, device) == (autosaved ? -3.0 : -9.0));
}

TEST_CASE("A save that cannot get a plugin's state says so, and leaves its file as it was",
          "[app][PRJ-13][UI-22][test_plugins]")
{
    Rig rig;
    const DeviceId device = rig.add_effect();
    rig.set_gain(device, -9.0);
    rig.session.save_as(rig.song);
    CHECK(rig.session.take_unread_plugin_states().empty());
    const auto saved = fs::last_write_time(state_file(rig.song, device));
    rig.set_gain(device, -3.0);

    // Its Sandbox ends, and nothing has noticed yet when the Project is saved.
    const std::vector<std::int64_t> processes = rig.engine.plugins().sandbox_processes();
    REQUIRE(processes.size() == 1);
    evenflow::test::kill_process(processes.front());
    rig.session.save();

    // In brackets, as Catch cannot print a file's time with Apple's library.
    CHECK((fs::last_write_time(state_file(rig.song, device)) == saved));
    rig.upkeep.tick();
    const auto listed = rig.listed(ProblemKind::plugin_state);
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].problem.subject == static_cast<std::uint32_t>(device));
    CHECK(rig.session.take_unread_plugin_states().empty()); // handed over once
}
