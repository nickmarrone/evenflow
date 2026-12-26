// SPDX-License-Identifier: AGPL-3.0-or-later

// What the engine tells the Scope (TOOL-61 to TOOL-65), against what leaves at the outputs.

#include "output_tap.hpp"
#include "wav_writer.hpp"
#include "../support/device.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/hardware_cv_out.hpp>
#include <evenflow/engine/loopback_device.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/scope_feed.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::Tap;
using evenflow::test::TempFolder;
using Catch::Matchers::WithinAbs;
using evenflow::test::set_cv_outputs;

namespace {

constexpr double rate = 48'000.0;
constexpr Tick beat = ticks_per_quarter_note;

// An LFO turned down by half on its way to one output, and notes of which the gate goes to
// another.
struct Rig {
    explicit Rig(std::uint32_t block = 256)
        : device(tap, {.sample_rate = rate,
                       .max_block_frames = block,
                       .input_channels = 4,
                       .output_channels = 4})
    {
        set_cv_outputs(engine, {{"Wave", 2, 10.0}, {"Gate", 3, 10.0}});
        project.set_lfo_rate(lfo, 7.0);
        cable = project.add_offset(lfo, ModulatorSettingDestination{wave, HardwareCvOut::signal},
                                   -0.5);
        (void)project.add_offset(gate_of_keys(),
                                 ModulatorSettingDestination{gate, HardwareCvOut::signal}, 1.0);
        const ClipId clip = project.create_midi_clip_at(keys, 0, 16 * beat);
        for (int n = 0; n < 32; ++n) {
            project.add_midi_note(clip, {.pitch = 60,
                                         .start = n * beat / 2 + 7 * n,
                                         .length = beat / 16});
        }
        engine.update(project);
        device.start();
    }
    ~Rig() { device.stop(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;
    Rig(Rig&&) = delete;
    Rig& operator=(Rig&&) = delete;

    [[nodiscard]] ModulationSource gate_of_keys() const
    {
        return NoteValueSource{.track = keys, .value = NoteValue::gate};
    }
    void run(std::size_t frames)
    {
        device.step(frames);
        ran += frames;
    }
    // The loopback gives what left a block later.
    void hear_the_rest(std::uint32_t block = 256) { device.step(block); }
    [[nodiscard]] double left_at(std::size_t channel, std::size_t frame) const
    {
        return static_cast<double>(tap.output(channel, frame)) * 10.0;
    }

    TempFolder folder;
    Project project{folder.path(), 1};
    TrackId keys = project.add_midi_track("Keys");
    ModulatorId lfo = project.add_lfo();
    ModulatorId wave = project.add_module(HardwareCvOut{.output = "Wave"});
    ModulatorId gate = project.add_module(HardwareCvOut{.output = "Gate"});
    AmountId cable{};
    Engine engine;
    Tap tap{engine};
    LoopbackDevice device;
    std::size_t ran = 0;
};

} // namespace

TEST_CASE("The Scope is told what leaves, each jump on its own sample, across an edit",
          "[engine][cv][TOOL-61][TOOL-62]")
{
    const std::uint32_t block = GENERATE(16U, 441U, 2'048U);
    CAPTURE(block);
    Rig rig(block);
    const std::uint32_t number = rig.engine.watch(
        {rig.gate_of_keys(), rig.cable, std::string("Wave"), ModulationSource{ModulatorId{99}}});
    REQUIRE(rig.engine.transport().play());

    std::size_t shown = 0;
    std::array<std::vector<double>, 3> seen;
    ScopePart part;
    const auto compare = [&] {
        while (rig.engine.read_scope(part)) {
            CHECK(part.number == number);
            CHECK(part.playing);
            REQUIRE(part.frame == shown);
            CHECK_THAT(part.tick,
                       WithinAbs(static_cast<double>(shown) * part.ticks_per_frame, 1.0));
            REQUIRE(part.volts[0].size() == part.frames);
            REQUIRE(part.volts[1].size() == part.frames);
            REQUIRE(part.volts[2].size() == part.frames);
            CHECK(part.volts[3].empty());
            for (std::size_t trace = 0; trace < seen.size(); ++trace) {
                seen[trace].insert(seen[trace].end(), part.volts[trace].begin(),
                                   part.volts[trace].end());
            }
            shown += part.frames;
        }
    };
    for (int n = 0; n < 10; ++n) {
        if (n == 4) { // an edit that has nothing to do with it, and one that has
            (void)rig.project.add_audio_track("Another");
            rig.engine.update(rig.project);
        } else if (n == 7) {
            rig.project.set_amount_strength(rig.cable, 0.8);
            rig.engine.update(rig.project);
        }
        rig.run(9'600);
        compare();
    }
    CHECK(shown == rig.ran);
    rig.hear_the_rest(block);
    std::size_t rises = 0;
    double before = 0.0;
    for (std::size_t n = 0; n < shown; ++n) {
        INFO(n);
        const double gate = rig.left_at(3, n);
        const double wave = rig.left_at(2, n);
        REQUIRE_THAT(seen[0][n], WithinAbs(gate, 1e-4));
        REQUIRE_THAT(seen[1][n], WithinAbs(wave, 1e-4));
        REQUIRE_THAT(seen[2][n], WithinAbs(wave, 1e-4));
        rises += gate > 2.0 && before <= 2.0 ? 1 : 0;
        before = gate;
    }
    CHECK(rises == 8);
}

TEST_CASE("The Scope gets the newest signals under a number of their own, and none once closed",
          "[engine][cv][TOOL-62][TOOL-65]")
{
    Rig rig;
    ScopePart part;
    rig.run(1'024);
    CHECK_FALSE(rig.engine.read_scope(part));

    const std::uint32_t first = rig.engine.watch({ModulationSource{rig.lfo}});
    CHECK(rig.engine.watch({ModulationSource{rig.lfo}}) == first);
    rig.run(1'024);
    const std::uint32_t second = rig.engine.watch({std::nullopt, ModulationSource{rig.lfo}});
    CHECK(second != first);
    rig.run(1'024);
    std::array<std::size_t, 2> frames{};
    while (rig.engine.read_scope(part)) {
        const bool newer = part.number == second;
        CHECK((newer || part.number == first));
        CHECK(part.volts[newer ? 1 : 0].size() == part.frames);
        CHECK(part.volts[newer ? 0 : 1].empty());
        frames[newer ? 1 : 0] += part.frames;
    }
    CHECK(frames == std::array<std::size_t, 2>{1'024, 1'024});

    (void)rig.engine.watch({});
    rig.run(1'024);
    CHECK_FALSE(rig.engine.read_scope(part));
}

TEST_CASE("A window that falls behind misses a part of the Scope, and then goes on",
          "[engine][cv][TOOL-65][RT-1]")
{
    Rig rig;
    (void)rig.engine.watch({ModulationSource{rig.lfo}});
    rig.run(2 * ScopeFeed::capacity);
    ScopePart part;
    std::uint64_t next = 0;
    while (rig.engine.read_scope(part)) {
        REQUIRE(part.frame == next);
        next += part.frames;
    }
    CHECK(next <= ScopeFeed::capacity);
    CHECK(next > ScopeFeed::capacity - 2'048);
    rig.run(1'024);
    REQUIRE(rig.engine.read_scope(part));
    CHECK(part.frame == rig.ran - 1'024);
}

TEST_CASE("Watching changes nothing that is heard or kept", "[engine][cv][TOOL-65]")
{
    Rig plain;
    Rig watched;
    const std::string kept = project_document(watched.project);
    REQUIRE(plain.engine.transport().play());
    REQUIRE(watched.engine.transport().play());
    for (int n = 0; n < 8; ++n) {
        (void)watched.engine.watch(n % 2 == 0 ? ScopeSignals{watched.cable, watched.gate_of_keys()}
                                              : ScopeSignals{});
        plain.run(4'800);
        watched.run(4'800);
    }
    plain.hear_the_rest();
    watched.hear_the_rest();
    for (std::size_t n = 0; n < plain.ran; ++n) {
        INFO(n);
        REQUIRE(plain.left_at(2, n) == watched.left_at(2, n));
        REQUIRE(plain.left_at(3, n) == watched.left_at(3, n));
    }
    CHECK(project_document(watched.project) == kept);
}

TEST_CASE("What the Scope shows is kept in the Project, but not what is gone",
          "[engine][cv][TOOL-65][TOOL-72][PRJ-3]")
{
    Rig rig;
    ScopeSettings scope;
    scope.signals = {rig.gate_of_keys(), rig.cable, std::string("Wave"),
                     ModulationSource{rig.wave}};
    scope.follows = 3;
    scope.span = ScopeTicks{4 * beat};
    scope.trigger = ScopeTrigger{.trace = 1, .volts = -0.5};
    scope.as_notes[3] = true;
    scope.fitted = true;
    CHECK(rig.project.scope() == ScopeGroups{});
    const auto groups = [&scope] {
        return ScopeGroups{.all = {{.name = "Drums and bass"}, {.name = "Pitch", .settings = scope}},
                           .shown = 1};
    };
    rig.project.set_scope(groups());
    save_project(rig.project);
    CHECK(open_project(rig.folder.path()).scope() == groups());

    rig.project.remove_amount(rig.cable);
    scope.signals[1].reset();
    scope.span = ScopeSeconds{2.5};
    ScopeGroups now = rig.project.scope();
    now.all[1].settings.span = scope.span;
    rig.project.set_scope(now);
    save_project(rig.project);
    CHECK(open_project(rig.folder.path()).scope() == groups());
}
