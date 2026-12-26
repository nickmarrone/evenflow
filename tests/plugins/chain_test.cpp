// SPDX-License-Identifier: AGPL-3.0-or-later

// A track's or Main's chain by itself (TRK-1, MIX-7), without a render graph around
// it: the test takes it through a block as the BlockRenderer does, and looks at what
// each plugin was given. What chains sound like in a Project is in
// effect_chain_test.cpp and the other playback tests.

#include "../../engine/src/block_sandboxes.hpp"
#include "../../engine/src/chain.hpp"

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"
#include "host/recorder_log_reader.hpp"
#include "host/scoped_log.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <evenflow/engine/modulation.hpp>

using Catch::Approx;
using namespace evenflow::engine;
namespace tp = evenflow::test_plugins;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t frames = 64;
constexpr double rate = 48000.0;

// One value on each side, as every sound here is steady.
using Sides = std::array<double, 2>;

// Two Sandboxes, and what plays chains in them.
struct Rig {
    tp::ScopedLog log; // before the Sandboxes start
    std::array<std::shared_ptr<Sandbox>, 2> boxes{
        std::make_shared<Sandbox>(SandboxOptions{.executable = EVENFLOW_SANDBOX}),
        std::make_shared<Sandbox>(SandboxOptions{.executable = EVENFLOW_SANDBOX})};
    BlockSandboxes sandboxes;

    std::shared_ptr<HostedPlugin> load(std::size_t box, double gain_db = 0.0,
                                       tp::Kind kind = tp::Kind::recorder_effect)
    {
        Sandbox& sandbox = *boxes[box];
        const SandboxSlot slot =
            sandbox.load(PluginFormat::clap,
                         tp::plugin_bundle(tp::Format::clap, tp::spec_for(kind).slug),
                         tp::plugin_id(tp::Format::clap, kind), rate, frames);
        auto plugin = std::make_shared<HostedPlugin>(
            boxes[box], slot, rate, static_cast<std::uint32_t>(frames), sandbox.parameters(slot),
            sandbox.outputs(slot));
        REQUIRE(plugin->parameters().set(tp::param_gain, gain_db));
        return plugin;
    }
    // What the plugin was given in the last block, on its first frame.
    static Sides given(HostedPlugin& plugin)
    {
        Sandbox& sandbox = plugin.sandbox();
        return {static_cast<double>(sandbox.input(plugin.slot(), 0)[0]),
                static_cast<double>(sandbox.input(plugin.slot(), 1)[0])};
    }
};

// A chain with its settings, as a render graph holds one.
struct Held {
    Chain chain;
    DestinationValues values;
    std::uint64_t last_id = 0;
    std::vector<double> left = std::vector<double>(frames);
    std::vector<double> right = std::vector<double>(frames);

    Held& plugin(ResolvedPlugin resolved, bool enabled = true,
                 PluginRole role = PluginRole::effect)
    {
        chain.add(PluginDevice{.id = DeviceId{++last_id}, .role = role, .enabled = enabled},
                  std::move(resolved), {}, {}, values);
        return *this;
    }
    Held& effect(std::size_t setting, double value, bool enabled = true)
    {
        EffectDevice device = EffectDevice::of(EffectKind::utility);
        device.id = DeviceId{++last_id};
        device.values[setting] = value;
        device.enabled = enabled;
        chain.add(device, rate, values);
        return *this;
    }
    // An Effect Stack with a Layer for each list of plugins (STK-4): an empty list is an
    // empty Layer.
    Held& stack(std::vector<std::vector<ResolvedPlugin>> layers)
    {
        StackNode node;
        node.id = DeviceId{++last_id};
        for (std::vector<ResolvedPlugin>& plugins : layers) {
            auto layer = std::make_unique<LayerNode>();
            layer->id = LayerId{++last_id};
            const auto setting = [&](LayerSetting which, const DestinationRange& range) {
                return values.add(LayerSettingDestination{layer->id, which}, range);
            };
            layer->volume = setting(LayerSetting::volume, DestinationRange::volume());
            layer->pan = setting(LayerSetting::pan, DestinationRange::pan());
            layer->mute = setting(LayerSetting::mute, DestinationRange::mute());
            layer->strip.follow(values, layer->volume, layer->pan, layer->mute,
                                StripGains::Pan::balance);
            for (ResolvedPlugin& plugin : plugins) {
                layer->chain.add(PluginDevice{.id = DeviceId{++last_id}}, std::move(plugin), {},
                                 {}, values);
            }
            node.layers.push_back(std::move(layer));
        }
        chain.add(std::move(node));
        return *this;
    }
    Held& swap_sides() { return effect(UtilitySetting::sides, UtilitySides::swapped); }
    Held& only_left() { return effect(UtilitySetting::sides, UtilitySides::left); }
    Held& flip_left() { return effect(UtilitySetting::phase_left, 1.0); }

