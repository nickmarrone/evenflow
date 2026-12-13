// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/midi_port_settings.hpp>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace evenflow::app {

// What the MIDI ports page of the settings shows and does (SYNC-3, SYNC-4),
// without any widgets: every MIDI input and output port with its Track and
// Sync switches and its timing offset. The Remote switch comes with control
// mapping and is not offered yet.
//
// Every edit is kept in the user's settings folder at once. The operations
// return what to tell the user, empty when there is nothing to say; none of
// them throws. Ports the user set that are not connected now are listed after
// the connected ones, marked, and keep their choices.
//
// An input's Track switch decides whether the MIDI Tracks hear its notes: the
// owner hands it to the engine when told of a change, and so does an output's
// Sync switch, whether the port sends clock (SYNC-1). An input's Sync switch and
// the offsets are only kept for now; applying them is a later ticket.
//
// UI thread only.
class MidiPortSettingsModel {
public:
    struct Setup {
        MidiPortSettings settings = {};
        std::filesystem::path settings_file; // where the choices are kept
        // Why the file could not be read, if it could not (the defaults are in
        // use): shown on the page.
        std::string load_trouble = {};
        // Called after every edit of settings(), if given.
        std::function<void()> changed = {};
    };

    struct Row {
        PortDirection direction = PortDirection::input;
        std::string port;
        bool connected = true;
        MidiPortChoice choice;
    };

    explicit MidiPortSettingsModel(Setup setup);

    // The ports the system offers now. Call it again when they change.
    void set_ports(std::vector<std::string> inputs, std::vector<std::string> outputs);

    // Inputs then outputs, each connected ports first, in the order given.
    [[nodiscard]] std::vector<Row> rows() const;

    std::string set_track(std::size_t row, bool on);
    std::string set_sync(std::size_t row, bool on);
    // The offset in milliseconds, rounded to the nearest 0.1 ms; refused
    // outside -100 to +100 ms.
    std::string set_offset_ms(std::size_t row, double milliseconds);

    // Why the settings could not be read when the app started, if so.
    [[nodiscard]] const std::string& load_trouble() const noexcept { return load_trouble_; }
    [[nodiscard]] const MidiPortSettings& settings() const noexcept { return settings_; }

private:
    template <class Change>
    std::string edit(std::size_t row, Change&& change);
    [[nodiscard]] std::string save();

    MidiPortSettings settings_;
    std::filesystem::path settings_file_;
    std::string load_trouble_;
    std::function<void()> changed_;
    std::vector<std::string> inputs_;
    std::vector<std::string> outputs_;
};

} // namespace evenflow::app
