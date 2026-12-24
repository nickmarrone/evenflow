// SPDX-License-Identifier: AGPL-3.0-or-later

// The gate that starts a Modulator (TOOL-47), on the frame it falls on (MOD-22), worked
// out by DestinationValues without rendering any audio.

#include <evenflow/engine/destination_values.hpp>
#include <evenflow/engine/envelope.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;

namespace {

// A thousand frames a second, so that a frame is a millisecond.
constexpr double frame_seconds = 0.001;
constexpr ModulationTime stopped{.seconds_per_frame = frame_seconds};
constexpr ModulationTime playing{.seconds_per_frame = frame_seconds, .playing = true};
constexpr ModulationTime starting{.seconds_per_frame = frame_seconds,
                                  .playing = true,
                                  .starts = true};
constexpr std::size_t longest = 256;
const ModulationDestination volume = TrackVolumeDestination{TrackId{1}};

// Linear, so that its values are easy to count: up in 10 ms, down to half in
// 10 ms, released in 10 ms.
Envelope counted()
{
    return {.attack_s = 0.010,
            .decay_s = 0.010,
            .release_s = 0.010,
            .sustain = 0.5,
            .attack_curve = 0.0,
            .decay_curve = 0.0,
            .release_curve = 0.0};
}

Modulator envelope(const Envelope& settings)
{
    return {.id = ModulatorId{1}, .kind = settings};
}

const ModulationSource notes = NoteValueSource{.track = TrackId{1}, .value = NoteValue::gate};

// One Destination from 0 to 1 at 0, which the Modulator moves by all of its
// output: its values are the Modulator's. `gate` is patched to what starts that.
struct Rig {
    DestinationValues values;
    DestinationValues::SourceIndex source = 0; // the gate
    DestinationValues::Index index = 0;

    explicit Rig(const Modulator& modulator, const std::optional<ModulationSource>& gate = notes,
                 const std::vector<Modulator>& others = {},
                 const std::vector<ModulationAmount>& more = {})
    {
        values.add_modulator(modulator);
        for (const Modulator& other : others) {
            values.add_modulator(other);
        }
        index = values.add(volume, DestinationRange{.min = 0.0, .max = 1.0});
        std::vector<ModulationAmount> amounts{{.id = AmountId{1},
                                               .source = ModulatorId{1},
                                               .destination = volume,
                                               .strength = 1.0}};
        if (gate) {
            if (!values.has(*gate)) {
                source = values.add_source(*gate);
            }
            amounts.push_back({.id = AmountId{2},
                               .source = *gate,
                               .destination = ModulatorSettingDestination{
                                   ModulatorId{1}, *gate_setting(modulator.kind)},
                               .strength = 1.0});
        }
        amounts.insert(amounts.end(), more.begin(), more.end());
        values.connect(amounts);
        values.reserve_block(longest, 1.0 / playing.seconds_per_frame);
        values.set_base(index, 0.0);
        // The Amount comes in.
        for (int n = 0; n < 4; ++n) {
            run(100, stopped);
        }
    }

    std::vector<double> run(std::size_t frames, const ModulationTime& time = playing)
    {
        values.run(frames, time, 0);
        const DestinationBlock block = values.at(index);
        std::vector<double> out;
        for (std::size_t n = 0; n < frames; ++n) {
            out.push_back(block.at(n));
        }
        return out;
    }
};

} // namespace

TEST_CASE("A note starts an envelope on its frame and holds it until it ends",
          "[engine][TOOL-47][MOD-22][ENV-1]")
{
    Rig rig(envelope(counted()));

    rig.values.press(rig.source, 30);
    const std::vector<double> first = rig.run(100);
    CHECK(first[30] == 0.0); // where it starts from
    CHECK(first[31] == Approx(0.1)); // a millisecond into its attack
    CHECK(first[40] == Approx(1.0));
    CHECK(first[50] == Approx(0.5)); // and decayed
    CHECK(first[99] == Approx(0.5)); // held

    rig.values.let_go(rig.source, 50);
    const std::vector<double> second = rig.run(100);
    CHECK(second[50] == Approx(0.5));
    CHECK(second[55] == Approx(0.25));
    CHECK(second[60] == Approx(0.0).margin(1e-12));
}

