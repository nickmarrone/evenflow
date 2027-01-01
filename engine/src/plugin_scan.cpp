// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/plugin_scan.hpp>

#include <evenflow/engine/plugin_presets.hpp>

#include "process.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace evenflow::engine {

namespace fs = std::filesystem;

namespace {

bool has_feature(const PluginInfo& plugin, std::string_view feature) noexcept
{
    return std::find(plugin.features.begin(), plugin.features.end(), feature) !=
           plugin.features.end();
}

// ---- Environment ------------------------------------------------------------

std::string environment_text(const char* name)
{
#ifdef _WIN32
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
        return {};
    }
    std::string text(value);
    std::free(value);
    return text;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string{};
#endif
}

#ifdef _WIN32
constexpr char search_path_separator = ';';
#else
constexpr char search_path_separator = ':';
#endif

// ---- Text form --------------------------------------------------------------

// Fields are separated by tabs and records by newlines, so those two and the
// escape character are escaped inside a field.
void append_field(std::string& out, std::string_view field)
{
    for (const char c : field) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\t': out += "\\t"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default: out += c; break;
        }
    }
}

std::optional<std::string> unescape(std::string_view field)
{
    std::string out;
    out.reserve(field.size());
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] != '\\') {
            out += field[i];
            continue;
        }
        if (++i == field.size()) {
            return std::nullopt;
        }
        switch (field[i]) {
        case '\\': out += '\\'; break;
        case 't': out += '\t'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        default: return std::nullopt;
        }
    }
    return out;
}

// A line split into unescaped fields; nothing if an escape is invalid.
std::optional<std::vector<std::string>> split_fields(std::string_view line)
{
    std::vector<std::string> fields;
    std::size_t start = 0;
    for (;;) {
        const std::size_t tab = line.find('\t', start);
        const auto raw = line.substr(start, tab == std::string_view::npos ? tab : tab - start);
        auto field = unescape(raw);
        if (!field) {
            return std::nullopt;
        }
        fields.push_back(std::move(*field));
        if (tab == std::string_view::npos) {
            return fields;
        }
        start = tab + 1;
    }
}

void append_plugin_line(std::string& out, const PluginInfo& plugin)
{
    out += "plugin\t";
    out += plugin_format_word(plugin.format);
    for (const std::string* field :
         {&plugin.id, &plugin.name, &plugin.vendor, &plugin.version, &plugin.description}) {
        out += '\t';
        append_field(out, *field);
    }
    for (const std::string& feature : plugin.features) {
        out += '\t';
        append_field(out, feature);
    }
    out += '\n';
}

void append_preset_line(std::string& out, const PluginPreset& preset)
{
    out += "preset\t";
    out += plugin_format_word(preset.format);
    for (const std::string& field :
         {preset.plugin, preset.name, preset.maker, utf8(preset.file), preset.key}) {
        out += '\t';
        append_field(out, field);
    }
    for (const std::string& feature : preset.features) {
        out += '\t';
        append_field(out, feature);
    }
    out += '\n';
}

std::optional<PluginPreset> preset_from_fields(const std::vector<std::string>& fields)
{
    const auto format = fields.size() >= 7 ? plugin_format_from_word(fields[1]) : std::nullopt;
    if (!format) {
        return std::nullopt;
    }
    return PluginPreset{.format = *format,
                        .plugin = fields[2],
                        .name = fields[3],
                        .maker = fields[4],
                        .features = {fields.begin() + 7, fields.end()},
                        .file = path_from_utf8(fields[5]),
                        .key = fields[6]};
}

// The fields of a "plugin" line, `file` left empty. Lines written before the
// format was recorded (`with_format` false) are all CLAP.
std::optional<PluginInfo> plugin_from_fields(const std::vector<std::string>& fields,
                                             bool with_format = true)
{
    // The word "plugin", the format's word, then five texts.
    const std::size_t first = with_format ? 2 : 1;
    const std::size_t fixed_fields = first + 5;
    if (fields.size() < fixed_fields || fields[0] != "plugin") {
        return std::nullopt;
    }
    PluginInfo plugin;
    if (with_format) {
        const auto format = plugin_format_from_word(fields[1]);
        if (!format) {
            return std::nullopt;
        }
        plugin.format = *format;
    }
    plugin.id = fields[first];
    plugin.name = fields[first + 1];
    plugin.vendor = fields[first + 2];
    plugin.version = fields[first + 3];
    plugin.description = fields[first + 4];
    plugin.features.assign(fields.begin() + static_cast<std::ptrdiff_t>(fixed_fields),
                           fields.end());
    return plugin;
}