    void ready()
    {
        values.connect({});
        values.reserve_block(frames);
        chain.reserve_block(frames);
    }
    void begin(const Sides& sound, std::size_t fade_frames = 1)
    {
        left.assign(frames, sound[0]);
        right.assign(frames, sound[1]);
        chain.set_bases(values);
        values.run(frames, {.seconds_per_frame = 1.0 / rate}, 1);
        chain.begin({.left = left.data(),
                     .right = right.data(),
                     .first = 0,
                     .frames = frames,
                     .fade_frames = fade_frames,
                     .values = &values});
    }
    [[nodiscard]] Sides finish()
    {
        chain.finish();
        return {left.front(), right.front()};
    }
};

// A round of the chains: whether there is more after it.
bool round_of(Rig& rig, const std::vector<Held*>& chains)
{
    rig.sandboxes.begin_round();
    bool more = false;
    for (Held* const held : chains) {
        more = held->chain.send_next(rig.sandboxes) || more;
    }
    for (const BlockSandboxes::Turn& turn : rig.sandboxes.turns()) {
        if (turn.open) {
            turn.sandbox->submit();
            REQUIRE(turn.sandbox->wait(10s));
        }
    }
    return more;
}

// Plays a block of `sound`. How many rounds it took comes back in `rounds`.
Sides play(Rig& rig, Held& held, const Sides& sound, std::size_t* rounds = nullptr)
{
    rig.sandboxes.begin_block(frames);
    held.begin(sound);
    std::size_t count = 0;
    if (held.chain.needs_rounds()) {
        for (count = 1; round_of(rig, {&held}); ++count) {
        }
    }
    if (rounds != nullptr) {
        *rounds = count;
    }
    return held.finish();
}

void check_sides(const Sides& heard, const Sides& expected)
{
    CHECK(heard[0] == Approx(expected[0]));
    CHECK(heard[1] == Approx(expected[1]));
}

constexpr double half_db = -6.020599913279624; // a gain of 0.5

} // namespace

TEST_CASE("A chain gives each plugin what the Devices before it make of the sound",
          "[engine][TRK-1][FX-1][PLG-11][test_plugins][TEST-5]")
{
    Rig rig;
    const auto first = rig.load(0, half_db);
    const auto second = rig.load(0, half_db);
    const auto third = rig.load(1, half_db);
    Held held;
    held.swap_sides()
        .plugin({.plugin = first})
        .flip_left()
        .plugin({.plugin = second})
        .plugin({.plugin = third})
        .only_left();
    held.ready();

    std::size_t rounds = 0;
    const Sides heard = play(rig, held, {0.8, 0.4}, &rounds);

    check_sides(Rig::given(*first), {0.4, 0.8});
    check_sides(Rig::given(*second), {-0.2, 0.4});
    check_sides(Rig::given(*third), {-0.1, 0.2});
    check_sides(heard, {-0.05, -0.05});
    CHECK(rounds == 3);
}

