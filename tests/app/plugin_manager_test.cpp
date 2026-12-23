// SPDX-License-Identifier: AGPL-3.0-or-later

// The scan and the engine together: plugins found in the background reach the
// engine, and a Project opened before the scan was done plays them once it is
// (PLG-1, PLG-13, TRK-1). The scanner and the Sandbox are the real programs and
// the plugins the repo's test plugins, in folders of the tests' own.

#include "plugin_test_support.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/plugin_manager.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/status_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/launch_quantization.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::PluginFolder;
using evenflow::test::TempFolder;
using evenflow::test::found_plugin;
using evenflow::test::wait_until;
using evenflow::test_plugins::Kind;
namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t block = 64;
constexpr std::uint32_t sample_rate = 48000;

// A project with a MIDI Track whose clip holds one long note, saved in `folder`,
// with the recorder instrument on the track if `with_instrument`.
void save_song(const fs::path& folder, bool with_instrument)
{
    Project project{folder.parent_path() / "scratch", 4};
    project.set_launch_quantization(LaunchQuantization::none());
    const TrackId track = project.add_midi_track("Keys");
    if (with_instrument) {
        (void)project.set_instrument(track, found_plugin(Kind::recorder_instrument));
    }
    (void)project.create_midi_clip(track, 0);
    project.add_midi_note(project.clip_at(track, 0),
                          MidiNote{.pitch = 69, .start = 0, .length = 8 * ticks_per_quarter_note,
                                   .velocity = 127});
    save_project_as(project, folder);
}

struct Rig {
    TempFolder files;
    PluginFolder plugins;
    TempFolder settings;
    Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    std::vector<std::vector<float>> storage{2, std::vector<float>(block)};
    std::vector<float*> outputs{storage[0].data(), storage[1].data()};