template <typename Integer>
bool parse_integer(const std::string& text, Integer& value)
{
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

// Calls `visit(line)` for each line of `text`, which must end with the line
// "end" and a newline and have nothing after it. Returns false if it does not,
// or if `visit` does.
template <typename Visit>
bool for_each_line(std::string_view text, std::span<const std::string_view> headers, Visit&& visit)
{
    std::size_t position = 0;
    bool first = true;
    while (position < text.size()) {
        const std::size_t newline = text.find('\n', position);
        if (newline == std::string_view::npos) {
            return false;  // cut off mid-line
        }
        const auto line = text.substr(position, newline - position);
        position = newline + 1;
        if (first) {
            if (std::find(headers.begin(), headers.end(), line) == headers.end()) {
                return false;
            }
            first = false;
            continue;
        }
        if (line == "end") {
            return position == text.size();
        }
        if (!visit(line)) {
            return false;
        }
    }
    return false;  // no "end"
}

// Version 2 added each plugin's format.
constexpr std::string_view scanner_header = "evenflow-scan 2";
// Version 2 added crash records and keeps times in the file clock's own ticks;
// version 3 added each plugin's format. A version 2 cache is still read, its
// plugins all CLAP.
constexpr std::string_view cache_header = "evenflow-scan-cache 3";
constexpr std::string_view cache_header_without_formats = "evenflow-scan-cache 2";

// The kinds of failure a crash record can hold, as words in the text form.
std::string_view crash_kind_word(ScanFailureKind kind)
{
    return kind == ScanFailureKind::timed_out ? "timed-out" : "crashed";
}

std::optional<ScanFailureKind> crash_kind_from_word(std::string_view word)
{
    if (word == "crashed") {
        return ScanFailureKind::crashed;
    }
    if (word == "timed-out") {
        return ScanFailureKind::timed_out;
    }
    return std::nullopt;
}

// ---- Files ------------------------------------------------------------------

// Whether `path`'s extension is `wanted` (".clap"), ignoring ASCII case.
bool has_extension(const fs::path& path, std::string_view wanted)
{
    const auto extension = path.extension().native();
    if (extension.size() != wanted.size()) {
        return false;
    }
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        const auto c = static_cast<char32_t>(extension[i]);
        const char lowered = c < 128 && c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32)
                                                              : (c < 128 ? static_cast<char>(c) : '\0');
        if (lowered != wanted[i]) {
            return false;
        }
    }
    return true;
}

std::optional<std::string> read_whole_file(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

fs::path unique_result_path(std::error_code& error)
{
    static std::atomic<unsigned> counter{0};
#ifdef _WIN32
    const auto pid = static_cast<unsigned long>(_getpid());
#else
    const auto pid = static_cast<unsigned long>(::getpid());
#endif
    const fs::path folder = fs::temp_directory_path(error);
    if (error) {
        return {};
    }
    return folder / ("evenflow-scan-" + std::to_string(pid) + "-" +
                     std::to_string(counter.fetch_add(1)) + ".txt");
}

ScanFailure failure_of(const fs::path& file, ScanFailureKind kind, std::string detail)
{
    return {file, kind, std::move(detail)};
}

// The paths as enabled folders, each once, in their first places.
std::vector<ScanFolder> enabled_once(std::vector<fs::path> paths)
{
    std::vector<ScanFolder> folders;
    for (fs::path& path : paths) {
        const bool repeated = std::any_of(folders.begin(), folders.end(),
                                          [&](const ScanFolder& f) { return f.path == path; });
        if (!repeated) {
            folders.push_back({std::move(path), true});
        }
    }
    return folders;
}

} // namespace

// ---- Wire format ------------------------------------------------------------