TEST_CASE("Each Device of a chain has the level of what it puts out",
          "[engine][UI-82][test_plugins][TEST-5]")
{
    Rig rig;
    Held held;
    std::vector<std::vector<ResolvedPlugin>> layers(1);
    layers[0].push_back({.plugin = rig.load(1, half_db)});
    held.effect(UtilitySetting::sides, UtilitySides::left)              // 1
        .plugin({.plugin = rig.load(0, half_db)})                      // 2
        .plugin({.plugin = rig.load(0, half_db)})                      // 3, in the same round
        .stack(std::move(layers))                                      // 4, 5, 6
        .effect(UtilitySetting::phase_left, 1.0, false);               // 7
    held.ready();
    (void)play(rig, held, {0.8, 0.4});

    const auto peak = [&](std::uint64_t id) {
        Chain::DeviceLevel* const found = held.chain.level_of(DeviceId{id});
        REQUIRE(found != nullptr);
        return found->level.read().peak_left;
    };
    CHECK(peak(1) == Approx(0.8));
    CHECK(peak(2) == Approx(0.4));
    CHECK(peak(3) == Approx(0.2));
    CHECK(peak(4) == Approx(0.1));
    CHECK(peak(6) == Approx(0.1)); // the plugin in the Layer
    CHECK(peak(7) == 0.0);         // switched off
    CHECK(held.chain.level_of(DeviceId{99}) == nullptr);

    // A Sandbox that is late: nothing comes from its plugins.
    rig.sandboxes.begin_block(frames);
    held.begin({0.8, 0.4});
    (void)held.chain.send_next(rig.sandboxes);
    held.chain.late(*rig.boxes[0]);
    (void)held.finish();
    CHECK(peak(1) == Approx(0.8));
    CHECK(peak(2) == 0.0);
}

TEST_CASE("A chain takes a round for each run of plugins in one Sandbox",
          "[engine][PLG-10][PLG-11][TRK-3][PLG-13][FX-1][test_plugins][TEST-5]")
{
    Rig rig;
    const auto rounds_of = [&](Held& held) {
        held.ready();
        std::size_t rounds = 0;
        (void)play(rig, held, {0.5, 0.5}, &rounds);
        return rounds;
    };
    Held own;
    own.flip_left();
    CHECK(rounds_of(own) == 0);
    Held off;
    off.plugin({.plugin = rig.load(0)}, false).plugin({.plugin = nullptr, .loading = true});
    CHECK(rounds_of(off) == 0);
    Held together;
    together.plugin({.plugin = rig.load(0)}).plugin({.plugin = rig.load(0)});
    CHECK(rounds_of(together) == 1);
    // Neither the one that is switched off nor the one that loads is in the way.
    Held past_skipped;
    past_skipped.plugin({.plugin = rig.load(0)})
        .plugin({.plugin = rig.load(1)}, false)
        .plugin({.plugin = nullptr, .loading = true})
        .plugin({.plugin = rig.load(0)});
    CHECK(rounds_of(past_skipped) == 1);
    Held parted;
    parted.plugin({.plugin = rig.load(0)}).flip_left().plugin({.plugin = rig.load(0)});
    CHECK(rounds_of(parted) == 2);
    Held across;
    across.plugin({.plugin = rig.load(0)})
        .plugin({.plugin = rig.load(1)})
        .plugin({.plugin = rig.load(0)});
    CHECK(rounds_of(across) == 3);
}

TEST_CASE("A chain whose Sandbox is late is silent, and one in another plays on",
          "[engine][PLG-12][FX-1][test_plugins][TEST-5]")
{
    Rig rig;
    const auto shared = rig.load(1);
    Held late;
    late.plugin({.plugin = rig.load(0)}).plugin({.plugin = shared}).flip_left();
    late.ready();
    Held on_time;
    const auto after = rig.load(0);
    on_time.plugin({.plugin = rig.load(1)}).plugin({.plugin = after});
    on_time.ready();
    check_sides(play(rig, late, {0.5, 0.5}), {-0.5, 0.5});

    rig.sandboxes.begin_block(frames);
    late.begin({0.25, 0.25});
    on_time.begin({0.125, 0.125});
    CHECK(round_of(rig, {&late, &on_time}));
    for (Held* const held : {&late, &on_time}) {
        held->chain.late(*rig.boxes[0]);
    }
    // The last round of both, though one has nothing to send.
    CHECK_FALSE(round_of(rig, {&late, &on_time}));
    CHECK(Rig::given(*shared)[0] == 0.5); // still the block before
    CHECK(Rig::given(*after)[0] == 0.125);
    const Sides silent = late.finish();
    CHECK(silent[0] == 0.0);
    CHECK(silent[1] == 0.0);
    check_sides(on_time.finish(), {0.125, 0.125});
    // And it plays again in the next.
    check_sides(play(rig, late, {0.5, 0.5}), {-0.5, 0.5});
}