TEST_CASE("Presses inside a block are taken in the order of their frames", "[engine][MOD-22]")
{
    Rig rig(envelope(counted()));
    rig.values.let_go(rig.source, 70);
    rig.values.press(rig.source, 10);
    const std::vector<double> values = rig.run(100);
    CHECK(values[10] == 0.0);
    CHECK(values[20] == Approx(1.0));
    CHECK(values[70] == Approx(0.5));
    CHECK(values[75] == Approx(0.25)); // released at 70
}

TEST_CASE("A new note starts a shared envelope again, unless it is Legato",
          "[engine][ENV-7][TOOL-47]")
{
    Envelope settings = counted();
    settings.from_zero = true;
    SECTION("Without Legato")
    {
        Rig rig(envelope(settings));
        rig.values.press(rig.source, 0);
        rig.values.press(rig.source, 50);
        rig.values.let_go(rig.source, 80); // the first ends; the second holds it
        const std::vector<double> values = rig.run(100);
        CHECK(values[49] == Approx(0.5));
        CHECK(values[51] == Approx(0.1)); // from 0 again
        CHECK(values[99] == Approx(0.5));
        rig.values.let_go(rig.source, 0); // the last ends
        CHECK(rig.run(20)[10] == Approx(0.0).margin(1e-12));
    }
    SECTION("With Legato")
    {
        settings.legato = true;
        Rig rig(envelope(settings));
        rig.values.press(rig.source, 0);
        rig.values.press(rig.source, 50);
        rig.values.let_go(rig.source, 60);
        const std::vector<double> values = rig.run(100);
        CHECK(values[50] == Approx(0.5)); // not started again
        CHECK(values[99] == Approx(0.5)); // still held by the second
        rig.values.let_go(rig.source, 0);
        CHECK(rig.run(20)[10] == Approx(0.0).margin(1e-12));
    }
}

TEST_CASE("A soft note starts an envelope with a lower peak, if it says so",
          "[engine][ENV-6][TOOL-47]")
{
    Envelope settings = counted();
    settings.velocity = 1.0;
    Rig rig(envelope(settings));
    rig.values.press(rig.source, 0, 0.5);
    CHECK(rig.run(100)[10] == Approx(0.5).margin(0.01));
}

TEST_CASE("The transport starts an envelope it triggers and lets go of it as it stops",
          "[engine][TOOL-47]")
{
    Rig rig(envelope(counted()), TransportSource{});
    CHECK(rig.run(100, stopped)[99] == 0.0);
    const std::vector<double> started = rig.run(100, starting);
    CHECK(started[1] == Approx(0.1));
    CHECK(started[99] == Approx(0.5));
    CHECK(rig.run(100)[99] == Approx(0.5)); // held while it plays
    const std::vector<double> halted = rig.run(100, stopped);
    CHECK(halted[1] == Approx(0.45)); // released
    CHECK(halted[99] == Approx(0.0).margin(1e-12));

    // Playing on from somewhere else starts it again.
    Envelope from_zero = counted();
    from_zero.from_zero = true;
    Rig again(envelope(from_zero), TransportSource{});
    (void)again.run(100, starting);
    CHECK(again.run(100, starting)[1] == Approx(0.1));
}

TEST_CASE("With nothing in its gate only a hand starts an envelope", "[engine][TOOL-47]")
{
    Rig by_hand(envelope(counted()), std::nullopt);
    CHECK(by_hand.run(100, starting)[99] == 0.0); // the transport does nothing

    // The Retrigger control: held while it is held.
    by_hand.values.retrigger(ModulatorId{1}, true);
    CHECK(by_hand.run(100)[99] == Approx(0.5));
    by_hand.values.retrigger(ModulatorId{1}, false);
    CHECK(by_hand.run(100)[99] == Approx(0.0).margin(1e-12));
    by_hand.values.retrigger(ModulatorId{2}, true); // none of these
    CHECK(by_hand.run(100)[99] == 0.0);
}

TEST_CASE("A held envelope goes on across an edit as if there had been none",
          "[engine][TOOL-47][RT-2]")
{
    Rig before(envelope(counted()));
    before.values.press(before.source, 0);
    (void)before.run(100);
    Rig after(envelope(counted()));
    after.values.take_over_from(before.values);
    CHECK(after.run(100)[50] == Approx(0.5));
    after.values.let_go(after.source, 0); // the note that held it before the edit
    CHECK(after.run(100)[50] == Approx(0.0).margin(1e-12));
}

