// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a control does while it does not stand where the parameter is (MAP-6), and what the
// steps of a knob without ends say (MAP-7).

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace evenflow::engine {

enum class PickUpMode : std::uint8_t {
    wait,  // nothing until the control passes the value
    jump,  // the value is where the control is, at once
    scale, // the value goes a part of the way that is left to the end
};

// One control that moves one parameter. A position is from 0 to 1, and the value is where the
// control would be for it: beyond that if the parameter is outside what the control covers.
class PickUp {
public:
    // In Scale, the most that the value goes for each part that the control goes. Close to an
    // end, all that is left would otherwise be one jump.
    static constexpr double most_scale = 4.0;

    // The control has moved to `position` while the parameter is at `value`. Where the
    // parameter goes; none if it stays.
    [[nodiscard]] std::optional<double> move(PickUpMode mode, double position,
                                             double value) noexcept EVENFLOW_REALTIME;
    // Where it put the parameter; 0 if it never has.
    [[nodiscard]] double put() const noexcept EVENFLOW_REALTIME { return put_; }
    // Where the control stands while it waits to be picked up (MAP-8).
    [[nodiscard]] std::optional<double> waits_at() const noexcept EVENFLOW_REALTIME
    {
        return waits_ ? at_ : std::nullopt;
    }

private:
    std::optional<double> at_; // the control, when it last moved
    double put_ = 0.0;         // where it put the parameter then
    bool holds_ = false;       // it has been picked up
    bool waits_ = false;
};

// How a knob without ends says which way and how far it was turned.
enum class StepCoding : std::uint8_t {
    twos_complement, // 1, 2, ... up; 127, 126, ... down
    sign_and_size,   // 1, 2, ... up; 65, 66, ... down
    around_64,       // 65, 66, ... up; 63, 62, ... down
};

// The steps that a value of a control change means: up is above 0.
[[nodiscard]] int steps_of(StepCoding coding, std::uint8_t value) noexcept EVENFLOW_REALTIME;

// Finds the coding from the first turns: slowly, some one way and some the other.
class StepCodingFinder {
public:
    void hear(std::uint8_t value) noexcept EVENFLOW_REALTIME;
    // None while more than one fits what was heard, or none does.
    [[nodiscard]] std::optional<StepCoding> found() const noexcept EVENFLOW_REALTIME;

private:
    bool low_ = false;    // 1 to 32
    bool below_ = false;  // 33 to 63
    bool above_ = false;  // 65 to 96
    bool high_ = false;   // 97 to 127
};

} // namespace evenflow::engine
