// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_ports.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

enum class PortDirection { input, output };

// What a pad is sent for what its Slot or Scene does (MAP-13), each from 0 to 127.
struct PadAnswers {
    std::uint8_t empty = 0;
    std::uint8_t filled = 5;
    std::uint8_t waiting = 14;
    std::uint8_t playing = 21;
    std::uint8_t recording = 72;

    friend bool operator==(const PadAnswers&, const PadAnswers&) = default;
};

// What the user chose for one MIDI port (SYNC-3, SYNC-4).
struct MidiPortChoice {
    bool track = false; // notes
    bool sync = false;  // clock: an output sends it, an input is the clock source
    // The port's timing offset in tenths of a millisecond, -1000 to +1000
    // (-100 ms to +100 ms in 0.1 ms steps); whole numbers so nothing drifts.
    int offset_tenths_ms = 0;
    // Controller mappings listen to an input (MAP-1), and answer to an output (MAP-13).
    bool remote = false;
    PadAnswers answers{}; // of an output
    // The controller at an input sends MPE, whether or not it says so (MPE-1).
    bool mpe = false;

    friend bool operator==(const MidiPortChoice&, const MidiPortChoice&) = default;
};

inline constexpr int max_midi_offset_tenths_ms = 1000;
static_assert(max_midi_offset_tenths_ms == 10 * engine::max_midi_offset_ms);

// A port nobody has chosen anything for: a new input port has Track on, and
// everything else is off (SYNC-4).
[[nodiscard]] MidiPortChoice default_midi_port_choice(PortDirection direction) noexcept;

// The MIDI port choices kept in the user's settings folder, beside the plugin
// settings and never in a Project (PRJ-5), by direction and port name.
//
// Only choices that differ from the defaults are kept. The choices of a port
// that is no longer there are kept too, so a device that is plugged in again
// has what the user set.
class MidiPortSettings {
public:
    // The choice for the port: the user's, or the default.
    [[nodiscard]] MidiPortChoice choice(PortDirection direction, std::string_view port) const;
    // Stores the choice. False, changing nothing, if the name is empty or
    // holds a line break, the offset is out of range, an answer is beyond 127,
    // or it has Sync on and so does the port of that name in the other direction: none is both the clock
    // source and a clock destination (SYNC-5). There is one clock source at most
    // (SYNC-10), so an input with Sync on turns it off for the other inputs.
    bool set_choice(PortDirection direction, std::string_view port, const MidiPortChoice& choice);

    struct Entry {
        PortDirection direction = PortDirection::input;
        std::string port;
        MidiPortChoice choice;

        friend bool operator==(const Entry&, const Entry&) = default;
    };
    // Every port whose choice differs from its default, in the order first set.
    [[nodiscard]] const std::vector<Entry>& entries() const noexcept { return entries_; }

    friend bool operator==(const MidiPortSettings&, const MidiPortSettings&) = default;

private:
    std::vector<Entry> entries_;
};

// The device's MIDI input ports as the engine takes them
// (DeviceConnections::midi_inputs): each name with its Track and Sync switches and
// offset.
[[nodiscard]] std::vector<engine::MidiInputPort> engine_midi_inputs(
    const std::vector<std::string>& names, const MidiPortSettings& settings);

// The same for its output ports (DeviceConnections::midi_outputs): each name with its
// Sync switch and offset.
[[nodiscard]] std::vector<engine::MidiOutputPort> engine_midi_outputs(
    const std::vector<std::string>& names, const MidiPortSettings& settings);

[[nodiscard]] std::filesystem::path midi_port_settings_file(
    const std::filesystem::path& settings_folder);

// The settings file's text, and the settings it holds. Unknown lines are
// ignored, so a newer file still loads, and of clock choices that rule each
// other out (see set_choice()) the first is kept. Nullopt (and why in *error, when
// given) if the text is not valid settings.
[[nodiscard]] std::string to_text(const MidiPortSettings& settings);
[[nodiscard]] std::optional<MidiPortSettings> midi_port_settings_from_text(
    std::string_view text, std::string* error = nullptr);

// Writes the file durably, creating the folder if needed. False (and why in
// *error) on failure; never throws.
bool save_midi_port_settings(const std::filesystem::path& file, const MidiPortSettings& settings,
                             std::string* error = nullptr);
// Nullopt if the file is missing or invalid; *error says which, when given
// (empty for a missing file). Never throws.
[[nodiscard]] std::optional<MidiPortSettings> load_midi_port_settings(
    const std::filesystem::path& file, std::string* error = nullptr);

} // namespace evenflow::app
