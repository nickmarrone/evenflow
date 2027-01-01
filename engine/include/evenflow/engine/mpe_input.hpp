// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/note_expression.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

// What comes in on a MIDI port, with the notes of an MPE controller put together from their
// channels (MPE-1): the notes of a zone come out on its first channel, and what was sent for the
// channel of one as the expression of that note. Without a zone everything is passed on, but
// for a key's own pressure, which is the Pressure of its note (MPE-2).
//
// Audio thread only, once made.
class MpeInput {
public:
    static constexpr int default_note_range = 48;
    static constexpr int default_zone_range = 2;

    // Notes on `channels` channels above the first one, from 0, or with `upper` below the last.
    struct Zone {
        std::uint8_t channels = 0; // 0: there is none
        double note_range = default_note_range; // in semitones
        double zone_range = default_zone_range;

        friend constexpr bool operator==(const Zone&, const Zone&) noexcept = default;
    };

    // Set to MPE it has the lower zone with every channel, until the controller says something
    // else. Off it has none, until the controller does.
    explicit MpeInput(bool mpe = false) noexcept;

    [[nodiscard]] const Zone& lower() const noexcept { return lower_; }
    [[nodiscard]] const Zone& upper() const noexcept { return upper_; }

    // Takes a channel message. `message(const MidiMessage&)` gets those to pass on, and
    // `expression(const NoteExpression&, channel)` what a note that sounds on that channel has
    // from now on. What a note starts with comes right after its start, unless it is neutral.
    // Fit for the audio thread as far as the two are, which is why it has no EVENFLOW_REALTIME of
    // its own: a MIDI file is read through it too, into lists that grow.
    template <typename Message, typename Expression>
    void take(const MidiMessage& in, const Message& message, const Expression& expression) noexcept
    {
        const std::uint8_t channel = in.channel();
        if (follow_settings(in)) {
            // Notes of a zone that changes would never end.
            for (std::size_t pitch = 0; pitch < pitches; ++pitch) {
                for (const std::uint8_t first : {lower_channel, upper_channel}) {
                    if (played_by(first)[pitch] != nobody) {
                        played_by(first)[pitch] = nobody;
                        message(MidiMessage::note_off(first, static_cast<std::uint8_t>(pitch)));
                    }
                }
            }
            return;
        }
        const Zone* const zone = zone_of(channel);
        if (zone == nullptr || channel == first_of(*zone)) {
            if (in.is_note_expression()) {
                expression(NoteExpression{NoteExpressionKind::pressure, in.data1, in.data2 / 127.0},
                           channel);
            } else if (zone == nullptr || !sets_something(in)) {
                message(in);
            }
            return;
        }
        const std::uint8_t first = first_of(*zone);
        auto& players = played_by(first);
        Channel& state = channels_[channel];
        const auto tell = [&](NoteExpressionKind kind) {
            for (std::size_t pitch = 0; pitch < pitches; ++pitch) {
                if (players[pitch] == channel) {
                    expression(NoteExpression{kind, static_cast<std::uint8_t>(pitch),
                                              state.value(kind, *zone)},
                               first);
                }
            }
        };
        if (in.is_note_on() && in.data2 > 0) {
            players[in.data1] = channel;
            message(in.on_channel(first));
            for (const auto kind : {NoteExpressionKind::bend, NoteExpressionKind::pressure,
                                    NoteExpressionKind::slide}) {
                if (const double value = state.value(kind, *zone); value != neutral(kind)) {
                    expression(NoteExpression{kind, in.data1, value}, first);
                }
            }
        } else if (in.is_note_off() || in.is_note_on()) {
            // One that started since on another channel goes on.
            if (players[in.data1] == channel) {
                players[in.data1] = nobody;
                message(in.on_channel(first));
            }
        } else if (in.is_pitch_bend()) {
            state.bend = in.bend();
            tell(NoteExpressionKind::bend);
        } else if (in.is_channel_pressure()) {
            state.pressure = in.data1;
            tell(NoteExpressionKind::pressure);
        } else if (in.is_control_change() && in.data1 == slide_controller) {
            state.slide = in.data2;
            tell(NoteExpressionKind::slide);
        } else if (in.is_note_expression() && players[in.data1] == channel) {
            expression(NoteExpression{NoteExpressionKind::pressure, in.data1, in.data2 / 127.0},
                       first);
        }
    }

private:
    static constexpr std::size_t pitches = 128;
    static constexpr std::uint8_t nobody = 0xFF;
    static constexpr std::uint8_t slide_controller = 74;
    static constexpr std::uint8_t lower_channel = 0;
    static constexpr std::uint8_t upper_channel = 15;
    static constexpr std::uint16_t no_setting = 0x3FFF;

    struct Channel {
        double bend = 0.0; // of its range
        std::uint8_t pressure = 0;
        std::uint8_t slide = 64;
        std::uint16_t setting = no_setting; // which registered parameter its data is for

        [[nodiscard]] double value(NoteExpressionKind kind, const Zone& zone) const noexcept
            EVENFLOW_REALTIME
        {
            switch (kind) {
            case NoteExpressionKind::bend:
                return bend * zone.note_range;
            case NoteExpressionKind::pressure:
                return pressure / 127.0;
            case NoteExpressionKind::slide:
                break;
            }
            // 64 is the middle, and both ends are reached.
            return slide <= 64 ? slide / 128.0 : 0.5 + (slide - 64) / 126.0;
        }
    };

    [[nodiscard]] const Zone* zone_of(std::uint8_t channel) const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] std::uint8_t first_of(const Zone& zone) const noexcept EVENFLOW_REALTIME
    {
        return &zone == &lower_ ? lower_channel : upper_channel;
    }
    [[nodiscard]] std::array<std::uint8_t, pitches>& played_by(std::uint8_t first) noexcept
        EVENFLOW_REALTIME
    {
        return first == lower_channel ? lower_players_ : upper_players_;
    }
    // Of a registered parameter: which, and its value.
    [[nodiscard]] static bool sets_something(const MidiMessage& in) noexcept EVENFLOW_REALTIME;
    // Takes what sets zones and ranges. Whether the zones are others now.
    [[nodiscard]] bool follow_settings(const MidiMessage& in) noexcept EVENFLOW_REALTIME;
    void set_zone(bool upper, std::uint8_t channels) noexcept EVENFLOW_REALTIME;

    Zone lower_{};
    Zone upper_{};
    std::array<Channel, 16> channels_{};
    // Which channel's note sounds at each pitch.
    std::array<std::uint8_t, pitches> lower_players_{};
    std::array<std::uint8_t, pitches> upper_players_{};
};

} // namespace evenflow::engine