    Rig()
    {
        plugins.add("recorder-instrument");
        plugins.add("recorder-effect");
        engine.transport().set_tempo(Tempo::from_hundredths_of_bpm(12'000));
        engine.prepare(AudioFormat{.sample_rate = static_cast<double>(sample_rate),
                                   .max_block_frames = block,
                                   .output_channels = 2});
    }
    ~Rig() { engine.release(); }

    PluginManagerSetup setup()
    {
        return {.programs = evenflow::test::real_programs(),
                .folders = plugins.folders(),
                .cache_file = plugin_scan_cache_file(settings.path()),
                .scan_timeout = std::chrono::seconds(60),
                .sandbox_wait = std::chrono::seconds(10),
                .loading = evenflow::engine::PluginLoading::blocking};
    }

    // The loudest sample over `blocks` blocks.
    float loudest(int blocks)
    {
        float peak = 0.0f;
        for (int i = 0; i < blocks; ++i) {
            engine.process(AudioBlock{.inputs = {}, .outputs = outputs, .frames = block});
            for (const auto& channel : storage) {
                for (const float sample : channel) {
                    peak = std::max(peak, std::abs(sample));
                }
            }
        }
        return peak;
    }

    // Launches the first clip of the Project's first MIDI Track.
    void launch()
    {
        const Track& track = session.project().tracks().at(0);
        REQUIRE(track.slots.at(0).clip.midi());
        REQUIRE(engine.launch_clip(track.id, track.slots.at(0).clip.midi()->id));
    }
    void stop()
    {
        (void)engine.stop_track(session.project().tracks().at(0).id);
        (void)loudest(sample_rate / block); // the fade out
        (void)engine.transport().stop();
    }
};

} // namespace

TEST_CASE("A Project opened before the scan is done plays its Instrument once it is",
          "[app][plugins][PLG-1][PLG-13]")
{
    Rig rig;
    const fs::path song = rig.files.path() / "Song";
    save_song(song, true);
    rig.session.open(song);
    PluginManager manager(rig.engine.plugins(), rig.setup());

    // No scan has started, so the plugin is nowhere: its track is silent.
    rig.launch();
    CHECK(rig.loudest(200) == 0.0f);
    rig.stop();

    manager.start();
    CHECK(manager.scanning());
    REQUIRE(wait_until([&] { return manager.poll(); }));
    CHECK_FALSE(manager.scanning());
    CHECK(manager.catalog().scanned());
    CHECK(rig.engine.poll_plugins());

    // The engine now has the plugins, and the Project plays through its Instrument.
    rig.launch();
    CHECK(rig.loudest(200) > 0.01f);
}

TEST_CASE("A plugin said to be missing is no longer once it is found, or taken out",
          "[app][plugins][PLG-50][UI-22]")
{
    Rig rig;
    const fs::path song = rig.files.path() / "Song";
    save_song(song, true);
    rig.session.open(song);
    PluginManager manager(rig.engine.plugins(), rig.setup());
    StatusModel status;
    const auto missing = [&] {
        return std::ranges::count(status.entries(), ProblemKind::missing_plugin,
                                  [](const StatusModel::Entry& e) { return e.problem.kind; });
    };

    (void)rig.loudest(1);
    CHECK(status.drain(rig.engine, rig.session.project()) > 0);
    // It is missing for now, and stays listed, whatever else is.
    status.report({ProblemKind::lost_sync, 0, 0});
    CHECK_FALSE(status.drop_found_plugins(rig.engine.plugins()));
    REQUIRE(missing() == 1);

    SECTION("found by the scan")
    {
        manager.start();
        REQUIRE(wait_until([&] { return manager.poll(); }));
        CHECK(rig.engine.poll_plugins());
    }
    SECTION("taken out of the Project")
    {
        rig.session.project().remove_instrument(rig.session.project().tracks().at(0).id);
        rig.engine.update(rig.session.project());
    }
    CHECK(status.drop_found_plugins(rig.engine.plugins()));
    (void)rig.loudest(1);
    (void)status.drain(rig.engine, rig.session.project());
    CHECK(missing() == 0);
    CHECK(status.entries().size() == 1);
}

TEST_CASE("An installed Instrument that will not load says so, and stays a problem",
          "[app][plugins][PLG-50][UI-22]")
{
    Rig rig;
    const fs::path song = rig.files.path() / "Song";
    save_song(song, true);
    rig.session.open(song);
    rig.session.grid().select_track(0);

    // The scan found it, but the file has gone since.
    PluginScanResult found;
    found.report.plugins = {found_plugin(Kind::recorder_instrument)};
    found.report.plugins[0].file = rig.files.path() / "gone.clap";
    PluginCatalog catalog;
    catalog.scan_done(found);
    rig.engine.plugins().set_hosting({.sandbox = evenflow::test::real_programs().sandbox,
                                      .plugins = catalog.plugins(),
                                      .wait = std::chrono::seconds(10),
                                      .loading = evenflow::engine::PluginLoading::blocking});

    ChainModel chain(rig.session, rig.engine, catalog);
    const auto view = chain.view();
    REQUIRE(view.instrument);
    CHECK(view.instrument->state == InstrumentStatus::State::not_loaded);

    StatusModel status;
    (void)rig.loudest(1);
    CHECK(status.drain(rig.engine, rig.session.project()) == 1);
    CHECK_FALSE(status.drop_found_plugins(rig.engine.plugins()));
    CHECK(status.entries().size() == 1);
}

TEST_CASE("Choosing an instrument in the picker makes the track play through it, and removing it stops",
          "[app][plugins][TRK-1][PLG-13]")
{
    Rig rig;
    PluginManager manager(rig.engine.plugins(), rig.setup());
    manager.start();
    REQUIRE(wait_until([&] { return manager.poll(); }));
    ChainModel chain(rig.session, rig.engine, manager.catalog());
    rig.session.project().set_launch_quantization(LaunchQuantization::none());
    const std::size_t midi = rig.session.grid().add_midi_track();
    rig.session.grid().select_track(midi);
    (void)rig.session.grid().create_midi_clip(midi, 0);
    const TrackId midi_id = rig.session.grid().track_id(midi);
    rig.session.project().add_midi_note(
        rig.session.project().clip_at(midi_id, 0), MidiNote{.pitch = 69, .start = 0, .length = 16 * ticks_per_quarter_note,
                             .velocity = 127});
    rig.engine.update(rig.session.project());
    const ClipId clip = rig.session.project().tracks().at(midi).slots.at(0).clip.midi()->id;

    // Without an Instrument nothing sounds.
    REQUIRE(rig.engine.launch_clip(midi_id, clip));
    CHECK(rig.loudest(100) == 0.0f);

    const auto choices = manager.catalog().instruments();
    REQUIRE(choices.size() == 1);
    CHECK(chain.choose_instrument(chain.view().target, choices[0]).empty());
    CHECK(rig.session.has_unsaved_changes());
    REQUIRE(rig.engine.launch_clip(midi_id, clip));
    CHECK(rig.loudest(200) > 0.01f);

    CHECK(chain.remove_instrument(chain.view().target).empty());
    (void)rig.loudest(sample_rate / block); // the fade out
    CHECK(rig.loudest(100) == 0.0f);
}

TEST_CASE("The scan finds its plugins without the window waiting for it", "[app][plugins][PLG-1]")
{
    Rig rig;
    PluginManager manager(rig.engine.plugins(), rig.setup());

    manager.start();

    // start() returned with the scan not done: the UI thread was not held.
    CHECK_FALSE(manager.catalog().scanned());
    CHECK(manager.catalog().instruments().empty());
    REQUIRE(wait_until([&] { return manager.poll(); }));
    REQUIRE(manager.catalog().instruments().size() == 1);
    CHECK(manager.catalog().instruments()[0].id == "org.evenflow.test.recorder-instrument");
    CHECK(manager.catalog().problems().empty());
}

TEST_CASE("Without the scanner program no plugin is found and the status area says why",
          "[app][plugins][PLG-2][UI-22]")
{
    Rig rig;
    PluginManagerSetup setup = rig.setup();
    setup.programs.scanner = rig.files.path() / "no-scanner";
    PluginManager manager(rig.engine.plugins(), setup);

    manager.start();

    CHECK(manager.catalog().scanned());
    CHECK_FALSE(manager.scanning());
    CHECK(manager.catalog().instruments().empty());
    REQUIRE(manager.catalog().problems().size() == 1);
    CHECK(manager.catalog().problems()[0].find("evenflow-plugin-scanner") != std::string::npos);
}

TEST_CASE("Without the Sandbox program instruments are found but cannot play",
          "[app][plugins][PLG-11][UI-22]")
{
    Rig rig;
    PluginManagerSetup setup = rig.setup();
    setup.programs.sandbox = rig.files.path() / "no-sandbox";
    PluginManager manager(rig.engine.plugins(), setup);

    manager.start();
    REQUIRE(wait_until([&] { return manager.poll(); }));

    CHECK(manager.catalog().instruments().size() == 1);
    REQUIRE(manager.catalog().problems().size() == 1);
    CHECK(manager.catalog().problems()[0].find("evenflow-sandbox") != std::string::npos);
    PluginDevice device{.plugin_id = "org.evenflow.test.recorder-instrument", .name = "x"};
    CHECK(manager.catalog().status_of(device).state == InstrumentStatus::State::no_host);
}

TEST_CASE("Quitting during a scan does not wait for it", "[app][plugins][PLG-2]")
{
    Rig rig;
    {
        PluginManager manager(rig.engine.plugins(), rig.setup());
        manager.start();
        // Gone before the scan is taken, as when the window closes.
    }
    SUCCEED();
}

TEST_CASE("A rescan finds a plugin added since, and the catalog keeps the old list meanwhile",
          "[app][plugins][PLG-1][PLG-3]")
{
    Rig rig;
    PluginManager manager(rig.engine.plugins(), rig.setup());
    manager.start();
    REQUIRE(wait_until([&] { return manager.poll(); }));
    REQUIRE(manager.catalog().plugins().size() == 2);

    rig.plugins.add("crash"); // a third plugin file
    CHECK(manager.rescan(rig.plugins.folders(), false));

    CHECK(manager.scanning());
    // The old result is what the pickers use until the new one lands.
    CHECK(manager.catalog().scanned());
    CHECK(manager.catalog().plugins().size() == 2);
    // One scan at a time.
    CHECK_FALSE(manager.rescan(rig.plugins.folders(), true));

    REQUIRE(wait_until([&] { return manager.poll(); }));
    CHECK_FALSE(manager.scanning());
    CHECK(manager.catalog().plugins().size() == 3);
    // The two files of the first scan came from the cache.
    CHECK(manager.catalog().last_scan().files_cached == 2);
    CHECK(manager.catalog().last_scan().files_scanned == 1);
}

TEST_CASE("A clean rescan scans every file again", "[app][plugins][PLG-3]")
{
    Rig rig;
    PluginManager manager(rig.engine.plugins(), rig.setup());
    manager.start();
    REQUIRE(wait_until([&] { return manager.poll(); }));

    REQUIRE(manager.rescan(rig.plugins.folders(), true));
    REQUIRE(wait_until([&] { return manager.poll(); }));

    CHECK(manager.catalog().last_scan().files_scanned == 2);
    CHECK(manager.catalog().last_scan().files_cached == 0);
    CHECK(manager.catalog().plugins().size() == 2);
}

TEST_CASE("A rescan that no longer finds a plugin in use leaves it playing until the Project is reopened",
          "[app][plugins][PLG-1][PLG-13]")
{
    Rig rig;
    const fs::path song = rig.files.path() / "Song";
    save_song(song, true);
    rig.session.open(song);
    PluginManager manager(rig.engine.plugins(), rig.setup());
    manager.start();
    REQUIRE(wait_until([&] { return manager.poll(); }));
    CHECK(rig.engine.poll_plugins());
    rig.launch();
    REQUIRE(rig.loudest(200) > 0.01f);
    rig.stop();

    // Every folder switched off: the rescan finds nothing.
    REQUIRE(manager.rescan({{rig.plugins.path(), false}}, false));
    REQUIRE(wait_until([&] { return manager.poll(); }));

    CHECK(manager.catalog().plugins().empty());
    CHECK(manager.catalog().instruments().empty());
    // The engine keeps the instance it has loaded, so the track still sounds.
    rig.launch();
    CHECK(rig.loudest(200) > 0.01f);
}

TEST_CASE("A rescan without the scanner program does nothing and says so", "[app][plugins][PLG-2]")
{
    Rig rig;
    PluginManagerSetup setup = rig.setup();
    setup.programs.scanner = rig.files.path() / "no-scanner";
    PluginManager manager(rig.engine.plugins(), setup);
    manager.start();

    CHECK_FALSE(manager.rescan(rig.plugins.folders(), false));
    CHECK_FALSE(manager.scanning());
}

TEST_CASE("The Sandbox mode and the plugins run alone reach the engine's Sandboxes",
          "[app][plugins][PLG-10]")
{
    struct Case {
        const char* what;
        SandboxMode mode;
        bool effect_alone;
        std::size_t processes;
    };
    // The instrument and the effect, which the test plugins give one vendor.
    const Case cases[] = {
        {"Shared", SandboxMode::shared, false, 1},
        {"By vendor", SandboxMode::by_vendor, false, 1},
        {"Each plugin alone", SandboxMode::each_alone, false, 2},
        {"Shared, the effect set to run alone", SandboxMode::shared, true, 2},
    };
    for (const Case& test : cases) {
        DYNAMIC_SECTION(test.what)
        {
            Rig rig;
            PluginManager manager(rig.engine.plugins(), rig.setup());
            std::vector<PluginKey> alone;
            if (test.effect_alone) {
                alone.push_back({PluginFormat::clap,
                                 found_plugin(Kind::recorder_effect).id});
            }
            manager.set_sandbox_options(test.mode, alone);
            manager.start();
            REQUIRE(wait_until([&] { return manager.poll(); }));

            Project project{rig.files.path() / "scratch", 4};
            const TrackId keys = project.add_midi_track("Keys");
            (void)project.set_instrument(keys, found_plugin(Kind::recorder_instrument));
            const TrackId audio = project.add_audio_track("Audio");
            (void)project.add_plugin_effect(audio, found_plugin(Kind::recorder_effect));
            rig.engine.update(project);
            CHECK(rig.engine.plugins().sandbox_processes().size() == test.processes);
        }
    }
}

TEST_CASE("A change of mode after the scan applies to the plugins that load from then on",
          "[app][plugins][PLG-10]")
{
    Rig rig;
    PluginManager manager(rig.engine.plugins(), rig.setup());
    manager.start();
    REQUIRE(wait_until([&] { return manager.poll(); }));
    Project project{rig.files.path() / "scratch", 4};
    const TrackId keys = project.add_midi_track("Keys");
    (void)project.set_instrument(keys, found_plugin(Kind::recorder_instrument));
    rig.engine.update(project);
    CHECK(rig.engine.plugins().sandbox_processes().size() == 1);

    manager.set_sandbox_options(SandboxMode::each_alone, {});
    CHECK(rig.engine.plugins().sandbox_processes().size() == 1); // the loaded one stays
    const TrackId audio = project.add_audio_track("Audio");
    (void)project.add_plugin_effect(audio, found_plugin(Kind::recorder_effect));
    rig.engine.update(project);
    CHECK(rig.engine.plugins().sandbox_processes().size() == 2);
}
