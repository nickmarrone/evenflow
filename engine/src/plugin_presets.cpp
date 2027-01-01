// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/plugin_presets.hpp>

#include "plugin_state.hpp"

#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/sandbox.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace evenflow::engine {
namespace {

namespace fs = std::filesystem;
using namespace std::string_view_literals;

// A .vstpreset is "VST3", a version of 4 bytes, the class of its plugin as 32 hex digits, and 8
// bytes that say where its list of chunks is. That is "List", their count in 4 bytes, and for
// each its name in 4, its place in 8 and its length in 8. Numbers begin with their lowest byte.
constexpr std::size_t head_bytes = 48;
constexpr std::uint32_t most_chunks = 1'000;

std::uint64_t number(const char* bytes, std::size_t count)
{
    std::uint64_t value = 0;
    for (std::size_t n = count; n > 0; --n) {
        value = value << 8 | static_cast<unsigned char>(bytes[n - 1]);
    }
    return value;
}

template <std::size_t Count>
bool read(std::ifstream& in, std::array<char, Count>& into)
{
    return static_cast<bool>(in.read(into.data(), static_cast<std::streamsize>(Count)));
}

// The class of the plugin it is for, and where the list is.
struct Head {
    std::string plugin;
    std::uint64_t list = 0;
};
std::optional<Head> read_head(std::ifstream& in)
{
    std::array<char, head_bytes> bytes{};
    if (!read(in, bytes) || std::string_view(bytes.data(), 4) != "VST3") {
        return std::nullopt;
    }
    Head head{.plugin = std::string(&bytes[8], 32), .list = number(&bytes[40], 8)};
    for (char& digit : head.plugin) {
        if (std::isxdigit(static_cast<unsigned char>(digit)) == 0) {
            return std::nullopt;
        }
        digit = static_cast<char>(std::toupper(static_cast<unsigned char>(digit)));
    }
    return head;
}

std::string read_component_state(const fs::path& file)
{
    const auto fail = [&file](const std::string& why) {
        throw std::runtime_error("The preset \"" + utf8(file.stem()) + "\" " + why);
    };
    std::error_code error;
    const std::uint64_t size = fs::file_size(file, error);
    std::ifstream in(file, std::ios::binary);
    if (error || !in) {
        fail("cannot be read.");
    }
    const auto head = read_head(in);
    std::array<char, 8> list{};
    if (!head || head->list > size || !in.seekg(static_cast<std::streamoff>(head->list))
        || !read(in, list) || std::string_view(list.data(), 4) != "List") {
        fail("is damaged.");
    }
    const std::uint64_t count = number(&list[4], 4);
    for (std::uint64_t n = 0; n < std::min<std::uint64_t>(count, most_chunks); ++n) {
        std::array<char, 20> chunk{};
        if (!read(in, chunk)) {
            break;
        }
        if (std::string_view(chunk.data(), 4) != "Comp") {
            continue;
        }
        const std::uint64_t at = number(&chunk[4], 8);
        const std::uint64_t length = number(&chunk[12], 8);
        if (at > size || length > size - at) {
            break;
        }
        if (length > Sandbox::max_state_bytes) {
            fail("is too large.");
        }
        std::string bytes(static_cast<std::size_t>(length), '\0');
        if (!in.seekg(static_cast<std::streamoff>(at))
            || !in.read(bytes.data(), static_cast<std::streamsize>(length))) {
            break;
        }
        return bytes;
    }
    fail("is damaged.");
    return {};
}

constexpr std::string_view place_head = "evenflow clap preset 1\0"sv;

} // namespace

std::vector<fs::path> standard_vst3_preset_folders(const ScanEnvironment& environment)
{
    std::vector<fs::path> folders;
#if defined(_WIN32)
    if (!environment.home.empty()) {
        folders.push_back(environment.home / "Documents" / "VST3 Presets");
        folders.push_back(environment.home / "AppData" / "Roaming" / "VST3 Presets");
    }
    folders.emplace_back("C:\\ProgramData\\VST3 Presets");
#elif defined(__APPLE__)
    if (!environment.home.empty()) {
        folders.push_back(environment.home / "Library/Audio/Presets");
    }
    folders.emplace_back("/Library/Audio/Presets");
#else
    if (!environment.home.empty()) {
        folders.push_back(environment.home / ".vst3/presets");
    }
    folders.emplace_back("/usr/share/vst3/presets");
    folders.emplace_back("/usr/local/share/vst3/presets");
#endif
    return folders;
}

std::vector<PluginPreset> find_vst3_presets(std::span<const fs::path> folders,
                                            const std::atomic<bool>* cancel)
{
    std::vector<PluginPreset> presets;
    std::set<fs::path> read_already;
    std::vector<fs::path> pending(folders.rbegin(), folders.rend());
    std::error_code error;
    while (!pending.empty() && (cancel == nullptr || !*cancel)) {
        const fs::path at = std::move(pending.back());
        pending.pop_back();
        fs::path real = fs::canonical(at, error);
        if (error || !read_already.insert(std::move(real)).second) {
            continue;
        }
        for (fs::directory_iterator entry(at, fs::directory_options::skip_permission_denied, error);
             !error && entry != fs::directory_iterator(); entry.increment(error)) {
            std::error_code none;
            if (entry->is_directory(none)) {
                pending.push_back(entry->path());
                continue;
            }
            std::string ending = utf8(entry->path().extension());
            std::ranges::transform(ending, ending.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            if (ending != ".vstpreset" || !entry->is_regular_file(none)) {
                continue;
            }
            std::ifstream in(entry->path(), std::ios::binary);
            if (auto head = read_head(in)) {
                presets.push_back({.format = PluginFormat::vst3,
                                   .plugin = std::move(head->plugin),
                                   .name = utf8(entry->path().stem()),
                                   .file = entry->path()});
            }
        }
    }
    std::ranges::sort(presets, {}, &PluginPreset::file);
    return presets;
}

std::string state_for(const PluginPreset& preset)
{
    if (preset.format == PluginFormat::vst3) {
        return write_plugin_state({.bytes = read_component_state(preset.file)});
    }
    std::string bytes(place_head);
    bytes += preset.file.empty() ? "plugin" : "file";
    bytes += '\0';
    bytes += utf8(preset.file);
    bytes += '\0';
    bytes += preset.key;
    return write_plugin_state({.bytes = std::move(bytes)});
}

std::optional<ClapPresetPlace> clap_preset_place(std::string_view state)
{
    if (!state.starts_with(place_head)) {
        return std::nullopt;
    }
    state.remove_prefix(place_head.size());
    const std::size_t kind = state.find('\0');
    const std::size_t file = kind == std::string_view::npos ? kind : state.find('\0', kind + 1);
    if (file == std::string_view::npos) {
        return std::nullopt;
    }
    return ClapPresetPlace{.in_plugin = state.substr(0, kind) == "plugin",
                           .file = std::string(state.substr(kind + 1, file - kind - 1)),
                           .key = std::string(state.substr(file + 1))};
}

} // namespace evenflow::engine
