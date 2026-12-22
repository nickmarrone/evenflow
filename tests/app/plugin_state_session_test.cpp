// SPDX-License-Identifier: AGPL-3.0-or-later

// A plugin's state through the File menu's actions (PRJ-13, PLG-50, PRJ-22):
// Save and Save As write it, Open gives it back, a Project opened without the
// plugin installed keeps its file untouched, and a recovery copy has its own.
// The Sandbox is the real program and the plugin the repo's recorder effect.

#include "plugin_test_support.hpp"
#include "../plugins/plugin_state_support.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/autosave.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
using evenflow::test::found_plugin;
using namespace evenflow::test::plugin_state;
using evenflow::test_plugins::Kind;
namespace tp = evenflow::test_plugins;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

constexpr std::uint32_t block = 64;

// An engine (the plugin installed, or not) with a session over it.
struct SessionRig {
    TempFolder files;
    Engine engine;
    Autosaver::Time now{};
    ProjectSession session;
    std::vector<std::vector<float>> storage{2, std::vector<float>(block)};
    std::vector<float*> outputs{storage[0].data(), storage[1].data()};

    explicit SessionRig(bool installed, PluginLoading loading = PluginLoading::blocking)
        : session(engine, files.path() / "Untitled", {}, [this] { return now; })
    {
        engine.plugins().set_hosting(
            {.sandbox = EVENFLOW_SANDBOX,
             .plugins = installed ? std::vector<PluginInfo>{found_plugin(Kind::recorder_effect)}
                                  : std::vector<PluginInfo>{},
             .wait = std::chrono::seconds(10),
             .loading = loading});
        engine.prepare(AudioFormat{.sample_rate = 48000.0,
                                   .max_block_frames = block,
                                   .output_channels = 2});
    }
    ~SessionRig() { engine.release(); }
    SessionRig(const SessionRig&) = delete;
    SessionRig& operator=(const SessionRig&) = delete;

    void run_block()
    {
        engine.process(AudioBlock{.inputs = {}, .outputs = outputs, .frames = block});
    }
    // Adds the effect to the first track and loads it.
    DeviceId add_effect()
    {
        const DeviceId device = session.project().add_plugin_effect(
            session.project().tracks().at(0).id, found_plugin(Kind::recorder_effect));
        engine.update(session.project());
        return device;
    }
    void set_gain(DeviceId device, double value)
    {
        REQUIRE(engine.plugins().set_parameter(device, tp::param_gain, value));
        run_block();
    }
    DeviceId first_effect()
    {
        return session.project().tracks().at(0).effects().at(0)->id;
    }
};

// Compared to a bool, as Catch2 cannot print every clock's count (libc++ keeps
// file times in a 128-bit integer).
bool same_time(fs::file_time_type a, fs::file_time_type b)
{
    return a == b;
}

fs::file_time_type long_ago()
{
    return fs::file_time_type::clock::now() - 24h * 365;
}

} // namespace

TEST_CASE("A plugin's state round-trips through Save and Open", "[app][plugins][PRJ-13][PLG-50]")
{
    TempFolder where;
    const fs::path song = where.path() / "Song";
    DeviceId device{};
    {
        SessionRig rig(true);
        device = rig.add_effect();
        rig.set_gain(device, -9.0);
        rig.session.save_as(song);
        // Changed since, and saved again over the first.
        rig.set_gain(device, -3.5);
        rig.session.save();
        CHECK(fs::is_regular_file(state_file(song, device)));
    }
    // A fresh engine and session: the plugin reports the saved value.
    SessionRig fresh(true);
    fresh.session.open(song);
    REQUIRE(fresh.first_effect() == device);
    CHECK(gain_of(fresh.engine, device) == -3.5);
    CHECK(fresh.engine.plugins().state_refused().empty());
    CHECK(fresh.engine.plugins().missing().empty());
}

