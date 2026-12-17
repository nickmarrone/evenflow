// SPDX-License-Identifier: AGPL-3.0-or-later

// The delay of what a hardware MIDI port sends (LAT-1, LAT-2, MID-11).

#include <evenflow/engine/midi_buffer.hpp>
#include <evenflow/engine/midi_delay.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

using evenflow::engine::MidiBuffer;
using evenflow::engine::MidiDelay;
using evenflow::engine::MidiMessage;
using evenflow::engine::MidiSourceDelay;

namespace {

using Sent = std::vector<std::pair<std::uint64_t, MidiMessage>>;
// Asked for by a source (MidiEvent::source).
struct Tagged {
    std::uint64_t frame = 0;
    MidiMessage message;
    std::uint32_t source = 0;
};

MidiMessage on(std::uint8_t pitch)
{
    return MidiMessage::note_on(0, pitch, 100);
}
MidiMessage off(std::uint8_t pitch)
{
    return MidiMessage::note_off(0, pitch);
}

// A port behind a delay, on a count of frames of its own.
struct Port {
    explicit Port(std::size_t capacity = MidiDelay::default_capacity) : delay(capacity) {}

    // Runs a block in which these messages are asked for, on frames of the block.
    void block(std::uint32_t frames, std::size_t latency, const Sent& asked = {})
    {
        buffer.clear();
        for (const auto& [frame, message] : asked) {
            REQUIRE(buffer.push(static_cast<std::uint32_t>(frame), message));
        }
        delay.process(buffer, frames, latency);
        take(frames);
    }
    void block(std::uint32_t frames, std::size_t latency, const std::vector<Tagged>& asked,
               std::span<const MidiSourceDelay> sources)
    {
        buffer.clear();
        for (const Tagged& event : asked) {
            REQUIRE(buffer.push(static_cast<std::uint32_t>(event.frame), event.message,
                                event.source));
        }
        delay.process(buffer, frames, latency, sources);
        take(frames);
    }
    void finish()
    {
        buffer.clear();
        delay.finish(buffer);
        take(1);
    }
    void take(std::uint32_t frames)
    {
        for (const auto& event : buffer.events()) {
            REQUIRE(event.frame < frames);
            REQUIRE(event.source == 0); // what leaves names no track
            sent.emplace_back(now + event.frame, event.message);
        }
        now += frames;
    }

    MidiDelay delay;
    MidiBuffer buffer;
    std::uint64_t now = 0;
    Sent sent;
};

} // namespace

TEST_CASE("A MIDI delay sends every message as late as it is told", "[engine][LAT-1][SYNC-6]")
{
    const std::size_t latency =
        GENERATE(std::size_t{0}, std::size_t{1}, std::size_t{64}, std::size_t{1000});
    CAPTURE(latency);
    Port port;
    port.block(64, latency, {{0, on(60)}, {63, off(60)}, {63, on(60)}});
    port.block(17, latency, {{16, off(60)}});
    for (int n = 0; n < 30; ++n) {
        port.block(64, latency);
    }
    CHECK(port.sent
          == Sent{{latency, on(60)}, {63 + latency, off(60)}, {63 + latency, on(60)},
                  {80 + latency, off(60)}});
}

TEST_CASE("What is overdue when a MIDI delay shrinks leaves at once, in order",
          "[engine][LAT-2]")
{
    Port port;
    port.block(64, 100, {{0, on(60)}, {10, off(60)}, {60, on(61)}});
    port.block(64, 20, {{5, off(61)}});
    CHECK(port.sent == Sent{{64, on(60)}, {64, off(60)}, {80, on(61)}, {89, off(61)}});
}

TEST_CASE("What waits when a MIDI delay grows waits longer", "[engine][LAT-2]")
{
    Port port;
    port.block(64, 0, {{0, on(60)}});
    port.block(64, 100, {{0, off(60)}});
    port.block(64, 200);
    port.block(64, 200);
    port.block(64, 200);
    CHECK(port.sent == Sent{{0, on(60)}, {264, off(60)}});
}

TEST_CASE("As the engine stops, waiting notes end and none starts", "[engine][LAT-1][MID-11]")
{
    Port port;
    port.block(64, 100, {{0, on(60)}, {50, off(60)}, {60, on(61)}});
    port.block(64, 100);
    REQUIRE(port.sent == Sent{{100, on(60)}});
    port.finish();
    CHECK(port.sent == Sent{{100, on(60)}, {128, off(60)}});
    port.block(64, 100);
    port.block(1000, 100);
    CHECK(port.sent.size() == 2);
}

TEST_CASE("As the engine stops, no waiting clock leaves but its Stop", "[engine][LAT-1][SYNC-1]")
{
    Port port;
    port.block(64, 100, {{0, MidiMessage::start()},
                         {0, MidiMessage::clock()},
                         {20, MidiMessage::stop()},
                         {30, MidiMessage::song_position(4)},
                         {40, MidiMessage::continue_playing()},
                         {40, MidiMessage::clock()}});
    port.finish();
    CHECK(port.sent == Sent{{64, MidiMessage::stop()}});
}

TEST_CASE("A MIDI delay that is full sends the oldest early and loses nothing",
          "[engine][LAT-1][MID-11]")
{
    Port port(2);
    port.block(64, 1000, {{0, on(60)}, {1, on(61)}, {2, off(60)}, {3, off(61)}});
    CHECK(port.sent == Sent{{63, on(60)}, {63, on(61)}});
    port.block(2000, 1000);
    CHECK(port.sent == Sent{{63, on(60)}, {63, on(61)}, {1002, off(60)}, {1003, off(61)}});
}

TEST_CASE("Each source waits for its own delay as well", "[engine][TRK-30][LAT-1]")
{
    Port port;
    const std::vector<MidiSourceDelay> sources{{.source = 7, .frames = 30},
                                               {.source = 8, .frames = -10}};
    port.block(64, 10,
               {{.frame = 0, .message = on(60), .source = 7},
                {.frame = 0, .message = on(61), .source = 8},
                {.frame = 0, .message = on(62), .source = 9}},
               sources);
    port.block(64, 10, {}, sources);
    CHECK(port.sent == Sent{{0, on(61)}, {10, on(62)}, {40, on(60)}});
}

TEST_CASE("A source whose delay shrinks keeps the order of its messages",
          "[engine][TRK-30][LAT-2][MID-11]")
{
    Port port;
    const std::vector<MidiSourceDelay> long_one{{.source = 7, .frames = 200}};
    port.block(64, 0, {{.frame = 0, .message = on(60), .source = 7}}, long_one);
    // Its note off comes with no delay: it may not leave before its note on.
    port.block(64, 0, {{.frame = 0, .message = off(60), .source = 7}}, {});
    for (int n = 0; n < 4; ++n) {
        port.block(64, 0);
    }
    CHECK(port.sent == Sent{{200, on(60)}, {200, off(60)}});
}
