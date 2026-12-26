// SPDX-License-Identifier: AGPL-3.0-or-later

// When each track starts and what waits where (LAT-1 to LAT-11), as numbers: by hand for each
// way there is, and by sending clicks through routings drawn at random.

#include "../../engine/src/latency_plan.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <set>
#include <utility>
#include <vector>

using namespace evenflow::engine;

namespace {

using Track = LatencyRouting::Track;
using Send = LatencyRouting::Send;
using To = Track::To;

Track with_latency(std::size_t frames) { return {.chain = {frames, frames}}; }

// How late a click is at Main, or where Main's sound leaves for a hardware output, that is
// `at` frames late where the chain of a track begins: by each way that it takes to there. The
// delays of the tracks themselves, which are meant, are taken away again.
void follow(const LatencyRouting& routing, const LatencyPlan& plan, std::size_t n,
            std::int64_t at, std::set<std::int64_t>& at_main, std::set<std::int64_t>& at_outputs)
{
    const Track& track = routing.tracks[n];
    const LatencyPlan::Track& planned = plan.tracks[n];
    const auto frames = [](std::size_t count) { return static_cast<std::int64_t>(count); };
    const std::int64_t out =
        at + frames(track.chain.running) + frames(planned.waits) - track.own_delay;
    switch (track.to) {
    case To::main: at_main.insert(out); break;
    case To::track: follow(routing, plan, track.track, out, at_main, at_outputs); break;
    case To::hardware: at_outputs.insert(out + frames(track.ahead)); break;
    case To::nowhere: break;
    }
    for (std::size_t s = 0; s < track.sends.size(); ++s) {
        const Send& send = track.sends[s];
        if (send.closes_loop || send.only_listens) {
            continue;
        }
        const std::int64_t sent =
            at + frames(send.tap.running) + frames(planned.sends[s].waits) - track.own_delay;
        if (send.to) {
            follow(routing, plan, *send.to, sent, at_main, at_outputs);
        } else {
            at_main.insert(sent);
        }
    }
}

// Whether any of its sound gets to Main or to a hardware output.
bool is_heard(const LatencyRouting& routing, std::size_t n)
{
    const Track& track = routing.tracks[n];
    return (track.sounds
            && (track.to == To::main || track.to == To::hardware
                || (track.to == To::track && is_heard(routing, track.track))))
           || std::ranges::any_of(track.sends, [&routing](const Send& send) {
                  return !send.closes_loop && !send.only_listens
                         && (!send.to || is_heard(routing, *send.to));
              });
}

// Tracks that only go into later ones, some to hardware outputs, with some latency switched
// off, delays, live ones, voltages, sidechains and loops. The first ones are MIDI Tracks, which
// no sound goes into: some without an Instrument, with a port, or with each other's notes.
LatencyRouting drawn(std::uint64_t seed)
{
    std::mt19937_64 random(seed);
    const auto up_to = [&random](std::size_t most) {
        return static_cast<std::size_t>(random() % (most + 1));
    };
    const auto one_in = [&](std::size_t count) { return up_to(count - 1) == 0; };
    const auto drawn_latency = [&]() -> PathLatency {
        const std::size_t reported = one_in(2) ? 0 : up_to(3000);
        return {reported, one_in(4) ? up_to(reported) : reported};
    };
    LatencyRouting routing;
    routing.main = drawn_latency();
    routing.ports = {{.offset = static_cast<std::int64_t>(up_to(2000)) - 1000, .used = one_in(2)}};
    if (one_in(3)) {
        routing.early.push_back(static_cast<std::int64_t>(up_to(4000)));
    }
    const std::size_t count = 1 + up_to(9);
    const std::size_t with_notes = up_to(count);
    for (std::size_t n = 0; n < count; ++n) {
        const bool has_notes = n < with_notes;
        const std::size_t next = std::max(n + 1, with_notes); // that it can go into
        Track track;
        track.chain = drawn_latency();
        track.to = static_cast<To>(up_to(3));
        if (track.to == To::track) {
            if (next == count) {
                track.to = To::main;
            } else {
                track.track = next + up_to(count - next - 1);
            }
        }
        track.ahead = track.to == To::hardware && one_in(2) ? up_to(2000) : 0;
        track.own_delay = one_in(3) ? static_cast<std::int64_t>(up_to(4000)) - 2000 : 0;
        track.live = one_in(4);
        track.sounds = !has_notes || !one_in(4);
        if (has_notes && n > 0 && one_in(4)) {
            track.with.push_back(up_to(n - 1));
        }
        if (has_notes && one_in(4)) {
            track.port = 0;
            routing.ports[0].used = true;
        }
        if (one_in(4)) {
            track.voltages.push_back(
                {.ahead = up_to(1500), .of_notes = has_notes && one_in(2), .at_once = one_in(4)});
        }
        for (std::size_t s = up_to(2); s > 0; --s) {
            Send send;
            send.tap.running = up_to(track.chain.running);
            send.tap.reported =
                send.tap.running + up_to(track.chain.reported - track.chain.running);
            if (next < count && !one_in(4)) {
                send.to = next + up_to(count - next - 1);
            }
            send.only_listens = one_in(3);
            if (one_in(6)) {
                send.closes_loop = true;
                send.to = n;
            }
            track.sends.push_back(send);
        }
        routing.tracks.push_back(track);
    }
    for (Track& track : routing.tracks) { // now that the chains are known
        for (Send& send : track.sends) {
            if (send.only_listens) {
                const PathLatency& there =
                    send.to ? routing.tracks[*send.to].chain : routing.main;
                send.before_listener = up_to(there.running);
            }
        }
    }
    return routing;
}

} // namespace

