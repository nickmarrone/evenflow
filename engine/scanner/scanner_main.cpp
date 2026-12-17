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

#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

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

// Loads a CLAP file and lists what it offers. On failure `output.error` says why.
ScannerOutput scan_clap(const fs::path& file)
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

ScannerOutput scan(const fs::path& file)
{
    return plugin_format_of(file) == PluginFormat::vst3 ? scan_vst3(file) : scan_clap(file);
}

// The process id in `text`, or 0 if it is none.
std::int64_t process_id_of(const std::string& text)
{
    std::int64_t id = 0;
    const char* const end = text.data() + text.size();
    const auto [rest, error] = std::from_chars(text.data(), end, id);
    return error == std::errc{} && rest == end && id > 0 ? id : 0;
}

int run(const fs::path& file, const fs::path& result_file, std::int64_t parent)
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

    const ScannerOutput output = scan(file);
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
    const std::int64_t parent = argc == 4 ? process_id_of(fs::path{argv[3]}.string()) : 0;
    if (parent == 0) {
        std::fputs("usage: evenflow-plugin-scanner <plugin file> <result file> <parent process id>\n",
                   stderr);
        return scanner_exit_usage;
    }
    return run(fs::path{argv[1]}, fs::path{argv[2]}, parent);
}
