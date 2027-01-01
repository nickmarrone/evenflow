// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/midi_port_settings_model.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <exception>
#include <utility>

namespace evenflow::app {

namespace {

bool contains(const std::vector<std::string>& names, const std::string& name)
{
    return std::ranges::find(names, name) != names.end();
}

} // namespace

MidiPortSettingsModel::MidiPortSettingsModel(Setup setup)
    : settings_(std::move(setup.settings)),
      settings_file_(std::move(setup.settings_file)),
      load_trouble_(std::move(setup.load_trouble)),
      changed_(std::move(setup.changed))
{
}

void MidiPortSettingsModel::set_ports(std::vector<std::string> inputs,
                                      std::vector<std::string> outputs)
{
    inputs_ = std::move(inputs);
    outputs_ = std::move(outputs);
}

std::vector<MidiPortSettingsModel::Row> MidiPortSettingsModel::rows() const
{
    std::vector<Row> rows;
    const auto add_direction = [&](PortDirection direction,
                                   const std::vector<std::string>& connected) {
        for (const std::string& port : connected) {
            rows.push_back({direction, port, true, settings_.choice(direction, port)});
        }
        for (const auto& entry : settings_.entries()) {
            if (entry.direction == direction && !contains(connected, entry.port)) {
                rows.push_back({direction, entry.port, false, entry.choice});
            }
        }
    };
    add_direction(PortDirection::input, inputs_);
    add_direction(PortDirection::output, outputs_);
    return rows;
}

std::string MidiPortSettingsModel::save()
{
    std::string error;
    if (save_midi_port_settings(settings_file_, settings_, &error)) {
        load_trouble_.clear();
        return {};
    }
    return "Could not save the MIDI port settings: " + error;
}

template <class Change>
std::string MidiPortSettingsModel::edit(std::size_t row, Change&& change)
{
    try {
        const auto all = rows();
        if (row >= all.size()) {
            return "There is no such MIDI port.";
        }
        MidiPortChoice choice = all[row].choice;
        if (std::string refusal = change(choice); !refusal.empty()) {
            return refusal;
        }
        if (!settings_.set_choice(all[row].direction, all[row].port, choice)) {
            return "That MIDI port setting is not allowed.";
        }
        // It holds even if it cannot be saved.
        if (changed_) {
            changed_();
        }
        return save();
    } catch (const std::exception& problem) {
        return std::string("Something went wrong: ") + problem.what();
    }
}

std::string MidiPortSettingsModel::set_track(std::size_t row, bool on)
{
    return edit(row, [on](MidiPortChoice& choice) {
        choice.track = on;
        return std::string();
    });
}

std::string MidiPortSettingsModel::set_sync(std::size_t row, bool on)
{
    return edit(row, [this, row, on](MidiPortChoice& choice) -> std::string {
        choice.sync = on;
        const Row port = rows()[row];
        const bool is_input = port.direction == PortDirection::input;
        if (on
            && settings_.choice(is_input ? PortDirection::output : PortDirection::input, port.port)
                   .sync) {
            return "\"" + port.port + "\" "
                   + (is_input ? "already sends clock, so it cannot give the clock too. Turn its "
                                 "output's Sync off first."
                               : "already gives the clock, so clock cannot be sent to it. Turn its "
                                 "input's Sync off first.");
        }
        return {};
    });
}

std::string MidiPortSettingsModel::set_remote(std::size_t row, bool on)
{
    return edit(row, [on](MidiPortChoice& choice) {
        choice.remote = on;
        return std::string();
    });
}

std::string MidiPortSettingsModel::set_mpe(std::size_t row, bool on)
{
    return edit(row, [this, row, on](MidiPortChoice& choice) -> std::string {
        if (rows()[row].direction != PortDirection::input) {
            return "Only an input can be set to MPE.";
        }
        choice.mpe = on;
        return {};
    });
}

std::string MidiPortSettingsModel::set_answer(std::size_t row, std::uint8_t PadAnswers::*state,
                                              const std::string& typed)
{
    int value = -1;
    const char* const end = typed.data() + typed.size();
    const auto read = std::from_chars(typed.data(), end, value);
    if (read.ec != std::errc() || read.ptr != end || value < 0 || value > 127) {
        return "What a pad is sent is a whole number from 0 to 127.";
    }
    return edit(row, [state, value](MidiPortChoice& choice) {
        choice.answers.*state = static_cast<std::uint8_t>(value);
        return std::string();
    });
}

std::string MidiPortSettingsModel::set_offset_ms(std::size_t row, double milliseconds)
{
    const double tenths = std::round(milliseconds * 10.0);
    if (!std::isfinite(tenths) || std::abs(tenths) > max_midi_offset_tenths_ms) {
        return "The offset must be between -100 ms and +100 ms.";
    }
    return edit(row, [tenths](MidiPortChoice& choice) {
        choice.offset_tenths_ms = static_cast<int>(tenths);
        return std::string();
    });
}

} // namespace evenflow::app
