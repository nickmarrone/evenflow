// SPDX-License-Identifier: AGPL-3.0-or-later

#include "latency_plan.hpp"

#include <algorithm>
#include <limits>

namespace evenflow::engine {

namespace {

using To = LatencyRouting::Track::To;

// How much earlier than the others it leaves. A later track waits in its own delay line, and an
// earlier one makes all that it meets wait as long instead (LAT-3).
std::size_t early(const LatencyRouting::Track& track)
{
    return static_cast<std::size_t>(std::max<std::int64_t>(0, -track.own_delay));
}

std::size_t moved(std::size_t late, const LatencyRouting::Track& track)
{
    return static_cast<std::size_t>(static_cast<std::int64_t>(late) + track.own_delay);
}

class Planner {
public:
    explicit Planner(const LatencyRouting& routing)
        : of_(routing), starts_(routing.tracks.size(), 0)
    {
    }

    LatencyPlan plan()
    {
        line_up();
        make_room_for_early();
        total_ = main_starts_ + of_.main.reported;
        start_live_late();
        return waits();
    }

private:
    // Where a Send goes.
    std::size_t& start(const LatencyRouting::Send& send)
    {
        return send.to ? starts_[*send.to] : main_starts_;
    }

    // Each track, and Main, starts as late as the latest that goes into it. What a Group holds
    // comes after it, so from the last track on, all that goes into one is known when its turn
    // comes. A Return that sends to a later one, or an Audio Track that takes in an earlier
    // track, takes another pass.
    void line_up()
    {
        bool changed = true;
        const auto arrive = [&changed](std::size_t& into, std::size_t late) {
            changed = changed || late > into;
            into = std::max(into, late);
        };
        while (changed) {
            changed = false;
            for (std::size_t n = of_.tracks.size(); n-- > 0;) {
                const LatencyRouting::Track& track = of_.tracks[n];
                const std::size_t late = starts_[n] + track.chain.reported + early(track);
                switch (track.to) {
                case To::track: arrive(starts_[track.track], late); break;
                case To::main: arrive(main_starts_, late); break;
                case To::hardware:
                    // It leaves with Main, which is as late again after its chain (LAT-4), or
                    // earlier.
                    arrive(main_starts_, std::max(late + track.ahead, of_.main.reported)
                                             - of_.main.reported);
                    break;
                case To::nowhere: break;
                }
                for (const LatencyRouting::Send& send : track.sends) {
                    if (send.closes_loop) {
                        continue;
                    }
                    std::size_t tap = starts_[n] + send.tap.reported;
                    // What runs before the Device gives it that much time. That is less once
                    // one of those is switched off: then all may come later.
                    tap -= std::min(tap, send.before_listener);
                    // A Device of its own hears it at once.
                    arrive(start(send), tap + (send.to == n ? 0 : early(track)));
                }
            }
        }
    }

    // What leaves before Main's sound can only do so if that waits (SYNC-3, TRK-30, LAT-10).
    void make_room_for_early()
    {
        const auto on_main = static_cast<std::int64_t>(of_.main.reported);
        const auto wait_for = [&](std::int64_t ahead) {
            if (ahead > on_main) {
                main_starts_ = std::max(main_starts_, static_cast<std::size_t>(ahead - on_main));
            }
        };
        for (const std::int64_t ahead : of_.early) {
            wait_for(ahead);
        }
        for (const LatencyRouting::Port& port : of_.ports) {
            if (port.used) {
                wait_for(-port.offset);
            }
        }
        for (const LatencyRouting::Track& track : of_.tracks) {
            wait_for(-track.own_delay);
            for (const LatencyRouting::Voltage& voltage : track.voltages) {
                wait_for(static_cast<std::int64_t>(voltage.ahead) - track.own_delay);
            }
            if (track.port) {
                wait_for(-(of_.ports[*track.port].offset + track.own_delay));
            }
        }
    }

    // All that a live track goes into, by its output and its Sends, and the tracks whose notes
    // it shares. What only listens, a sidechain or a follower, hears it as it is.
    [[nodiscard]] std::vector<bool> on_the_way_of_live() const
    {
        std::vector<bool> on_the_way(of_.tracks.size(), false);
        std::vector<std::size_t> next;
        for (std::size_t n = 0; n < of_.tracks.size(); ++n) {
            if (of_.tracks[n].live) {
                next.push_back(n);
            }
        }
        while (!next.empty()) {
            const std::size_t n = next.back();
            next.pop_back();
            if (on_the_way[n]) {
                continue;
            }
            on_the_way[n] = true;
            const LatencyRouting::Track& track = of_.tracks[n];
            if (track.to == To::track) {
                next.push_back(track.track);
            }
            for (const LatencyRouting::Send& send : track.sends) {
                if (is_heard(send) && send.to) {
                    next.push_back(*send.to);
                }
            }
            for (std::size_t other = 0; other < of_.tracks.size(); ++other) {
                if (std::ranges::count(track.with, other) > 0
                    || std::ranges::count(of_.tracks[other].with, n) > 0) {
                    next.push_back(other);
                }
            }
        }
        return on_the_way;
    }

    [[nodiscard]] static bool is_heard(const LatencyRouting::Send& send)
    {
        return !send.closes_loop && !send.only_listens;
    }

