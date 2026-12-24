// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/recording_list.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include "json.hpp"
#include "wav_head.hpp"

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

namespace evenflow::engine {

namespace fs = std::filesystem;

namespace {

std::uint64_t number_at(std::string_view bytes, std::size_t at, int count)
{
    std::uint64_t value = 0;
    for (int n = count - 1; n >= 0; --n) {
        value = (value << 8U)
                | static_cast<unsigned char>(bytes[at + static_cast<std::size_t>(n)]);
    }
    return value;
}

std::optional<ListedRecording> read_one(const json::Value& entry)
{
    using Kind = json::Value::Kind;
    if (entry.kind() != Kind::object) {
        return std::nullopt;
    }
    ListedRecording one;
    const json::Value* const file = entry.find("file");
    const json::Value* const track = entry.find("track");
    if (file == nullptr || file->kind() != Kind::string || track == nullptr
        || track->kind() != Kind::string) {
        return std::nullopt;
    }
    one.file = path_from_utf8(file->text());
    one.track = track->text();
    // In the media folder itself, whatever the list says.
    if (one.file.is_absolute() || one.file.parent_path() != fs::path("media")
        || one.file.filename() == ".." || one.file.filename().empty()) {
        return std::nullopt;
    }
    const auto whole = [&entry](std::string_view key, std::uint64_t most) -> std::uint64_t {
        std::uint64_t value = 0;
        const json::Value* const found = entry.find(key);
        return found != nullptr && found->kind() == Kind::number
                       && json::to_unsigned(found->text(), value)
                   ? std::min(value, most)
                   : 0;
    };
    one.at = static_cast<Tick>(whole("at", std::uint64_t{1} << 52U));
    one.frame = whole("frame", std::uint64_t{1} << 52U);
    double bpm = 0.0;
    if (const json::Value* const tempo = entry.find("tempo");
        tempo != nullptr && tempo->kind() == Kind::number && json::to_double(tempo->text(), bpm)) {
        one.tempo = Tempo::from_bpm(bpm);
    }
    return one;
}

} // namespace

fs::path recording_list_path(const fs::path& project_folder)
{
    return project_folder / "autosave" / "recordings.json";
}

std::vector<ListedRecording> read_recording_list(const fs::path& project_folder)
{
    std::vector<ListedRecording> all;
    std::ifstream in(recording_list_path(project_folder), std::ios::binary);
    if (!in) {
        return all;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    try {
        const json::Value root = json::parse(text);
        if (root.kind() == json::Value::Kind::array) {
            for (const json::Value& entry : root.items()) {
                if (auto one = read_one(entry)) {
                    all.push_back(std::move(*one));
                }
            }
        }
    } catch (const json::ParseError&) {
        // The files are there all the same.
    }
    return all;
}

void write_recording_list(const fs::path& project_folder,
                          const std::vector<ListedRecording>& recordings)
{
    const fs::path path = recording_list_path(project_folder);
    if (recordings.empty()) {
        fs::remove(path);
        return;
    }
    json::Value root = json::Value::array();
    for (const ListedRecording& one : recordings) {
        json::Value& entry = root.push(json::Value::object(true));
        entry.add("file", json::Value::string(utf8_generic(one.file)));
        entry.add("track", json::Value::string(one.track));
        entry.add("at", json::Value::integer(static_cast<std::uint64_t>(std::max<Tick>(one.at, 0))));
        entry.add("frame", json::Value::integer(one.frame));
        entry.add("tempo", json::Value::number(one.tempo.hundredths_of_bpm() / 100.0));
    }
    make_folders_durably(path.parent_path());
    write_file_durably(path, json::write(root));
}

std::optional<double> mend_recording(const fs::path& file)
{
    std::error_code trouble;
    const std::uint64_t size = fs::file_size(file, trouble);
    std::string head(wav_head_bytes, '\0');
    if (trouble || size < wav_head_bytes) {
        return std::nullopt;
    }
    {
        std::ifstream in(file, std::ios::binary);
        if (!in.read(head.data(), static_cast<std::streamsize>(head.size()))) {
            return std::nullopt;
        }
    }
    // Where wav_head() puts them.
    constexpr std::size_t format = 12 + 36 + 8;
    const WavLayout layout{
        .sample_rate = static_cast<std::uint32_t>(number_at(head, format + 4, 4)),
        .channels = static_cast<std::uint32_t>(number_at(head, format + 2, 2)),
        .bits = 32};
    if (layout.sample_rate == 0 || layout.channels < 1 || layout.channels > 2) {
        return std::nullopt;
    }
    constexpr std::uint64_t riff_limit = 0xFFFF'FFFF;
    const auto same_but_sizes = [&](const std::string& other) {
        // The tags, and the format with them.
        return head.compare(8, 4, other, 8, 4) == 0
               && head.compare(12 + 36, 26 + 8, other, 12 + 36, 26 + 8) == 0
               && head.compare(wav_head_bytes - 8, 4, other, wav_head_bytes - 8, 4) == 0;
    };
    const std::uint64_t frames = (size - wav_head_bytes) / layout.frame_bytes();
    const std::string right = wav_head(layout, frames, riff_limit);
    if (!same_but_sizes(right)) {
        return std::nullopt;
    }
    if (head != right) {
        std::fstream out(file, std::ios::binary | std::ios::in | std::ios::out);
        out.write(right.data(), static_cast<std::streamsize>(right.size()));
        out.flush();
        if (!out) {
            return std::nullopt;
        }
    }
    return static_cast<double>(frames) / layout.sample_rate;
}

} // namespace evenflow::engine
