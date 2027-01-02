// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A controller mapping: a control on a MIDI input that moves something of Evenflow (MAP-1).

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/modulation.hpp>
#include <evenflow/engine/next_action.hpp>
#include <evenflow/engine/pick_up.hpp>
#include <evenflow/engine/realtime.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {

// What a control sends (MAP-2).
enum class ControlKind : std::uint8_t {
    control_change,
    note,
    pitch_bend,
    channel_pressure,
    program_change,
    // One of 14 bits: `number`, from 0 to 31, has the upper 7, and the one 32 above it the
    // lower.
    fine_control_change,
};

// Which messages are the control's.
struct ControlMessages {
    ControlKind kind = ControlKind::control_change;
    // Of a control change, a note or a program change: which. The others have 0.
    std::uint8_t number = 0;
    // From 1, as the Project counts them; none for every channel.
    std::optional<std::uint8_t> channel{};

    // Where the message puts the control, from 0 to 1; none if it is not the control's. A
    // note is at its velocity while it is held, and at 0 once let go; a program change is at 1.
    // One of 14 bits takes two messages: ControlReader has them.
    [[nodiscard]] std::optional<double> position(const MidiMessage& message) const noexcept
        EVENFLOW_REALTIME;
    // Whether a message of the control's can have this first byte after its status.
    [[nodiscard]] bool can_start_with(std::size_t data) const noexcept;

    friend bool operator==(const ControlMessages&, const ControlMessages&) = default;
};

// What says that the control is there, from 0 to 1, to the controller itself (MAP-13): on
// channel 1 if the control is on every one. Of 14 bits there are two; for a program change,
// which is nowhere, none.
[[nodiscard]] std::vector<MidiMessage> messages_at(const ControlMessages& control,
                                                   double position);

// Follows one control through its messages.
class ControlReader {
public:
    struct Heard {
        bool mine = false;                // the message is the control's
        std::optional<double> position{}; // where it is, from 0 to 1, once that is known
    };
    [[nodiscard]] Heard hear(const ControlMessages& control, const MidiMessage& message) noexcept
        EVENFLOW_REALTIME;
    // So much time goes by. Where it is, if the lower half of 14 bits did not come after the
    // upper one.
    [[nodiscard]] std::optional<double> wait(double seconds) noexcept EVENFLOW_REALTIME;
    static constexpr double longest_wait = 0.005;
    [[nodiscard]] bool waits() const noexcept EVENFLOW_REALTIME { return waits_; }

private:
    std::optional<std::uint8_t> upper_;
    bool fine_ = false; // it does send the lower half
    bool waits_ = false;
    double waited_ = 0.0;
};

// Why a control of a port of this name cannot be mapped; none where it can.
[[nodiscard]] std::optional<std::string> refusal(const std::string& port,
                                                 const ControlMessages& control);

// A button, pad or pedal that triggers a command (MAP-9). It is none of the Project's: it
// counts in every one (MAP-4).
struct ControlTrigger {
    std::uint32_t id = 0; // the caller's own, by which its presses are told
    std::string port;
    ControlMessages control{};
    // What the engine does by itself, on the frame of the press; the rest is only told.
    enum class Does : std::uint8_t { nothing, play_or_stop, stop_all_sound };
    Does does = Does::nothing;
    // A switch is on for as long as the button is down, rather than changed over by a press.
    bool follows = false;

    // Whether the message presses it, or lets it go; none if it is not the control's. From
    // half way on it is pressed, and a note with any velocity.
    [[nodiscard]] std::optional<bool> pressed(const MidiMessage& message) const noexcept
        EVENFLOW_REALTIME;

    friend bool operator==(const ControlTrigger&, const ControlTrigger&) = default;
};
enum class SwitchMappingId : std::uint64_t {};
struct ControlPress {
    std::uint32_t trigger = 0;
    bool down = true;
    // The Project's own that was pressed, in place of a trigger.
    std::optional<SwitchMappingId> mapping{};
    // When its message came, in seconds of the sound since the engine was made. Two that differ
    // in this alone are equal.
    double seconds = 0.0;

    friend bool operator==(const ControlPress& a, const ControlPress& b) noexcept
    {
        return a.trigger == b.trigger && a.down == b.down && a.mapping == b.mapping;
    }
};

enum class ControllerMappingId : std::uint64_t {};

