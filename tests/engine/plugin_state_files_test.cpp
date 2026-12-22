// SPDX-License-Identifier: AGPL-3.0-or-later

// A plugin's state files in the Project folder (PRJ-13, PLG-50): written by
// Save, carried across by Save As, and never rewritten or deleted for a plugin
// that has no state to give (a missing one). The state itself comes from a
// stand-in for the engine.

#include "wav_writer.hpp"

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::TempFolder;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

// Compared to a bool, as Catch2 cannot print every clock's count (libc++ keeps
// file times in a 128-bit integer).
bool same_time(fs::file_time_type a, fs::file_time_type b)
{
    return a == b;
}

PluginInfo plugin(std::string id, bool instrument = false)
{
    PluginInfo info;
    info.file = "/plugins/" + id + ".clap";
    info.name = id;
    info.id = std::move(id);
    info.features = {instrument ? "instrument" : "audio-effect"};
    return info;
}

fs::path state_of(const fs::path& folder, DeviceId device)
{
    return folder / "state" / (std::to_string(static_cast<std::uint64_t>(device)) + ".bin");
}

std::string read(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void write(const fs::path& file, const std::string& bytes)
{
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << bytes;
}

// A state source that gives what a test says, as the engine does for a loaded
// plugin.
PluginStateSource source_of(std::map<DeviceId, std::string> states,
                            std::vector<fs::path> folders = {})
{
    return PluginStateSource{
        .current = [states = std::move(states)](DeviceId device) -> std::optional<std::string> {
            const auto found = states.find(device);
            if (found == states.end()) {
                return std::nullopt;
            }
            return found->second;
        },
        .folders = std::move(folders)};
}

struct Fixture {
    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId audio = project.add_audio_track("Audio");
    TrackId midi = project.add_midi_track("MIDI");
    DeviceId loaded = project.add_plugin_effect(audio, plugin("org.example.loaded"));
    DeviceId missing = project.add_plugin_effect(audio, plugin("org.example.missing"));
    DeviceId instrument = project.set_instrument(midi, plugin("org.example.synth", true));
};

// A time well before any file made now, so a write shows.
fs::file_time_type long_ago()
{
    return fs::file_time_type::clock::now() - 24h * 365;
}

} // namespace

TEST_CASE("Save writes each loaded plugin's state to state/<id>.bin, durably",
          "[engine][PRJ-13][PLG-50]")
{
    Fixture f;
    std::vector<std::pair<DurableStep, fs::path>> steps;
    save_project(f.project, [&](DurableStep step, const fs::path& path) { steps.emplace_back(step, path); },
                 source_of({{f.loaded, std::string("state \0 of one", 14)}, {f.instrument, "synth"}}));

    CHECK(read(state_of(f.folder.path(), f.loaded)) == std::string("state \0 of one", 14));
    CHECK(read(state_of(f.folder.path(), f.instrument)) == "synth");
    // The plugin that gave none has no file.
    CHECK_FALSE(fs::exists(state_of(f.folder.path(), f.missing)));

    // Each through a temporary, renamed over the file, and before the document
    // that names the plugins, which is written last.
    const auto replaced = [&](const fs::path& file) {
        for (std::size_t n = 0; n < steps.size(); ++n) {
            if (steps[n].first == DurableStep::replaced && steps[n].second == file) {
                return static_cast<int>(n);
            }
        }
        return -1;
    };
    const int loaded_at = replaced(state_of(f.folder.path(), f.loaded));
    const int synth_at = replaced(state_of(f.folder.path(), f.instrument));
    const int document_at = replaced(f.folder.path() / "project.json");
    CHECK(loaded_at >= 0);
    CHECK(synth_at >= 0);
    CHECK(document_at > loaded_at);
    CHECK(document_at > synth_at);

    // No temporary is left behind.
    for (const auto& entry : fs::directory_iterator(f.folder.path() / "state")) {
        CHECK(entry.path().extension() == ".bin");
    }
}

TEST_CASE("Save without a source writes no state, and an unchanged state is not rewritten",
          "[engine][PRJ-13][PLG-50]")
{
    Fixture f;
    save_project(f.project);
    CHECK(fs::is_empty(f.folder.path() / "state"));

    save_project(f.project, {}, source_of({{f.loaded, "same"}}));
    const fs::path file = state_of(f.folder.path(), f.loaded);
    fs::last_write_time(file, long_ago());
    const auto before = fs::last_write_time(file);
    save_project(f.project, {}, source_of({{f.loaded, "same"}}));
    CHECK(same_time(fs::last_write_time(file), before));
    save_project(f.project, {}, source_of({{f.loaded, "changed"}}));
    CHECK(read(file) == "changed");
}

TEST_CASE("A plugin with no state to give keeps its state file, untouched, through a save",
          "[engine][PRJ-13][PLG-50]")
{
    Fixture f;
    const fs::path file = state_of(f.folder.path(), f.missing);
    write(file, "state from a machine that had the plugin");
    fs::last_write_time(file, long_ago());
    const auto before = fs::last_write_time(file);

    save_project(f.project, {}, source_of({{f.loaded, "loaded"}}));
    CHECK(read(file) == "state from a machine that had the plugin");
    CHECK(same_time(fs::last_write_time(file), before));

    // Nor does a Project without any source touch it.
    save_project(f.project);
    CHECK(read(file) == "state from a machine that had the plugin");
    CHECK(same_time(fs::last_write_time(file), before));
}

