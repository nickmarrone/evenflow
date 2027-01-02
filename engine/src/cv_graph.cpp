// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_graph.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <stdexcept>
#include <typeinfo>
#include <unordered_map>

namespace evenflow::engine {

namespace {

// How long a change takes to get there.
constexpr double glide_seconds = 0.005;

// How often a module may run on one frame. Two strikes of a gate take three runs.
constexpr int max_runs_on_a_frame = 16;

// How long the stretch of a module that rests is: longer than anything is played.
constexpr std::int64_t rest_frames = std::int64_t{1} << 48;

} // namespace

// The parts

double CvGraph::Line::at(std::int64_t frame) const noexcept EVENFLOW_REALTIME
{
    if (frame <= start) {
        return from;
    }
    if (frame >= end) {
        return to;
    }
    return from + slope * static_cast<double>(frame - start);
}

CvGraph::Line CvGraph::Line::over(std::int64_t start, std::int64_t end, double from,
                                  double to) noexcept EVENFLOW_REALTIME
{
    return {.start = start,
            .end = end,
            .from = from,
            .to = to,
            .slope = from == to || end <= start ? 0.0
                                                : (to - from) / static_cast<double>(end - start)};
}

const CvGraph::Line& CvGraph::Signal::line(std::int64_t number) const noexcept EVENFLOW_REALTIME
{
    return lines[static_cast<std::size_t>(number) & (lines.size() - 1)];
}

void CvGraph::Signal::add(const Line& line) noexcept EVENFLOW_REALTIME
{
    lines[static_cast<std::size_t>(count) & (lines.size() - 1)] = line;
    ++count;
}

std::int64_t CvGraph::Feed::next_start(const Signal& from_signal) const noexcept EVENFLOW_REALTIME
{
    return line + 1 < from_signal.count ? from_signal.line(line + 1).start + delay
                                        : CvModule::never;
}

// Building it

CvGraph::CvGraph(CvPatch patch, const Format& format)
    : glide_frames_(std::max<std::int64_t>(1, std::llround(glide_seconds * format.sample_rate))),
      limit_(format.limit)
{
    if (!(limit_ >= cv_lowest_limit && limit_ <= cv_highest_limit)) {
        throw std::invalid_argument("the limit of CV is out of range");
    }
    connect(patch, format.max_frames);
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        nodes_[n].module = std::move(patch.modules[n].module);
        nodes_[n].module->prepare(format.sample_rate, format.max_frames);
    }
    put_in_order();
    gather_feeds();
    make_room(format.max_frames);
}

CvGraph::~CvGraph() = default;

void CvGraph::connect(const CvPatch& patch, std::size_t max_frames)
{
    const auto demand = [](bool holds, const char* what) {
        if (!holds) {
            throw std::invalid_argument(what);
        }
    };
    std::unordered_map<std::uint64_t, std::size_t> modules;
    std::size_t most_outputs = 0;
    for (const CvPatch::Module& module : patch.modules) {
        demand(module.module != nullptr, "a CV patch has a module that is none");
        demand(modules.emplace(module.id, nodes_.size()).second,
               "a CV patch has two modules with one id");
        const CvPorts ports = module.module->ports();
        demand(module.settings.size() <= ports.inputs.size(),
               "a CV module has more settings than inputs");
        nodes_.push_back({.id = module.id,
                          .first_input = inputs_.size(),
                          .inputs = ports.inputs.size(),
                          .first_signal = signals_.size(),
                          .signals = ports.outputs.size(),
                          .stage = module.stage});
        for (std::size_t n = 0; n < ports.inputs.size(); ++n) {
            const CvInputPort port = ports.inputs[n];
            const bool volts =
                port.kind != CvInputKind::control && port.kind != CvInputKind::choice;
            inputs_.push_back({.base = n < module.settings.size() ? module.settings[n] : 0.0,
                               .low = volts ? -limit_ : 0.0,
                               .high = volts ? limit_ : 1.0,
                               .port = port});
        }
        signals_.resize(signals_.size() + ports.outputs.size());
        most_outputs = std::max(most_outputs, ports.outputs.size());
    }
    read_.resize(inputs_.size());
    written_.resize(most_outputs);

    first_strength_ = inputs_.size();
    std::unordered_map<std::uint64_t, std::size_t> cables;
    for (const CvPatch::Cable& cable : patch.cables) {
        demand(cables.emplace(cable.id, cables.size()).second,
               "a CV patch has two cables with one id");
        inputs_.push_back({.base = cable.strength,
                           .low = -1.0,
                           .high = 1.0,
                           .port = {.kind = CvInputKind::control}});
        cables_by_id_.emplace_back(cable.id, cables_by_id_.size());
    }
    std::ranges::sort(cables_by_id_);
    nodes_by_id_.resize(nodes_.size());
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        nodes_by_id_[n] = n;
    }
    std::ranges::sort(nodes_by_id_, {}, [&](std::size_t n) { return nodes_[n].id; });

    // Where each goes in, and the cable, in the order of the inputs.
    std::vector<std::pair<std::size_t, std::size_t>> ends;
    for (std::size_t n = 0; n < patch.cables.size(); ++n) {
        const CvPatch::Cable& cable = patch.cables[n];
        const auto from = modules.find(cable.from);
        demand(from != modules.end() && cable.output < nodes_[from->second].signals,
               "a CV cable comes from no output");
        if (cable.to_strength) {
            const auto to = cables.find(cable.to);
            demand(to != cables.end(), "a CV cable moves the strength of none");
            ends.emplace_back(first_strength_ + to->second, n);
        } else {
            const auto to = modules.find(cable.to);
            demand(to != modules.end() && cable.input < nodes_[to->second].inputs,
                   "a CV cable goes to no input");
            ends.emplace_back(nodes_[to->second].first_input + cable.input, n);
        }
    }
    std::ranges::sort(ends, {}, [&](const auto& end) {
        return std::pair{end.first, patch.cables[end.second].id};
    });
    for (const auto& [input, n] : ends) {
        const CvPatch::Cable& cable = patch.cables[n];
        const std::size_t node = modules.at(cable.from);
        if (inputs_[input].taps++ == 0) {
            inputs_[input].first_tap = taps_.size();
        }
        taps_.push_back({.cable = cable.id,
                         .from = cable.from,
                         .output = cable.output,
                         .node = node,
                         .signal = nodes_[node].first_signal + cable.output,
                         .strength = first_strength_ + n,
                         .per_volt = cable.per_volt,
                         .delay = static_cast<std::int64_t>(
                             cable.behind ? std::max(cable.delay, max_frames) : cable.delay),
                         .behind = cable.behind,
                         .before = cable.before,
                         .first = cable.first});
    }

    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        for (const std::size_t output : patch.modules[n].only_shown) {
            demand(output < nodes_[n].signals, "a CV module has no such output");
            signals_[nodes_[n].first_signal + output].only_shown = true;
        }
    }
    for (const Tap& tap : taps_) {
        signals_[tap.signal].only_shown = false;
    }

    // Each node with all that comes in, the strengths included.
    std::size_t reached = 0;
    for (Node& node : nodes_) {
        for (std::size_t n = 0; n < node.inputs; ++n) {
            node.all_inputs.push_back(node.first_input + n);
            if (inputs_[node.first_input + n].taps > 0) {
                node.patched.push_back(n);
                read_[node.first_input + n].patched = true;
            }
        }
        for (std::size_t n = 0; n < node.all_inputs.size(); ++n) {
            const Input input = inputs_[node.all_inputs[n]];
            for (std::size_t tap = input.first_tap; tap < input.first_tap + input.taps; ++tap) {
                node.all_taps.push_back(tap);
                node.all_inputs.push_back(taps_[tap].strength);
            }
        }
        reached += node.all_taps.size();
        for (const std::size_t n : node.patched) {
            Input& input = inputs_[node.first_input + n];
            const auto taps = std::span{taps_}.subspan(input.first_tap, input.taps);
            input.straight = std::ranges::all_of(
                taps, [&](const Tap& tap) { return inputs_[tap.strength].taps == 0; });
        }
    }
    demand(reached == taps_.size(), "a CV cable moves its own strength");
}