TEST_CASE("A track waits as long as the latest one is late", "[engine][latency_plan][LAT-1][LAT-3]")
{
    const LatencyPlan plan =
        plan_latency({.tracks = {with_latency(300), with_latency(1000), {}}});
    CHECK(plan.total == 1000);
    CHECK(plan.tracks[0].waits == 700);
    CHECK(plan.tracks[1].waits == 0);
    CHECK(plan.tracks[2].waits == 1000);
    CHECK(plan.tracks[2].starts == 0);
}

TEST_CASE("What Main's Devices take is on top of what the tracks take",
          "[engine][latency_plan][LAT-1][LAT-3]")
{
    const LatencyPlan plan = plan_latency(
        {.main = {500, 200}, .tracks = {with_latency(300), {}}});
    CHECK(plan.main_starts == 300);
    CHECK(plan.total == 800);
    CHECK(plan.main_waits == 300); // for the Device that is switched off
}

TEST_CASE("Switching a Device off moves nothing", "[engine][latency_plan][LAT-1][TRK-3]")
{
    const LatencyPlan plan = plan_latency(
        {.tracks = {{.chain = {1000, 0}}, {}}});
    CHECK(plan.total == 1000);
    CHECK(plan.tracks[0].waits == 1000);
}

TEST_CASE("A Group and a Return start with the latest that goes into them",
          "[engine][latency_plan][LAT-4]")
{
    // A Group holds two tracks, one of which also sends to a Return with latency.
    LatencyRouting routing;
    routing.tracks = {with_latency(100), with_latency(400), {}, with_latency(250)};
    routing.tracks[1].to = routing.tracks[2].to = To::track;
    routing.tracks[2].sends = {{.to = 3}};
    routing.tracks[1].track = routing.tracks[2].track = 0;
    const LatencyPlan plan = plan_latency(routing);
    CHECK(plan.tracks[0].starts == 400);
    CHECK(plan.tracks[2].waits == 400);
    CHECK(plan.tracks[3].starts == 0);
    CHECK(plan.total == 500);
    CHECK(plan.tracks[3].waits == 250);
}

