// SPDX-License-Identifier: AGPL-3.0-or-later

#include "settings_text.hpp"

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <charconv>
#include <exception>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace evenflow::app {

namespace {

std::vector<std::string_view> split(std::string_view text, char separator)
{
    std::vector<std::string_view> parts;
    while (true) {
        const auto at = text.find(separator);
        if (at == std::string_view::npos) {
            parts.push_back(text);
            return parts;
        }
        parts.push_back(text.substr(0, at));
        text.remove_prefix(at + 1);
    }
}

} // namespace

std::string escape(std::string_view text)
{
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\t': out += "\\t"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string unescape(std::string_view text)
{
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            ++i;
            switch (text[i]) {
            case 't': out += '\t'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            default: out += text[i]; break;
            }
        } else {
            out += text[i];
        }
    }
    return out;
}

bool whole_int(std::string_view text, int& value)
{
    const auto [end, code] = std::from_chars(text.data(), text.data() + text.size(), value);
    return code == std::errc{} && end == text.data() + text.size();
}

std::string settings_header(const SettingsFormat& format)
{
    return std::string(format.header) + '\t' + std::to_string(format.version) + '\n';
}

std::nullopt_t settings_error(std::string* error, std::string message)
{
    if (error != nullptr) {
        *error = std::move(message);
    }
    return std::nullopt;
}

std::optional<std::vector<SettingsLine>>
read_settings_lines(std::string_view text, const SettingsFormat& format, std::string* error)
{
    std::vector<SettingsLine> lines;
    bool header_seen = false;
    for (std::string_view line : split(text, '\n')) {
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (line.empty()) {
            continue;
        }
        SettingsLine fields = split(line, '\t');
        if (header_seen) {
            lines.push_back(std::move(fields));
            continue;
        }
        int version = 0;
        if (fields[0] != format.header || fields.size() != 2 || !whole_int(fields[1], version)) {
            break;
        }
        if (version != format.version) {
            return settings_error(error, "the " + std::string(format.name) + " file is version "
                                             + std::to_string(version)
                                             + ", which this Evenflow cannot read");
        }
        header_seen = true;
    }
    if (!header_seen) {
        return settings_error(error,
                              "not an Evenflow " + std::string(format.name) + " file");
    }
    return lines;
}

bool save_settings_text(const std::filesystem::path& file, std::string_view text,
                        std::string* error)
{
    try {
        if (file.has_parent_path()) {
            std::filesystem::create_directories(file.parent_path());
        }
        engine::write_file_durably(file, text);
    } catch (const std::filesystem::filesystem_error& problem) {
        // Not what(), which has the paths in the platform's own encoding.
        settings_error(error,
                       "cannot write " + engine::utf8(file) + ": " + problem.code().message());
        return false;
    } catch (const std::exception& problem) {
        settings_error(error, "cannot write " + engine::utf8(file) + ": " + problem.what());
        return false;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

std::optional<std::string> load_settings_text(const std::filesystem::path& file,
                                              std::string* error)
{
    if (error != nullptr) {
        error->clear();
    }
    std::error_code code;
    if (!std::filesystem::exists(file, code) && !code) {
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return settings_error(error, "cannot read " + engine::utf8(file));
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace evenflow::app