void CvGraph::gather_feeds()
{
    for (Node& node : nodes_) {
        node.first_feed = feeds_.size();
        for (const std::size_t n : node.all_taps) {
            Tap& tap = taps_[n];
            tap.feed = node.first_feed;
            while (tap.feed < feeds_.size()
                   && (feeds_[tap.feed].signal != tap.signal
                       || feeds_[tap.feed].delay != tap.delay)) {
                ++tap.feed;
            }
            if (tap.feed == feeds_.size()) {
                feeds_.push_back({.signal = tap.signal, .delay = tap.delay});
            }
        }
        node.feeds = feeds_.size() - node.first_feed;
        node.first_heard = node.first_feed;
        node.heard = node.feeds;
    }
    outputs_.resize(signals_.size());
    one_feed_.resize(signals_.size());
    columns_.assign(inputs_.size(), std::numeric_limits<std::size_t>::max());
    std::size_t gains = 0;
    std::size_t most_patched = 0;
    for (Node& node : nodes_) {
        node.can_sum = !node.patched.empty()
                       && std::ranges::all_of(node.patched, [&](std::size_t n) {
                              const Input& input = inputs_[node.first_input + n];
                              return input.straight && input.port.kind == CvInputKind::voltage;
                          });
        if (!node.can_sum) {
            continue;
        }
        node.first_gain = gains;
        gains += node.signals * node.patched.size();
        most_patched = std::max(most_patched, node.patched.size());
        for (std::size_t column = 0; column < node.patched.size(); ++column) {
            const Input& input = inputs_[node.first_input + node.patched[column]];
            columns_[node.first_input + node.patched[column]] = column;
            for (std::size_t n = input.first_tap; n < input.first_tap + input.taps; ++n) {
                node.summed.push_back(
                    {.tap = n, .column = column, .feed = taps_[n].feed});
            }
        }
    }
    sum_gains_.resize(gains);
    sums_.resize(most_patched);
}

void CvGraph::put_in_order()
{
    // Which nodes make a loop together, found so that each comes after what it hears (Tarjan).
    std::vector<std::vector<std::size_t>> parts;
    std::vector<std::size_t> found(nodes_.size(), 0); // from 1 on
    std::vector<std::size_t> lowest(nodes_.size(), 0);
    std::vector<std::size_t> part_of(nodes_.size(), nodes_.size());
    std::vector<std::size_t> open;
    std::size_t next = 1;
    const std::function<void(std::size_t)> visit = [&](std::size_t n) {
        found[n] = lowest[n] = next++;
        open.push_back(n);
        for (const std::size_t tap : nodes_[n].all_taps) {
            const std::size_t from = taps_[tap].node;
            if (taps_[tap].behind) {
                continue;
            }
            if (found[from] == 0) {
                visit(from);
                lowest[n] = std::min(lowest[n], lowest[from]);
            } else if (part_of[from] == nodes_.size()) {
                lowest[n] = std::min(lowest[n], found[from]);
            }
        }
        if (lowest[n] != found[n]) {
            return;
        }
        std::vector<std::size_t>& part = parts.emplace_back();
        std::size_t member = 0;
        do {
            member = open.back();
            open.pop_back();
            part_of[member] = parts.size() - 1;
            part.push_back(member);
        } while (member != n);
    };
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        if (found[n] == 0) {
            visit(n);
        }
    }

    // Where each node's signals go.
    std::vector<std::vector<std::size_t>> hears(nodes_.size());
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        for (const std::size_t tap : nodes_[n].all_taps) {
            if (!taps_[tap].behind) {
                hears[taps_[tap].node].push_back(n);
            }
        }
    }
    std::vector<std::size_t> place(nodes_.size(), 0);
    for (std::size_t p = 0; p < parts.size(); ++p) {
        std::vector<std::size_t>& part = parts[p];
        std::ranges::sort(part);
        // A loop runs from where something comes into it, on along its cables, so that it
        // closes where it gets back to that.
        const auto entry = std::ranges::find_if(part, [&](std::size_t n) {
            return std::ranges::any_of(nodes_[n].all_taps, [&](std::size_t tap) {
                return part_of[taps_[tap].node] != p;
            });
        });
        std::vector<std::size_t> last_first;
        const std::function<void(std::size_t)> follow = [&](std::size_t n) {
            found[n] = 0;
            for (const std::size_t to : hears[n]) {
                if (part_of[to] == p && found[to] != 0) {
                    follow(to);
                }
            }
            last_first.push_back(n);
        };
        follow(entry == part.end() ? part.front() : *entry);

        Group group{.first = order_.size(), .count = part.size()};
        for (std::size_t n = last_first.size(); n-- > 0;) {
            place[last_first[n]] = order_.size();
            order_.push_back(last_first[n]);
        }
        for (const std::size_t n : part) {
            for (const std::size_t tap : nodes_[n].all_taps) {
                if (!taps_[tap].behind && part_of[taps_[tap].node] == p
                    && place[taps_[tap].node] >= place[n]) {
                    taps_[tap].delay = std::max(taps_[tap].delay, cv_point_frames);
                    group.loop = true;
                }
            }
        }
        // Parts come after what they hear, whose stages are settled.
        for (const std::size_t n : part) {
            group.stage = std::max(group.stage, nodes_[n].stage);
            for (const std::size_t tap : nodes_[n].all_taps) {
                if (!taps_[tap].behind) {
                    group.stage = std::max(group.stage, nodes_[taps_[tap].node].stage);
                }
            }
        }
        for (const std::size_t n : part) {
            nodes_[n].stage = group.stage;
            nodes_[n].group = groups_.size();
        }
        groups_.push_back(group);
    }
}