TEST_CASE("Only what closes a loop is left as late as it is", "[engine][latency_plan][LAT-4]")
{
    LatencyRouting routing;
    routing.tracks = {with_latency(100), with_latency(400)};
    routing.tracks[0].sends = {{.to = 0, .closes_loop = true, .tap = {100, 100}},
                               {.to = 1, .tap = {100, 100}}};
    const LatencyPlan plan = plan_latency(routing);
    CHECK(plan.tracks[0].sends[0].waits == 0);
    CHECK(plan.tracks[0].sends[1].arrives == plan.tracks[1].starts);
    CHECK(plan.total == 500);
}

TEST_CASE("What a Device listens to comes with the sound that it acts on",
          "[engine][latency_plan][LAT-1][SIDE-5]")
{
    // The Device is the second of its chain; the first takes 600.
    LatencyRouting routing;
    routing.tracks = {with_latency(200), with_latency(700)};
    routing.tracks[0].sends = {
        {.to = 1, .only_listens = true, .tap = {200, 200}, .before_listener = 600}};
    const LatencyPlan plan = plan_latency(routing);
    CHECK(plan.tracks[1].starts == 0); // it has not to wait: 600 are enough
    CHECK(plan.tracks[0].sends[0].waits == 400);
}

TEST_CASE("A delay below 0 makes the others wait, and one above only its track",
          "[engine][latency_plan][TRK-30][LAT-3]")
{
    LatencyRouting routing;
    routing.tracks = {{.own_delay = -300}, {}, {.own_delay = 200}};
    const LatencyPlan plan = plan_latency(routing);
    CHECK(plan.total == 300);
    CHECK(plan.tracks[0].waits == 0);
    CHECK(plan.tracks[1].waits == 300);
    CHECK(plan.tracks[2].waits == 500);
}

TEST_CASE("A port and an output that are early make the mix wait, once",
          "[engine][latency_plan][SYNC-3][LAT-10][LAT-11]")
{
    LatencyRouting routing;
    routing.main = {100, 100};
    routing.ports = {{.offset = -400, .used = false}, {.offset = -250, .used = true}};
    routing.tracks = {{.to = To::hardware, .ahead = 700}, {}};
    LatencyPlan plan = plan_latency(routing);
    CHECK(plan.total == 700); // what Main takes is used first
    CHECK(plan.tracks[0].waits == 0);
    CHECK(plan.tracks[1].waits == 600);
    CHECK(plan.ports == std::vector<std::size_t>{300, 450});
    routing.early = {900};
    plan = plan_latency(routing);
    CHECK(plan.total == 900);
    CHECK(plan.voltage_waits(900, 0) == 0);
    CHECK(plan.voltage_waits(0, -200) == 700);
}

TEST_CASE("What leaves ahead of the sound makes the mix wait only while it is used",
          "[engine][latency_plan][SYNC-3][TRK-30][LAT-10]")
{
    // Nothing of the track goes into Main.
    LatencyRouting routing;
    routing.tracks = {{.to = To::nowhere}};
    Track& track = routing.tracks[0];
    const auto total = [&routing] { return plan_latency(routing).total; };

    SECTION("by its own delay")
    {
        track.own_delay = -300;
        CHECK(total() == 300);
    }
    SECTION("at a port")
    {
        routing.ports = {{.offset = -250, .used = false}};
        CHECK(total() == 0);
        routing.ports[0].used = true;
        CHECK(total() == 250);
        routing.ports[0].used = false;
        track.port = 0;
        CHECK(total() == 250);
        track.own_delay = -100;
        CHECK(total() == 350);
    }
    SECTION("as voltages")
    {
        track.voltages = {{.ahead = 300}};
        CHECK(total() == 300);
        track.own_delay = -100;
        CHECK(total() == 400);
        track.own_delay = 100;
        CHECK(total() == 200);
        CHECK(plan_latency(routing).tracks[0].voltages == std::vector<std::size_t>{0});
    }
}

