// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Saving and opening a Project folder (PRJ-1..5, PRJ-10, PRJ-11, ADR 0008).
//
// A Project folder holds the document `project.json`, the `media/` folder of
// imported files, and the `state/` and `autosave/` folders (PRJ-1). The
// document is JSON in one fixed layout, so saving an unchanged Project writes
// the same bytes on every machine, and small edits make small diffs (PRJ-3):
//
// - two-space indents, `\n` line endings, and a final newline;
// - every object's keys in one fixed order (the order below, not sorted);
// - each Scene, mixer strip, time signature and launch quantization on one
//   line; tracks and clips one key per line. When clips gain Anchors and
//   MIDI clips gain notes, each will take one line of its clip's array;
// - numbers in the shortest form that reads back exactly; -infinity (a
//   silent fader or clip) as the string "-inf"; colours as "#rrggbb"; an
//   empty optional as null.
//
// The document holds only the Project: never device settings, calibration,
// plugin scan results or caches (PRJ-5). Clip audio is not in it: each clip
// names its file (PRJ-4), and opening the Project loads the file again.
//
// All of this does file I/O: call it on the UI thread, never the audio thread.

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/project.hpp>

#include <filesystem>
#include <functional>
#include <optional>
#include <vector>
#include <stdexcept>
#include <set>
#include <string>
#include <string_view>