void CvGraph::make_room(std::size_t max_frames)
{
    for (const Tap& tap : taps_) {
        nodes_[tap.node].kept = std::max(nodes_[tap.node].kept, tap.delay);
    }
    // A block takes half of a ring at most, so that what is heard late is still there.
    // Most modules jump now and then, and whenever what they hear does; those on every frame,
    // and what hears them, need more. A track's voices make many signals, so each has no more
    // than it needs.
    constexpr std::size_t most_heard = 14;
    std::vector<std::size_t> heard(nodes_.size(), 1); // modules, itself among them
    for (bool more = true; more;) {
        more = false;
        for (const std::size_t n : order_) {
            std::size_t all = 1;
            for (const std::size_t tap : nodes_[n].all_taps) {
                all = std::min(most_heard, all + heard[taps_[tap].node]);
            }
            more = more || all > heard[n];
            heard[n] = std::max(heard[n], all);
        }
    }
    const auto usual_of = [&](std::size_t n) {
        return std::bit_ceil(max_frames / 8 + 32 * heard[n]);
    };
    const std::size_t dense = std::bit_ceil(64 + 2 * max_frames);
    std::vector<bool> is_dense(nodes_.size(), false);
    for (bool more = true; more;) {
        more = false;
        for (const std::size_t n : order_) {
            if (!is_dense[n]
                && (nodes_[n].module->ports().every_frame
                    || std::ranges::any_of(nodes_[n].all_taps, [&](std::size_t tap) {
                           return is_dense[taps_[tap].node];
                       }))) {
                is_dense[n] = true;
                more = true;
            }
        }
    }
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        const auto kept = static_cast<std::size_t>(nodes_[n].kept);
        const std::size_t room =
            is_dense[n] ? std::bit_ceil(dense + 2 * kept) : std::bit_ceil(usual_of(n) + kept / 8);
        for (std::size_t s = 0; s < nodes_[n].signals; ++s) {
            Signal& signal = signals_[nodes_[n].first_signal + s];
            signal.lines.resize(signal.only_shown ? 2 : 2 * room);
        }
        nodes_[n].most_lines = static_cast<std::int64_t>(is_dense[n] ? dense : usual_of(n));
    }
}

// Going on from the graph before

void CvGraph::take_over_from(const CvGraph& previous) noexcept EVENFLOW_REALTIME
{
    now_ = previous.now_;
    block_start_ = now_;
    to_song_ = previous.to_song_;
    time_ = previous.time_after(previous.now_ - previous.block_start_);
    for (Node& node : nodes_) {
        // What was worked out in here, if anything, counts no more.
        node.stale = true;
        node.settled = false;
        node.sums = false;
    }
    // The modules first, as an input goes by which of them are still there.
    std::size_t old = 0;
    for (const std::size_t n : nodes_by_id_) {
        Node& node = nodes_[n];
        while (old < previous.nodes_by_id_.size()
               && previous.nodes_[previous.nodes_by_id_[old]].id < node.id) {
            ++old;
        }
        if (old == previous.nodes_by_id_.size()) {
            break;
        }
        const Node& was = previous.nodes_[previous.nodes_by_id_[old]];
        const CvModule& module = *node.module;
        const CvModule& before = *was.module;
        if (was.id != node.id || typeid(module) != typeid(before)) {
            continue;
        }
        node.carried = true;
        node.module->take_over_from(before);
        node.at = was.at;
        set_asleep(node, was.sleeps);
        for (std::size_t s = 0; s < node.signals; ++s) {
            const auto output = module.output_before(s, before);
            if (!output || *output >= was.signals) {
                continue;
            }
            const Signal& from = previous.signals_[was.first_signal + *output];
            Signal& to = signals_[node.first_signal + s];
            // As far back as it is heard.
            const std::int64_t back = now_ - std::max(cv_point_frames, node.kept);
            const std::int64_t most =
                static_cast<std::int64_t>(std::min(from.lines.size(), to.lines.size()) / 2);
            const std::int64_t oldest = std::max<std::int64_t>(0, from.count - most);
            std::int64_t first = from.count;
            while (first > oldest
                   && (first == from.count || from.line(first).start > back)) {
                --first;
            }
            if (first < from.count && from.only_shown && from.line(first).start > back) {
                // What was not kept was near what is: a cable that is late starts there.
                const Line& oldest_kept = from.line(first);
                to.add(Line::over(back, oldest_kept.start, oldest_kept.from, oldest_kept.from));
            }
            for (std::int64_t line = first; line < from.count; ++line) {
                to.add(from.line(line));
            }
        }
    }
    for (Node& node : nodes_) {
        if (!node.carried) {
            node.module->joins();
        }
    }
    old = 0;
    for (const std::size_t n : nodes_by_id_) {
        const Node& node = nodes_[n];
        if (!node.carried) {
            continue;
        }
        while (previous.nodes_[previous.nodes_by_id_[old]].id < node.id) {
            ++old;
        }
        const Node& was = previous.nodes_[previous.nodes_by_id_[old]];
        for (std::size_t i = 0; i < node.inputs; ++i) {
            const auto from = node.module->input_before(i, *was.module);
            if (from && *from < was.inputs) {
                carry(inputs_[node.first_input + i], previous.inputs_[was.first_input + *from],
                      previous);
            }
        }
    }
    old = 0;
    for (const auto& [id, n] : cables_by_id_) {
        while (old < previous.cables_by_id_.size() && previous.cables_by_id_[old].first < id) {
            ++old;
        }
        if (old < previous.cables_by_id_.size() && previous.cables_by_id_[old].first == id) {
            carry(inputs_[first_strength_ + n],
                  previous.inputs_[previous.first_strength_ + previous.cables_by_id_[old].second],
                  previous);
        }
    }
}