    // What is played live waits for nothing (LAT-8): the tracks that it goes through on the way
    // to the speakers start as late as they can and still be in time, so that nothing has to
    // wait after their chains. Their clips wait ahead of them.
    void start_live_late()
    {
        if (total_ == 0) {
            return;
        }
        const std::vector<bool> on_the_way = on_the_way_of_live();
        // Backwards from Main: nowhere may it come later than the rest does. Nothing here goes
        // round in a circle, so this ends.
        constexpr std::size_t open = std::numeric_limits<std::size_t>::max();
        std::vector<std::size_t> latest(of_.tracks.size(), open);
        const auto start_of = [&](std::size_t n) {
            return on_the_way[n] ? latest[n] : starts_[n];
        };
        for (bool changed = true; changed;) {
            changed = false;
            const auto no_later = [&](std::size_t n, std::size_t than) {
                changed = changed || than < latest[n];
                latest[n] = std::min(latest[n], than);
            };
            for (std::size_t n = 0; n < of_.tracks.size(); ++n) {
                if (!on_the_way[n]) {
                    continue;
                }
                const LatencyRouting::Track& track = of_.tracks[n];
                const auto within = [&](std::size_t there, std::size_t takes) {
                    if (there != open) {
                        no_later(n, there - takes);
                    }
                };
                const std::size_t through = track.chain.reported + early(track);
                // Notes for a port, and voltages, leave with Main's sound and not before it. A
                // port with an offset has them that much earlier.
                if (track.port) {
                    within(static_cast<std::size_t>(std::clamp<std::int64_t>(
                               static_cast<std::int64_t>(total_) + of_.ports[*track.port].offset,
                               static_cast<std::int64_t>(early(track)),
                               static_cast<std::int64_t>(total_))),
                           early(track));
                }
                if (std::ranges::any_of(track.voltages, [](const LatencyRouting::Voltage& each) {
                        return each.of_notes && !each.at_once;
                    })) {
                    std::size_t ahead = 0;
                    for (const LatencyRouting::Voltage& voltage : track.voltages) {
                        ahead = std::max(ahead, voltage.ahead);
                    }
                    within(total_ - std::min(total_, ahead), early(track));
                }
                switch (track.sounds ? track.to : To::nowhere) {
                case To::track: within(start_of(track.track), through); break;
                case To::main: within(main_starts_, through); break;
                case To::hardware: within(total_ - track.ahead, through); break;
                case To::nowhere: break;
                }
                for (const LatencyRouting::Send& send : track.sends) {
                    if (is_heard(send)) {
                        within(send.to ? start_of(*send.to) : main_starts_,
                               send.tap.reported + early(track));
                    }
                }
                // So that the notes of one stay in time with those of the other.
                for (const std::size_t other : track.with) {
                    no_later(n, latest[other]);
                    no_later(other, latest[n]);
                }
            }
        }
        for (std::size_t n = 0; n < of_.tracks.size(); ++n) {
            starts_[n] = latest[n] != open ? latest[n] : starts_[n];
        }
    }

    [[nodiscard]] std::size_t arrives(std::size_t n) const
    {
        const LatencyRouting::Track& track = of_.tracks[n];
        switch (track.to) {
        case To::track: return starts_[track.track];
        case To::main: break;
        case To::hardware: return total_ - track.ahead;
        case To::nowhere: return starts_[n] + track.chain.reported + early(track);
        }
        return main_starts_;
    }

    [[nodiscard]] LatencyPlan waits()
    {
        LatencyPlan plan;
        plan.total = total_;
        plan.main_starts = main_starts_;
        plan.main_waits = of_.main.reported - of_.main.running;
        for (const LatencyRouting::Port& port : of_.ports) {
            plan.ports.push_back(static_cast<std::size_t>(
                std::max<std::int64_t>(0, static_cast<std::int64_t>(total_) + port.offset)));
        }
        for (std::size_t n = 0; n < of_.tracks.size(); ++n) {
            const LatencyRouting::Track& track = of_.tracks[n];
            LatencyPlan::Track& planned = plan.tracks.emplace_back();
            planned.starts = starts_[n];
            planned.arrives = arrives(n);
            planned.leaves = moved(planned.arrives, track);
            // One without an Instrument may start later than that, and has nothing to hold back.
            planned.waits = planned.leaves
                            - std::min(planned.leaves, planned.starts + track.chain.running);
            for (const LatencyRouting::Voltage& voltage : track.voltages) {
                const std::size_t late =
                    voltage.at_once ? 0 : plan.voltage_waits(voltage.ahead, track.own_delay);
                const std::size_t already = voltage.of_sound ? planned.starts + track.chain.running
                                            : voltage.of_notes ? planned.starts
                                                               : 0;
                planned.voltages.push_back(late - std::min(late, already));
            }
            for (const LatencyRouting::Send& send : track.sends) {
                const std::size_t tap = starts_[n] + send.tap.running;
                std::size_t there =
                    tap + static_cast<std::size_t>(std::max<std::int64_t>(0, track.own_delay));
                if (!send.closes_loop) {
                    // One that listens, with the sound that its Device acts on (SIDE-5).
                    there = start(send) + send.before_listener;
                    there = send.to == n ? there : moved(there, track);
                }
                // Live sound may come too late for one that only listens (LAT-8).
                planned.sends.push_back({.arrives = there, .waits = there - std::min(there, tap)});
            }
        }
        return plan;
    }

    const LatencyRouting& of_;
    std::vector<std::size_t> starts_;
    std::size_t main_starts_ = 0;
    std::size_t total_ = 0;
};

} // namespace

std::size_t LatencyPlan::voltage_waits(std::size_t ahead, std::int64_t own_delay) const
{
    return static_cast<std::size_t>(
        std::max<std::int64_t>(0, static_cast<std::int64_t>(total - ahead) + own_delay));
}

LatencyPlan plan_latency(const LatencyRouting& routing) { return Planner(routing).plan(); }

} // namespace evenflow::engine