namespace evenflow::engine {

// The version of the document this Evenflow writes (PRJ-2). It goes up by one
// with a change to the layout an older Evenflow could not read, and each rise
// comes with a migration step from the version before (project_file.cpp).
// Until well after milestone 2 the layout only gains keys that are optional
// on read, and it stays at 1.
inline constexpr int project_schema_version = 1;

// The document's name inside a Project folder (PRJ-1).
inline constexpr std::string_view project_document_name = "project.json";

// A document that cannot be opened: not JSON, not an Evenflow Project, or a
// value out of range. The message says what and where for the user. Media
// that cannot be found or read never makes one: the clip is offline instead
// (AUD-50).
class ProjectFileError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// A document written by a newer Evenflow, with a schema version this one does
// not know (PRJ-2). It is refused, never half read. what() names both the
// document's version and the newest this Evenflow opens.
class NewerProjectError : public ProjectFileError {
public:
    explicit NewerProjectError(int version);
    [[nodiscard]] int version() const noexcept { return version_; }

private:
    int version_;
};

// The document for `project`, as save_project() writes it (PRJ-3).
[[nodiscard]] std::string project_document(const Project& project);

// Reads a document into a Project kept in `folder`, loading each clip's audio
// from its file through `services`, as an import does (GRID-20, AUD-3), and
// starting its overview on the background worker (AUD-4). Throws
// NewerProjectError for a newer schema version, and ProjectFileError for
// anything else that stops it from being read.
//
// A clip whose file is missing, cannot be read or decoded, or does not hold
// the part the clip plays, opens offline (AUD-50): no audio, a `fault` saying
// which, and every setting and its reference as the document has them, so
// saving the Project writes the same document. This is the same for a
// recovery copy.
[[nodiscard]] Project read_project_document(std::string_view document,
                                            std::filesystem::path folder,
                                            MediaServices services = {});

// A Project read from a document, and the schema version the document had if
// it was older than project_schema_version and so was migrated in memory
// (PRJ-2). Nothing on disk changed: the older document stays as it is until
// the user saves over it, which the app asks about first.
struct OpenedProject {
    Project project;
    std::optional<int> migrated_from;
};

// The schema version of a document older than the one this Evenflow writes
// (PRJ-2), read without reading the rest of it; empty for a current or newer
// document, or one without a whole `schema_version`. Used to learn whether
// the saved document a recovery copy would be saved over is an older one.
[[nodiscard]] std::optional<int> older_schema_version(std::string_view document);

// As read_project_document(), also saying whether the document was migrated.
[[nodiscard]] OpenedProject read_project_document_migrating(std::string_view document,
                                                            std::filesystem::path folder,
                                                            MediaServices services = {});

// New ids in the Project come after that of every state file in `state_folder`
// (PRJ-13). An id can be free again there: that of a device whose adding was undone
// before a save. A new device with it would find a state that is not its own. The
// open_project() functions do so for the Project's own folder.
void skip_ids_with_state(Project& project, const std::filesystem::path& state_folder);

// The ids of the plugin devices of `project`, in track order: an Instrument,
// then the effects, of each track.
[[nodiscard]] std::vector<DeviceId> plugin_devices(const Project& project);

// The name of the file with a plugin's state A or B (DEV-1): `<device id>.bin`, and
// `<device id>-b.bin`.
[[nodiscard]] std::string plugin_state_file_name(DeviceId device, bool in_b);

// The files of the plugins of `project`: for each, that of the state it is in, and that of
// the other.
struct PluginStateFile {
    DeviceId device{};
    bool present = true;
    std::string name;
};
[[nodiscard]] std::vector<PluginStateFile> plugin_state_files(const Project& project);

// Where Save gets a plugin's states (PRJ-13): the plugin's own opaque bytes,
// written to files of plugin_state_file_name() in `state` in the Project folder.
struct PluginStateSource {
    // The state of the plugin of a device as it is now: the engine's
    // plugin_state(). Empty for a device that has none to give (missing, still
    // loading, state refused, no plugin loaded...): its file is then never
    // written or deleted by a save (PLG-50). Called on the thread that saves,
    // for each plugin of the Project; may wait on the Sandbox.
    std::function<std::optional<std::string>(DeviceId)> current;
    // The one of its two states that it is not in, likewise.
    std::function<std::optional<std::string>(DeviceId)> other{};
    // Where to find the file of a device that gave none, to carry it into the
    // folder saved to, in order: the first `<folder>/<device id>.bin` that
    // exists. Empty: the `state` folder of the Project's own folder. A Project
    // opened from its recovery copy names `autosave/state` first (PRJ-22).
    // A file already where it is wanted is left alone, its time too.
    std::vector<std::filesystem::path> folders;
};

// Writes the Project's document into its folder, making the folder and its
// `media/`, `state/` and `autosave/` folders if they are missing (PRJ-1). The
// document is written durably (write_file_durably(): a temporary, flushed,
// then renamed over the old one), so a crash during the save leaves the old
// Project or the new one, never a mixture (PRJ-10). If the folder already
// holds exactly these bytes, nothing is written. `observer` is told of each
// step. Throws std::filesystem::filesystem_error if it cannot be written.
//
// Each plugin of the Project that `states` has state for gets its file under
// `state/`, written durably (and not at all if it holds exactly those bytes),
// before the document, which stays the commit. One that has none keeps the file
// it has, never rewritten, touched or deleted (PLG-50); one found only in
// another of `states.folders` is copied in. The file of a device taken out of
// the Project is left where it is, so undoing the removal finds the state
// again; the ids are never made twice (Project::restore()), so it names no
// other device. The document is the same with or without state (the device id
// names its file), and keeps its schema version.
void save_project(const Project& project, const DurableObserver& observer = {},
                  const PluginStateSource& states = {});

// Save As (PRJ-11): makes `folder`, which must not exist or be empty, a new
// Project folder holding the Project's document and its media. Each media
// file inside the old Project folder is hard-linked into the new one where
// the file system allows, and copied where it does not; files referenced in
// place (absolute paths, PRJ-4) stay where they are. The media reach the disk
// before the document is written, and the document is written last, durably,
// so a crash leaves the old Project as it was and the new folder either
// without a document or complete (PRJ-10). `observer` is told of each step.
// The Project is then kept in `folder`. Throws
// std::filesystem::filesystem_error if `folder` is not empty or anything
// cannot be written; the Project is then unchanged and nothing is left in
// `folder`. The plugins' state goes across as save_project() has it: written
// from `states`, or, for a plugin with none to give, carried over from its
// file in the old folder (or `states.folders`), which stays as it was.
// The files `copied`, and nothing else, are in `folder` already (MediaCopies).
void save_project_as(Project& project, const std::filesystem::path& folder,
                     const DurableObserver& observer = {}, const PluginStateSource& states = {},
                     const std::set<std::filesystem::path>& copied = {});

// Opens the Project in `folder`: reads its document with
// read_project_document(). Throws ProjectFileError (or NewerProjectError) if
// it cannot, including when `folder` holds no document.
[[nodiscard]] Project open_project(const std::filesystem::path& folder,
                                   MediaServices services = {});

// As open_project(), also saying whether the document was migrated (PRJ-2).
[[nodiscard]] OpenedProject open_project_migrating(const std::filesystem::path& folder,
                                                   MediaServices services = {});

namespace json {
class Value;
}

namespace detail {

// A step that takes a parsed document from one schema version to the next.
using Migration = void (*)(json::Value& root);

// Tests only (PRJ-2). Until the first real change of version there is no
// older document to migrate, so this stands in for one: while it lives, the
// reader and writer act as if the current version were `current`, migrating
// through `steps` (the first from version 1). One at a time, on one thread.
class SchemaForTests {
public:
    SchemaForTests(int current, std::vector<Migration> steps);
    ~SchemaForTests();
    SchemaForTests(const SchemaForTests&) = delete;
    SchemaForTests& operator=(const SchemaForTests&) = delete;

    [[nodiscard]] int current() const noexcept { return current_; }
    [[nodiscard]] const std::vector<Migration>& steps() const noexcept { return steps_; }

private:
    int current_;
    std::vector<Migration> steps_;
};

} // namespace detail

} // namespace evenflow::engine
