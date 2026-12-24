// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_graph.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <optional>
#include <stdexcept>
#include <typeinfo>
#include <unordered_map>

namespace evenflow::engine {

namespace {

// How long a change takes to get there.
constexpr double glide_seconds = 0.005;

// How often a module may run on one frame. Two strikes of a gate take three runs.
constexpr int max_runs_on_a_frame = 16;

} // namespace

// CvStretch

CvReading CvStretch::in(std::size_t input) const noexcept EVENFLOW_REALTIME
{
    const Input& read = inputs_[input];
    double to = read.to;
    if (length_ < planned_) {
        to = read.from
             + (read.to - read.from) * static_cast<double>(length_)
                   / static_cast<double>(planned_);
    }
    return {.from = read.from, .to = to, .on = read.on, .rose = read.rose, .fell = read.fell};
}

double CvStretch::last(std::size_t output) const noexcept EVENFLOW_REALTIME
{
    return outputs_[output].last;
}

void CvStretch::cut(std::int64_t frames) noexcept EVENFLOW_REALTIME
{
    length_ = std::clamp<std::int64_t>(frames, 0, length_);
}

void CvStretch::out(std::size_t output, double from, double to) noexcept EVENFLOW_REALTIME
{
    outputs_[output].from = from;
    outputs_[output].to = to;
}

// The parts

double CvGraph::Line::at(std::int64_t frame) const noexcept EVENFLOW_REALTIME
{
    if (frame <= start) {
        return from;
    }
    if (frame >= end) {
        return to;
    }
    return from + (to - from) * static_cast<double>(frame - start) / static_cast<double>(end - start);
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

std::int64_t CvGraph::Tap::next_start(const Signal& from_signal) const noexcept EVENFLOW_REALTIME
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
    std::size_t most_inputs = 0;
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
                port.kind == CvInputKind::voltage || port.kind == CvInputKind::gate;
            inputs_.push_back({.base = n < module.settings.size() ? module.settings[n] : 0.0,
                               .low = volts ? -limit_ : 0.0,
                               .high = volts ? limit_ : 1.0,
                               .port = port});
        }
        signals_.resize(signals_.size() + ports.outputs.size());
        most_inputs = std::max(most_inputs, ports.inputs.size());
        most_outputs = std::max(most_outputs, ports.outputs.size());
    }
    read_.resize(most_inputs);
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
                         .behind = cable.behind});
    }

    // Each node with all that comes in, the strengths included.
    std::size_t reached = 0;
    for (Node& node : nodes_) {
        for (std::size_t n = 0; n < node.inputs; ++n) {
            node.all_inputs.push_back(node.first_input + n);
        }
        for (std::size_t n = 0; n < node.all_inputs.size(); ++n) {
            const Input input = inputs_[node.all_inputs[n]];
            for (std::size_t tap = input.first_tap; tap < input.first_tap + input.taps; ++tap) {
                node.all_taps.push_back(tap);
                node.all_inputs.push_back(taps_[tap].strength);
            }
        }
        reached += node.all_taps.size();
    }
    demand(reached == taps_.size(), "a CV cable moves its own strength");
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
    // Most modules jump now and then; those on every frame, and what hears them, need more.
    const std::size_t usual = std::bit_ceil(256 + max_frames / 8);
    const std::size_t dense = std::bit_ceil(256 + 2 * max_frames);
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
            is_dense[n] ? std::bit_ceil(dense + 2 * kept) : std::bit_ceil(usual + kept / 8);
        for (std::size_t s = 0; s < nodes_[n].signals; ++s) {
            signals_[nodes_[n].first_signal + s].lines.resize(2 * room);
        }
        nodes_[n].most_lines = static_cast<std::int64_t>(is_dense[n] ? dense : usual);
    }
}

// Going on from the graph before

