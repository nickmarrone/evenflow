// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/groove_file.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/preset.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>

namespace evenflow::engine {

namespace fs = std::filesystem;

void write_groove_file(const fs::path& grooves, const Groove& groove)
{
    if (const std::string refused = preset_name_refused(groove.name); !refused.empty()) {
        throw std::invalid_argument(refused);
    }
    Project content(fs::path{}, 1);
    content.add_groove(groove);
    make_folders_durably(grooves);
    write_file_durably(grooves / path_from_utf8(groove.name + ".json"),
                       project_document(content));
}

void remove_groove_file(const fs::path& grooves, const std::string& name)
{
    fs::remove(grooves / path_from_utf8(name + ".json"));
}

std::vector<Groove> grooves_in(const fs::path& grooves)
{
    std::vector<Groove> found;
    std::error_code failed;
    for (fs::directory_iterator at(grooves, failed), end; !failed && at != end;
         at.increment(failed)) {
        const fs::path& file = at->path();
        if (file.extension() != ".json") {
            continue;
        }
        try {
            std::ifstream in(file, std::ios::binary);
            const std::string document{std::istreambuf_iterator<char>(in),
                                       std::istreambuf_iterator<char>()};
            const Project content = read_project_document(document, fs::path{});
            if (!content.grooves().empty()) {
                Groove groove = content.grooves().front();
                groove.id = {};
                groove.name = utf8(file.stem()); // it may have been renamed
                found.push_back(std::move(groove));
            }
        } catch (const std::exception&) {
            continue; // not one of ours, or of a newer Evenflow
        }
    }
    std::ranges::sort(found, {}, &Groove::name);
    return found;
}

} // namespace evenflow::engine
