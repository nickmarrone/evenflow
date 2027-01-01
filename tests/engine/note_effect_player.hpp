// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Plays lists of notes into MIDI effects, without a track.

#include "../../engine/src/note_effects.hpp"
#include "note_event.hpp"

#include <evenflow/engine/effects.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace evenflow::test {

using namespace evenflow::engine;

using Notes = std::vector<NoteEvent>;

// A quarter note is 24000 frames: 120 BPM at 48 kHz.
constexpr std::uint32_t quarter = 24000;
constexpr std::uint32_t block = 256;

inline EffectDevice device_of(EffectKind kind, std::uint64_t id = 1)
{
    EffectDevice device = EffectDevice::of(kind);
    device.id = DeviceId{id};
    return device;
}

// Plays notes into MIDI effects, a block at a time, and keeps what they make.
struct Player {
    DestinationValues values;
    NoteEffects effects;
    NoteTime time{.frames = block, .playing = true};
    std::uint64_t at = 0;
    Notes heard{};
    std::vector<std::pair<std::uint64_t, NoteExpression>> told{};
    std::array<bool, 128> sounds{};

    void add(const EffectDevice& device) { effects.add(device, values); }

    // `notes` in the order of their frames; `ticks`: how long those are, if that is known.
    void play(const Notes& notes, std::uint64_t until, double ticks = 0.0)
    {
        std::size_t next = 0;
        while (at < until) {
            std::vector<LiveMidiEvent> in;
            for (; next < notes.size() && notes[next].frame < at + block; ++next) {
                const NoteEvent& note = notes[next];
                in.push_back({.frame = static_cast<std::uint32_t>(note.frame - at),
                              .message = note.velocity != 0
                                             ? MidiMessage::note_on(0, note.pitch, note.velocity)
                                             : MidiMessage::note_off(0, note.pitch),
                              .ticks = note.velocity != 0 ? ticks : 0.0});
            }
            run(in);
        }
    }
    void run(const std::vector<LiveMidiEvent>& in)
    {
        if (effects.begins_anew()) { // as what plays them does
            for (std::uint8_t pitch = 0; pitch < sounds.size(); ++pitch) {
                if (std::exchange(sounds[pitch], false)) {
                    heard.push_back({at, pitch, 0});
                }
            }
        }
        std::uint32_t last = 0;
        for (const LiveMidiEvent& event : effects.run(in, time)) {
            if (event.message.is_note_expression()) {
                REQUIRE(event.frame >= last);
                REQUIRE(sounds[event.message.data1]); // never for one that does not
                last = event.frame;
                told.emplace_back(at + event.frame, event.message.note_expression());
                continue;
            }
            const bool on = starts_note(event);
            REQUIRE(event.frame >= last);
            REQUIRE(event.frame < block);
            REQUIRE(sounds[event.message.data1] != on); // each once
            sounds[event.message.data1] = on;
            last = event.frame;
            heard.push_back({at + event.frame, event.message.data1,
                             on ? event.message.data2 : std::uint8_t{0}});
        }
        at += block;
        time.halts = false;
    }
};

} // namespace evenflow::test