std::string encode_scanner_output(const ScannerOutput& output)
{
    std::string text{scanner_header};
    text += '\n';
    if (output.error) {
        text += "error\t";
        append_field(text, *output.error);
        text += '\n';
    }
    for (const PluginInfo& plugin : output.plugins) {
        append_plugin_line(text, plugin);
    }
    for (const PluginPreset& preset : output.presets) {
        append_preset_line(text, preset);
    }
    text += "end\n";
    return text;
}

std::optional<ScannerOutput> decode_scanner_output(std::string_view text)
{
    ScannerOutput output;
    const std::string_view headers[] = {scanner_header};
    const bool ok = for_each_line(text, headers, [&](std::string_view line) {
        const auto fields = split_fields(line);
        if (!fields) {
            return false;
        }
        if ((*fields)[0] == "error" && fields->size() == 2 && !output.error) {
            output.error = (*fields)[1];
            return true;
        }
        if ((*fields)[0] == "preset") {
            auto preset = preset_from_fields(*fields);
            if (preset) {
                output.presets.push_back(std::move(*preset));
            }
            return preset.has_value();
        }
        auto plugin = plugin_from_fields(*fields);
        if (!plugin) {
            return false;
        }
        output.plugins.push_back(std::move(*plugin));
        return true;
    });
    if (!ok) {
        return std::nullopt;
    }
    return output;
}

// ---- Formats ----------------------------------------------------------------

std::string_view plugin_format_word(PluginFormat format) noexcept
{
    switch (format) {
    case PluginFormat::vst3: return "vst3";
    case PluginFormat::clap: break;
    }
    return "clap";
}

std::optional<PluginFormat> plugin_format_from_word(std::string_view word) noexcept
{
    for (const PluginFormat format : {PluginFormat::clap, PluginFormat::vst3}) {
        if (word == plugin_format_word(format)) {
            return format;
        }
    }
    return std::nullopt;
}

PluginFormat plugin_format_of(const fs::path& file)
{
    return has_extension(file, ".vst3") ? PluginFormat::vst3 : PluginFormat::clap;
}

// ---- Where to look ----------------------------------------------------------

ScanEnvironment scan_environment_from_process()
{
    ScanEnvironment environment;
#ifdef _WIN32
    environment.home = path_from_utf8(environment_text("USERPROFILE"));
#else
    environment.home = path_from_utf8(environment_text("HOME"));
#endif
    environment.local_app_data = path_from_utf8(environment_text("LOCALAPPDATA"));
    environment.common_program_files = path_from_utf8(environment_text("COMMONPROGRAMFILES"));
    environment.clap_path = environment_text("CLAP_PATH");
    return environment;
}