TEST_CASE("The same Project opened again in a session loads each plugin afresh",
          "[app][plugins][PRJ-13]")
{
    TempFolder where;
    const fs::path first = where.path() / "First";
    const fs::path second = where.path() / "Second";
    SessionRig rig(true);
    const DeviceId device = rig.add_effect();
    rig.set_gain(device, -9.0);
    rig.session.save_as(first);
    // A Project with the same device id and no state of its own.
    {
        SessionRig other(true);
        const DeviceId same = other.add_effect();
        REQUIRE(same == device);
        other.session.save_as(second);
    }
    rig.session.open(second);
    CHECK(gain_of(rig.engine, device) == 0.0);
    rig.session.open(first);
    CHECK(gain_of(rig.engine, device) == -9.0);
}

TEST_CASE("Opening without the plugin keeps its state file untouched, through Save, autosave and Save As",
          "[app][plugins][PRJ-13][PLG-50][PRJ-22]")
{
    TempFolder where;
    const fs::path song = where.path() / "Song";
    DeviceId device{};
    std::string state;
    {
        SessionRig rig(true);
        device = rig.add_effect();
        rig.set_gain(device, -9.0);
        rig.session.save_as(song);
        state = read_file(state_file(song, device));
        REQUIRE_FALSE(state.empty());
    }
    const fs::path file = state_file(song, device);
    fs::last_write_time(file, long_ago());
    const auto before = fs::last_write_time(file);

    SessionRig rig(false);
    rig.session.open(song);
    // Missing: it keeps its place in the chain and is shown as missing.
    CHECK(rig.session.project().tracks().at(0).effects().size() == 1);
    CHECK(rig.engine.plugins().missing() == std::vector<DeviceId>{device});
    StatusModel status;
    (void)rig.session.project().add_audio_track("Changed");
    rig.run_block();
    CHECK(status.drain(rig.engine, rig.session.project()) > 0);

    const auto untouched = [&] {
        CHECK(read_file(file) == state);
        CHECK(same_time(fs::last_write_time(file), before));
    };
    rig.session.save();
    untouched();
    rig.now += 61s;
    rig.session.poll_autosave();
    rig.session.finish_autosave();
    untouched();
    // Autosave has no state of its own to write for it.
    CHECK_FALSE(fs::exists(autosave_state_folder(song) / (std::to_string(static_cast<std::uint64_t>(device)) + ".bin")));

    // Save As carries the file across, and leaves the old one as it was.
    const fs::path copy = where.path() / "Copy";
    rig.session.save_as(copy);
    CHECK(read_file(state_file(copy, device)) == state);
    untouched();
    rig.session.save();
    CHECK(read_file(state_file(copy, device)) == state);

    // The plugin turns up later (the scan finishes): it loads with its state.
    rig.engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {found_plugin(Kind::recorder_effect)},
                                      .wait = std::chrono::seconds(10),
                                      .loading = PluginLoading::blocking});
    rig.engine.update(rig.session.project());
    CHECK(rig.engine.plugins().missing().empty());
    CHECK(gain_of(rig.engine, device) == -9.0);
}

TEST_CASE("A state that cannot be loaded is shown as a problem and is not overwritten by Save",
          "[app][plugins][PRJ-13][PLG-50][UI-22]")
{
    TempFolder where;
    const fs::path song = where.path() / "Song";
    DeviceId device{};
    {
        SessionRig rig(true);
        device = rig.add_effect();
        rig.session.save_as(song);
    }
    const std::string corrupt = "these bytes were not written by the plugin";
    write_state_file(song, device, corrupt);

    SessionRig rig(true);
    rig.session.open(song);
    StatusModel status;
    CHECK(status.sync_plugin_state(rig.engine.plugins()));
    REQUIRE(status.entries().size() == 1);
    CHECK(status.entries()[0].problem.kind == ProblemKind::plugin_state);
    CHECK(status.entries()[0].problem.subject == static_cast<std::uint32_t>(device));
    CHECK(StatusModel::describe(status.entries()[0].problem).find("defaults") != std::string::npos);
    CHECK(gain_of(rig.engine, device) == 0.0);
    CHECK(rig.engine.plugins().missing().empty());
    // Listed once, however often the UI looks.
    CHECK_FALSE(status.sync_plugin_state(rig.engine.plugins()));
    CHECK(status.entries().size() == 1);

    // Saving does not replace the file the plugin could not read.
    rig.session.save();
    CHECK(read_file(state_file(song, device)) == corrupt);

    // It is no problem once the device is gone.
    rig.session.project().remove_device(rig.session.project().tracks().at(0).id, device);
    rig.engine.update(rig.session.project());
    CHECK(status.sync_plugin_state(rig.engine.plugins()));
    CHECK(status.entries().empty());
}

