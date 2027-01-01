// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/midi_port_settings.hpp>

#include "settings_text.hpp"

#include <algorithm>
#include <array>
#include <sstream>
#include <utility>

namespace evenflow::app {

namespace {

constexpr SettingsFormat file_format{"evenflow-midi-port-settings", 1, "MIDI port settings"};

std::array<int, 5> values_of(const PadAnswers& answers)
{
    return {answers.empty, answers.filled, answers.waiting, answers.playing, answers.recording};
}

std::optional<PadAnswers> answers_from(std::string_view text)
{
    std::array<std::uint8_t, 5> values{};
    for (std::size_t n = 0; n < values.size(); ++n) {
        const std::size_t end = text.find(',');
        int value = 0;
        if ((end == std::string_view::npos) != (n + 1 == values.size())
            || !whole_int(text.substr(0, end), value) || value < 0 || value > 127) {
            return std::nullopt;
        }
        values[n] = static_cast<std::uint8_t>(value);
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
    }
    return PadAnswers{values[0], values[1], values[2], values[3], values[4]};
}

} // namespace

MidiPortChoice default_midi_port_choice(PortDirection direction) noexcept
{
    MidiPortChoice choice;
    choice.track = direction == PortDirection::input;
    return choice;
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
        || choice.offset_tenths_ms > max_midi_offset_tenths_ms
        || std::ranges::any_of(values_of(choice.answers), [](int value) { return value > 127; })) {
        return false;
    }
    if (choice.sync) {
        const bool is_input = direction == PortDirection::input;
        if (this->choice(is_input ? PortDirection::output : PortDirection::input, port).sync) {
            return false;
        }
        if (is_input) {
            for (Entry& entry : entries_) {
                if (entry.direction == direction && entry.port != port) {
                    entry.choice.sync = false;
                }
            }
            std::erase_if(entries_, [](const Entry& entry) {
                return entry.choice == default_midi_port_choice(entry.direction);
            });
        }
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

std::vector<engine::MidiInputPort> engine_midi_inputs(const std::vector<std::string>& names,
                                                      const MidiPortSettings& settings)
{
    std::vector<engine::MidiInputPort> ports;
    for (const std::string& name : names) {
        const MidiPortChoice choice = settings.choice(PortDirection::input, name);
        ports.push_back({.name = name,
                         .track = choice.track,
                         .offset_ms = choice.offset_tenths_ms / 10.0,
                         .mpe = choice.mpe,
                         .sync = choice.sync,
                         .remote = choice.remote});
    }
    return ports;
}

std::vector<engine::MidiOutputPort> engine_midi_outputs(const std::vector<std::string>& names,
                                                        const MidiPortSettings& settings)
{
    std::vector<engine::MidiOutputPort> ports;
    for (const std::string& name : names) {
        const MidiPortChoice choice = settings.choice(PortDirection::output, name);
        ports.push_back({name, choice.sync, choice.offset_tenths_ms / 10.0});
    }
    return ports;
}

std::filesystem::path midi_port_settings_file(const std::filesystem::path& settings_folder)
{
    return settings_folder / "midi-ports.conf";
}

std::string to_text(const MidiPortSettings& settings)
{
    std::ostringstream out;
    out << settings_header(file_format);
    for (const auto& entry : settings.entries()) {
        out << "port\t" << (entry.direction == PortDirection::input ? "in" : "out") << '\t'
            << (entry.choice.track ? "on" : "off") << '\t' << (entry.choice.sync ? "on" : "off")
            << '\t' << entry.choice.offset_tenths_ms << '\t' << escape(entry.port)
            << (entry.choice.remote ? "\tremote" : "");
        if (entry.choice.mpe) { // of an input, which answers nothing
            out << (entry.choice.remote ? "\tmpe" : "\t-\tmpe");
        } else if (entry.choice.answers != PadAnswers{}) {
            out << (entry.choice.remote ? "\t" : "\t-\t");
            for (const char* between = ""; const int value : values_of(entry.choice.answers)) {
                out << std::exchange(between, ",") << value;
            }
        }
        out << '\n';
    }
    return out.str();
}

std::optional<MidiPortSettings> midi_port_settings_from_text(std::string_view text,
                                                             std::string* error)
{
    const auto fail = [error](std::string message) -> std::optional<MidiPortSettings> {
        return settings_error(error, std::move(message));
    };

    const auto lines = read_settings_lines(text, file_format, error);
    if (!lines) {
        return std::nullopt;
    }
    MidiPortSettings settings;
    for (const SettingsLine& fields : *lines) {
        const std::string_view key = fields[0];
        if (key != "port") {
            continue; // from a newer version: ignored
        }
        int offset = 0;
        const auto is_switch = [](std::string_view s) { return s == "on" || s == "off"; };
        const bool remote = fields.size() > 6 && fields[6] == "remote";
        const bool mpe = fields.size() == 8 && fields[7] == "mpe" && fields[1] == "in";
        const std::optional<PadAnswers> answers =
            fields.size() == 8 && !mpe ? answers_from(fields[7]) : PadAnswers{};
        if (fields.size() < 6 || fields.size() > 8 || !answers
            || (fields.size() == 7 && !remote)
            || (fields.size() == 8 && !remote && fields[6] != "-") || (fields[1] != "in" && fields[1] != "out")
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
        // Files from before inputs had a use for Sync may have it on where it
        // cannot be now.
        const bool taken = std::ranges::any_of(settings.entries(), [&](const auto& entry) {
            return entry.choice.sync
                   && (entry.direction == direction ? direction == PortDirection::input
                                                    : entry.port == port);
        });
        if (!settings.set_choice(direction, port,
                                 {fields[2] == "on", fields[3] == "on" && !taken, offset, remote,
                                  *answers, mpe})) {
            return fail("a port line has an offset outside -100 ms to +100 ms or a bad name");
        }
    }
    return settings;
}

bool save_midi_port_settings(const std::filesystem::path& file, const MidiPortSettings& settings,
                             std::string* error)
{
    return save_settings_text(file, to_text(settings), error);
}

std::optional<MidiPortSettings> load_midi_port_settings(const std::filesystem::path& file,
                                                        std::string* error)
{
    const auto text = load_settings_text(file, error);
    return text ? midi_port_settings_from_text(*text, error) : std::nullopt;
}

} // namespace evenflow::app