std::vector<ScanFolder> standard_clap_folders(const ScanEnvironment& environment)
{
    std::vector<fs::path> paths;
#if defined(_WIN32)
    if (!environment.common_program_files.empty()) {
        paths.push_back(environment.common_program_files / "CLAP");
    }
    if (!environment.local_app_data.empty()) {
        paths.push_back(environment.local_app_data / "Programs" / "Common" / "CLAP");
    }
#elif defined(__APPLE__)
    paths.push_back("/Library/Audio/Plug-Ins/CLAP");
    if (!environment.home.empty()) {
        paths.push_back(environment.home / "Library" / "Audio" / "Plug-Ins" / "CLAP");
    }
#else
    if (!environment.home.empty()) {
        paths.push_back(environment.home / ".clap");
    }
    paths.push_back("/usr/lib/clap");
#endif

    const std::string_view list = environment.clap_path;
    std::size_t start = 0;
    while (start <= list.size()) {
        const std::size_t end = list.find(search_path_separator, start);
        const auto entry = list.substr(start, end == std::string_view::npos ? end : end - start);
        if (!entry.empty()) {
            paths.push_back(path_from_utf8(entry));
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }

    return enabled_once(std::move(paths));
}

std::vector<ScanFolder> standard_vst3_folders(const ScanEnvironment& environment)
{
    std::vector<fs::path> paths;
#if defined(_WIN32)
    if (!environment.common_program_files.empty()) {
        paths.push_back(environment.common_program_files / "VST3");
    }
    if (!environment.local_app_data.empty()) {
        paths.push_back(environment.local_app_data / "Programs" / "Common" / "VST3");
    }
#elif defined(__APPLE__)
    paths.push_back("/Library/Audio/Plug-Ins/VST3");
    if (!environment.home.empty()) {
        paths.push_back(environment.home / "Library" / "Audio" / "Plug-Ins" / "VST3");
    }
#else
    if (!environment.home.empty()) {
        paths.push_back(environment.home / ".vst3");
    }
    paths.push_back("/usr/lib/vst3");
    paths.push_back("/usr/local/lib/vst3");
#endif
    return enabled_once(std::move(paths));
}

std::vector<ScanFolder> standard_plugin_folders(const ScanEnvironment& environment)
{
    std::vector<fs::path> paths;
    for (const auto& folders : {standard_clap_folders(environment), standard_vst3_folders(environment)}) {
        for (const ScanFolder& folder : folders) {
            paths.push_back(folder.path);
        }
    }
    return enabled_once(std::move(paths));
}

bool is_instrument(const PluginInfo& plugin) noexcept
{
    // CLAP's feature names (clap/plugin-features.h); VST3's subcategories
    // (ivstaudioprocessor.h), such as "Instrument|Synth", split at the bars.
    return has_feature(plugin, plugin.format == PluginFormat::vst3 ? "Instrument" : "instrument");
}

bool is_audio_effect(const PluginInfo& plugin) noexcept
{
    return has_feature(plugin, plugin.format == PluginFormat::vst3 ? "Fx" : "audio-effect") &&
           !is_instrument(plugin);
}

fs::path clap_module_path(const fs::path& file)
{
#ifdef __APPLE__
    std::error_code error;
    if (fs::is_directory(file, error)) {
        return file / "Contents" / "MacOS" / file.stem();
    }
#endif
    return file;
}

std::vector<fs::path> find_plugin_files(std::span<const ScanFolder> folders)
{
    constexpr int deepest = 8;  // also ends a symbolic link loop
    std::set<fs::path> seen;
    std::vector<fs::path> files;
    for (const ScanFolder& folder : folders) {
        std::error_code error;
        if (!folder.enabled || !fs::is_directory(folder.path, error)) {
            continue;
        }
        fs::recursive_directory_iterator it(
            folder.path,
            fs::directory_options::follow_directory_symlink |
                fs::directory_options::skip_permission_denied,
            error);
        for (; !error && it != fs::recursive_directory_iterator{}; it.increment(error)) {
            const fs::path& path = it->path();
            std::error_code status_error;
            const bool is_directory = it->is_directory(status_error);
            const bool vst3 = has_extension(path, ".vst3");
            if (!vst3 && !has_extension(path, ".clap")) {
                if (is_directory && it.depth() >= deepest) {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if (is_directory) {
                it.disable_recursion_pending();  // a bundle, not a folder to look in
            }
            // A VST3 plugin is a bundle; on Windows an older one may be a
            // single file. A CLAP plugin is a file, or a bundle on macOS.
#ifdef _WIN32
            constexpr bool vst3_files = true;
#else
            constexpr bool vst3_files = false;
#endif
#ifdef __APPLE__
            constexpr bool clap_bundles = true;
#else
            constexpr bool clap_bundles = false;
#endif
            const bool as_bundle = vst3 || clap_bundles;
            const bool as_file = !vst3 || vst3_files;
            const bool is_plugin =
                is_directory ? as_bundle : as_file && it->is_regular_file(status_error);
            if (!is_plugin) {
                continue;
            }
            std::error_code canonical_error;
            fs::path identity = fs::weakly_canonical(path, canonical_error);
            if (canonical_error) {
                identity = path;
            }
            if (seen.insert(std::move(identity)).second) {
                files.push_back(path);
            }
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

// ---- Asking one file --------------------------------------------------------

namespace {

// What a scanner's process tells of the file: its plugins, or its presets.
struct Answer {
    ScannerOutput output;
    std::optional<ScanFailure> failure;
};
Answer ask_scanner(const fs::path& file, const ScanOptions& options, bool presets)
{
    const auto fail = [&](ScanFailureKind kind, std::string detail) {
        return Answer{.output = {}, .failure = failure_of(file, kind, std::move(detail))};
    };

    std::error_code error;
    const fs::path result_path = unique_result_path(error);
    if (error) {
        return fail(ScanFailureKind::scanner_unavailable,
                    "no temporary folder: " + error.message());
    }

    std::vector<fs::path> arguments{file, result_path, std::to_string(ipc::current_process_id())};
    if (presets) {
        arguments.emplace_back(scanner_presets_word);
    }
    const detail::ProcessOutcome outcome =
        detail::run_process(options.scanner, arguments, options.timeout, options.cancel);
    const std::optional<std::string> text = read_whole_file(result_path);
    fs::remove(result_path, error);

    using State = detail::ProcessOutcome::State;
    switch (outcome.state) {
    case State::not_started:
        return fail(ScanFailureKind::scanner_unavailable, outcome.detail);
    case State::timed_out:
        return fail(ScanFailureKind::timed_out,
                    "did not finish scanning in " + std::to_string(options.timeout.count()) + " ms");
    case State::cancelled:
        return fail(ScanFailureKind::cancelled, "the scan was cancelled");
    case State::killed:
        return fail(ScanFailureKind::crashed, "the scan " + outcome.detail);
    case State::exited:
        break;
    }

    if (outcome.exit_code != scanner_exit_ok && outcome.exit_code != scanner_exit_load_failed) {
        return fail(ScanFailureKind::crashed,
                    "the scan exited with code " + std::to_string(outcome.exit_code));
    }
    std::optional<ScannerOutput> output =
        text ? decode_scanner_output(*text) : std::nullopt;
    if (!output) {
        return fail(ScanFailureKind::bad_output, "the scan gave no readable answer");
    }
    if (outcome.exit_code == scanner_exit_load_failed || output->error) {
        return fail(ScanFailureKind::load_failed,
                    output->error ? *output->error : "cannot be loaded as a plugin");
    }

    return {.output = std::move(*output), .failure = std::nullopt};
}

} // namespace

FileScan scan_plugin_file(const fs::path& file, const ScanOptions& options)
{
    Answer answer = ask_scanner(file, options, false);
    for (PluginInfo& plugin : answer.output.plugins) {
        plugin.file = file;
    }
    return {.plugins = std::move(answer.output.plugins), .failure = std::move(answer.failure)};
}

PresetScan ask_for_presets(const fs::path& file, const ScanOptions& options)
{
    Answer answer = ask_scanner(file, options, true);
    return {.presets = std::move(answer.output.presets), .failure = std::move(answer.failure)};
}

// ---- The cache --------------------------------------------------------------

namespace {

std::int64_t ticks_of(fs::file_time_type time)
{
    // The clock's own count: nanoseconds on Linux and macOS (as a 128-bit
    // number with libc++), 100 ns since 1601 on Windows, which would overflow
    // a 64-bit count of nanoseconds. Either fits in 64 bits as it is.
    return static_cast<std::int64_t>(time.time_since_epoch().count());
}

// A folder's stamp: the latest time of it and everything in it, and the total
// size of the files in it. Links inside are not followed.
std::optional<FileStamp> folder_stamp(const fs::path& folder)
{
    std::error_code error;
    FileStamp stamp;
    stamp.modified = ticks_of(fs::last_write_time(folder, error));
    if (error) {
        return std::nullopt;
    }
    fs::recursive_directory_iterator it(folder, error);
    for (; !error && it != fs::recursive_directory_iterator{}; it.increment(error)) {
        const fs::directory_entry& entry = *it;
        std::error_code entry_error;
        const fs::file_status status = entry.symlink_status(entry_error);
        if (entry_error) {
            return std::nullopt;
        }
        if (fs::is_symlink(status)) {
            continue;  // what it points at is stamped where it is, if inside
        }
        // Asked of the file itself, not of the entry: on Windows the entry
        // holds what the folder listing said, which can lag behind a file
        // that was only just written, and the stamp would then change on
        // the next scan with nothing changed.
        const auto modified = fs::last_write_time(entry.path(), entry_error);
        if (entry_error) {
            return std::nullopt;
        }
        stamp.modified = std::max(stamp.modified, ticks_of(modified));
        if (fs::is_regular_file(status)) {
            const std::uintmax_t size = fs::file_size(entry.path(), entry_error);
            if (entry_error) {
                return std::nullopt;
            }
            stamp.size += size;
        }
    }
    if (error) {
        return std::nullopt;
    }
    return stamp;
}

} // namespace

std::optional<FileStamp> stamp_of(const fs::path& file)
{
    std::error_code error;
    if (fs::is_directory(file, error)) {
        return folder_stamp(file);
    }
    std::error_code time_error;
    std::error_code size_error;
    const auto modified = fs::last_write_time(file, time_error);
    const auto size = fs::file_size(file, size_error);
    if (time_error || size_error) {
        return std::nullopt;
    }
    return FileStamp{ticks_of(modified), size};
}

const ScanCache::Entry* ScanCache::find(const fs::path& file) const
{
    const auto found = entries_.find(file);
    return found == entries_.end() ? nullptr : &found->second;
}

void ScanCache::store(const fs::path& file, Entry entry)
{
    entries_[file] = std::move(entry);
}

void ScanCache::erase(const fs::path& file)
{
    entries_.erase(file);
}

void ScanCache::drop_missing()
{
    for (auto it = entries_.begin(); it != entries_.end();) {
        std::error_code error;
        // Only a file known to be absent goes; one that cannot be checked stays.
        const bool gone = !fs::exists(it->first, error) && !error;
        it = gone ? entries_.erase(it) : std::next(it);
    }
    for (auto it = crashes_.begin(); it != crashes_.end();) {
        std::error_code error;
        const bool gone = !fs::exists(it->first, error) && !error;
        it = gone ? crashes_.erase(it) : std::next(it);
    }
}

void ScanCache::record_crash(const fs::path& file, const FileStamp& stamp, ScanFailureKind kind,
                             std::string detail)
{
    Crashes& crashes = crashes_[file];
    if (crashes.count == 0 || crashes.stamp != stamp) {
        crashes = Crashes{stamp, 0, kind, {}};
    }
    if (crashes.count < scan_crashes_to_disable) {
        ++crashes.count;
    }
    crashes.kind = kind;
    crashes.detail = std::move(detail);
}

void ScanCache::forget_crashes(const fs::path& file)
{
    crashes_.erase(file);
}

bool ScanCache::is_disabled(const fs::path& file) const
{
    const auto found = crashes_.find(file);
    return found != crashes_.end() && found->second.count >= scan_crashes_to_disable;
}

bool ScanCache::is_disabled(const fs::path& file, const FileStamp& stamp) const
{
    return is_disabled(file) && crashes_.at(file).stamp == stamp;
}

std::optional<ScanFailure> ScanCache::why_disabled(const fs::path& file) const
{
    if (!is_disabled(file)) {
        return std::nullopt;
    }
    const Crashes& crashes = crashes_.at(file);
    return failure_of(file, crashes.kind, crashes.detail);
}

std::vector<ScanFailure> ScanCache::disabled() const
{
    std::vector<ScanFailure> files;
    for (const auto& [file, crashes] : crashes_) {
        if (crashes.count >= scan_crashes_to_disable) {
            files.push_back(failure_of(file, crashes.kind, crashes.detail));
        }
    }
    return files;
}

std::string ScanCache::to_text() const
{
    std::string text{cache_header};
    text += '\n';
    for (const auto& [file, entry] : entries_) {
        text += "file\t";
        append_field(text, utf8(file));
        text += '\t' + std::to_string(entry.stamp.modified);
        text += '\t' + std::to_string(entry.stamp.size) + '\n';
        for (const PluginInfo& plugin : entry.plugins) {
            append_plugin_line(text, plugin);
        }
    }
    for (const auto& [file, crashes] : crashes_) {
        text += "crashed\t";
        append_field(text, utf8(file));
        text += '\t' + std::to_string(crashes.stamp.modified);
        text += '\t' + std::to_string(crashes.stamp.size);
        text += '\t' + std::to_string(crashes.count);
        text += '\t';
        text += crash_kind_word(crashes.kind);
        text += '\t';
        append_field(text, crashes.detail);
        text += '\n';
    }
    text += "end\n";
    return text;
}

ScanCache ScanCache::from_text(std::string_view text)
{
    ScanCache cache;
    fs::path current;
    bool have_file = false;
    const bool with_formats = text.starts_with(cache_header);
    const std::string_view headers[] = {cache_header, cache_header_without_formats};
    const bool ok = for_each_line(text, headers, [&](std::string_view line) {
        const auto fields = split_fields(line);
        if (!fields) {
            return false;
        }
        if ((*fields)[0] == "file") {
            Entry entry;
            if (fields->size() != 4 || !parse_integer((*fields)[2], entry.stamp.modified) ||
                !parse_integer((*fields)[3], entry.stamp.size)) {
                return false;
            }
            current = path_from_utf8((*fields)[1]);
            have_file = true;
            cache.entries_[current] = std::move(entry);
            return true;
        }
        if ((*fields)[0] == "crashed") {
            have_file = false;  // plugin lines belong to a "file" line only
            Crashes crashes;
            const auto kind = fields->size() == 7 ? crash_kind_from_word((*fields)[5]) : std::nullopt;
            if (!kind || !parse_integer((*fields)[2], crashes.stamp.modified) ||
                !parse_integer((*fields)[3], crashes.stamp.size) ||
                !parse_integer((*fields)[4], crashes.count) || crashes.count == 0) {
                return false;
            }
            crashes.kind = *kind;
            crashes.detail = (*fields)[6];
            cache.crashes_[path_from_utf8((*fields)[1])] = std::move(crashes);
            return true;
        }
        auto plugin = plugin_from_fields(*fields, with_formats);
        if (!plugin || !have_file) {
            return false;
        }
        plugin->file = current;
        cache.entries_[current].plugins.push_back(std::move(*plugin));
        return true;
    });
    return ok ? cache : ScanCache{};
}

// ---- Scanning folders -------------------------------------------------------

ScanReport scan_plugins(std::span<const ScanFolder> folders, ScanCache& cache,
                             const ScanOptions& options)
{
    ScanReport report;
    const std::vector<fs::path> files = find_plugin_files(folders);
    report.files_found = files.size();
    cache.drop_missing();

    const auto cancelled = [&] { return options.cancel != nullptr && options.cancel->load(); };
    for (const fs::path& file : files) {
        if (cancelled()) {
            report.cancelled = true;
            break;
        }
        const std::optional<FileStamp> stamp = stamp_of(file);
        if (!stamp) {
            report.failures.push_back(
                failure_of(file, ScanFailureKind::load_failed, "the file cannot be read"));
            continue;
        }
        if (const ScanCache::Entry* cached = cache.find(file); cached && cached->stamp == *stamp) {
            ++report.files_cached;
            report.plugins.insert(report.plugins.end(), cached->plugins.begin(),
                                  cached->plugins.end());
            continue;
        }
        if (cache.is_disabled(file)) {
            if (cache.is_disabled(file, *stamp)) {
                report.disabled.push_back(*cache.why_disabled(file));
                continue;
            }
            cache.forget_crashes(file);  // a new version, which gets its own chances
        }

        ++report.files_scanned;
        FileScan scan = scan_plugin_file(file, options);
        if (scan.failure && scan.failure->kind == ScanFailureKind::cancelled) {
            report.cancelled = true;  // not the file's fault: nothing is recorded
            break;
        }
        if (scan.failure) {
            cache.erase(file);  // what was known of an older version no longer holds
            const ScanFailureKind kind = scan.failure->kind;
            if (kind == ScanFailureKind::crashed || kind == ScanFailureKind::timed_out) {
                cache.record_crash(file, *stamp, kind, scan.failure->detail);
                if (cache.is_disabled(file)) {
                    report.disabled.push_back(*cache.why_disabled(file));
                }
            }
            report.failures.push_back(std::move(*scan.failure));
            continue;
        }
        cache.forget_crashes(file);
        report.plugins.insert(report.plugins.end(), scan.plugins.begin(), scan.plugins.end());
        cache.store(file, {*stamp, std::move(scan.plugins)});
    }
    return report;
}

} // namespace evenflow::engine