void CvGraph::take_over_from(const CvGraph& previous) noexcept EVENFLOW_REALTIME
{
    now_ = previous.now_;
    block_start_ = now_;
    to_song_ = previous.to_song_;
    time_ = previous.time_after(previous.now_ - previous.block_start_);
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
        if (was.id != node.id || typeid(module) != typeid(before) || was.signals != node.signals
            || was.inputs != node.inputs) {
            continue;
        }
        node.carried = true;
        node.module->take_over_from(before);
        node.at = was.at;
        node.sleeps = was.sleeps;
        for (std::size_t s = 0; s < node.signals; ++s) {
            const Signal& from = previous.signals_[was.first_signal + s];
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
            carry(inputs_[node.first_input + i], previous.inputs_[was.first_input + i], previous);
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

double CvGraph::without_glide(const Input& input, std::int64_t frame) const noexcept
    EVENFLOW_REALTIME
{
    double volts = input.base;
    for (std::size_t n = input.first_tap; n < input.first_tap + input.taps; ++n) {
        const Tap& tap = taps_[n];
        if (tap.line >= 0) {
            volts += signals_[tap.signal].line(tap.line).at(frame - tap.delay) * tap.per_volt
                     * value_of(inputs_[tap.strength], frame);
        }
    }
    return volts;
}

double CvGraph::value_of(const Input& input, std::int64_t frame) const noexcept EVENFLOW_REALTIME
{
    return std::clamp(without_glide(input, frame) + input.glide.at(frame), input.low, input.high);
}

ModulationTime CvGraph::time_after(std::int64_t frames) const noexcept EVENFLOW_REALTIME
{
    ModulationTime time = time_;
    if (frames > 0) {
        time.starts = false;
        if (time.playing) {
            const double into = time.into_tick + static_cast<double>(frames) * time.ticks_per_frame;
            const double whole = std::floor(into);
            time.tick += static_cast<Tick>(whole);
            time.into_tick = into - whole;
        }
    }
    return time;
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
    for (Node& node : nodes_) {
        node.room = node.most_lines;
    }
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
    for (std::int64_t from = block_start_; from < block_end_;) {
        const std::int64_t to = group.loop ? std::min(block_end_, next_point(from)) : block_end_;
        for (std::size_t n = group.first; n < group.first + group.count; ++n) {
            Node& node = nodes_[order_[n]];
            if (!node.sleeps) {
                run_node(node, from, to);
            }
        }
        from = to;
    }
}

void CvGraph::sleep(std::size_t module, bool sleeps) noexcept EVENFLOW_REALTIME
{
    Node& node = nodes_[module];
    if (node.sleeps && !sleeps) {
        node.stale = true;
        // What it has not heard may no longer be there.
        for (const std::size_t n : node.all_taps) {
            const Signal& signal = signals_[taps_[n].signal];
            taps_[n].line = std::max(
                taps_[n].line,
                std::max<std::int64_t>(
                    -1, signal.count - static_cast<std::int64_t>(signal.lines.size() / 2)));
        }
    }
    node.sleeps = sleeps;
}

void CvGraph::run_node(Node& node, std::int64_t begin, std::int64_t end) noexcept
    EVENFLOW_REALTIME
{
    std::int64_t from = begin;
    int runs = 0; // on that frame
    while (true) {
        std::int64_t frame = node.stale || node.until == CvModule::never ? from : node.until;
        frame = std::min(frame, node.module->wakes_at());
        for (const std::size_t tap : node.all_taps) {
            frame = std::min(frame, taps_[tap].next_start(signals_[taps_[tap].signal]));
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

void CvGraph::work_out(Node& node, std::int64_t frame) noexcept EVENFLOW_REALTIME
{
    std::int64_t length = next_point(frame) - frame;
    for (const std::size_t n : node.all_taps) {
        Tap& tap = taps_[n];
        const Signal& signal = signals_[tap.signal];
        while (tap.next_start(signal) < frame) {
            ++tap.line;
        }
        // One at a time of those on this frame, as each has something to say.
        if (tap.next_start(signal) == frame) {
            ++tap.line;
        }
        if (tap.line >= 0) {
            const Line& line = signal.line(tap.line);
            const std::int64_t line_end = line.end + tap.delay;
            if (line_end > frame || line.start + tap.delay == frame) {
                length = std::min(length, line_end - frame);
            }
        }
    }
    // The strengths come after what they are the strength of, which needs them.
    for (std::size_t n = node.all_inputs.size(); n-- > 0;) {
        Input& input = inputs_[node.all_inputs[n]];
        if (input.changed) {
            input.changed = false;
            input.glide = {.start = frame,
                           .end = frame + glide_frames_,
                           .from = input.before - without_glide(input, frame),
                           .to = 0.0};
        }
        if (input.glide.end > frame) {
            length = std::min(length, input.glide.end - frame);
        }
    }

    for (std::size_t n = 0; n < node.inputs; ++n) {
        Input& input = inputs_[node.first_input + n];
        CvStretch::Input& read = read_[n];
        read.from = value_of(input, frame);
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
        // Up to where it changes over.
        for (std::int64_t ahead = 1; ahead < length; ++ahead) {
            const double value = value_of(input, frame + ahead);
            if (input.on ? value < cv_gate_off_below : value > cv_gate_on_above) {
                length = ahead;
            }
        }
    }
    for (std::size_t n = 0; n < node.inputs; ++n) {
        read_[n].to = value_of(inputs_[node.first_input + n], frame + length);
    }
    for (std::size_t n = 0; n < node.signals; ++n) {
        const Signal& signal = signals_[node.first_signal + n];
        const double last = signal.count > 0 ? signal.line(signal.count - 1).at(frame) : 0.0;
        written_[n] = {.last = last, .from = last, .to = last};
    }

    CvStretch stretch;
    stretch.frame_ = frame;
    stretch.length_ = length;
    stretch.planned_ = length;
    stretch.time_ = time_after(frame - block_start_);
    stretch.elapsed_ = node.at == CvModule::never ? 0 : frame - node.at;
    stretch.inputs_ = std::span{read_}.first(node.inputs);
    stretch.outputs_ = std::span{written_}.first(node.signals);
    node.module->run(stretch);

    for (std::size_t n = 0; n < node.signals; ++n) {
        signals_[node.first_signal + n].add({.start = frame,
                                             .end = frame + stretch.length_,
                                             .from = held(written_[n].from),
                                             .to = held(written_[n].to)});
    }
    node.at = frame;
    node.until = frame + stretch.length_;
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
    if (set.port.glides()) {
        set.glide = {.start = now_,
                     .end = now_ + glide_frames_,
                     .from = set.base - volts + set.glide.at(now_),
                     .to = 0.0};
    }
    set.base = volts;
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
    for (std::size_t n = 0; n < values.size(); ++n) {
        const std::int64_t frame = block_start_ + static_cast<std::int64_t>(n);
        while (line + 1 < signal.count && signal.line(line + 1).start <= frame) {
            ++line;
        }
        values[n] = line < 0 ? 0.0 : signal.line(line).at(frame);
    }
}

} // namespace evenflow::engine