TEST_CASE("Voltages of notes wait only for what their notes have not waited yet",
          "[engine][latency_plan][LAT-8][HWD-7]")
{
    LatencyRouting routing;
    routing.tracks = {{.live = true, .sounds = false}, with_latency(1000)};
    Track& track = routing.tracks[0];
    const auto waits = [&routing] { return plan_latency(routing).tracks[0].voltages; };
    const auto starts = [&routing] { return plan_latency(routing).tracks[0].starts; };

    // As late as the voltages of the notes leave, so that those do not wait.
    track.voltages = {{.ahead = 100, .of_notes = true}, {.ahead = 0}};
    CHECK(starts() == 900);
    CHECK(waits() == std::vector<std::size_t>{0, 1000}); // a clock's wait for all of it
    // What belongs to a sound that comes that much later leaves at once, and holds up nothing.
    track.voltages = {{.of_notes = true, .at_once = true}};
    CHECK(starts() == 0);
    CHECK(waits() == std::vector<std::size_t>{0});
    // Those of clips wait here.
    track.live = false;
    track.voltages = {{.ahead = 100, .of_notes = true}};
    CHECK(starts() == 0);
    CHECK(waits() == std::vector<std::size_t>{900});
}

TEST_CASE("The delay of a track is heard round a loop, and not by its own Devices",
          "[engine][latency_plan][TRK-30][LAT-4][SIDE-5]")
{
    LatencyRouting routing;
    routing.tracks = {{.own_delay = 200, .sends = {{.to = 0, .closes_loop = true}}}};
    CHECK(plan_latency(routing).tracks[0].sends[0].waits == 200);
    // A Device that listens to what goes into its own chain.
    routing.tracks = {{.own_delay = -200, .sends = {{.to = 0, .only_listens = true}}}};
    const LatencyPlan plan = plan_latency(routing);
    CHECK(plan.tracks[0].starts == 0);
    CHECK(plan.tracks[0].sends[0].waits == 0);
}

TEST_CASE("A live track waits before its Devices and not after them",
          "[engine][latency_plan][LAT-8]")
{
    // Into a Group, beside a track that is later.
    LatencyRouting routing;
    routing.tracks = {{}, with_latency(100), with_latency(1000)};
    routing.tracks[1].to = To::track;
    routing.tracks[1].track = 0;
    routing.tracks[1].live = true;
    const LatencyPlan plan = plan_latency(routing);
    CHECK(plan.total == 1000);
    CHECK(plan.tracks[1].starts == 900);
    CHECK(plan.tracks[1].waits == 0);
    CHECK(plan.tracks[0].starts == 1000);
    CHECK(plan.tracks[0].waits == 0);
}

TEST_CASE("A live track that only plays a port waits for nothing",
          "[engine][latency_plan][LAT-8][TRK-11]")
{
    // Its notes leave with Main's sound, which is later than what goes into Main.
    LatencyRouting routing;
    routing.main = {500, 500};
    routing.ports = {{.used = true}};
    routing.tracks = {{.live = true, .sounds = false, .port = 0}, with_latency(1000)};
    const LatencyPlan plan = plan_latency(routing);
    CHECK(plan.tracks[0].starts == 1500);
    CHECK(plan.tracks[0].waits == 0);
    // They leave earlier with a port that does.
    routing.ports[0].offset = -200;
    CHECK(plan_latency(routing).tracks[0].starts == 1300);
}

TEST_CASE("Tracks that play each other's notes start together",
          "[engine][latency_plan][LAT-8]")
{
    LatencyRouting routing;
    routing.tracks = {{.live = true}, with_latency(400), with_latency(1000)};
    routing.tracks[1].with = {0};
    const LatencyPlan plan = plan_latency(routing);
    CHECK(plan.tracks[0].starts == 600);
    CHECK(plan.tracks[1].starts == 600);
}