TEST_CASE("A recovery copy keeps its plugins' state apart from the saved one, and restores it",
          "[app][plugins][PRJ-13][PRJ-22]")
{
    TempFolder where;
    const fs::path song = where.path() / "Song";
    DeviceId device{};
    {
        SessionRig rig(true);
        device = rig.add_effect();
        rig.set_gain(device, -9.0);
        rig.session.save_as(song);
        // Saved a while ago: file times are coarse (the recovery copy must be newer).
        fs::last_write_time(song / "project.json", fs::file_time_type::clock::now() - 30s);
        const std::string saved = read_file(state_file(song, device));
        fs::last_write_time(state_file(song, device), long_ago());
        const auto saved_time = fs::last_write_time(state_file(song, device));

        // The plugin changes, and so does the document; an interval passes.
        rig.set_gain(device, 4.0);
        (void)rig.session.project().add_audio_track("Changed");
        rig.now += 61s;
        rig.session.poll_autosave();
        rig.session.finish_autosave();

        // Autosave never replaces what the user saved (PRJ-22).
        CHECK(read_file(state_file(song, device)) == saved);
        CHECK(same_time(fs::last_write_time(state_file(song, device)), saved_time));
        CHECK(fs::is_regular_file(autosave_state_folder(song)
                                  / (std::to_string(static_cast<std::uint64_t>(device)) + ".bin")));
        REQUIRE(ProjectSession::has_recovery(song));
    }

    SECTION("restoring the copy gives the plugin the state it had")
    {
        SessionRig rig(true);
        rig.session.open_recovered(song);
        CHECK(gain_of(rig.engine, device) == 4.0);
        CHECK(rig.session.has_unsaved_changes());
        // Saving it puts that state where the Project keeps it, and removes the copy.
        rig.session.save();
        rig.session.finish_autosave();
        CHECK_FALSE(fs::exists(autosave_state_folder(song)));
        SessionRig again(true);
        again.session.open(song);
        CHECK(gain_of(again.engine, device) == 4.0);
    }
    SECTION("opening the saved version gives the saved state")
    {
        SessionRig rig(true);
        rig.session.open(song);
        CHECK(gain_of(rig.engine, device) == -9.0);
    }
    SECTION("restoring the copy without the plugin, then saving, keeps its recovered state")
    {
        SessionRig rig(false);
        rig.session.open_recovered(song);
        CHECK(rig.engine.plugins().missing() == std::vector<DeviceId>{device});
        rig.session.save();
        SessionRig later(true);
        later.session.open(song);
        CHECK(gain_of(later.engine, device) == 4.0);
    }
}

