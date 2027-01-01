// SPDX-License-Identifier: AGPL-3.0-or-later

// The scanner process (PLG-1, PLG-2): asks one plugin file, CLAP or VST3, what
// plugins it offers and writes the answer for its parent.
//
//     evenflow-plugin-scanner <plugin file> <result file> <parent process id>
//
// It loads the file and reads the plugin factory's descriptions (for VST3,
// its audio processor classes); it never creates a plugin. Whatever the plugin does while loading, it does here, so a
// crash or hang costs the parent only this process, and a hang ends with the parent. Exit codes are in
// <evenflow/engine/plugin_scan.hpp>.

#include <evenflow/engine/ipc.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/plugin_scan.hpp>

#include <clap/clap.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <public.sdk/source/vst/hosting/module.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <crtdbg.h>
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/resource.h>
#endif
#ifdef __linux__
#include <sys/prctl.h>
#endif

namespace fs = std::filesystem;
using namespace evenflow::engine;

namespace {

std::string text_of(const char* text)
{
    return text != nullptr ? std::string(text) : std::string{};
}

void write_result(const fs::path& result_file, const ScannerOutput& output)
{
    std::ofstream out(result_file, std::ios::binary | std::ios::trunc);
    out << encode_scanner_output(output);
}

// ---- The presets of a CLAP file (BRW-9) -----------------------------------------------------

// Enough for any library, and an end for a plugin that never stops telling.
constexpr std::size_t most_presets = 200'000;

// Takes in what a provider declares and then what it tells of each place.
struct PresetReader {
    struct Place {
        std::uint32_t kind = CLAP_PRESET_DISCOVERY_LOCATION_FILE;
        std::string location;
    };
    std::vector<Place> places;
    std::vector<std::string> endings; // without the dot; one that is empty stands for any file
    std::string only_plugin;          // of a file that has a single one
    std::vector<PluginPreset> found;

    // While a place is read:
    fs::path file;
    std::optional<PluginPreset> open;
    bool other_format = false; // the open one is for plugins of another format only