TEST_CASE("A chain that is silent drops the notes for its Instrument",
          "[engine][PLG-24][PLG-12][PLG-50][test_plugins][TEST-5]")
{
    Rig rig;
    const auto instrument = rig.load(0, 0.0, tp::Kind::recorder_instrument);
    const auto note_ons = [&] {
        return tp::events_of_kind(tp::read_recorder_log(rig.log.path()), "note_on").size();
    };
    const auto strike = [](Held& held) {
        REQUIRE(held.chain.plays_notes());
        InstrumentNotes* notes = nullptr;
        held.chain.for_each_notes([&notes](InstrumentNotes& each, const auto&, const auto&) { notes = &each; });
        notes->begin_block();
        REQUIRE(notes->note_on(TrackId{1}, 0, 60, 100, 5));
        notes->note_off(TrackId{1}, 0, 60, 9);
    };
    Held playing;
    playing.plugin({.plugin = instrument}, true, PluginRole::instrument);
    playing.ready();
    strike(playing);
    (void)play(rig, playing, {});
    CHECK(note_ons() == 1);

    SECTION("a plugin after it is missing")
    {
        Held missing;
        missing.plugin({.plugin = instrument}, true, PluginRole::instrument).plugin({});
        missing.ready();
        strike(missing);
        (void)play(rig, missing, {});
        CHECK(note_ons() == 1);
    }
    SECTION("its Sandbox was late earlier in the block")
    {
        strike(playing);
        rig.sandboxes.begin_block(frames);
        playing.begin({});
        rig.sandboxes.begin_round();
        REQUIRE(rig.sandboxes.open(*rig.boxes[0]) != nullptr);
        rig.boxes[0]->submit();
        REQUIRE(rig.boxes[0]->wait(10s));
        rig.sandboxes.turns().front().late = true;
        CHECK_FALSE(round_of(rig, {&playing}));
        (void)playing.finish();
        CHECK(note_ons() == 1);
        // What was dropped does not come later.
        playing.chain.for_each_notes(
            [](InstrumentNotes& notes, const auto&, const auto&) { notes.begin_block(); });
        (void)play(rig, playing, {});
        CHECK(note_ons() == 1);
    }
}

TEST_CASE("A chain tells of each missing plugin once, and one after an edit does not again",
          "[engine][PLG-50][PLG-12][PLG-13]")
{
    Held held;
    held.plugin({})
        .flip_left()
        .plugin({.plugin = nullptr, .loading = true})
        .plugin({.plugin = nullptr, .crashed = true})
        .plugin({});
    CHECK(held.chain.take_missing() == DeviceId{1});

    Held next;
    next.plugin({}).flip_left().plugin({}).plugin({.plugin = nullptr, .crashed = true}).plugin({});
    CHECK(next.chain.take_over_from(held.chain));
    CHECK(next.chain.take_missing() == DeviceId{3}); // it has not loaded after all
    CHECK(next.chain.take_missing() == DeviceId{5});
    CHECK(next.chain.take_missing() == std::nullopt);
}

TEST_CASE("A chain counts the latency of every plugin, and what those that run add",
          "[engine][LAT-1][PLG-40][TRK-3][test_plugins][TEST-5]")
{
    Rig rig;
    Held held;
    held.plugin({.plugin = rig.load(0), .latency = 100})
        .flip_left()
        .plugin({.plugin = rig.load(0), .latency = 20}, false)
        .plugin({.plugin = nullptr, .latency = 3, .crashed = true});
    CHECK(held.chain.latency().reported == 123);
    CHECK(held.chain.latency().running == 100);
}

