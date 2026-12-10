// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/media.hpp>

#include <algorithm>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace evenflow::engine {
namespace {

namespace fs = std::filesystem;

// Whether two files hold the same bytes.
bool same_bytes(const fs::path& a, const fs::path& b)
{
    std::error_code ignored;
    if (fs::equivalent(a, b, ignored)) {
        return true;
    }
    if (fs::file_size(a) != fs::file_size(b)) {
        return false;
    }
    std::ifstream in_a(a, std::ios::binary);
    std::ifstream in_b(b, std::ios::binary);
    if (!in_a || !in_b) {
        throw fs::filesystem_error("could not compare the files", a, b,
                                   std::make_error_code(std::errc::io_error));
    }
    std::vector<char> block_a(1 << 16);
    std::vector<char> block_b(block_a.size());
    for (;;) {
        in_a.read(block_a.data(), static_cast<std::streamsize>(block_a.size()));
        in_b.read(block_b.data(), static_cast<std::streamsize>(block_b.size()));
        const std::streamsize count = in_a.gcount();
        if (count != in_b.gcount()) {
            return false;
        }
        if (count == 0) {
            return true;
        }
        if (!std::equal(block_a.begin(), block_a.begin() + count, block_b.begin())) {
            return false;
        }
    }
}

// The n-th name tried for a file called `name`: the name itself, then
// "stem-2.ext", "stem-3.ext" and so on.
fs::path numbered(const fs::path& name, int n)
{
    if (n == 1) {
        return name;
    }
    fs::path numbered_name = name.stem();
    numbered_name += "-" + std::to_string(n);
    numbered_name += name.extension();
    return numbered_name;
}

// Copies `file` to `target` by way of a temporary file beside it.
void copy_whole(const fs::path& file, const fs::path& target)
{
    fs::path temporary = target.parent_path() / ".";
    temporary += target.filename();
    temporary += ".part";
    try {
        fs::copy_file(file, temporary, fs::copy_options::overwrite_existing);
        fs::rename(temporary, target);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw;
    }
}

} // namespace

fs::path copy_into_project(const fs::path& file, const fs::path& project_folder)
{
    if (!fs::is_regular_file(file)) {
        throw fs::filesystem_error("not a file that can be imported", file,
                                   std::make_error_code(std::errc::no_such_file_or_directory));
    }
    const fs::path media = project_folder / "media";
    fs::create_directories(media);

    constexpr int most_names_tried = 10'000;
    for (int n = 1; n <= most_names_tried; ++n) {
        const fs::path name = numbered(file.filename(), n);
        const fs::path target = media / name;
        if (fs::exists(target)) {
            if (same_bytes(file, target)) {
                return fs::path("media") / name;
            }
            continue;
        }
        copy_whole(file, target);
        return fs::path("media") / name;
    }
    throw fs::filesystem_error("too many media files share this name", file,
                               std::make_error_code(std::errc::file_exists));
}

} // namespace evenflow::engine