void CvGraph::carry(Input& input, const Input& was, const CvGraph& before) noexcept
    EVENFLOW_REALTIME
{
    input.on = was.on;
    input.glide = was.glide;
    input.changed = was.changed;
    input.before = was.before;
    if (!input.port.glides()) {
        return;
    }
    bool same = limit_ == before.limit_ && input.base == was.base && input.taps == was.taps;
    for (std::size_t n = 0; same && n < input.taps; ++n) {
        const Tap& now = taps_[input.first_tap + n];
        const Tap& then = before.taps_[was.first_tap + n];
        same = now.cable == then.cable && now.from == then.from && now.output == then.output
               && now.per_volt == then.per_volt && now.delay == then.delay
               && nodes_[now.node].carried;
    }
    if (!same && !was.changed) {
        input.changed = true;
        input.before = before.value_of(was, now_);
    }
}

// Running it

double CvGraph::held(double volts) const noexcept EVENFLOW_REALTIME
{
    return std::isfinite(volts) ? std::clamp(volts, -limit_, limit_) : 0.0;
}

std::int64_t CvGraph::next_point(std::int64_t frame) const noexcept EVENFLOW_REALTIME
{
    const std::int64_t past = (frame + to_song_) % cv_point_frames;
    return frame + cv_point_frames - (past < 0 ? past + cv_point_frames : past);
}

double CvGraph::before(const Tap& tap) const noexcept EVENFLOW_REALTIME
{
    const Signal& signal = signals_[tap.signal];
    return tap.first && signal.count > 0 ? signal.line(0).from : tap.before;
}

double CvGraph::without_glide(const Input& input, std::int64_t frame) const noexcept
    EVENFLOW_REALTIME
{
    double volts = input.base;
    for (std::size_t n = input.first_tap; n < input.first_tap + input.taps; ++n) {
        const Tap& tap = taps_[n];
        const std::int64_t line = feeds_[tap.feed].line;
        const double carried = line >= 0
                                   ? signals_[tap.signal].line(line).at(frame - tap.delay)
                                   : before(tap);
        volts += carried * tap.per_volt * value_of(inputs_[tap.strength], frame);
    }
    return volts;
}

double CvGraph::value_of(const Input& input, std::int64_t frame) const noexcept EVENFLOW_REALTIME
{
    return input.still ? input.value
                       : std::clamp(without_glide(input, frame) + input.glide.at(frame), input.low,
                                    input.high);
}

std::pair<double, double> CvGraph::ends_of(const Input& input, std::int64_t from,
                                           std::int64_t to) const noexcept EVENFLOW_REALTIME
{
    if (input.still) {
        return {input.value, input.value};
    }
    const auto [first, last] = sums_of(input, from, to);
    return {std::clamp(first, input.low, input.high), std::clamp(last, input.low, input.high)};
}

std::pair<double, double> CvGraph::sums_of(const Input& input, std::int64_t from,
                                           std::int64_t to) const noexcept EVENFLOW_REALTIME
{
    double first = input.base + input.glide.at(from);
    double last = input.base + input.glide.at(to);
    for (const Tap& tap : std::span{taps_}.subspan(input.first_tap, input.taps)) {
        double here = 0.0;
        double there = 0.0;
        if (const std::int64_t now = feeds_[tap.feed].line; now < 0) {
            here = there = before(tap);
        } else {
            const Line& line = signals_[tap.signal].line(now);
            here = line.at(from - tap.delay);
            there = line.from == line.to ? here : line.at(to - tap.delay);
        }
        const Input& strength = inputs_[tap.strength];
        if (strength.still) {
            const double by = tap.per_volt * strength.value;
            first += here * by;
            last += there * by;
        } else {
            first += here * tap.per_volt * value_of(strength, from);
            last += there * tap.per_volt * value_of(strength, to);
        }
    }
    return {first, last};
}

std::int64_t CvGraph::straight_for(const Node& node, std::int64_t frame,
                                   std::span<CvStretch::Input> read) const noexcept
    EVENFLOW_REALTIME
{
    if (!node.settled) {
        return 0;
    }
    std::int64_t length = rest_frames;
    for (const std::size_t n : node.patched) {
        const Input& input = inputs_[node.first_input + n];
        if (!input.straight) {
            return 0;
        }
        for (const Tap& tap : std::span{taps_}.subspan(input.first_tap, input.taps)) {
            const std::int64_t now = feeds_[tap.feed].line;
            if (now < 0) {
                continue;
            }
            const Line& line = signals_[tap.signal].line(now);
            const std::int64_t end = line.end + tap.delay;
            if (line.from == line.to || end <= frame) {
                continue; // it stands
            }
            if (input.port.kind == CvInputKind::gate) {
                return 0; // it may go on or off on the way
            }
            length = std::min(length, end - frame);
        }
    }
    for (const std::size_t n : node.patched) {
        const Input& input = inputs_[node.first_input + n];
        const double last = sums_of(input, frame, frame + length).second;
        if (last < input.low || last > input.high) {
            return 0;
        }
        read[n].to = last;
    }
    return length;
}

void CvStretch::work_out(std::size_t input) const noexcept EVENFLOW_REALTIME
{
    const CvGraph::Node& node = graph_->nodes_[node_];
    Input& read = inputs_[input];
    std::tie(read.from, read.to) =
        graph_->ends_of(graph_->inputs_[node.first_input + input], frame_, frame_ + planned_);
    read.waits = false;
}

bool CvStretch::sums() noexcept EVENFLOW_REALTIME
{
    if (summed_ == 0) {
        return false;
    }
    std::ranges::fill(sums_, Sum{});
    std::ranges::fill(sum_gains_, 0.0);
    sums_said_ = true;
    return true;
}

void CvStretch::lengthen() noexcept EVENFLOW_REALTIME
{
    // Something ends sooner than at the next point.
    if (length_ != planned_ || length_ < graph_->next_point(frame_) - frame_) {
        return;
    }
    if (const std::int64_t length = graph_->straight_for(graph_->nodes_[node_], frame_, inputs_);
        length > length_) {
        length_ = planned_ = length;
    }
}

bool CvGraph::stand_still(const Node& node) const noexcept EVENFLOW_REALTIME
{
    return node.settled
           && std::ranges::all_of(heard_feeds(node), [&](const Feed& feed) noexcept EVENFLOW_REALTIME {
                  if (feed.line < 0) {
                      return true;
                  }
                  const Line& line = signals_[feed.signal].line(feed.line);
                  return line.from == line.to && line.end - line.start >= rest_frames;
              });
}

