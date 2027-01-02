// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/own_files.hpp>

#include <evenflow/engine/path_text.hpp>

#include <system_error>

namespace evenflow::app {

std::string rename_own_file(const std::filesystem::path& from, const std::filesystem::path& to)
{
    std::error_code failed;
    if (!std::filesystem::exists(from, failed)) {
        return "It is no longer there.";
    }
    if (from == to) {
        return {};
    }
    // On a disk that does not tell capitals apart, its own new name is there already.
    if (std::filesystem::exists(to, failed) && !std::filesystem::equivalent(from, to, failed)) {
        return "There is another \"" + engine::utf8(to.stem()) + "\" already.";
    }
    std::filesystem::rename(from, to, failed);
    return failed ? "It could not be renamed: " + failed.message() : std::string();
}

std::string remove_own_file(const std::filesystem::path& file, const Trash& trash)
{
    std::error_code failed;
    if (!std::filesystem::exists(file, failed)) {
        return "It is no longer there.";
    }
    return trash(file) ? std::string() : "It could not be moved to the trash.";
}

} // namespace evenflow::app
