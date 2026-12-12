// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/media.hpp>

#include <evenflow/engine/durable_file.hpp>

#include <algorithm>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace evenflow::engine {
namespace {

namespace fs = std::filesystem;

// Whether two files hold the same bytes.
bool same_bytes(const fs::path& a, const fs::path& b, const std::atomic<bool>* cancel = nullptr)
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
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            return false;
        }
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

// A file in `media` with the same bytes as `file`, under any name, or an empty
// path. Files whose names start with a dot (copies being written) are
// skipped.
fs::path find_same_bytes(const fs::path& file, const fs::path& media)
{
    const auto size = fs::file_size(file);
    std::vector<fs::path> names;
    for (const auto& entry : fs::directory_iterator(media)) {
        const fs::path name = entry.path().filename();
        if (!name.empty() && name.native().front() != '.' && entry.is_regular_file()
            && entry.file_size() == size) {
            names.push_back(name);
        }
    }
    std::ranges::sort(names);
    for (const fs::path& name : names) {
        if (same_bytes(file, media / name)) {
            return name;
        }
    }
    return {};
}

} // namespace

bool files_have_same_bytes(const fs::path& a, const fs::path& b, const std::atomic<bool>* cancel)
{
    return same_bytes(a, b, cancel);
}

fs::path reference_in_place(const fs::path& file)
{
    if (!fs::is_regular_file(file)) {
        throw fs::filesystem_error("not a file that can be imported", file,
                                   std::make_error_code(std::errc::no_such_file_or_directory));
    }
    return fs::absolute(file).lexically_normal();
}

fs::path copy_into_project(const fs::path& file, const fs::path& project_folder)
{
    if (!fs::is_regular_file(file)) {
        throw fs::filesystem_error("not a file that can be imported", file,
                                   std::make_error_code(std::errc::no_such_file_or_directory));
    }
    const fs::path media = project_folder / "media";
    make_folders_durably(media);

    // The same bytes under another name are the same file (AUD-2).
    if (const fs::path same = find_same_bytes(file, media); !same.empty()) {
        return fs::path("media") / same;
    }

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
        // Durably, so that a document saved after it never names media a
        // crash could lose (PRJ-10).
        copy_file_durably(file, target);
        return fs::path("media") / name;
    }
    throw fs::filesystem_error("too many media files share this name", file,
                               std::make_error_code(std::errc::file_exists));
}

} // namespace evenflow::engine