ModulationTime CvGraph::time_after(std::int64_t frames) const noexcept EVENFLOW_REALTIME
{
    return CvStretch::later(time_, frames);
}

void CvGraph::run(std::size_t frames, std::int64_t song_frame, const ModulationTime& time) noexcept
    EVENFLOW_REALTIME
{
    start(frames, song_frame, time);
    finish();
}

void CvGraph::start(std::size_t frames, std::int64_t song_frame,
                    const ModulationTime& time) noexcept EVENFLOW_REALTIME
{
    // Less than a frame apart is only rounding.
    const ModulationTime expected = time_after(now_ - block_start_);
    const double apart = static_cast<double>(time.tick - expected.tick)
                         + (time.into_tick - expected.into_tick);
    if (time.starts || time.playing != expected.playing
        || time.ticks_per_frame != expected.ticks_per_frame
        || time.ticks_per_bar != expected.ticks_per_bar || time.first_bar != expected.first_bar
        || std::abs(apart) > 0.5 * time.ticks_per_frame) {
        for (Node& node : nodes_) {
            node.stale = true;
        }
    }
    time_ = time;
    block_start_ = now_;
    to_song_ = song_frame - now_;
    block_end_ = now_ + static_cast<std::int64_t>(frames);
    for (Group& group : groups_) {
        group.done = false;
    }
}

void CvGraph::reach(std::size_t stage) noexcept EVENFLOW_REALTIME
{
    for (Group& group : groups_) {
        if (!group.done && group.stage <= stage) {
            run_group(group);
        }
    }
}

void CvGraph::finish() noexcept EVENFLOW_REALTIME
{
    for (Group& group : groups_) {
        if (!group.done) {
            run_group(group);
        }
    }
    now_ = block_end_;
}

void CvGraph::run_group(Group& group) noexcept EVENFLOW_REALTIME
{
    group.done = true;
    if (group.asleep == group.count) {
        return;
    }
    for (std::int64_t from = block_start_; from < block_end_;) {
        const std::int64_t to = group.loop ? std::min(block_end_, next_point(from)) : block_end_;
        for (std::size_t n = group.first; n < group.first + group.count; ++n) {
            Node& node = nodes_[order_[n]];
            if (from == block_start_) {
                node.room = node.most_lines;
            }
            if (!node.sleeps) {
                run_node(node, from, to);
            }
        }
        from = to;
    }
}

void CvGraph::hear_all(Node& node) noexcept EVENFLOW_REALTIME
{
    node.choosy = false;
    node.first_heard = node.first_feed;
    node.heard = node.feeds;
    for (Feed& feed : feeds_of(node)) {
        const Signal& signal = signals_[feed.signal];
        feed.line =
            std::max(feed.line,
                     std::max<std::int64_t>(
                         -1, signal.count - static_cast<std::int64_t>(signal.lines.size() / 2)));
    }
}

void CvGraph::sleep(std::size_t module, bool sleeps) noexcept EVENFLOW_REALTIME
{
    Node& node = nodes_[module];
    if (node.sleeps && !sleeps) {
        node.stale = true;
        hear_all(node);
    }
    set_asleep(node, sleeps);
}

void CvGraph::set_asleep(Node& node, bool sleeps) noexcept EVENFLOW_REALTIME
{
    if (node.sleeps != sleeps) {
        node.sleeps = sleeps;
        Group& group = groups_[node.group];
        group.asleep += sleeps ? 1U : 0U;
        group.asleep -= sleeps ? 0U : 1U;
    }
}

void CvGraph::run_node(Node& node, std::int64_t begin, std::int64_t end) noexcept
    EVENFLOW_REALTIME
{
    std::int64_t from = begin;
    int runs = 0; // on that frame
    while (true) {
        if (node.sums && sum_across(node, from, end)) {
            return;
        }
        std::int64_t frame = node.stale || node.until == CvModule::never ? from : node.until;
        frame = std::min(frame, node.module->wakes_at());
        if (!node.anew) {
            frame = std::min(frame, node.anew_at);
        }
        for (const Feed& feed : heard_feeds(node)) {
            frame = std::min(frame, feed.next_start(signals_[feed.signal]));
        }
        frame = std::max(frame, from);
        // Little room is left: only at the points from here on, for which there is enough.
        if (node.room <= (block_end_ - from) / cv_point_frames + 2 && !node.stale) {
            frame = std::max(frame, next_point(node.at));
        }
        if (frame >= end) {
            return;
        }
        runs = frame == from ? runs + 1 : 1;
        if (runs > max_runs_on_a_frame) {
            from = frame + 1;
            runs = 0;
            continue;
        }
        from = frame;
        work_out(node, frame);
    }
}

bool CvGraph::sum_across(Node& node, std::int64_t from, std::int64_t end) noexcept
    EVENFLOW_REALTIME
{
    if (node.stale || !node.settled || node.module->wakes_at() < end
        || (!node.anew && node.anew_at < end)) {
        return false;
    }
    const std::span<Feed> feeds = feeds_of(node);
    if (std::ranges::any_of(feeds, [](const Feed& feed) noexcept EVENFLOW_REALTIME {
            return feed.line < 0; // nothing has got there
        })) {
        return false;
    }
    if (fold_feeds(node)) {
        return one_feed_across(node, from, end);
    }
    const std::int64_t least_room = (block_end_ - from) / cv_point_frames + 2;
    while (true) {
        std::int64_t start = std::max(node.until, from);
        for (const Feed& feed : feeds) {
            start = std::min(start, feed.next_start(signals_[feed.signal]));
        }
        if (start >= end) {
            return true;
        }
        if (start < from || node.room <= least_room || !sum_stretch(node, start)) {
            return false;
        }
    }
}

bool CvGraph::fold_feeds(Node& node) noexcept EVENFLOW_REALTIME
{
    std::optional<std::size_t> moving;
    bool known = node.folded;
    for (std::size_t n = node.first_feed; n < node.first_feed + node.feeds; ++n) {
        const Feed& feed = feeds_[n];
        const Signal& signal = signals_[feed.signal];
        const Line& line = signal.line(feed.line);
        if (feed.line + 1 == signal.count && line.from == line.to) {
            known = known && (feed.folded == feed.line || node.moving == n);
        } else if (moving) {
            return false;
        } else {
            moving = n;
        }
    }
    // If all stand, any will do.
    if (!known || (moving && *moving != node.moving)) {
        node.moving = moving.value_or(node.first_feed);
        work_out_one_feed(node);
        node.folded = true;
    }
    return true;
}