TEST_CASE("Whatever the routing, one click is heard once at Main and at each output",
          "[engine][latency_plan][LAT-1][LAT-4][LAT-8][LAT-10]")
{
    for (std::uint64_t seed = 0; seed < 20'000; ++seed) {
        const LatencyRouting routing = drawn(seed);
        const LatencyPlan plan = plan_latency(routing);
        INFO("seed " << seed);
        // The clips of each track wait until it starts, so a click of them is as late as that.
        std::set<std::int64_t> at_main;
        std::set<std::int64_t> at_outputs;
        for (std::size_t n = 0; n < routing.tracks.size(); ++n) {
            if (!routing.tracks[n].sounds) {
                continue;
            }
            follow(routing, plan, n, static_cast<std::int64_t>(plan.tracks[n].starts), at_main,
                   at_outputs);
        }
        for (const std::int64_t at : at_main) {
            REQUIRE(at == static_cast<std::int64_t>(plan.main_starts));
        }
        for (const std::int64_t at : at_outputs) {
            REQUIRE(at == static_cast<std::int64_t>(plan.total));
        }
        REQUIRE(plan.total == plan.main_starts + routing.main.running + plan.main_waits);
    }
}

TEST_CASE("Whatever the routing, nothing waits for longer than something needs",
          "[engine][latency_plan][LAT-3][LAT-8]")
{
    for (std::uint64_t seed = 0; seed < 20'000; ++seed) {
        LatencyRouting routing = drawn(seed);
        const LatencyPlan plan = plan_latency(routing);
        INFO("seed " << seed);
        for (std::size_t n = 0; n < routing.tracks.size(); ++n) {
            const LatencyPlan::Track& track = plan.tracks[n];
            if (is_heard(routing, n)) {
                REQUIRE(track.starts <= plan.total);
            }
            // Below 0 it would be more than all there is together.
            constexpr std::size_t all = 100'000;
            REQUIRE(track.waits < all);
            for (const std::size_t waits : track.voltages) {
                REQUIRE(waits < all);
            }
            for (const LatencyPlan::Send& send : track.sends) {
                REQUIRE(send.waits < all);
            }
        }
        // Live or not, the whole is as late.
        for (Track& track : routing.tracks) {
            track.live = false;
        }
        REQUIRE(plan_latency(routing).total == plan.total);
    }
}

TEST_CASE("Whatever the routing, a live track starts as late as it can and be in time",
          "[engine][latency_plan][LAT-8]")
{
    std::size_t looked_at = 0;
    for (std::uint64_t seed = 0; seed < 20'000; ++seed) {
        const LatencyRouting routing = drawn(seed);
        const LatencyPlan plan = plan_latency(routing);
        INFO("seed " << seed);
        for (std::size_t n = 0; n < routing.tracks.size(); ++n) {
            const Track& track = routing.tracks[n];
            const bool notes_too =
                track.port || !track.voltages.empty()
                || std::ranges::any_of(routing.tracks, [&](const Track& other) {
                       return !other.with.empty(); // which may have to start before it
                   });
            if (!track.live || notes_too) {
                continue;
            }
            // How much later it could start by each way that it is heard.
            const auto early = std::max<std::int64_t>(0, -track.own_delay);
            const auto starts = static_cast<std::int64_t>(plan.tracks[n].starts);
            std::vector<std::int64_t> room;
            if (track.sounds && track.to != To::nowhere
                && (track.to != To::track || is_heard(routing, track.track))) {
                room.push_back(static_cast<std::int64_t>(plan.tracks[n].arrives) - early
                               - static_cast<std::int64_t>(track.chain.reported) - starts);
            }
            for (std::size_t s = 0; s < track.sends.size(); ++s) {
                const Send& send = track.sends[s];
                if (!send.closes_loop && !send.only_listens
                    && (!send.to || is_heard(routing, *send.to))) {
                    room.push_back(static_cast<std::int64_t>(plan.tracks[n].sends[s].arrives)
                                   - track.own_delay - early
                                   - static_cast<std::int64_t>(send.tap.reported)
                                   - starts);
                }
            }
            if (!room.empty()) {
                REQUIRE(std::ranges::min(room) == 0);
                ++looked_at;
            }
        }
    }
    CHECK(looked_at > 1000);
}