TEST_CASE("The state file of a device taken out of the Project is left in place",
          "[engine][PRJ-13][PLG-50]")
{
    // Undoing the removal brings the device back with its id, and so its state
    // (undo keeps no state of its own, but the file is still there to load).
    Fixture f;
    save_project(f.project, {}, source_of({{f.loaded, "one"}, {f.missing, "two"}}));
    f.project.remove_device(f.audio, f.loaded);
    save_project(f.project, {}, source_of({{f.missing, "two"}}));
    CHECK(read(state_of(f.folder.path(), f.loaded)) == "one");
    CHECK(read(state_of(f.folder.path(), f.missing)) == "two");
}

TEST_CASE("Save As writes live state and carries the others across, leaving the old folder alone",
          "[engine][PRJ-13][PRJ-11][PLG-50]")
{
    Fixture f;
    const fs::path kept = state_of(f.folder.path(), f.missing);
    write(kept, "kept for a missing plugin");
    fs::last_write_time(kept, long_ago());
    const auto before = fs::last_write_time(kept);
    save_project(f.project);

    TempFolder destination;
    const fs::path target = destination.path() / "copy";
    save_project_as(f.project, target, {}, source_of({{f.loaded, "live"}, {f.instrument, "synth"}}));

    CHECK(read(state_of(target, f.loaded)) == "live");
    CHECK(read(state_of(target, f.instrument)) == "synth");
    CHECK(read(state_of(target, f.missing)) == "kept for a missing plugin");
    // The old folder keeps what it had, to the byte and the time.
    CHECK(read(kept) == "kept for a missing plugin");
    CHECK(same_time(fs::last_write_time(kept), before));
    CHECK_FALSE(fs::exists(state_of(f.folder.path(), f.loaded)));
    // The Project now lives in the new folder, and a Save there keeps its files.
    CHECK(f.project.folder() == target);
    save_project(f.project);
    CHECK(read(state_of(target, f.missing)) == "kept for a missing plugin");
}

TEST_CASE("A recovery copy's state is carried from the folders the source names, first first",
          "[engine][PRJ-13][PRJ-22][PLG-50]")
{
    Fixture f;
    write(state_of(f.folder.path(), f.missing), "saved");
    write(state_of(f.folder.path(), f.loaded), "saved too");
    // The recovery copy has newer state for one of them only.
    const fs::path recovery = f.folder.path() / "autosave" / "state";
    write(recovery / (std::to_string(static_cast<std::uint64_t>(f.missing)) + ".bin"), "recovered");

    const std::vector<fs::path> folders{recovery, f.folder.path() / "state"};
    SECTION("Save puts the recovered state where the Project keeps it")
    {
        save_project(f.project, {}, source_of({}, folders));
        CHECK(read(state_of(f.folder.path(), f.missing)) == "recovered");
        CHECK(read(state_of(f.folder.path(), f.loaded)) == "saved too");
    }
    SECTION("Save As carries it into the new folder")
    {
        TempFolder destination;
        const fs::path target = destination.path() / "copy";
        save_project_as(f.project, target, {}, source_of({}, folders));
        CHECK(read(state_of(target, f.missing)) == "recovered");
        CHECK(read(state_of(target, f.loaded)) == "saved too");
        // The saved Project it came from is not changed (PRJ-22).
        CHECK(read(state_of(f.folder.path(), f.missing)) == "saved");
    }
}

TEST_CASE("The document does not change with plugin state", "[engine][PRJ-13][PRJ-3]")
{
    Fixture f;
    const std::string document = project_document(f.project);
    save_project(f.project, {}, source_of({{f.loaded, "state"}}));
    CHECK(read(f.folder.path() / "project.json") == document);
    CHECK(document.find("\"schema_version\": 1") != std::string::npos);
}

TEST_CASE("A new device never finds the state file of one that is gone", "[engine][PRJ-13]")
{
    TempFolder folder;
    DeviceId gone{};
    {
        Project project{folder.path(), 1};
        const TrackId track = project.add_audio_track("Audio");
        const ProjectSnapshot before = project.snapshot();
        gone = project.add_plugin_effect(track, plugin("org.example.gone"));
        save_project(project, {}, source_of({{gone, "its state"}}));
        // Undone, the document no longer counts its id as used.
        project.restore(before);
        save_project(project, {}, source_of({}));
    }
    REQUIRE(fs::exists(state_of(folder.path(), gone)));
    Project opened = open_project(folder.path());
    const std::string document = project_document(opened);
    const DeviceId added = opened.add_plugin_effect(opened.tracks().front().id,
                                                    plugin("org.example.other"));
    CHECK(added != gone);
    CHECK_FALSE(fs::exists(state_of(folder.path(), added)));

    // Opening it changes nothing in the document.
    CHECK(project_document(open_project(folder.path())) == document);
}
