// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The MIDI effects that stand before an Instrument, in a track's chain or a Layer's (MFX-1), one
// after the other. In their order they take the block's notes, each what the one before it made.
//
// What sounds past them is not theirs to end: where one is added, taken out, moved or switched,
// all of it is ended there, they forget what they did, and the keys that are still down go in
// anew (MFX-2). So nothing hangs, whatever an effect was in the middle of.

#include "note_effect.hpp"
#include "notes_seen.hpp"

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/devices.hpp>
#include <evenflow/engine/realtime.hpp>

#include <atomic>
#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace evenflow::engine {

class NoteEffects {
public:
    // UI thread: one more, after the others. Its settings join `destinations`.
    void add(const EffectDevice& device, DestinationValues& destinations);
    [[nodiscard]] bool empty() const noexcept EVENFLOW_REALTIME { return effects_.empty(); }
    // Sets those of its settings that a graph is not made for anew.
    void set(const EffectDevice& device) noexcept;

    // What goes through the one of this Device, if it is one of them.
    [[nodiscard]] std::optional<MidiEffectNotes> seen(DeviceId device) noexcept;

    // Audio thread.
    void set_bases(DestinationValues& destinations) const noexcept EVENFLOW_REALTIME;
    // Its settings for the next block, as modulation left them at the end of the last one.
    void read_settings(const DestinationValues& destinations) noexcept EVENFLOW_REALTIME;
    // Goes on from those of the graph that is replaced, in the same place.
    void take_over_from(NoteEffects& old) noexcept EVENFLOW_REALTIME;
    // Whether all that sounds past them has to end before the next block.
    [[nodiscard]] bool begins_anew() const noexcept EVENFLOW_REALTIME { return anew_; }
    // What they make of a block's notes, for which `in` need not be in order itself.
    [[nodiscard]] std::span<const LiveMidiEvent>
    run(std::span<const LiveMidiEvent> in, const NoteTime& time) noexcept EVENFLOW_REALTIME;
    // Forgets every note: they have been ended.
    void clear() noexcept EVENFLOW_REALTIME;

private:
    struct Each {
        DeviceId id{};
        const EffectType* type = nullptr;
        bool enabled = true;
        std::vector<std::size_t> settings; // among the DestinationValues, or no_destination
        std::vector<std::atomic<double>> bases;
        std::vector<double> values;
        std::unique_ptr<NoteEffect> effect;
        std::unique_ptr<NoteWriter> out;
        std::unique_ptr<NotesSeen> seen_in = std::make_unique<NotesSeen>();
        std::unique_ptr<NotesSeen> seen_out = std::make_unique<NotesSeen>();
        std::unique_ptr<std::atomic<std::int32_t>> step =
            std::make_unique<std::atomic<std::int32_t>>(-1); // or none
    };
    static constexpr std::size_t no_destination = static_cast<std::size_t>(-1);

    struct Held {
        std::uint8_t velocity = 0; // 0: its key is up
        double tune = 0.0;
        double ticks = 0.0;
        KeyExpression expression{};
    };

    std::vector<Each> effects_;
    NoteTape in_;
    std::array<Held, MidiNote::max_pitch + 1U> held_{};
    bool anew_ = false;
};

} // namespace evenflow::engine