void CvGraph::work_out_one_feed(Node& node) noexcept EVENFLOW_REALTIME
{
    // Narrows it to where `add` and `gain` times the signal is between `low` and `high`.
    const auto keep = [&node](double add, double gain, double low, double high)
                          noexcept EVENFLOW_REALTIME {
        if (gain == 0.0) {
            if (!(add >= low && add <= high)) {
                node.feed_high = -std::numeric_limits<double>::infinity();
            }
            return;
        }
        const double first = (low - add) / gain;
        const double last = (high - add) / gain;
        node.feed_low = std::max(node.feed_low, std::min(first, last));
        node.feed_high = std::min(node.feed_high, std::max(first, last));
    };
    node.feed_low = -std::numeric_limits<double>::infinity();
    node.feed_high = std::numeric_limits<double>::infinity();
    const std::size_t patched = node.patched.size();
    for (std::size_t output = 0; output < node.signals; ++output) {
        one_feed_[node.first_signal + output] = {.add = outputs_[node.first_signal + output].add};
    }
    // What stands in each input, and how much of what moves.
    for (std::size_t column = 0; column < patched; ++column) {
        sums_[column] = {inputs_[node.first_input + node.patched[column]].base, 0.0};
    }
    for (std::size_t n = node.first_feed; n < node.first_feed + node.feeds; ++n) {
        Feed& feed = feeds_[n];
        feed.folded = n == node.moving ? -1 : feed.line;
        feed.here = signals_[feed.signal].line(feed.line).to;
    }
    for (const Summed& each : node.summed) {
        const double by = taps_[each.tap].per_volt * inputs_[taps_[each.tap].strength].value;
        if (each.feed == node.moving) {
            sums_[each.column].second += by;
        } else {
            sums_[each.column].first += by * feeds_[each.feed].here;
        }
    }
    for (std::size_t column = 0; column < patched; ++column) {
        const Input& input = inputs_[node.first_input + node.patched[column]];
        const auto [add, by] = sums_[column];
        keep(add, by, input.low, input.high);
        for (std::size_t output = 0; output < node.signals; ++output) {
            const double gain = sum_gains_[node.first_gain + output * patched + column];
            one_feed_[node.first_signal + output].add += gain * add;
            one_feed_[node.first_signal + output].gain += gain * by;
        }
    }
    for (std::size_t output = 0; output < node.signals; ++output) {
        const OfFeed& each = one_feed_[node.first_signal + output];
        const CvStretch::Sum& sum = outputs_[node.first_signal + output];
        keep(each.add, each.gain, std::max(sum.low, -limit_), std::min(sum.high, limit_));
    }
}

bool CvGraph::one_feed_across(Node& node, std::int64_t from, std::int64_t end) noexcept
    EVENFLOW_REALTIME
{
    Feed& feed = feeds_[node.moving];
    const Signal& signal = signals_[feed.signal];
    const std::int64_t least_room = (block_end_ - from) / cv_point_frames + 2;
    const auto write = [&](const Line& line, std::int64_t start,
                           bool only_shown) noexcept EVENFLOW_REALTIME {
        for (std::size_t n = node.first_signal; n < node.first_signal + node.signals; ++n) {
            if (signals_[n].only_shown != only_shown) {
                continue;
            }
            const OfFeed& each = one_feed_[n];
            signals_[n].add({.start = start,
                             .end = line.end + feed.delay,
                             .from = each.add + each.gain * line.from,
                             .to = each.add + each.gain * line.to,
                             .slope = each.gain * line.slope});
        }
    };
    const std::int64_t before = feed.line;
    const auto done = [&](bool all) noexcept EVENFLOW_REALTIME {
        if (feed.line != before) {
            write(signal.line(feed.line), node.at, true);
        }
        return all;
    };
    while (true) {
        const std::int64_t start = feed.next_start(signal);
        if (node.until < end && node.until < start) {
            return done(false);
        }
        if (start >= end) {
            return done(true);
        }
        if (start < from || node.room <= least_room) {
            return done(false);
        }
        const Line& line = signal.line(feed.line + 1);
        // Where something is cut off, it is no straight line.
        if (!(std::min(line.from, line.to) >= node.feed_low
              && std::max(line.from, line.to) <= node.feed_high)) {
            return done(false);
        }
        const std::int64_t stop = line.end + feed.delay;
        write(line, start, false);
        ++feed.line;
        node.at = start;
        node.until = stop;
        --node.room;
    }
}

bool CvGraph::sum_stretch(Node& node, std::int64_t start) noexcept EVENFLOW_REALTIME
{
    const auto next_starts = [&](const Feed& feed) noexcept EVENFLOW_REALTIME {
        return feed.next_start(signals_[feed.signal]) == start;
    };
    // One at a time of those on this frame.
    const auto line_of = [&](const Feed& feed) noexcept EVENFLOW_REALTIME -> const Line& {
        return signals_[feed.signal].line(feed.line + (next_starts(feed) ? 1 : 0));
    };
    std::int64_t length = rest_frames;
    for (const Feed& feed : feeds_of(node)) {
        const Line& line = line_of(feed);
        const std::int64_t stop = line.end + feed.delay;
        if (line.start == line.end ? line.start + feed.delay == start
                                   : line.from != line.to && stop > start) {
            length = std::min(length, stop - start);
        }
    }
    for (Feed& feed : feeds_of(node)) {
        const Line& line = line_of(feed);
        feed.here = line.at(start - feed.delay);
        feed.there = line.from == line.to ? feed.here : line.at(start + length - feed.delay);
    }

    const std::size_t patched = node.patched.size();
    for (std::size_t n = 0; n < patched; ++n) {
        const double base = inputs_[node.first_input + node.patched[n]].base;
        sums_[n] = {base, base};
    }
    for (const Summed& each : node.summed) {
        const Tap& tap = taps_[each.tap];
        const Feed& feed = feeds_[each.feed];
        const double by = tap.per_volt * inputs_[tap.strength].value;
        sums_[each.column].first += feed.here * by;
        sums_[each.column].second += feed.there * by;
    }
    // Where something is cut off, it is no straight line.
    for (std::size_t n = 0; n < patched; ++n) {
        const Input& input = inputs_[node.first_input + node.patched[n]];
        if (!(std::min(sums_[n].first, sums_[n].second) >= input.low
              && std::max(sums_[n].first, sums_[n].second) <= input.high)) {
            return false;
        }
    }
    const double* gains = sum_gains_.data() + node.first_gain;
    for (std::size_t output = 0; output < node.signals; ++output, gains += patched) {
        const CvStretch::Sum& sum = outputs_[node.first_signal + output];
        double first = sum.add;
        double last = first;
        for (std::size_t n = 0; n < patched; ++n) {
            first += gains[n] * sums_[n].first;
            last += gains[n] * sums_[n].second;
        }
        if (!(std::min(first, last) >= std::max(sum.low, -limit_)
              && std::max(first, last) <= std::min(sum.high, limit_))) {
            return false;
        }
        written_[output].from = first;
        written_[output].to = last;
    }
    for (std::size_t output = 0; output < node.signals; ++output) {
        signals_[node.first_signal + output].add(
            Line::over(start, start + length, written_[output].from, written_[output].to));
    }
    for (Feed& feed : feeds_of(node)) {
        feed.line += next_starts(feed) ? 1 : 0;
    }
    node.at = start;
    node.until = start + length;
    --node.room;
    return true;
}

