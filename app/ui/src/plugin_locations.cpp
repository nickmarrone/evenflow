// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/plugin_locations.hpp>

#include <string>

namespace evenflow::app {

namespace {

std::filesystem::path program_beside(const std::filesystem::path& executable,
                                     std::string_view name, std::string_view suffix)
{
    return executable.parent_path() / (std::string(name) + std::string(suffix));
}

bool is_file(const std::filesystem::path& path)
{
    std::error_code ignored;
    return std::filesystem::is_regular_file(path, ignored);
}

} // namespace

std::string_view native_program_suffix() noexcept
{
#ifdef _WIN32
    return ".exe";
#else
    return "";
#endif
}

PluginPrograms plugin_programs_beside(const std::filesystem::path& executable,
                                      std::string_view suffix)
{
    return {program_beside(executable, scanner_program_name, suffix),
            program_beside(executable, sandbox_program_name, suffix)};
}

std::vector<std::string_view> missing_programs(const PluginPrograms& programs)
{
    std::vector<std::string_view> missing;
    if (!is_file(programs.scanner)) {
        missing.push_back(scanner_program_name);
    }
    if (!is_file(programs.sandbox)) {
        missing.push_back(sandbox_program_name);
    }
    return missing;
}

std::filesystem::path plugin_scan_cache_file(const std::filesystem::path& settings_folder)
{
    return settings_folder / "plugin-scan.cache";
}

} // namespace evenflow::app
