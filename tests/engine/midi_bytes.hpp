// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Standard MIDI Files built as bytes inside a test, so no test needs a binary
// fixture: a file is a header chunk and track chunks, each track a list of
// delta-timed events.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace evenflow::test {

// A variable-length quantity: seven bits a byte, most significant first, the
// high bit set on all but the last.
inline std::vector<std::uint8_t> vlq(std::uint32_t value)
{
    std::vector<std::uint8_t> out{static_cast<std::uint8_t>(value & 0x7FU)};
    while ((value >>= 7) != 0) {
        out.insert(out.begin(), static_cast<std::uint8_t>((value & 0x7FU) | 0x80U));
    }
    return out;
}

// One track's events. Every method takes the ticks since the previous event.
class MidiTrackBytes {
public:
    MidiTrackBytes& note_on(std::uint32_t delta, std::uint8_t channel, std::uint8_t pitch,
                            std::uint8_t velocity)
    {
        return channel_message(delta, 0x90U | channel, pitch, velocity);
    }
    MidiTrackBytes& note_off(std::uint32_t delta, std::uint8_t channel, std::uint8_t pitch)
    {
        return channel_message(delta, 0x80U | channel, pitch, 64);
    }
    // A message that goes out with the status byte of the one before (running
    // status).
    MidiTrackBytes& running(std::uint32_t delta, std::uint8_t data1, std::uint8_t data2)
    {
        append(vlq(delta));
        bytes_.push_back(data1);
        bytes_.push_back(data2);
        return *this;
    }
    MidiTrackBytes& program_change(std::uint32_t delta, std::uint8_t channel, std::uint8_t program)
    {
        append(vlq(delta));
        bytes_.push_back(static_cast<std::uint8_t>(0xC0U | channel));
        bytes_.push_back(program);
        return *this;
    }
    MidiTrackBytes& channel_pressure(std::uint32_t delta, std::uint8_t channel, std::uint8_t value)
    {
        append(vlq(delta));
        bytes_.push_back(static_cast<std::uint8_t>(0xD0U | channel));
        bytes_.push_back(value);
        return *this;
    }
    MidiTrackBytes& control_change(std::uint32_t delta, std::uint8_t channel, std::uint8_t number,
                                   std::uint8_t value)
    {
        return channel_message(delta, 0xB0U | channel, number, value);
    }
    // From 0 to 16383, with 8192 in the middle.
    MidiTrackBytes& pitch_bend(std::uint32_t delta, std::uint8_t channel, int value)
    {
        return channel_message(delta, 0xE0U | channel, static_cast<std::uint8_t>(value % 128),
                               static_cast<std::uint8_t>(value / 128));
    }
    MidiTrackBytes& name(std::uint32_t delta, const std::string& text)
    {
        return meta(delta, 0x03, std::vector<std::uint8_t>(text.begin(), text.end()));
    }
    MidiTrackBytes& tempo(std::uint32_t delta, std::uint32_t microseconds_per_quarter)
    {
        return meta(delta, 0x51,
                    {static_cast<std::uint8_t>(microseconds_per_quarter >> 16),
                     static_cast<std::uint8_t>(microseconds_per_quarter >> 8),
                     static_cast<std::uint8_t>(microseconds_per_quarter)});
    }
    MidiTrackBytes& time_signature(std::uint32_t delta, std::uint8_t numerator,
                                   std::uint8_t denominator_power)
    {
        return meta(delta, 0x58, {numerator, denominator_power, 24, 8});
    }
    MidiTrackBytes& sysex(std::uint32_t delta, const std::vector<std::uint8_t>& data)
    {
        append(vlq(delta));
        bytes_.push_back(0xF0);
        append(vlq(static_cast<std::uint32_t>(data.size())));
        append(data);
        return *this;
    }
    MidiTrackBytes& meta(std::uint32_t delta, std::uint8_t type,
                         const std::vector<std::uint8_t>& data)
    {
        append(vlq(delta));
        bytes_.push_back(0xFF);
        bytes_.push_back(type);
        append(vlq(static_cast<std::uint32_t>(data.size())));
        append(data);
        return *this;
    }
    MidiTrackBytes& end(std::uint32_t delta = 0) { return meta(delta, 0x2F, {}); }

    // The track as a chunk: "MTrk", its length, and the events.
    [[nodiscard]] std::vector<std::uint8_t> chunk() const
    {
        std::vector<std::uint8_t> out{'M', 'T', 'r', 'k'};
        const auto size = static_cast<std::uint32_t>(bytes_.size());
        for (int shift = 24; shift >= 0; shift -= 8) {
            out.push_back(static_cast<std::uint8_t>(size >> shift));
        }
        out.insert(out.end(), bytes_.begin(), bytes_.end());
        return out;
    }

private:
    MidiTrackBytes& channel_message(std::uint32_t delta, unsigned status, std::uint8_t data1,
                                    std::uint8_t data2)
    {
        append(vlq(delta));
        bytes_.push_back(static_cast<std::uint8_t>(status));
        bytes_.push_back(data1);
        bytes_.push_back(data2);
        return *this;
    }
    void append(const std::vector<std::uint8_t>& more)
    {
        bytes_.insert(bytes_.end(), more.begin(), more.end());
    }

    std::vector<std::uint8_t> bytes_;
};

// A whole file: the header, then each track's chunk.
inline std::vector<std::uint8_t> midi_file_bytes(std::uint16_t format, std::uint16_t division,
                                                 const std::vector<MidiTrackBytes>& tracks)
{
    std::vector<std::uint8_t> out{'M', 'T', 'h', 'd', 0, 0, 0, 6};
    out.push_back(static_cast<std::uint8_t>(format >> 8));
    out.push_back(static_cast<std::uint8_t>(format));
    out.push_back(static_cast<std::uint8_t>(tracks.size() >> 8));
    out.push_back(static_cast<std::uint8_t>(tracks.size()));
    out.push_back(static_cast<std::uint8_t>(division >> 8));
    out.push_back(static_cast<std::uint8_t>(division));
    for (const MidiTrackBytes& track : tracks) {
        const auto chunk = track.chunk();
        out.insert(out.end(), chunk.begin(), chunk.end());
    }
    return out;
}

inline void write_bytes(const std::filesystem::path& file, const std::vector<std::uint8_t>& bytes)
{
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
}

} // namespace evenflow::test