    void close()
    {
        if (open) {
            if (open->plugin.empty() && !other_format) {
                open->plugin = only_plugin;
            }
            if (!open->plugin.empty() && found.size() < most_presets) {
                found.push_back(std::move(*open));
            }
            open.reset();
        }
        other_format = false;
    }
    [[nodiscard]] bool wants(const fs::path& path) const
    {
        const std::string ending = utf8(path.extension());
        return std::any_of(endings.begin(), endings.end(), [&ending](const std::string& each) {
            return each.empty() || (!ending.empty() && ending.compare(1, std::string::npos, each) == 0);
        });
    }
    void read(const clap_preset_discovery_provider_t& provider, const Place& place)
    {
        const clap_preset_discovery_metadata_receiver_t receiver = {
            this,
            [](const clap_preset_discovery_metadata_receiver_t*, std::int32_t, const char*) {},
            [](const clap_preset_discovery_metadata_receiver_t* self, const char* name,
               const char* key) {
                auto& reader = *static_cast<PresetReader*>(self->receiver_data);
                reader.close();
                reader.open = PluginPreset{.format = PluginFormat::clap,
                                           .name = text_of(name),
                                           .file = reader.file,
                                           .key = text_of(key)};
                if (reader.open->name.empty()) {
                    reader.open->name = utf8(reader.file.stem());
                }
                return reader.found.size() < most_presets;
            },
            [](const clap_preset_discovery_metadata_receiver_t* self,
               const clap_universal_plugin_id_t* id) {
                auto& reader = *static_cast<PresetReader*>(self->receiver_data);
                if (!reader.open || id == nullptr) {
                    return;
                }
                if (text_of(id->abi) == "clap" && reader.open->plugin.empty()) {
                    reader.open->plugin = text_of(id->id);
                } else {
                    reader.other_format = true;
                }
            },
            [](const clap_preset_discovery_metadata_receiver_t*, const char*) {},
            [](const clap_preset_discovery_metadata_receiver_t*, std::uint32_t) {},
            [](const clap_preset_discovery_metadata_receiver_t* self, const char* creator) {
                auto& reader = *static_cast<PresetReader*>(self->receiver_data);
                if (reader.open && reader.open->maker.empty()) {
                    reader.open->maker = text_of(creator);
                }
            },
            [](const clap_preset_discovery_metadata_receiver_t*, const char*) {},
            [](const clap_preset_discovery_metadata_receiver_t*, clap_timestamp, clap_timestamp) {},
            [](const clap_preset_discovery_metadata_receiver_t* self, const char* feature) {
                auto& reader = *static_cast<PresetReader*>(self->receiver_data);
                if (reader.open && feature != nullptr) {
                    reader.open->features.emplace_back(feature);
                }
            },
            [](const clap_preset_discovery_metadata_receiver_t*, const char*, const char*) {}};
        if (place.kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN) {
            file.clear();
            (void)provider.get_metadata(&provider, place.kind, nullptr, &receiver);
            close();
            return;
        }
        const auto read_file = [&](const fs::path& path) {
            file = path;
            (void)provider.get_metadata(&provider, place.kind, utf8(path).c_str(), &receiver);
            close();
        };
        const fs::path at = path_from_utf8(place.location);
        std::error_code error;
        if (fs::is_regular_file(at, error)) {
            read_file(at);
            return;
        }
        std::vector<fs::path> files;
        for (fs::recursive_directory_iterator
                 entry(at, fs::directory_options::skip_permission_denied, error);
             !error && entry != fs::recursive_directory_iterator() && files.size() < most_presets;
             entry.increment(error)) {
            std::error_code none;
            if (entry->is_regular_file(none) && wants(entry->path())) {
                files.push_back(entry->path());
            }
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& each : files) {
            read_file(each);
        }
    }
};

std::vector<PluginPreset> presets_of(const clap_plugin_entry_t& entry, std::string only_plugin)
{
    const void* found = entry.get_factory(CLAP_PRESET_DISCOVERY_FACTORY_ID);
    if (found == nullptr) {
        found = entry.get_factory(CLAP_PRESET_DISCOVERY_FACTORY_ID_COMPAT);
    }
    std::vector<PluginPreset> presets;
    if (found == nullptr) {
        return presets;
    }
    const auto* factory = static_cast<const clap_preset_discovery_factory_t*>(found);
    const std::uint32_t count = factory->count(factory);
    for (std::uint32_t n = 0; n < count; ++n) {
        const auto* descriptor = factory->get_descriptor(factory, n);
        if (descriptor == nullptr || descriptor->id == nullptr) {
            continue;
        }
        PresetReader reader;
        reader.only_plugin = only_plugin;
        const clap_preset_discovery_indexer_t indexer = {
            CLAP_VERSION,
            "Evenflow",
            "Evenflow",
            "https://github.com/nickmarrone/evenflow",
            "1",
            &reader,
            [](const clap_preset_discovery_indexer_t* self,
               const clap_preset_discovery_filetype_t* type) {
                static_cast<PresetReader*>(self->indexer_data)
                    ->endings.push_back(text_of(type->file_extension));
                return true;
            },
            [](const clap_preset_discovery_indexer_t* self,
               const clap_preset_discovery_location_t* place) {
                static_cast<PresetReader*>(self->indexer_data)
                    ->places.push_back({place->kind, text_of(place->location)});
                return true;
            },
            [](const clap_preset_discovery_indexer_t*, const clap_preset_discovery_soundpack_t*) {
                return true;
            },
            [](const clap_preset_discovery_indexer_t*, const char*) -> const void* {
                return nullptr;
            }};
        const auto* provider = factory->create(factory, &indexer, descriptor->id);
        if (provider == nullptr || !provider->init(provider)) {
            continue;
        }
        for (std::size_t each = 0; each < reader.places.size(); ++each) {
            reader.read(*provider, PresetReader::Place(reader.places[each]));
        }
        presets.insert(presets.end(), std::make_move_iterator(reader.found.begin()),
                       std::make_move_iterator(reader.found.end()));
    }
    return presets;
}

// Loads a CLAP file and lists what it offers. On failure `output.error` says why.
ScannerOutput scan_clap(const fs::path& file, bool presets)
{
    ScannerOutput output;
    const auto fail = [&](std::string message) {
        output.plugins.clear();
        output.error = std::move(message);
        return output;
    };

    fs::path module = file;
#ifdef __APPLE__
    std::error_code error;
    if (fs::is_directory(file, error)) {
        module = clap_module_path(file);
    }
#endif

#ifdef _WIN32
    HMODULE library = LoadLibraryExW(module.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (library == nullptr) {
        return fail("cannot load the library (error " + std::to_string(GetLastError()) + ")");
    }
    void* symbol = reinterpret_cast<void*>(GetProcAddress(library, "clap_entry"));
#else
    void* library = dlopen(module.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        return fail("cannot load the library: " + text_of(dlerror()));
    }
    void* symbol = dlsym(library, "clap_entry");
#endif
    const auto* entry = static_cast<const clap_plugin_entry_t*>(symbol);
    if (entry == nullptr) {
        return fail("the library has no clap_entry");
    }
    if (!clap_version_is_compatible(entry->clap_version)) {
        return fail("the plugin was built for an incompatible CLAP version");
    }
    // Never deinitialised or unloaded: this process exits as soon as it has answered.
    if (!entry->init(utf8(file).c_str())) {
        return fail("the plugin's init failed");
    }
    const auto* factory =
        static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    if (factory == nullptr) {
        return fail("the library has no plugin factory");
    }
    const std::uint32_t count = factory->get_plugin_count(factory);
    for (std::uint32_t i = 0; i < count; ++i) {
        const clap_plugin_descriptor_t* descriptor = factory->get_plugin_descriptor(factory, i);
        if (descriptor == nullptr || descriptor->id == nullptr || descriptor->name == nullptr) {
            continue;  // a descriptor without an id or a name cannot be used
        }
        PluginInfo plugin;
        plugin.format = PluginFormat::clap;
        plugin.id = descriptor->id;
        plugin.name = descriptor->name;
        plugin.vendor = text_of(descriptor->vendor);
        plugin.version = text_of(descriptor->version);
        plugin.description = text_of(descriptor->description);
        if (descriptor->features != nullptr) {
            for (const char* const* feature = descriptor->features; *feature != nullptr; ++feature) {
                plugin.features.emplace_back(*feature);
            }
        }
        output.plugins.push_back(std::move(plugin));
    }
    if (presets) {
        output.presets = presets_of(
            *entry, output.plugins.size() == 1 ? output.plugins.front().id : std::string{});
        output.plugins.clear();
    }
    return output;
}

// Loads a VST3 bundle and lists its audio processor classes. On failure
// `output.error` says why.
ScannerOutput scan_vst3(const fs::path& file)
{
    ScannerOutput output;
    std::string error;
    // Never released: this process exits as soon as it has answered.
    static VST3::Hosting::Module::Ptr module;
    module = VST3::Hosting::Module::create(utf8(file), error);
    if (!module) {
        output.error = "cannot load the module" + (error.empty() ? std::string{} : ": " + error);
        return output;
    }
    const VST3::Hosting::PluginFactory& factory = module->getFactory();
    const std::string factory_vendor = factory.info().vendor();
    for (const VST3::Hosting::ClassInfo& info : factory.classInfos()) {
        if (info.category() != kVstAudioEffectClass || info.name().empty()) {
            continue;
        }
        PluginInfo plugin;
        plugin.format = PluginFormat::vst3;
        plugin.id = info.ID().toString();
        plugin.name = info.name();
        plugin.vendor = info.vendor().empty() ? factory_vendor : info.vendor();
        plugin.version = info.version();
        plugin.features = info.subCategories();
        output.plugins.push_back(std::move(plugin));
    }
    return output;
}

ScannerOutput scan(const fs::path& file, bool presets)
{
    if (plugin_format_of(file) == PluginFormat::clap) {
        return scan_clap(file, presets);
    }
    // Those of VST3 are files that are read without the plugin.
    return presets ? ScannerOutput{} : scan_vst3(file);
}

// The process id in `text`, or 0 if it is none.
std::int64_t process_id_of(const std::string& text)
{
    std::int64_t id = 0;
    const char* const end = text.data() + text.size();
    const auto [rest, error] = std::from_chars(text.data(), end, id);
    return error == std::errc{} && rest == end && id > 0 ? id : 0;
}

int run(const fs::path& file, const fs::path& result_file, std::int64_t parent, bool presets)
{
#ifdef _WIN32
    // Crashing is a plugin's business here, so never stop on a dialog.
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_DEBUG);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_DEBUG);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#else
    // No core dumps, and no waiting for a crash handler.
    const rlimit no_core{0, 0};
    setrlimit(RLIMIT_CORE, &no_core);
#endif
#ifdef __linux__
    prctl(PR_SET_DUMPABLE, 0);
#endif

    ipc::end_with_parent(parent, std::chrono::milliseconds(0));

    const ScannerOutput output = scan(file, presets);
    write_result(result_file, output);
    // Skip the plugin library's static destructors and leak checks: the answer
    // is written, and a plugin's tidy-up is not part of it.
    std::_Exit(output.error ? scanner_exit_load_failed : scanner_exit_ok);
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    const bool presets = argc == 5 && fs::path{argv[4]} == fs::path{scanner_presets_word};
    const std::int64_t parent = argc == 4 || presets ? process_id_of(fs::path{argv[3]}.string()) : 0;
    if (parent == 0) {
        std::fputs("usage: evenflow-plugin-scanner <plugin file> <result file> <parent process id> [presets]\n",
                   stderr);
        return scanner_exit_usage;
    }
    return run(fs::path{argv[1]}, fs::path{argv[2]}, parent, presets);
}