TEST_CASE("A change of a plugin's settings is undone, and is an unsaved change",
          "[app][plugins][PRJ-30][PRJ-20]")
{
    SessionRig rig(true);
    const DeviceId device = rig.add_effect();
    rig.session.save_as(rig.files.path() / "Song");
    CHECK_FALSE(rig.session.has_unsaved_changes());
    const auto set = [&](double value, Gesture gesture = {}) {
        REQUIRE(rig.session.editor().set_plugin_parameter(device, tp::param_gain, value, gesture));
        rig.run_block();
    };
    // The plugin takes what it is sent with the next block.
    const auto gain = [&] {
        rig.run_block();
        return gain_of(rig.engine, device);
    };

    const Gesture drag = Gesture::start();
    set(-3.0, drag);
    set(-9.0, drag);
    CHECK(rig.session.has_unsaved_changes());
    CHECK(rig.session.history().undo_name() == "Change Gain");

    // Autosave writes it, once.
    const fs::path copy =
        autosave_state_folder(rig.session.project().folder()) / plugin_state_file_name(device, false);
    rig.now += 61s;
    rig.session.poll_autosave();
    const fs::path document = autosave_document_path(rig.session.project().folder());
    // The document is written last.
    for (int n = 0; n < 1000 && !fs::exists(document); ++n) {
        std::this_thread::sleep_for(10ms);
    }
    REQUIRE(fs::exists(document));
    REQUIRE(fs::exists(copy));
    fs::remove(copy);
    rig.now += 61s;
    rig.session.poll_autosave();
    std::this_thread::sleep_for(200ms);
    CHECK_FALSE(fs::exists(copy));

    REQUIRE(rig.session.undo());
    CHECK(gain() == 0.0);
    CHECK_FALSE(rig.session.has_unsaved_changes());
    REQUIRE(rig.session.redo());
    CHECK(gain() == -9.0);
    rig.run_block();
    rig.session.save();
    CHECK_FALSE(rig.session.has_unsaved_changes());

    // It is undone in the state in which it was made, whichever that is by then.
    const TrackId track = rig.session.project().tracks().at(0).id;
    const auto go_to = [&](bool b) {
        rig.session.editor().edit("Switch A/B", [&] {
            rig.session.project().change_device<PluginDevice>(
                track, device, [b](PluginDevice& it) { it.in_b = b; });
        });
        rig.engine.update(rig.session.project());
    };
    go_to(true);
    set(3.0);
    go_to(false);
    CHECK(gain() == -9.0);
    REQUIRE(rig.session.editor().copy_plugin_state(device));
    CHECK(rig.session.history().undo_name() == "Copy to the Other State");
    REQUIRE(rig.session.undo()); // the copy
    REQUIRE(rig.session.undo()); // back in B
    CHECK(gain() == 3.0);
    REQUIRE(rig.session.undo());
    CHECK(gain() == -9.0);
    const std::size_t all = rig.session.history().size();
    REQUIRE(rig.session.editor().go_to(all));
    CHECK(gain() == -9.0);
    go_to(true);
    CHECK(gain() == -9.0); // copied
    REQUIRE(rig.session.editor().go_to(all - 2)); // in B, before the copy
    CHECK(gain() == 3.0);
}

TEST_CASE("A plugin that was removed comes back with the settings it had",
          "[app][plugins][PRJ-30][PRJ-13]")
{
    const PluginLoading loading = GENERATE(PluginLoading::blocking, PluginLoading::background);
    SessionRig rig(true, loading);
    const auto wait = [&] { REQUIRE(rig.engine.wait_for_plugin_loads(10s)); };
    const DeviceId device = rig.add_effect();
    // The plugin takes what it is sent with the next block.
    const auto gain = [&] {
        for (int n = 0; n < 4; ++n) {
            rig.run_block();
        }
        return gain_of(rig.engine, device);
    };
    wait();
    rig.session.save_as(rig.files.path() / "Song");
    REQUIRE(rig.session.editor().set_plugin_parameter(device, tp::param_gain, -9.0));
    rig.run_block();
    const TrackId track = rig.session.project().tracks().at(0).id;
    rig.session.editor().edit("Remove Device",
                              [&] { rig.session.project().remove_device(track, device); });
    rig.engine.update(rig.session.project());
    REQUIRE(rig.session.undo());

    SECTION("as it was removed")
    {
        wait();
        CHECK(gain() == -9.0);
    }
    SECTION("and before that was changed, though it still loads")
    {
        REQUIRE(rig.session.undo());
        // Saved now, it has the value already.
        rig.session.save();
        wait();
        CHECK(gain() == 0.0);
        rig.session.open(rig.files.path() / "Song");
        wait();
        CHECK(gain() == 0.0);
    }
    SECTION("or when both are undone at once")
    {
        REQUIRE(rig.session.redo());
        REQUIRE(rig.session.editor().go_to(1));
        wait();
        CHECK(gain() == 0.0);
    }
}
