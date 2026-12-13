// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/pitch_names.hpp>

#include <array>
#include <cctype>
#include <charconv>

namespace evenflow::app {

std::string pitch_name(int pitch)
{
    static constexpr std::array names{"C",  "C#", "D",  "D#", "E",  "F",
                                      "F#", "G",  "G#", "A",  "A#", "B"};
    return std::string(names.at(static_cast<std::size_t>(pitch % 12)))
           + std::to_string(pitch / 12 - 1);
}

std::optional<int> pitch_named(std::string_view name)
{
    if (name.empty()) {
        return std::nullopt;
    }
    int pitch = 0;
    switch (std::toupper(static_cast<unsigned char>(name.front()))) {
    case 'C': pitch = 0; break;
    case 'D': pitch = 2; break;
    case 'E': pitch = 4; break;
    case 'F': pitch = 5; break;
    case 'G': pitch = 7; break;
    case 'A': pitch = 9; break;
    case 'B': pitch = 11; break;
    default: return std::nullopt;
    }
    name.remove_prefix(1);
    if (name.starts_with('#')) {
        ++pitch;
        name.remove_prefix(1);
    } else if (name.starts_with('b')) {
        --pitch;
        name.remove_prefix(1);
    }
    int octave = 0;
    const char* const end = name.data() + name.size();
    const auto read = std::from_chars(name.data(), end, octave);
    if (read.ec != std::errc{} || read.ptr != end || octave < -1 || octave > 9) {
        return std::nullopt;
    }
    pitch += 12 * (octave + 1);
    return pitch >= 0 && pitch <= 127 ? std::optional(pitch) : std::nullopt;
}

} // namespace evenflow::app
