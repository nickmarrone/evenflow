// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Where the expression of a key that is down stands (MPE-2), for what starts a note of it
// later: a MIDI effect, or one that takes the keys over.

#include "live_midi.hpp"

#include <evenflow/engine/note_expression.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

class KeyExpression {
public:
    void take(const NoteExpression& now) noexcept EVENFLOW_REALTIME
    {
        values_[static_cast<std::size_t>(now.kind)] = now.value;
    }
    // Calls `send(message)` for each that is not as it is on a key that only is down.
    template <typename Send>
    void tell(std::uint8_t pitch, const Send& send) const noexcept EVENFLOW_REALTIME
    {
        for (std::size_t n = 0; n < values_.size(); ++n) {
            const auto kind = static_cast<NoteExpressionKind>(n);
            if (values_[n] != neutral(kind)) {
                send(MidiMessage::note_expression(
                    0, {.kind = kind, .pitch = pitch, .value = values_[n]}));
            }
        }
    }

private:
    std::array<double, 3> values_{neutral(NoteExpressionKind::bend),
                                  neutral(NoteExpressionKind::pressure),
                                  neutral(NoteExpressionKind::slide)};
};

} // namespace evenflow::engine
