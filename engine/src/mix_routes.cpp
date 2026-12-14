// SPDX-License-Identifier: AGPL-3.0-or-later

#include "mix_routes.hpp"

#include "render_graph.hpp"

#include <algorithm>
#include <limits>

namespace evenflow::engine {
namespace {

// Where the sound that a track of `own` sends to `output` is summed now: there,
// unless `output` has gone on into a newer graph.
TrackNode& sum_of(std::span<RenderGraph* const> graphs, RenderGraph& own, TrackId output) noexcept
    EVENFLOW_REALTIME
{
    if (output == main_track) {
        return graphs.front()->main_node();
    }
    TrackNode* found = own.find(output);
    for (std::size_t n = 0; n < graphs.size() && (found == nullptr || found->gone_on); ++n) {
        found = graphs[n]->find(output);
    }
    return found != nullptr && !found->gone_on ? *found : graphs.front()->main_node();
}

void connect(MixRoute& route, const TrackNode& from, TrackNode& to) noexcept EVENFLOW_REALTIME
{
    route = MixRoute{.from = &from, .to = &to, .next = nullptr};
    MixPlace& place = to.place;
    if (place.last_input != nullptr) {
        place.last_input->next = &route;
    } else {
        place.first_input = &route;
    }
    place.last_input = &route;
}

// Makes every route. The stages are still to be found.
void connect_all(std::span<RenderGraph* const> graphs) noexcept EVENFLOW_REALTIME
{
    for (RenderGraph* const graph : graphs) {
        graph->main_node().place = {};
        for (TrackNode& track : graph->tracks()) {
            track.place = {};
            track.place.stage = track.kind == TrackKind::group ? 1 : 0;
        }
    }
    for (RenderGraph* const graph : graphs) {
        for (TrackNode& track : graph->tracks()) {
            if (track.gone_on && !track.leaving) {
                continue; // silent: it sounds in a newer graph
            }
            connect(track.place.output, track, sum_of(graphs, *graph, track.output()));
            if (!track.playing.moved.settled()) {
                connect(track.place.former_output, track,
                        sum_of(graphs, *graph, track.playing.former_output));
            }
        }
    }
}

// Puts each Group after all that goes into it. Returns false if there is no such
// order, as something goes into itself.
bool find_stages(std::span<RenderGraph* const> graphs) noexcept EVENFLOW_REALTIME
{
    std::size_t groups = 0;
    for (RenderGraph* const graph : graphs) {
        groups += static_cast<std::size_t>(
            std::ranges::count(graph->tracks(), TrackKind::group, &TrackNode::kind));
    }
    // What is in a Group comes after it, so from the last track to the first one
    // pass finds them all, and another that nothing changes. Routes from one
    // graph to another can take more, but not more than there are Groups.
    for (std::size_t pass = 0; pass <= groups + 1; ++pass) {
        bool changed = false;
        for (RenderGraph* const graph : graphs) {
            const std::span<TrackNode> nodes = graph->tracks();
            for (std::size_t n = nodes.size(); n-- > 0;) {
                const MixPlace& from = nodes[n].place;
                for (const MixRoute* const route : {&from.output, &from.former_output}) {
                    if (route->to != nullptr && route->to->id != main_track
                        && route->to->place.stage <= from.stage) {
                        route->to->place.stage = from.stage + 1;
                        changed = true;
                    }
                }
            }
        }
        if (!changed) {
            return true;
        }
    }
    return false;
}

} // namespace

std::size_t connect_mix(std::span<RenderGraph* const> graphs) noexcept EVENFLOW_REALTIME
{
    connect_all(graphs);
    if (!find_stages(graphs)) {
        // Two edits at once turned Groups inside out: one that still fades out of
        // another now holds it. Such tracks move at once.
        for (RenderGraph* const graph : graphs) {
            for (TrackNode& track : graph->tracks()) {
                track.playing.moved.advance(std::numeric_limits<std::size_t>::max());
            }
        }
        connect_all(graphs);
        (void)find_stages(graphs);
    }
    std::size_t last = 0;
    for (RenderGraph* const graph : graphs) {
        for (const TrackNode& track : graph->tracks()) {
            last = std::max(last, track.place.stage);
        }
    }
    return last + 1;
}

bool takes_in_sound(const TrackNode& into) noexcept EVENFLOW_REALTIME
{
    for (const MixRoute* input = into.place.first_input; input != nullptr; input = input->next) {
        if (input->from->block.strip != TrackBlock::Strip::silent) {
            return true;
        }
    }
    return false;
}

void add_inputs(const TrackNode& into, double* left, double* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    for (const MixRoute* input = into.place.first_input; input != nullptr; input = input->next) {
        const TrackBlock& block = input->from->block;
        const bool former = input == &input->from->place.former_output;
        if (former && !block.moving) {
            continue; // it has moved
        }
        // The gains are the strip's for a frame. While the track moves to another
        // Group, each of the two gets its part.
        const auto add = [&](auto left_gain, auto right_gain) noexcept EVENFLOW_REALTIME {
            const double* const in_left = block.out_left.data();
            const double* const in_right = block.out_right.data();
            if (!block.moving) {
                for (std::size_t n = 0; n < frames; ++n) {
                    left[n] += left_gain(n) * in_left[n];
                    right[n] += right_gain(n) * in_right[n];
                }
                return;
            }
            const double* const moved = block.moved.data();
            for (std::size_t n = 0; n < frames; ++n) {
                const double part = former ? 1.0 - moved[n] : moved[n];
                left[n] += part * left_gain(n) * in_left[n];
                right[n] += part * right_gain(n) * in_right[n];
            }
        };
        switch (block.strip) {
        case TrackBlock::Strip::silent: break;
        case TrackBlock::Strip::steady:
            add([gain = block.left_gain](std::size_t) noexcept EVENFLOW_REALTIME { return gain; },
                [gain = block.right_gain](std::size_t) noexcept EVENFLOW_REALTIME { return gain; });
            break;
        case TrackBlock::Strip::moving:
            add([gains = block.left_gains.data()](std::size_t n) noexcept EVENFLOW_REALTIME {
                    return gains[n];
                },
                [gains = block.right_gains.data()](std::size_t n) noexcept EVENFLOW_REALTIME {
                    return gains[n];
                });
            break;
        }
    }
}

} // namespace evenflow::engine
