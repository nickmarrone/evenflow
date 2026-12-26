// SPDX-License-Identifier: AGPL-3.0-or-later

#pragma once

#include <cstdint>
#include <ostream>

namespace evenflow::test {

// A note that begins or ends, as a test wants it and as it came out.
struct NoteEvent {
    std::uint64_t frame = 0;
    std::uint8_t pitch = 0;
    std::uint8_t velocity = 0; // 0 as it ends

    friend bool operator==(const NoteEvent&, const NoteEvent&) = default;
};

inline std::ostream& operator<<(std::ostream& out, const NoteEvent& event)
{
    return out << "{frame " << event.frame << " pitch " << int{event.pitch} << " vel "
               << int{event.velocity} << "}";
}

} // namespace evenflow::test
