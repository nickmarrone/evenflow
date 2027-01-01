// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Finding Plugins (PLG-1) and remembering what was found (PLG-3).
//
// A scan looks through folders for plugin files and asks a separate process
// about each one, so a plugin that crashes or hangs while it is scanned fails
// alone (PLG-2). What a file held is cached against its modification time, so
// a file that has not changed is not scanned again. A file that crashes or
// hangs the scan twice is disabled, and skipped, until it changes or the user
// re-enables it (PLG-2).
//
// CLAP plugins are files (bundles on macOS) named `*.clap`; VST3 plugins are
// bundles named `*.vst3`. Both are looked for in every folder.

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine {

enum class PluginFormat
{
    clap,
    vst3,
};

// The word a format is stored as ("clap", "vst3"), and back. A plugin's format
// is part of its identity: the CLAP and VST3 builds of a plugin are two plugins.
[[nodiscard]] std::string_view plugin_format_word(PluginFormat format) noexcept;
[[nodiscard]] std::optional<PluginFormat> plugin_format_from_word(std::string_view word) noexcept;

// One Plugin a file offers. A file can offer several.
struct PluginInfo
{
    PluginFormat format = PluginFormat::clap;
    std::filesystem::path file;  // the file or bundle it came from
    std::string id;              // stable, unique per plugin and format (CLAP: reverse-domain;
                                 // VST3: the class id, 32 hex digits)
    std::string name;
    std::string vendor;
    std::string version;
    std::string description;
    std::vector<std::string> features;  // the format's feature tags, e.g. "instrument" (CLAP)
                                        // or the subcategories, e.g. "Fx" (VST3)

    friend bool operator==(const PluginInfo&, const PluginInfo&) = default;
};

// A preset that a plugin keeps itself, in a place its format defines (BRW-9).
struct PluginPreset
{
    PluginFormat format = PluginFormat::clap;
    std::string plugin{};               // the PluginInfo::id it is for
    std::string name;
    std::string maker{};                // empty where it is not told
    std::vector<std::string> features{};// what it is like, in the plugin's words
    std::filesystem::path file{};       // empty if it is within the plugin
    std::string key{};                  // which one of the file's or the plugin's (CLAP)

    friend bool operator==(const PluginPreset&, const PluginPreset&) = default;
};

// Whether `plugin` is an instrument: the format's feature tags say so (for
// CLAP, "instrument"; for VST3, the subcategory "Instrument"). It goes only
// in a MIDI Track's Instrument position (PLG-4).
[[nodiscard]] bool is_instrument(const PluginInfo& plugin) noexcept;

// Whether `plugin` is an audio effect: the format's feature tags say so (for
// CLAP, "audio-effect"; for VST3, the subcategory "Fx") and do not make it an
// Instrument, which goes only in a MIDI Track's Instrument position (PLG-4).
[[nodiscard]] bool is_audio_effect(const PluginInfo& plugin) noexcept;

// ---- Where to look ----------------------------------------------------------

struct ScanFolder
{
    std::filesystem::path path;
    bool enabled = true;  // a folder can be switched off without being forgotten

    friend bool operator==(const ScanFolder&, const ScanFolder&) = default;
};

// What the standard folders are built from. Taken from the process by
// scan_environment_from_process(); tests build their own.
struct ScanEnvironment
{
    std::filesystem::path home;                  // the user's home folder
    std::filesystem::path local_app_data;        // Windows: %LOCALAPPDATA%
    std::filesystem::path common_program_files;  // Windows: %COMMONPROGRAMFILES%
    std::string clap_path;                       // CLAP_PATH: folders separated by ':' (';' on Windows)
};

ScanEnvironment scan_environment_from_process();

// The folders CLAP plugins are looked for in by default, each enabled: the
// platform's standard folders (on Linux `~/.clap` and `/usr/lib/clap`), then
// the folders in CLAP_PATH. A user's own folders are appended by the caller.
std::vector<ScanFolder> standard_clap_folders(const ScanEnvironment& environment);

// The folders VST3 plugins are looked for in by default, each enabled: on
// Linux `~/.vst3`, `/usr/lib/vst3` and `/usr/local/lib/vst3`; on Windows
// `%COMMONPROGRAMFILES%\VST3` and `%LOCALAPPDATA%\Programs\Common\VST3`; on
// macOS `/Library/Audio/Plug-Ins/VST3` and `~/Library/Audio/Plug-Ins/VST3`.
std::vector<ScanFolder> standard_vst3_folders(const ScanEnvironment& environment);

// The CLAP folders, then the VST3 ones, each once. Every format's plugins
// are looked for in every folder.
std::vector<ScanFolder> standard_plugin_folders(const ScanEnvironment& environment);

// Every plugin in the enabled folders, searched recursively and without
// repeats, in a stable order. A folder that does not exist is skipped.
// Plugins are files named `*.clap` (on macOS, bundles named `*.clap`) and
// bundles named `*.vst3` (on Windows, also single files so named). Nothing
// inside a bundle is looked at.
std::vector<std::filesystem::path> find_plugin_files(std::span<const ScanFolder> folders);

// The format of a plugin file found by find_plugin_files(), from its name.
PluginFormat plugin_format_of(const std::filesystem::path& file);

// The file inside a CLAP plugin that is loaded: the file itself, or on macOS
// the executable inside the bundle.
std::filesystem::path clap_module_path(const std::filesystem::path& file);

// ---- Asking one file --------------------------------------------------------

enum class ScanFailureKind
{
    scanner_unavailable,  // the scanner process could not be started
    load_failed,          // the file is not a loadable plugin of its format
    crashed,              // the scanner process died or exited abnormally
    timed_out,            // the scanner process did not finish in time and was killed
    bad_output,           // the scanner finished but its answer could not be read
    cancelled,            // the caller asked to stop; says nothing about the file
};

struct ScanFailure
{
    std::filesystem::path file;
    ScanFailureKind kind = ScanFailureKind::crashed;
    std::string detail;  // human-readable; for the log and the plugin list
};

struct ScanOptions
{
    // The scanner executable, `evenflow-plugin-scanner`, built next to the app.
    std::filesystem::path scanner;
    // A scan that takes longer is killed and reported as timed out.
    std::chrono::milliseconds timeout{30'000};
    // Set to true from any thread to end the scan: a scanner process that is
    // running is killed at once, and scan_plugins() returns without
    // scanning the files left. A scan stopped so is no fault of the plugin's:
    // it is never counted as a crash (PLG-2). Must outlive the scan.
    const std::atomic<bool>* cancel = nullptr;
};

struct FileScan
{
    std::vector<PluginInfo> plugins;    // empty when `failure` is set
    std::optional<ScanFailure> failure;
};

// Scans one file in a new process. Never throws and never crashes the caller,
// whatever the plugin does.
FileScan scan_plugin_file(const std::filesystem::path& file, const ScanOptions& options);

// ---- The cache --------------------------------------------------------------

// What identifies a version of a file: when it was last written and how big it is.
struct FileStamp
{
    // In the file clock's own ticks since its epoch, which differ by platform
    // (on Windows, 100 ns since 1601): only ever compared, never converted.
    std::int64_t modified = 0;
    std::uint64_t size = 0;

    friend bool operator==(const FileStamp&, const FileStamp&) = default;
};

// The stamp of a plugin file, or nothing if it cannot be read. A plugin that
// is a folder (a macOS bundle) is stamped as a whole: the latest time of the
// folder and of everything in it, and the total size of its files. So
// replacing any part of it, or touching the bundle, makes a new version.
std::optional<FileStamp> stamp_of(const std::filesystem::path& file);

// A plugin file is disabled once scanning it has crashed this many times, all
// with the same version of the file (PLG-2). A scan that hangs counts too.
inline constexpr std::uint32_t scan_crashes_to_disable = 2;

// What earlier scans found, per file, and which files crashed their scans.
// Kept in the user's settings: to_text() and from_text() are the whole of how
// it is stored.
class ScanCache
{
public:
    struct Entry
    {
        FileStamp stamp;
        std::vector<PluginInfo> plugins;
    };

    const Entry* find(const std::filesystem::path& file) const;
    void store(const std::filesystem::path& file, Entry entry);
    void erase(const std::filesystem::path& file);
    // Forgets entries and crash records for files that no longer exist.
    void drop_missing();
    // A clean rescan starts from here (PLG-3): everything is forgotten, crash
    // records included, so every file is scanned again.
    void clear()
    {
        entries_.clear();
        crashes_.clear();
    }

    // Files with plugins cached; crash records are not counted.
    std::size_t size() const { return entries_.size(); }
    bool empty() const { return entries_.empty() && crashes_.empty(); }

    // ---- Scans that crashed (PLG-2) ----

    // Notes that scanning `file` at `stamp` crashed or hung (`kind` and
    // `detail` say how). Crashes of another version are forgotten first.
    void record_crash(const std::filesystem::path& file, const FileStamp& stamp,
                      ScanFailureKind kind, std::string detail);
    // Forgets the crashes of `file`, as when a scan of it succeeds.
    void forget_crashes(const std::filesystem::path& file);
    // The user re-enables a disabled file: it is scanned next time, and is
    // disabled again only if it crashes the scan twice more.
    void enable(const std::filesystem::path& file) { forget_crashes(file); }
    // Whether `file` is disabled.
    bool is_disabled(const std::filesystem::path& file) const;
    // Whether `file` is disabled and still at `stamp`: a disabled file that
    // has changed since is scanned again.
    bool is_disabled(const std::filesystem::path& file, const FileStamp& stamp) const;
    // Why `file` is disabled (the last crash counted), or nothing if it is not.
    std::optional<ScanFailure> why_disabled(const std::filesystem::path& file) const;
    // The disabled files, in path order, each with the last crash counted.
    std::vector<ScanFailure> disabled() const;

    std::string to_text() const;
    // Text that cannot be read (damaged, or from another version) gives an
    // empty cache, which only costs a rescan.
    static ScanCache from_text(std::string_view text);

private:
    struct Crashes
    {
        FileStamp stamp;          // the version whose scans crashed
        std::uint32_t count = 0;  // how many did
        ScanFailureKind kind = ScanFailureKind::crashed;  // the latest crash
        std::string detail;
    };

    std::map<std::filesystem::path, Entry> entries_;
    std::map<std::filesystem::path, Crashes> crashes_;
};

// ---- Scanning folders -------------------------------------------------------

struct ScanReport
{
    std::vector<PluginInfo> plugins;    // everything found, new and cached
    std::vector<ScanFailure> failures;  // files that could not be scanned this time
    // Files found that are disabled once this scan is done (PLG-2), each with
    // the last crash counted: those skipped, and any this scan's crash
    // disabled (also in `failures`). The user can re-enable them.
    std::vector<ScanFailure> disabled;
    std::size_t files_found = 0;
    std::size_t files_scanned = 0;  // files a scanner process was started for
    std::size_t files_cached = 0;   // files answered from the cache
    // The scan was cancelled (ScanOptions::cancel): the plugins are those of
    // the files done by then, and the rest were left alone.
    bool cancelled = false;
};

// Finds the CLAP and VST3 plugins in `folders`. A file whose stamp matches the cache is
// answered from it, and a disabled file that has not changed is skipped; any
// other file is scanned in its own process and the cache updated. A file that
// fails is reported and left out of the cache, so it is tried again next
// time, unless it crashed or hung: the second such scan of the same version
// disables it (PLG-2).
ScanReport scan_plugins(std::span<const ScanFolder> folders, ScanCache& cache,
                             const ScanOptions& options);

// ---- The scanner's wire format ---------------------------------------------

// What the scanner process writes for its parent, and what the cache is made
// of. Exposed so the scanner executable and the library share one codec.
struct ScannerOutput
{
    std::vector<PluginInfo> plugins;
    std::optional<std::string> error;  // set when the file could not be loaded
    std::vector<PluginPreset> presets{};  // when it was asked for them
};

std::string encode_scanner_output(const ScannerOutput& output);
// Nothing for text that is not complete, such as output cut off by a crash.
std::optional<ScannerOutput> decode_scanner_output(std::string_view text);

// What the scanner's fourth argument is when it is to tell the presets, not the plugins.
inline constexpr std::string_view scanner_presets_word = "presets";

// Exit codes of the scanner executable. Any other nonzero code, or death by a
// signal, counts as a crash.
inline constexpr int scanner_exit_ok = 0;
inline constexpr int scanner_exit_usage = 2;
inline constexpr int scanner_exit_load_failed = 20;

} // namespace evenflow::engine