TEST_CASE("A chain takes over from the one an edit replaces",
          "[engine][RT-2][FX-6][test_plugins][TEST-5]")
{
    Rig rig;
    const auto instrument = rig.load(0, 0.0, tp::Kind::recorder_instrument);
    const auto effect = rig.load(0);

    SECTION("its plugins run in one of them only, and its effects go on")
    {
        Held before;
        before.plugin({.plugin = effect}).flip_left();
        before.ready();
        check_sides(play(rig, before, {0.5, 0.5}), {-0.5, 0.5});
        Held after; // the effect is switched off
        after.plugin({.plugin = effect}).effect(UtilitySetting::phase_left, 1.0, false);
        after.ready();
        REQUIRE(after.chain.take_over_from(before.chain));
        CHECK(after.chain.needs_rounds());
        CHECK_FALSE(before.chain.needs_rounds());

        rig.sandboxes.begin_block(frames);
        after.begin({0.5, 0.5}, frames);
        CHECK_FALSE(round_of(rig, {&after}));
        (void)after.finish();
        // Over the block it fades out, from where it was.
        CHECK(after.left.front() < -0.4);
        CHECK(after.left[frames / 2] == Approx(0.0).margin(0.05));
        CHECK(after.left.back() > 0.4);
    }
    SECTION("the old one plays on if its Instrument is gone")
    {
        Held before;
        before.plugin({.plugin = instrument}, true, PluginRole::instrument);
        Held after;
        after.plugin({.plugin = effect});
        CHECK_FALSE(after.chain.take_over_from(before.chain));
        CHECK(before.chain.needs_rounds());
    }
    SECTION("but not if an effect after it is still there")
    {
        Held before;
        before.plugin({.plugin = instrument}, true, PluginRole::instrument)
            .plugin({.plugin = effect});
        Held after;
        after.plugin({.plugin = effect});
        CHECK(after.chain.take_over_from(before.chain));
        CHECK_FALSE(before.chain.needs_rounds());
    }
}

TEST_CASE("A Device that puts out a broken signal is silent, named once, and the chain plays on",
          "[engine][SIG-5][TRK-1][test_plugins][TEST-5]")
{
    Rig rig;
    const auto fine = rig.load(0);
    const auto broken = rig.load(0, 0.0, tp::Kind::latent_effect);
    const auto after = rig.load(1);
    Held held;
    held.plugin({.plugin = fine})
        .plugin({.plugin = broken})
        .flip_left()
        .plugin({.plugin = after})
        .effect(UtilitySetting::width, 200.0);
    held.ready();
    const auto play_until_heard = [&] {
        Sides heard{};
        for (std::size_t n = 0; n < 6; ++n) { // the latency it has
            heard = play(rig, held, {0.5, 0.5});
        }
        return heard;
    };
    check_sides(play_until_heard(), {-1.0, 1.0});
    CHECK_FALSE(held.chain.take_broken());

    REQUIRE(broken->parameters().set(tp::param_break, tp::break_once));
    check_sides(play(rig, held, {0.5, 0.5}), {0.0, 0.0});
    CHECK(held.chain.take_broken() == DeviceId{2});
    CHECK_FALSE(held.chain.take_broken());
    check_sides(play_until_heard(), {-1.0, 1.0});
    CHECK_FALSE(held.chain.take_broken());

    // One of ours: what the width makes of this is past the largest number there is.
    Held ours;
    ours.effect(UtilitySetting::width, 200.0).swap_sides();
    ours.ready();
    check_sides(play(rig, ours, {1e308, -1e308}), {0.0, 0.0});
    CHECK(ours.chain.take_broken() == DeviceId{1});
    CHECK_FALSE(ours.chain.take_broken());
    check_sides(play(rig, ours, {0.5, 0.0}), {-0.25, 0.75});
    CHECK_FALSE(ours.chain.take_broken());
}