struct ControllerMapping {
    ControllerMappingId id{};
    // The input port's name. The mapping stays while the port is missing (MAP-4).
    std::string port;
    ControlMessages control{};
    ModulationDestination destination{};
    // Where the control's ends put the parameter, in the units of a Range mapping's ends
    // (ModulationAmount::minimum). The minimum may be above the maximum (MAP-5).
    double minimum = 0.0;
    double maximum = 0.0;
    // The message goes to the tracks as well (MAP-2).
    bool passes_on = false;
    // What it does while it does not stand where the parameter is (MAP-6). A note, a program
    // change and a knob without ends stand nowhere.
    PickUpMode pick_up = PickUpMode::wait;
    // Of a knob without ends: what its values mean, and how much of the parameter's travel a
    // step is (MAP-7). At least one place of a list.
    std::optional<StepCoding> steps{};
    double step = 0.01;
    // Its value is sent back to the controller (MAP-13).
    bool answers = true;

    friend bool operator==(const ControllerMapping&, const ControllerMapping&) = default;
};

enum class PadMappingId : std::uint64_t {};

// A pad that is the launch control of a Slot or a Scene, or a block of them for a block of
// those (GRID-80, GRID-82).
struct PadMapping {
    PadMappingId id{};
    // The input port's name, as a ControllerMapping's.
    std::string port;
    // The first pad: `number` is its note, or what else it sends.
    ControlMessages control{.kind = ControlKind::note};
    // The last one's number. The pads go along the tracks, and row by row from Scene to
    // Scene; where controllers count their rows from the bottom, the numbers of the later rows
    // are the lower ones.
    std::uint8_t last = 0;
    // The track of the first pad's Slot, and those beside it follow; none for Scenes.
    std::optional<TrackId> track{};
    // The first pad's Scene; none for the one that is selected.
    std::optional<SceneId> scene{};
    int across = 1; // so many tracks,
    int down = 1;   // and so many Scenes
    // The messages go to the tracks as well (MAP-2).
    bool passes_on = false;
    // What the Slots and Scenes do is sent back (MAP-13).
    bool answers = true;

    // How far the numbers of a row are from those of the row before it.
    [[nodiscard]] int row_step() const noexcept EVENFLOW_REALTIME;
    // What one of the pads sends.
    [[nodiscard]] ControlMessages control_of(std::size_t pad) const noexcept;
    // What a message does to which pad, counted along the rows; none if it is no pad's.
    struct Hit {
        std::size_t pad = 0;
        bool down = false;
        double velocity = 1.0; // of a note, from 0 to 1; a button has all of it
    };
    [[nodiscard]] std::optional<Hit> hit(const MidiMessage& message) const noexcept
        EVENFLOW_REALTIME;

    friend bool operator==(const PadMapping&, const PadMapping&) = default;
};
// Why it cannot be; none where it can. Whether its track and Scene exist is the Project's to
// say.
[[nodiscard]] std::optional<std::string> refusal(const PadMapping& mapping);

// What a button can switch of a track or a Device, and no Destination is (MAP-15).
struct SwitchTarget {
    enum class Kind : std::uint8_t {
        solo,
        arm,
        cue,
        stop,   // the track's clip, as its stop control does
        device, // on, or bypassed
    };
    Kind kind = Kind::solo;
    TrackId track{};   // for all but a Device
    DeviceId device{}; // for that

    friend bool operator==(const SwitchTarget&, const SwitchTarget&) = default;
};

struct SwitchMapping {
    SwitchMappingId id{};
    // The input port's name, as a ControllerMapping's.
    std::string port;
    ControlMessages control{.kind = ControlKind::note};
    SwitchTarget target{};
    // It is on for as long as the button is down, rather than changed over by a press.
    bool follows = false;
    // The message goes to the tracks as well (MAP-2).
    bool passes_on = false;
    // Whether it is on is sent back (MAP-13).
    bool answers = true;

    friend bool operator==(const SwitchMapping&, const SwitchMapping&) = default;
};
// Why it cannot be; none where it can. Whether its target exists is the Project's to say.
[[nodiscard]] std::optional<std::string> refusal(const SwitchMapping& mapping);

// Something that a pad did and the engine leaves to the UI: an empty Slot was pressed, which
// records or stops its track, or with no track, a Scene was launched.
struct PadPress {
    std::optional<TrackId> track{};
    SceneId scene{};

    friend bool operator==(const PadPress&, const PadPress&) = default;
};

} // namespace evenflow::engine
