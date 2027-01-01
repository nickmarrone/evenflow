// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Notes of any pitch for what knows only keys (SCL-6): each goes on a channel of its own, with
// the nearest key and a bend. The first channel is left for what goes for all of them. Trivially
// copyable, so it goes from one graph to the next. Audio thread only.

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_note.hpp>
#include <evenflow/engine/realtime.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

class BendChannels {
public:
    static constexpr std::size_t count = 15;
    static constexpr std::uint8_t for_all = 0; // the channel

    // What a note is known by where it comes from.
    using Key = std::uint16_t;
    struct Place {
        std::uint8_t channel = 0;
        std::uint8_t pitch = 0;
    };

    // Where the note is that started as `key` and has not ended; null if it has no channel.
    [[nodiscard]] const Place* find(Key key) const noexcept EVENFLOW_REALTIME
    {
        for (const Channel& each : channels_) {
            if (each.held && each.key == key) {
                return &each.place;
            }
        }
        return nullptr;
    }
    [[nodiscard]] bool full() const noexcept EVENFLOW_REALTIME
    {
        return std::all_of(channels_.begin(), channels_.end(),
                           [](const Channel& each) noexcept { return each.held; });
    }
    // Of those held, the one that started first: what ends when another has no channel left.
    [[nodiscard]] Key oldest() const noexcept EVENFLOW_REALTIME
    {
        return std::min_element(channels_.begin(), channels_.end(), Before{true})->key;
    }

    // Starts a note that sounds at `pitch`, with a fraction, on the channel that has been
    // silent for longest, and sends `bend` the bend that goes before it. Not if full().
    template <typename Send>
    Place start(Key key, double pitch, double range, const Send& bend) noexcept EVENFLOW_REALTIME
    {
        Channel& to = *std::min_element(channels_.begin(), channels_.end(), Before{false});
        const double nearest = std::clamp(std::round(pitch), 0.0,
                                          static_cast<double>(MidiNote::max_pitch));
        to.held = true;
        to.used = true;
        to.key = key;
        to.since = ++time_;
        to.place.pitch = static_cast<std::uint8_t>(nearest);
        to.place.channel = static_cast<std::uint8_t>(1 + (&to - channels_.data()));
        to.off = range > 0.0 ? (pitch - nearest) / range : 0.0;
        bend(bend_of(to));
        return to.place;
    }
    void end(Key key) noexcept EVENFLOW_REALTIME
    {
        for (Channel& each : channels_) {
            if (each.held && each.key == key) {
                each.held = false;
                each.since = ++time_;
            }
        }
    }
    // All of them are bent together, from -1 to 1 of the range.
    template <typename Send>
    void bend_all(double by, const Send& bend) noexcept EVENFLOW_REALTIME
    {
        by_ = by;
        for (const Channel& each : channels_) {
            if (each.used) {
                bend(bend_of(each));
            }
        }
    }
    // Puts the channels back in the middle, once no note is held, for notes that go as they are.
    template <typename Send>
    void leave(const Send& bend) noexcept EVENFLOW_REALTIME
    {
        if (time_ == 0
            || std::any_of(channels_.begin(), channels_.end(),
                           [](const Channel& each) noexcept { return each.held; })) {
            return;
        }
        for (const Channel& each : channels_) {
            if (each.used) {
                bend(MidiMessage::pitch_bend(each.place.channel, MidiMessage::no_bend));
            }
        }
        *this = {};
    }

private:
    struct Channel {
        bool held = false;
        bool used = false;
        Key key = 0;
        Place place{};
        double off = 0.0; // the bend that is the note's own
        std::uint64_t since = 0; // when it started or ended last
    };
    // Those that are `held` or not first, and of those the one that has been so for longest.
    struct Before {
        bool held = false;
        bool operator()(const Channel& a, const Channel& b) const noexcept EVENFLOW_REALTIME
        {
            return a.held != b.held ? a.held == held : a.since < b.since;
        }
    };
    [[nodiscard]] MidiMessage bend_of(const Channel& of) const noexcept EVENFLOW_REALTIME
    {
        const double bend = std::clamp(of.off + by_, -1.0, 1.0);
        const long steps = std::lround(bend * (bend < 0.0 ? 8192.0 : 8191.0));
        return MidiMessage::pitch_bend(of.place.channel,
                                       MidiMessage::no_bend + static_cast<int>(steps));
    }

    std::array<Channel, count> channels_{};
    std::uint64_t time_ = 0;
    double by_ = 0.0;
};

} // namespace evenflow::engine