TEST_CASE("A chain that is reset forgets what its plugins heard",
          "[engine][SIG-5][SEND-6][test_plugins][TEST-5]")
{
    Rig rig;
    const auto first = rig.load(0, 0.0, tp::Kind::latent_effect);
    const auto second = rig.load(1, 0.0, tp::Kind::latent_effect);
    Held held;
    held.plugin({.plugin = first}).flip_left().plugin({.plugin = second});
    held.ready();
    for (std::size_t n = 0; n < 12; ++n) {
        (void)play(rig, held, {0.5, 0.5});
    }
    check_sides(play(rig, held, {0.5, 0.5}), {-0.5, 0.5});

    // Nothing is left of it in the next block, nor in those that follow.
    held.chain.reset();
    for (std::size_t n = 0; n < 12; ++n) {
        check_sides(play(rig, held, {0.0, 0.0}), {0.0, 0.0});
    }
    CHECK(tp::events_of_kind(tp::read_recorder_log(rig.log.path()), "reset").size() == 2);
    CHECK_FALSE(held.chain.take_broken());
}

TEST_CASE("The Layers of a Stack play side by side, in the same rounds, and are summed",
          "[engine][STK-4][STK-5][test_plugins][TEST-5]")
{
    Rig rig;
    Held held;
    std::vector<std::vector<ResolvedPlugin>> layers(3);
    layers[0].push_back({.plugin = rig.load(0, half_db)});
    layers[1].push_back({.plugin = rig.load(1)});
    const auto after = rig.load(0);
    held.stack(std::move(layers)).plugin({.plugin = after}).flip_left();
    held.ready();
    std::size_t rounds = 0;
    // 0.25 + 0.5 + the empty Layer's 0.5.
    check_sides(play(rig, held, {0.5, 0.5}, &rounds), {-1.25, 1.25});
    CHECK(Rig::given(*after)[1] == Approx(1.25));
    // The Layers' plugins in one round, the one after them in the next.
    CHECK(rounds == 2);
}

TEST_CASE("A Stack after a plugin is given what it makes, and one before none",
          "[engine][STK-4][test_plugins][TEST-5]")
{
    Rig rig;
    Held held;
    std::vector<std::vector<ResolvedPlugin>> layers(2);
    held.plugin({.plugin = rig.load(0, half_db)}).stack(std::move(layers));
    held.ready();
    check_sides(play(rig, held, {0.5, 0.5}), {0.5, 0.5});
}

TEST_CASE("A Layer whose Sandbox is late is silent, and the others of its Stack play on",
          "[engine][STK-4][PLG-12][test_plugins][TEST-5]")
{
    Rig rig;
    Held held;
    std::vector<std::vector<ResolvedPlugin>> layers(2);
    layers[0].push_back({.plugin = rig.load(0, half_db)});
    layers[1].push_back({.plugin = rig.load(1)});
    held.stack(std::move(layers));
    held.ready();
    check_sides(play(rig, held, {0.5, 0.5}), {0.75, 0.75});

    rig.sandboxes.begin_block(frames);
    held.begin({0.5, 0.5});
    CHECK(round_of(rig, {&held}));
    held.chain.late(*rig.boxes[0]);
    (void)round_of(rig, {&held});
    check_sides(held.finish(), {0.5, 0.5});
    // And it plays again in the next.
    check_sides(play(rig, held, {0.5, 0.5}), {0.75, 0.75});
}

TEST_CASE("A plugin that crashed silences its own Layer, and nothing else",
          "[engine][STK-4][PLG-12][test_plugins][TEST-5]")
{
    Rig rig;
    Held held;
    std::vector<std::vector<ResolvedPlugin>> layers(3);
    layers[0].push_back({.plugin = nullptr, .crashed = true});
    layers[0].push_back({.plugin = rig.load(0)}); // after it: silence
    layers[1].push_back({.plugin = rig.load(1, half_db)});
    const auto after = rig.load(0);
    held.stack(std::move(layers)).plugin({.plugin = after});
    held.ready();
    // The empty Layer's 0.5 and the other's 0.25.
    check_sides(play(rig, held, {0.5, 0.5}), {0.75, 0.75});
    CHECK(Rig::given(*after)[0] == Approx(0.75));
}
