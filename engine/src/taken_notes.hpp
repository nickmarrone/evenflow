// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The notes that reach the MIDI effects of a Layer in a block, from whoever plays it: its
// track, others that send there, and cables. Each player's come in the order of their frames,
// one player after the other; here they become one list, in which a pitch that two play sounds
// until the last of them lets go. Audio thread only, once made.

#include "live_midi.hpp"

#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace evenflow::engine {

class TakenNotes {
public:
    // Off the audio thread.
    void prepare()
    {
        taken_.resize(capacity);
        merged_.resize(capacity);
    }

    // What comes after the block's were read is for the next one, at its start.
    void begin_block() noexcept EVENFLOW_REALTIME { read_ = false; }
    // False if there is no room for the note.
    [[nodiscard]] bool note_on(TrackId from, std::uint8_t pitch, std::uint8_t velocity,
                               std::uint32_t frame, double tune, double ticks) noexcept
        EVENFLOW_REALTIME
    {
        if (size_ >= capacity / 2) { // the rest is for the ends
            return false;
        }
        add({.event = {.frame = frame,
                       .message = MidiMessage::note_on(0, pitch, velocity),
                       .tune = tune,
                       .ticks = ticks},
             .from = from});
        return true;
    }
    void note_off(TrackId from, std::uint8_t pitch, std::uint32_t frame,
                  std::uint8_t release = MidiNote::usual_release) noexcept EVENFLOW_REALTIME
    {
        add({.event = {.frame = frame, .message = MidiMessage::note_off(0, pitch, release)},
             .from = from});
    }
    void control(const MidiMessage& message, std::uint32_t frame) noexcept EVENFLOW_REALTIME
    {
        if (size_ < capacity / 2) {
            add({.event = {.frame = frame, .message = message.on_channel(0)}, .from = {}});
        }
    }

    // All of them, in the order of their frames. An end that nobody's start came before does
    // nothing.
    [[nodiscard]] std::span<const LiveMidiEvent> read() noexcept EVENFLOW_REALTIME
    {
        std::size_t count = 0;
        for (std::size_t n = 0; n < size_; ++n) {
            const Taken& taken = taken_[n];
            const std::uint8_t pitch = taken.event.message.data1;
            if (taken.event.message.is_note()) {
                const auto end = held_.begin() + static_cast<std::ptrdiff_t>(held_count_);
                const auto same = std::find(held_.begin(), end, Held{taken.from, pitch});
                if (taken.event.message.is_note_on()) {
                    if (same == end) {
                        if (held_count_ == held_.size()) {
                            continue;
                        }
                        held_[held_count_++] = {taken.from, pitch};
                    }
                } else {
                    if (same == end) {
                        continue;
                    }
                    *same = held_[--held_count_];
                    if (std::any_of(held_.begin(),
                                    held_.begin() + static_cast<std::ptrdiff_t>(held_count_),
                                    [pitch](const Held& held) noexcept EVENFLOW_REALTIME {
                                        return held.pitch == pitch;
                                    })) {
                        continue;
                    }
                }
            }
            merged_[count++] = taken.event;
        }
        size_ = 0;
        read_ = true;
        return std::span<const LiveMidiEvent>(merged_.data(), count);
    }

    void clear() noexcept EVENFLOW_REALTIME { size_ = held_count_ = 0; }
    void take_over_from(TakenNotes& old) noexcept EVENFLOW_REALTIME
    {
        held_ = old.held_;
        held_count_ = old.held_count_;
        old.clear();
    }

private:
    static constexpr std::size_t capacity = 4096;

    struct Taken {
        LiveMidiEvent event;
        TrackId from{};
    };
    struct Held {
        TrackId from{};
        std::uint8_t pitch = 0;
        friend bool operator==(const Held&, const Held&) = default;
    };

    void add(Taken taken) noexcept EVENFLOW_REALTIME
    {
        if (size_ == taken_.size()) {
            return;
        }
        if (read_) {
            taken.event.frame = 0;
        }
        std::size_t place = size_++;
        for (; place > 0 && taken_[place - 1].event.frame > taken.event.frame; --place) {
            taken_[place] = taken_[place - 1];
        }
        taken_[place] = taken;
    }

    std::vector<Taken> taken_;
    std::vector<LiveMidiEvent> merged_;
    std::size_t size_ = 0;
    std::array<Held, 256> held_{}; // the first held_count_ of them
    std::size_t held_count_ = 0;
    bool read_ = false;
};

} // namespace evenflow::engine
