// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/unused_media.hpp>

#include <evenflow/engine/autosave.hpp>

#include "json.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace evenflow::engine {

namespace {

std::string text_of(const std::filesystem::path& path)
{
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

// Every string of it: whichever of them is a file's name, that file is used.
void visit_strings(const json::Value& value, const auto& visit)
{
    if (value.kind() == json::Value::Kind::string) {
        visit(value.text());
    }
    for (const json::Value& item : value.items()) {
        visit_strings(item, visit);
    }
    for (const json::Member& member : value.members()) {
        visit_strings(member.value, visit);
    }
}

} // namespace

MediaInUse::MediaInUse(std::filesystem::path project_folder) : folder_(std::move(project_folder)) {}

std::string MediaInUse::key(const std::filesystem::path& file) const
{
    std::error_code trouble;
    const std::filesystem::path whole = file.is_absolute() ? file : folder_ / file;
    std::filesystem::path real = std::filesystem::weakly_canonical(whole, trouble);
    std::string text = text_of(trouble ? whole.lexically_normal() : real);
    std::ranges::transform(text, text.begin(), [](char letter) {
        return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
    });
    return text;
}

void MediaInUse::add(const std::filesystem::path& file)
{
    if (!file.empty()) {
        files_.insert(key(file));
    }
}

void MediaInUse::add(const Project& project)
{
    for_each_audio_clip(project.tracks(), [this](const AudioClip& clip) { add(clip.file); });
    const auto add_frozen = [this](const auto& holder) {
        if (!holder.clip.empty() && holder.clip->frozen) {
            add(holder.clip->frozen->file);
        }
    };
    for (const Track& track : project.tracks()) {
        std::ranges::for_each(track.slots, add_frozen);
        std::ranges::for_each(track.timeline, add_frozen);
    }
}

void MediaInUse::add(const ProjectSnapshot& snapshot)
{
    snapshot.for_each_media_file([this](const std::filesystem::path& file) { add(file); });
}

void MediaInUse::add_documents()
{
    for (const std::filesystem::path& folder :
         {folder_, autosave_document_path(folder_).parent_path()}) {
        std::error_code trouble;
        if (!std::filesystem::is_directory(folder, trouble)) {
            continue;
        }
        for (const auto& entry : std::filesystem::directory_iterator(folder)) {
            const std::string name = text_of(entry.path().filename());
            if (!entry.is_regular_file() || name.find(".json") == std::string::npos) {
                continue;
            }
            std::ifstream in(entry.path(), std::ios::binary);
            const std::string document{std::istreambuf_iterator<char>(in), {}};
            try {
                if (!in.good() && !in.eof()) {
                    throw std::runtime_error("unreadable");
                }
                visit_strings(json::parse(document), [this](const std::string& text) {
                    // No name of a file is that long, but a plugin's state may be.
                    if (text.size() < 4'096) {
                        add(std::filesystem::path(std::u8string(text.begin(), text.end())));
                    }
                });
            } catch (const std::exception&) {
                throw std::runtime_error("\"" + name
                                         + "\" of this Project cannot be read, so nobody knows "
                                           "which files it uses.");
            }
        }
    }
}

bool MediaInUse::has(const std::filesystem::path& file) const
{
    return files_.contains(key(file));
}

std::vector<UnusedMedia> MediaInUse::unused() const
{
    std::vector<UnusedMedia> found;
    const std::filesystem::path media = folder_ / "media";
    std::error_code trouble;
    if (!std::filesystem::is_directory(media, trouble)) {
        return found;
    }
    for (const auto& entry : std::filesystem::recursive_directory_iterator(media)) {
        if (entry.is_regular_file() && !has(entry.path())) {
            found.push_back({.stored = entry.path().lexically_relative(folder_),
                             .bytes = entry.file_size()});
        }
    }
    std::ranges::sort(found, {}, &UnusedMedia::stored);
    return found;
}

} // namespace evenflow::engine
