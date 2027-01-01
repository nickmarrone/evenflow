// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The pitches that sound at one place, told by the audio thread to the UI thread. A note that
// is over before the window looks is seen all the same.

#include "live_midi.hpp"
#include "note_effect.hpp"

#include <evenflow/engine/midi_effect_notes.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace evenflow::engine {

class NotesSeen {
public:
    // Audio thread: the events of a block.
    void follow(std::span<const LiveMidiEvent> events) noexcept EVENFLOW_REALTIME
    {
        for (const LiveMidiEvent& event : events) {
            if (event.message.is_controller()) {
                continue;
            }
            const std::size_t word = event.message.data1 / bits;
            const std::uint64_t bit = std::uint64_t{1} << (event.message.data1 % bits);
            if (starts_note(event)) {
                sounds_[word] |= bit;
                seen_[word].fetch_or(bit, std::memory_order_relaxed);
            } else {
                sounds_[word] &= ~bit;
            }
        }
        for (std::size_t word = 0; word < words; ++word) {
            now_[word].store(sounds_[word], std::memory_order_relaxed);
        }
    }
    void clear() noexcept EVENFLOW_REALTIME
    {
        sounds_ = {};
        follow({});
    }

    // UI thread.
    [[nodiscard]] MidiEffectNotes::Pitches take() noexcept
    {
        MidiEffectNotes::Pitches all;
        for (std::size_t word = 0; word < words; ++word) {
            const std::uint64_t its = seen_[word].exchange(0, std::memory_order_relaxed)
                                      | now_[word].load(std::memory_order_relaxed);
            for (std::size_t bit = 0; bit < bits; ++bit) {
                all[word * bits + bit] = (its >> bit & 1U) != 0;
            }
        }
        return all;
    }

private:
    static constexpr std::size_t bits = 64;
    static constexpr std::size_t words = 2;
    std::array<std::uint64_t, words> sounds_{};
    std::array<std::atomic<std::uint64_t>, words> now_{};
    std::array<std::atomic<std::uint64_t>, words> seen_{};
};

} // namespace evenflow::engine