bool CvGraph::begins_anew(Node& node, std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    if (frame < node.anew_at || (node.anew && frame > node.anew_at)) {
        return false;
    }
    node.anew = true;
    if (!node.module->begins_anew()) {
        return false;
    }
    node.settled = false;
    for (std::size_t n = node.first_input; n < node.first_input + node.inputs; ++n) {
        inputs_[n].on = false; // a gate that is on starts it
    }
    return true;
}

void CvGraph::work_out(Node& node, std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    const bool anew = begins_anew(node, frame);
    if (node.choosy && (node.stale || !node.settled || node.module->wakes_at() <= frame)) {
        hear_all(node);
    }
    std::int64_t length = next_point(frame) - frame;
    for (Feed& feed : heard_feeds(node)) {
        const Signal& signal = signals_[feed.signal];
        while (feed.next_start(signal) < frame) {
            ++feed.line;
        }
        // One at a time of those on this frame, as each has something to say.
        if (feed.next_start(signal) == frame) {
            ++feed.line;
        }
        if (feed.line >= 0) {
            const Line& line = signal.line(feed.line);
            const std::int64_t line_end = line.end + feed.delay;
            if (line_end > frame || line.start + feed.delay == frame) {
                length = std::min(length, line_end - frame);
            }
        }
    }
    // What nothing moves is worked out once, and then again when it is set.
    const bool settled = node.settled;
    if (!settled) {
        node.settled = true;
        // The strengths come after what they are the strength of, which needs them.
        for (std::size_t n = node.all_inputs.size(); n-- > 0;) {
            Input& input = inputs_[node.all_inputs[n]];
            if (input.changed) {
                input.changed = false;
                input.glide = Line::over(frame, frame + glide_frames_,
                                         input.before - without_glide(input, frame), 0.0);
            }
            const bool glides = input.glide.end > frame;
            if (glides) {
                length = std::min(length, input.glide.end - frame);
                node.settled = false;
            }
            input.still = false;
            if (!glides && input.taps == 0) {
                input.value = value_of(input, frame);
                input.still = true;
            }
        }
    }

    const std::span<const std::size_t> counting =
        node.choosy ? std::span<const std::size_t>{&node.only_input, node.heard} : node.patched;
    const std::size_t inputs = settled ? counting.size() : node.inputs;
    const auto place = [&](std::size_t n) noexcept EVENFLOW_REALTIME {
        return node.first_input + (settled ? counting[n] : n);
    };
    const std::int64_t planned = length;
    for (std::size_t n = 0; n < inputs; ++n) {
        Input& input = inputs_[place(n)];
        CvStretch::Input& read = read_[place(n)];
        // Of a module with many inputs only a few may count now.
        read.waits = settled && input.port.kind != CvInputKind::gate;
        if (read.waits) {
            read.on = read.rose = read.fell = false;
            continue;
        }
        std::tie(read.from, read.to) = ends_of(input, frame, frame + length);
        read.rose = false;
        read.fell = false;
        if (input.port.kind != CvInputKind::gate) {
            read.on = false;
            continue;
        }
        const bool was_on = input.on;
        input.on = was_on ? read.from >= cv_gate_off_below : read.from > cv_gate_on_above;
        read.on = input.on;
        read.rose = input.on && !was_on;
        read.fell = was_on && !input.on;
        if (read.rose || read.fell) {
            node.settled = false; // it does so no more in the next
        }
        // Up to where it changes over. A straight line has not, if it has not at its end.
        const auto changes = [&](double value) noexcept EVENFLOW_REALTIME {
            return input.on ? value < cv_gate_off_below : value > cv_gate_on_above;
        };
        if (input.still || (input.straight && !changes(read.to))) {
            continue;
        }
        for (std::int64_t ahead = 1; ahead < length; ++ahead) {
            if (changes(value_of(input, frame + ahead))) {
                length = ahead;
            }
        }
    }
    if (length != planned) {
        for (std::size_t n = 0; n < inputs; ++n) {
            if (!read_[place(n)].waits) {
                read_[place(n)].to = value_of(inputs_[place(n)], frame + length);
            }
        }
    }
    for (std::size_t n = 0; n < node.signals; ++n) {
        const Signal& signal = signals_[node.first_signal + n];
        const double last = signal.count > 0 && !anew ? signal.line(signal.count - 1).at(frame) : 0.0;
        written_[n] = {.last = last, .from = last, .to = last};
    }

    // One for all, as to make it anew costs as much as a small module takes to run.
    CvStretch& stretch = stretch_;
    stretch.rests_ = false;
    stretch.time_.reset();
    stretch.sums_said_ = false;
    stretch.only_said_ = false;
    stretch.summed_ = 0;
    stretch.first_patched_ = node.patched.empty() ? node.inputs : node.patched.front();
    stretch.frame_ = frame;
    stretch.length_ = length;
    stretch.planned_ = length;
    stretch.block_time_ = &time_;
    stretch.into_block_ = frame - block_start_;
    stretch.elapsed_ = node.at == CvModule::never || anew ? 0 : frame - node.at;
    stretch.settled_ = settled;
    stretch.graph_ = this;
    stretch.node_ = static_cast<std::size_t>(&node - nodes_.data());
    stretch.inputs_ = std::span{read_}.subspan(node.first_input, node.inputs);
    stretch.outputs_ = std::span{written_}.first(node.signals);
    if (node.can_sum && settled) {
        stretch.summed_ = node.patched.size();
        stretch.sums_ = std::span{outputs_}.subspan(node.first_signal, node.signals);
        stretch.sum_gains_ =
            std::span{sum_gains_}.subspan(node.first_gain, node.signals * node.patched.size());
        stretch.columns_ = std::span{columns_}.subspan(node.first_input, node.inputs);
    }
    node.module->run(stretch);
    node.sums = stretch.sums_said_;
    if (stretch.only_said_ && !node.choosy && node.settled) {
        // Only what is simple: one cable, of a steady strength, into no gate.
        const Input* const input =
            stretch.only_ ? &inputs_[node.first_input + *stretch.only_] : nullptr;
        if (input == nullptr || input->taps == 0) {
            node.choosy = true;
            node.heard = 0;
        } else if (input->taps == 1 && input->straight
                   && input->port.kind != CvInputKind::gate) {
            node.choosy = true;
            node.only_input = *stretch.only_;
            node.first_heard = taps_[input->first_tap].feed;
            node.heard = 1;
        }
    }
    node.folded = false;
    if (stretch.length_ > length
        && std::ranges::any_of(stretch.outputs_, [&](const CvStretch::Output& each) noexcept
                               EVENFLOW_REALTIME { return held(each.to) != each.to; })) {
        // On the way it gets to the limit, where it is not straight: only to the next point.
        const double part = static_cast<double>(length) / static_cast<double>(stretch.length_);
        for (CvStretch::Output& each : stretch.outputs_) {
            each.to = each.from + (each.to - each.from) * part;
        }
        stretch.length_ = length;
    }
    const bool rests =
        stretch.rests_ && stretch.length_ == stretch.planned_ && stand_still(node);
    const std::int64_t end = frame + (rests ? rest_frames : stretch.length_);

    for (std::size_t n = 0; n < node.signals; ++n) {
        const double from = held(written_[n].from);
        const double to = written_[n].to == written_[n].from ? from : held(written_[n].to);
        signals_[node.first_signal + n].add(Line::over(frame, end, from, to));
    }
    node.at = frame;
    node.until = end;
    node.stale = false;
    --node.room;
}

