// SPDX-License-Identifier: AGPL-3.0-or-later

#include "wav_head.hpp"

#include <utility>

namespace evenflow::engine {

std::string wav_head(const WavLayout& layout, std::uint64_t frames, std::uint64_t limit)
{
    constexpr std::uint32_t unknown = 0xFFFF'FFFF;
    const std::uint64_t frame_bytes = layout.frame_bytes();
    const std::uint64_t data = frames * frame_bytes;
    const std::uint64_t riff = wav_head_bytes - 8 + data;
    const bool large = riff > limit;
    Bytes out(true);
    out.tag(large ? "RF64" : "RIFF");
    out.number(large ? unknown : riff, 4);
    out.tag("WAVE");
    out.tag(large ? "ds64" : "JUNK");
    out.number(28, 4);
    if (large) {
        out.number(riff, 8);
        out.number(data, 8);
        out.number(frames, 8);
        out.number(0, 4); // no other sizes
    } else {
        out.zeros(28);
    }
    out.tag("fmt ");
    out.number(18, 4);
    out.number(layout.bits == 32 ? 3 : 1, 2);
    out.number(layout.channels, 2);
    out.number(layout.sample_rate, 4);
    out.number(layout.sample_rate * frame_bytes, 4);
    out.number(frame_bytes, 2);
    out.number(static_cast<std::uint64_t>(layout.bits), 2);
    out.number(0, 2);
    out.tag("fact");
    out.number(4, 4);
    out.number(large ? unknown : frames, 4);
    out.tag("data");
    out.number(large ? unknown : data, 4);
    return std::move(out.all());
}

} // namespace evenflow::engine
