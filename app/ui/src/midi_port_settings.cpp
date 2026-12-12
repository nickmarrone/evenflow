// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/midi_port_settings.hpp>

#include <evenflow/engine/durable_file.hpp>

#include <algorithm>
#include <charconv>
#include <exception>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>
#include <utility>

namespace evenflow::app {

namespace {

constexpr std::string_view file_header = "evenflow-midi-port-settings";
constexpr int file_version = 1;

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

bool whole_int(std::string_view text, int& value)
{
    const auto [end, code] = std::from_chars(text.data(), text.data() + text.size(), value);
    return code == std::errc{} && end == text.data() + text.size();
}

std::string message_of(const std::filesystem::path& file)
{
    const std::u8string text = file.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

} // namespace

MidiPortChoice default_midi_port_choice(PortDirection direction) noexcept
{
    return {direction == PortDirection::input, false, 0};
}

MidiPortChoice MidiPortSettings::choice(PortDirection direction, std::string_view port) const
{
    for (const Entry& entry : entries_) {
        if (entry.direction == direction && entry.port == port) {
            return entry.choice;
        }
    }
    return default_midi_port_choice(direction);
}

bool MidiPortSettings::set_choice(PortDirection direction, std::string_view port,
                                  const MidiPortChoice& choice)
{
    if (port.empty() || port.find_first_of("\r\n") != std::string_view::npos
        || choice.offset_tenths_ms < -max_midi_offset_tenths_ms
        || choice.offset_tenths_ms > max_midi_offset_tenths_ms) {
        return false;
    }
    const auto found = std::ranges::find_if(entries_, [&](const Entry& entry) {
        return entry.direction == direction && entry.port == port;
    });
    const bool is_default = choice == default_midi_port_choice(direction);
    if (found != entries_.end()) {
        if (is_default) {
            entries_.erase(found);
        } else {
            found->choice = choice;
        }
    } else if (!is_default) {
        entries_.push_back({direction, std::string(port), choice});
    }
    return true;
}

std::filesystem::path midi_port_settings_file(const std::filesystem::path& settings_folder)
{
    return settings_folder / "midi-ports.conf";
}

std::string to_text(const MidiPortSettings& settings)
{
    std::ostringstream out;
    out << file_header << '\t' << file_version << '\n';
    for (const auto& entry : settings.entries()) {
        out << "port\t" << (entry.direction == PortDirection::input ? "in" : "out") << '\t'
            << (entry.choice.track ? "on" : "off") << '\t' << (entry.choice.sync ? "on" : "off")
            << '\t' << entry.choice.offset_tenths_ms << '\t' << escape(entry.port) << '\n';
    }
    return out.str();
}

std::optional<MidiPortSettings> midi_port_settings_from_text(std::string_view text,
                                                             std::string* error)
{
    const auto fail = [error](std::string message) -> std::optional<MidiPortSettings> {
        if (error != nullptr) {
            *error = std::move(message);
        }
        return std::nullopt;
    };

    MidiPortSettings settings;
    bool header_seen = false;
    for (auto line : split(text, '\n')) {
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.empty()) {
            continue;
        }
        const auto fields = split(line, '\t');
        const std::string_view key = fields[0];
        if (!header_seen) {
            int version = 0;
            if (key != file_header || fields.size() != 2 || !whole_int(fields[1], version)) {
                return fail("not an Evenflow MIDI port settings file");
            }
            if (version != file_version) {
                return fail("MIDI port settings file version " + std::to_string(version)
                            + " is not supported");
            }
            header_seen = true;
            continue;
        }
        if (key != "port") {
            continue; // from a newer version: ignored
        }
        int offset = 0;
        const auto is_switch = [](std::string_view s) { return s == "on" || s == "off"; };
        if (fields.size() != 6 || (fields[1] != "in" && fields[1] != "out")
            || !is_switch(fields[2]) || !is_switch(fields[3]) || !whole_int(fields[4], offset)
            || fields[5].empty()) {
            return fail("a port line needs in or out, Track and Sync as on or off, an offset "
                        "and a name");
        }
        const PortDirection direction =
            fields[1] == "in" ? PortDirection::input : PortDirection::output;
        const std::string port = unescape(fields[5]);
        const bool known = std::ranges::any_of(settings.entries(), [&](const auto& entry) {
            return entry.direction == direction && entry.port == port;
        });
        if (known) {
            continue; // a repeat of a port keeps the first
        }
        if (!settings.set_choice(direction, port,
                                 {fields[2] == "on", fields[3] == "on", offset})) {
            return fail("a port line has an offset outside -100 ms to +100 ms or a bad name");
        }
    }
    if (!header_seen) {
        return fail("not an Evenflow MIDI port settings file");
    }
    return settings;
}

bool save_midi_port_settings(const std::filesystem::path& file, const MidiPortSettings& settings,
                             std::string* error)
{
    try {
        if (file.has_parent_path()) {
            std::filesystem::create_directories(file.parent_path());
        }
        engine::write_file_durably(file, to_text(settings));
    } catch (const std::exception& problem) {
        if (error != nullptr) {
            *error = problem.what();
        }
        return false;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

std::optional<MidiPortSettings> load_midi_port_settings(const std::filesystem::path& file,
                                                        std::string* error)
{
    if (error != nullptr) {
        error->clear();
    }
    std::error_code code;
    if (!std::filesystem::exists(file, code)) {
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        if (error != nullptr) {
            *error = "cannot read " + message_of(file);
        }
        return std::nullopt;
    }
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return midi_port_settings_from_text(text, error);
}

} // namespace evenflow::app