void CvGraph::set(std::size_t module, std::size_t input, double volts) noexcept EVENFLOW_REALTIME
{
    Node& node = nodes_[module];
    Input& set = inputs_[node.first_input + input];
    if (set.base == volts) {
        return;
    }
    if (set.port.glides() && node.at != CvModule::never) { // one that has run
        set.glide = Line::over(now_, now_ + glide_frames_,
                               set.base - volts + set.glide.at(now_), 0.0);
    }
    set.base = volts;
    set.still = false;
    node.settled = false;
    node.stale = true;
}

void CvGraph::read(std::size_t module, std::size_t output, std::span<double> values) const noexcept
    EVENFLOW_REALTIME
{
    const Signal& signal = signals_[nodes_[module].first_signal + output];
    const std::int64_t oldest =
        std::max<std::int64_t>(0, signal.count - static_cast<std::int64_t>(signal.lines.size()));
    std::int64_t line = signal.count - 1;
    while (line > oldest && signal.line(line).start > block_start_) {
        --line;
    }
    const std::int64_t end = block_start_ + static_cast<std::int64_t>(values.size());
    for (std::int64_t frame = block_start_; frame < end;) {
        while (line + 1 < signal.count && signal.line(line + 1).start <= frame) {
            ++line;
        }
        // All of one line at a time.
        const std::int64_t next =
            line + 1 < signal.count ? std::min(end, signal.line(line + 1).start) : end;
        const std::span<double> part = values.subspan(
            static_cast<std::size_t>(frame - block_start_), static_cast<std::size_t>(next - frame));
        frame = next;
        if (line < 0) {
            std::ranges::fill(part, 0.0);
            continue;
        }
        const Line& now = signal.line(line);
        const std::int64_t first = next - static_cast<std::int64_t>(part.size());
        const auto moving = static_cast<std::size_t>(std::clamp<std::int64_t>(
            now.end - first, 0, static_cast<std::int64_t>(part.size())));
        // As at() has it, to the last digit, wherever the block starts.
        const auto into = static_cast<double>(first - now.start);
        for (std::size_t n = 0; n < moving; ++n) {
            part[n] = now.from
                      + now.slope * (into + static_cast<double>(static_cast<std::int32_t>(n)));
        }
        std::ranges::fill(part.subspan(moving), now.to);
    }
}

double CvGraph::at(std::size_t module, std::size_t output, std::size_t frame) const noexcept
    EVENFLOW_REALTIME
{
    const Signal& signal = signals_[nodes_[module].first_signal + output];
    const std::int64_t at = block_start_ + static_cast<std::int64_t>(frame);
    const std::int64_t oldest =
        std::max<std::int64_t>(0, signal.count - static_cast<std::int64_t>(signal.lines.size()));
    std::int64_t line = signal.count - 1;
    while (line > oldest && signal.line(line).start > at) {
        --line;
    }
    return line < 0 ? 0.0 : signal.line(line).at(at);
}

std::optional<double> CvGraph::steady(std::size_t module, std::size_t output) const noexcept
    EVENFLOW_REALTIME
{
    const Signal& signal = signals_[nodes_[module].first_signal + output];
    const std::int64_t oldest =
        std::max<std::int64_t>(0, signal.count - static_cast<std::int64_t>(signal.lines.size()));
    if (signal.count == 0) {
        return 0.0;
    }
    const double value = signal.line(signal.count - 1).to;
    for (std::int64_t n = signal.count - 1; n >= oldest; --n) {
        const Line& line = signal.line(n);
        if (line.from != value || line.to != value) {
            return std::nullopt;
        }
        if (line.start <= block_start_) {
            break;
        }
    }
    return value;
}

std::size_t CvGraph::jumps(std::size_t module, std::size_t output,
                           std::span<std::size_t> frames) const noexcept EVENFLOW_REALTIME
{
    const Signal& signal = signals_[nodes_[module].first_signal + output];
    const std::int64_t oldest =
        std::max<std::int64_t>(0, signal.count - static_cast<std::int64_t>(signal.lines.size()));
    std::int64_t line = signal.count;
    while (line > oldest && signal.line(line - 1).start >= block_start_) {
        --line;
    }
    std::size_t count = 0;
    for (line = std::max(line, oldest + 1); line < signal.count && count < frames.size(); ++line) {
        const Line& now = signal.line(line);
        // Less is rounding, in volts or of a travel.
        constexpr double no_jump = 1.0e-9;
        if (std::abs(now.from - signal.line(line - 1).at(now.start)) <= no_jump) {
            continue;
        }
        const auto frame = static_cast<std::size_t>(now.start - block_start_);
        if (count == 0 || frames[count - 1] != frame) {
            frames[count++] = frame;
        }
    }
    return count;
}

} // namespace evenflow::engine