TEST_CASE("A free LFO starts its cycle again when its trigger is pressed", "[engine][TOOL-47]")
{
    const Modulator lfo{.id = ModulatorId{1},
                        .kind = Lfo{.waveform = LfoWaveform::ramp_up, .rate_hz = 10.0}};
    Rig rig(lfo);
    (void)rig.run(30);
    rig.values.press(rig.source, 10);
    const std::vector<double> values = rig.run(100);
    Rig fresh(lfo);
    fresh.values.press(fresh.source, 0);
    const std::vector<double> started = fresh.run(90);
    for (std::size_t n = 0; n < 90; ++n) {
        INFO("frame " << n);
        REQUIRE(values[n + 10] == Approx(started[n]));
    }
}

TEST_CASE("An LFO starts an envelope on the frame its wave goes up", "[engine][cv][TOOL-47][MOD-22]")
{
    // A square of 10 Hz, high in the first half of each 100 frames: 5 V and -5 V.
    const Modulator square{.id = ModulatorId{2},
                           .kind = Lfo{.waveform = LfoWaveform::square, .rate_hz = 10.0}};
    Envelope settings = counted();
    settings.from_zero = true;
    Rig rig(envelope(settings), ModulationSource{ModulatorId{2}}, {square});
    std::vector<double> values = rig.run(200);
    // Where it leaves 0 is one frame after its start, each time.
    std::vector<std::size_t> starts;
    for (std::size_t n = 1; n < values.size(); ++n) {
        if (values[n - 1] == 0.0 && values[n] > 0.0) {
            starts.push_back(n - 1);
        }
    }
    REQUIRE(starts.size() == 2);
    CHECK(starts[1] - starts[0] == 100);
    CHECK(values[starts[1] + 1] == Approx(0.1));
    CHECK(values[starts[1] + 10] == Approx(1.0));
    CHECK(values[starts[1] + 45] == Approx(0.5)); // held
    CHECK(values[starts[1] + 55] == Approx(0.25)); // and let go half a cycle on
}

TEST_CASE("A hand starts an envelope that a cable holds", "[engine][cv][TOOL-47]")
{
    Envelope settings = counted();
    settings.from_zero = true;
    Rig rig(envelope(settings));
    rig.values.press(rig.source, 0);
    CHECK(rig.run(50)[49] == Approx(0.5));
    rig.values.retrigger(ModulatorId{1}, true);
    CHECK(rig.run(50)[1] == Approx(0.1)); // from 0 again
    rig.values.retrigger(ModulatorId{1}, false);
    CHECK(rig.run(50)[49] == Approx(0.5)); // the note still holds it
    rig.values.let_go(rig.source, 0);
    CHECK(rig.run(50)[49] == Approx(0.0).margin(1e-12));
}

TEST_CASE("What is patched to an envelope's Gate Velocity stands in for the notes'",
          "[engine][cv][TOOL-47][ENV-6]")
{
    Envelope settings = counted();
    settings.velocity = 1.0;
    Rig rig(envelope(settings), notes, {},
            {{.id = AmountId{3},
              .source = MacroId{7},
              .destination = ModulatorSettingDestination{ModulatorId{1},
                                                         EnvelopeSetting::gate_velocity},
              .strength = 0.3}});
    rig.values.press(rig.source, 0, 0.9);
    CHECK(rig.run(20)[10] == Approx(0.9).margin(0.01)); // no such Macro: the notes'

    const Modulator still{.id = ModulatorId{3},
                          .kind = Lfo{.waveform = LfoWaveform::square, .rate_hz = 0.01}};
    Rig other(envelope(settings), notes, {still},
              {{.id = AmountId{3},
                .source = ModulatorId{3},
                .destination = ModulatorSettingDestination{ModulatorId{1},
                                                           EnvelopeSetting::gate_velocity},
                .strength = 0.6}});
    other.values.press(other.source, 0, 0.9);
    CHECK(other.run(20)[10] == Approx(0.3).margin(0.01)); // 5 V, of which 60 % come
}
