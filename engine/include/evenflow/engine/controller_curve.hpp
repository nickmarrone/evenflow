// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Controller curves (MID-43): what a MIDI clip holds of a pitch wheel, a pedal or another
// controller, over its time.

#include <evenflow/engine/automation.hpp>
#include <evenflow/engine/destination_range.hpp>
#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/musical_time.hpp>
#include <evenflow/engine/realtime.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace evenflow::engine {

// Which controller of a channel a curve is of. Its steps are whole numbers: of the pitch bend
// from -8192 to 8191, of all others from 0 to 127.
struct MidiController {
    enum class Kind : std::uint8_t { pitch_bend, channel_pressure, control_change };

    static constexpr std::uint8_t max_number = 119; // those above say something to a whole device
    // Each has a place of its own among so many.
    static constexpr std::size_t places = 2U + max_number + 1U;

    Kind kind = Kind::pitch_bend;
    std::uint8_t number = 0; // of a control change

    // The one that a message is of; none for a note, a program change and what has no curve.
    [[nodiscard]] static constexpr std::optional<MidiController>
    of(const MidiMessage& message) noexcept
    {
        if (message.is_pitch_bend()) {
            return MidiController{};
        }
        if (message.is_channel_pressure()) {
            return MidiController{.kind = Kind::channel_pressure};
        }
        if (message.is_control_change() && message.data1 <= max_number) {
            return MidiController{.kind = Kind::control_change, .number = message.data1};
        }
        return std::nullopt;
    }
    // What such a message of it says, and a message that says it, on the first channel.
    [[nodiscard]] static constexpr int step_of(const MidiMessage& message) noexcept
    {
        return message.is_pitch_bend()
                   ? message.data1 + 128 * message.data2 - MidiMessage::no_bend
                   : message.is_channel_pressure() ? message.data1 : message.data2;
    }
    [[nodiscard]] constexpr MidiMessage message(int step) const noexcept
    {
        switch (kind) {
        case Kind::pitch_bend: return MidiMessage::pitch_bend(0, step + MidiMessage::no_bend);
        case Kind::channel_pressure:
            return MidiMessage::channel_pressure(0, static_cast<std::uint8_t>(step));
        case Kind::control_change: break;
        }
        return MidiMessage::control_change(0, number, static_cast<std::uint8_t>(step));
    }
    [[nodiscard]] constexpr std::size_t place() const noexcept
    {
        return kind == Kind::pitch_bend ? 0U : kind == Kind::channel_pressure ? 1U : 2U + number;
    }
    // Whether it goes back to 0 where nothing plays (MID-44); any other stays where it was.
    [[nodiscard]] constexpr bool rests() const noexcept
    {
        return kind != Kind::control_change || number == MidiMessage::sustain_pedal;
    }
    [[nodiscard]] constexpr bool valid() const noexcept { return number <= max_number; }
    [[nodiscard]] constexpr DestinationRange range() const noexcept
    {
        return kind == Kind::pitch_bend
                   ? DestinationRange{.min = -8192.0, .max = 8191.0, .smoothed = false}
                   : DestinationRange{.min = 0.0, .max = 127.0, .smoothed = false};
    }

    friend constexpr auto operator<=>(const MidiController&,
                                      const MidiController&) noexcept = default;
};

// The curve of one controller in a clip. It never changes, and what is made of it is shared
// between all copies.
class ControllerCurve {
public:
    // From `tick` of the clip on it is at `value`, until the next.
    struct Step {
        Tick tick = 0;
        std::int16_t value = 0;
        friend bool operator==(const Step&, const Step&) = default;
    };
    // On a slope the steps are no closer than this: about a millisecond.
    static constexpr Tick least_apart = ticks_per_quarter_note / 504;

    // At least one point, in order (order_refusal()), each at a step of the controller.
    ControllerCurve(MidiController of, AutomationPoints points);

    MidiController controller;

    [[nodiscard]] const AutomationPoints& points() const noexcept { return made_->points; }
    // At least one; before the first of them it is where that is.
    [[nodiscard]] const std::vector<Step>& steps() const noexcept { return made_->steps; }
    [[nodiscard]] int value_at(Tick tick) const noexcept EVENFLOW_REALTIME;
    // The first change after `tick`; none if there is none.
    [[nodiscard]] std::optional<Tick> next_change(Tick tick) const noexcept EVENFLOW_REALTIME;

    friend bool operator==(const ControllerCurve& a, const ControllerCurve& b)
    {
        return a.controller == b.controller
               && (a.made_ == b.made_ || a.made_->points == b.made_->points);
    }

private:
    struct Made {
        AutomationPoints points;
        std::vector<Step> steps;
    };
    std::shared_ptr<const Made> made_;
};

// Why these cannot be the points of its curve; none where they can.
[[nodiscard]] std::optional<std::string> points_refusal(const MidiController& controller,
                                                        const AutomationPoints& points);

// Makes curves of the messages of controllers as they come: each step where it was, and nothing
// where one says again what was. What rests is at 0 until its first.
class ControllerTake {
public:
    // The ticks come in order.
    void add(Tick tick, const MidiMessage& message);
    // Of each that moved, in their order.
    [[nodiscard]] std::vector<ControllerCurve> curves() const;

private:
    std::map<MidiController, AutomationPoints> points_;
};

// What it does from `from` up to `to`, with ticks counted from there: as part_of() has it, at
// whole steps, and without points that say what the one before them said.
[[nodiscard]] AutomationPoints part_of(const ControllerCurve& curve, Tick from, Tick to);

// `curves` with these points for the controller from `from` up to `to`, counted from `from`; its
// curve is added if there is none, and stays then where the points end unless it rests.
void put_controller(std::vector<ControllerCurve>& curves, const MidiController& controller,
                    Tick from, Tick to, const AutomationPoints& part);

} // namespace evenflow::engine
