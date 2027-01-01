// SPDX-License-Identifier: AGPL-3.0-or-later

// The notes of an MPE controller, put together from their channels (MPE-1, MPE-2).

#include <evenflow/engine/mpe_input.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <initializer_list>
#include <vector>

using namespace evenflow::engine;
using Catch::Approx;
using Kind = NoteExpressionKind;

namespace {

struct Told {
    std::vector<MidiMessage> messages;
    std::vector<NoteExpression> expressions;
};

Told take(MpeInput& input, std::initializer_list<MidiMessage> messages)
{
    Told told;
    for (const MidiMessage& each : messages) {
        input.take(
            each, [&told](const MidiMessage& message) { told.messages.push_back(message); },
            [&told](const NoteExpression& one, std::uint8_t /*channel*/) {
                told.expressions.push_back(one);
            });
    }
    return told;
}

// What sets the registered parameter `setting` on a channel.
Told set(MpeInput& input, std::uint8_t channel, std::uint8_t setting, std::uint8_t value)
{
    return take(input, {MidiMessage::control_change(channel, 101, 0),
                        MidiMessage::control_change(channel, 100, setting),
                        MidiMessage::control_change(channel, 6, value)});
}

} // namespace

TEST_CASE("Each note of an MPE controller has the bend, pressure and slide of its channel",
          "[engine][MPE-1][MPE-2]")
{
    MpeInput input(true);
    CHECK(input.lower() == MpeInput::Zone{.channels = 15});
    const Told chord = take(input, {MidiMessage::pitch_bend(1, 0), MidiMessage::note_on(1, 60, 90),
                                    MidiMessage::note_on(2, 64, 80)});
    // Both on the zone's first channel, and the first is bent as it starts.
    CHECK(chord.messages
          == std::vector{MidiMessage::note_on(0, 60, 90), MidiMessage::note_on(0, 64, 80)});
    REQUIRE(chord.expressions.size() == 1);
    CHECK(chord.expressions[0] == NoteExpression{Kind::bend, 60, -48.0});

    const Told moved = take(input, {MidiMessage::pitch_bend(2, 16'383),
                                    MidiMessage::channel_pressure(1, 127),
                                    MidiMessage::control_change(2, 74, 127),
                                    MidiMessage::control_change(2, 74, 0),
                                    MidiMessage::control_change(2, 74, 64)});
    CHECK(moved.messages.empty());
    CHECK(moved.expressions
          == std::vector<NoteExpression>{{Kind::bend, 64, 48.0},
                                         {Kind::pressure, 60, 1.0},
                                         {Kind::slide, 64, 1.0},
                                         {Kind::slide, 64, 0.0},
                                         {Kind::slide, 64, 0.5}});

    // With its release velocity; and then its channel moves nothing.
    CHECK(take(input, {MidiMessage::note_off(1, 60, 33)}).messages
          == std::vector{MidiMessage::note_off(0, 60, 33)});
    CHECK(take(input, {MidiMessage::pitch_bend(1, 9'000)}).expressions.empty());
    // What is for the whole zone is passed on.
    CHECK(take(input, {MidiMessage::pitch_bend(0, 9'000)}).messages.size() == 1);
}

TEST_CASE("A pitch that starts again on another channel is not ended by the first",
          "[engine][MPE-2]")
{
    MpeInput input(true);
    take(input, {MidiMessage::note_on(1, 60, 90), MidiMessage::note_on(2, 60, 90)});
    CHECK(take(input, {MidiMessage::note_off(1, 60)}).messages.empty());
    CHECK(take(input, {MidiMessage::note_on(2, 60, 0)}).messages.size() == 1);
}

TEST_CASE("The zones and ranges that a controller tells are taken from it", "[engine][MPE-1]")
{
    MpeInput input; // not set to MPE
    CHECK(input.lower().channels == 0);
    // Seven channels from below, and five from above.
    set(input, 0, 6, 7);
    set(input, 15, 6, 5);
    CHECK(input.lower().channels == 7);
    CHECK(input.upper().channels == 5);
    // A range that one channel of notes is given is all of theirs.
    set(input, 3, 0, 24);
    set(input, 0, 0, 12);
    CHECK(input.lower() == MpeInput::Zone{.channels = 7, .note_range = 24.0, .zone_range = 12.0});
    CHECK(input.upper().note_range == 48.0);
    take(input, {MidiMessage::control_change(3, 38, 50)});
    CHECK(input.lower().note_range == Approx(24.5));
    set(input, 3, 0, 24);

    const Told both = take(input, {MidiMessage::note_on(1, 60, 90), MidiMessage::note_on(14, 72, 90),
                                   MidiMessage::note_on(8, 50, 90), // of neither
                                   MidiMessage::pitch_bend(1, 16'383),
                                   MidiMessage::pitch_bend(14, 16'383)});
    CHECK(both.messages
          == std::vector{MidiMessage::note_on(0, 60, 90), MidiMessage::note_on(15, 72, 90),
                         MidiMessage::note_on(8, 50, 90)});
    CHECK(both.expressions
          == std::vector<NoteExpression>{{Kind::bend, 60, 24.0}, {Kind::bend, 72, 48.0}});

    // One that grows takes the other's channels, and what sounds is ended.
    const Told grown = set(input, 0, 6, 12);
    CHECK(grown.messages.size() == 2);
    CHECK(input.lower() == MpeInput::Zone{.channels = 12});
    CHECK(input.upper().channels == 2);
    set(input, 0, 6, 15);
    CHECK(input.upper().channels == 0);
    // And it can say that it is none.
    set(input, 0, 6, 0);
    CHECK(input.lower().channels == 0);
    CHECK(take(input, {MidiMessage::note_on(1, 60, 90)}).messages
          == std::vector{MidiMessage::note_on(1, 60, 90)});
}

TEST_CASE("Any controller's pressure for a key is the Pressure of its note", "[engine][MPE-2]")
{
    MpeInput input;
    const Told told = take(input, {MidiMessage::note_on(4, 60, 90), MidiMessage{0xA4, 60, 127},
                                   MidiMessage::pitch_bend(4, 0),
                                   MidiMessage::control_change(4, 74, 3)});
    CHECK(told.expressions == std::vector<NoteExpression>{{Kind::pressure, 60, 1.0}});
    // And all else is as it was.
    CHECK(told.messages.size() == 3);
}
