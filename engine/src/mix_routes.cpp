// SPDX-License-Identifier: AGPL-3.0-or-later

#include "mix_routes.hpp"

#include "render_graph.hpp"

#include <algorithm>
#include <limits>

namespace evenflow::engine {
namespace {

// Where the track `id` of `own` plays now: there, unless it has gone on into a newer
// graph. Null if it plays nowhere.
TrackNode* current(std::span<RenderGraph* const> graphs, RenderGraph& own, TrackId id) noexcept
    EVENFLOW_REALTIME
{
    TrackNode* found = own.find(id);
    for (std::size_t n = 0; n < graphs.size() && (found == nullptr || found->gone_on); ++n) {
        found = graphs[n]->find(id);
    }
    return found != nullptr && !found->gone_on ? found : nullptr;
}

// Where the sound that a track of `own` gives to `output` is summed now: null if
// nowhere. Main and the hardware outputs are those of the graph in play.
MixPlace* sum_of(std::span<RenderGraph* const> graphs, RenderGraph& own,
                 const WayOut& output) noexcept EVENFLOW_REALTIME
{
    switch (output.to) {
    case WayOut::To::track:
        if (TrackNode* const found = current(graphs, own, output.track)) {
            return &found->place;
        }
        break;
    case WayOut::To::main:
        break;
    case WayOut::To::hardware: {
        HardwareNode* const found = graphs.front()->find_hardware(output.channel);
        return found != nullptr ? &found->place : nullptr;
    }
    case WayOut::To::nowhere:
        return nullptr;
    }
    return &graphs.front()->main().place;
}

void connect(MixRoute& route, const TrackNode& from, MixPlace* to) noexcept EVENFLOW_REALTIME
{
    route = MixRoute{.from = &from, .to = to, .next = nullptr};
    if (to == nullptr) {
        return;
    }
    if (to->last_input != nullptr) {
        to->last_input->next = &route;
    } else {
        to->first_input = &route;
    }
    to->last_input = &route;
}

// Makes the way of one of the Sends of `track`, in `own`, if it has one. `fade_frames` are
// for one that stops.
void connect_send(SendNode& send, std::span<RenderGraph* const> graphs, RenderGraph& own,
                  TrackNode& track, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    send.from = nullptr;
    send.into = nullptr;
    send.next = nullptr;
    if (send.gone_on || send.has_left()) {
        return;
    }
    TrackNode* const from =
        track.gone_on && !track.leaving ? current(graphs, own, track.id) : &track;
    const bool is_sidechain = send.kind == SendNode::Kind::sidechain;
    MixPlace* into = nullptr;
    if (is_sidechain && send.to == main_track) {
        MainNode& main = graphs.front()->main();
        into = main.chain.side(send.listener).left != nullptr ? &main.place : nullptr;
    } else if (TrackNode* const found = current(graphs, own, send.to)) {
        // A Device that an edit took away, or its source, listens no more.
        into = !is_sidechain || found->chain.side(send.listener).left != nullptr ? &found->place
                                                                                 : nullptr;
    }
    if (from == nullptr || into == nullptr) {
        return;
    }
    send.from = from;
    send.into = into;
    SendNode*& first = is_sidechain ? into->first_sidechain : into->first_send;
    SendNode*& last = is_sidechain ? into->last_sidechain : into->last_send;
    (last != nullptr ? last->next : first) = &send;
    last = &send;
    if (send.output && !send.cut && !from->chain.takes(*send.output)) {
        send.stop(fade_frames); // the newer graph does not keep that output any more
    }
    if (send.is_dry() && !send.hears_own_input()) {
        from->place.dry_taken = true;
    }
}

// Makes every route; `fade_frames` as for connect_send(). The stages are still to be found.
void connect_all(std::span<RenderGraph* const> graphs,
                 std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    for (RenderGraph* const graph : graphs) {
        graph->main().place = {};
        graph->main().place.last = true;
        for (HardwareNode& output : graph->hardware()) {
            output.place = {};
            output.place.last = true;
        }
        for (TrackNode& track : graph->tracks()) {
            track.place = {};
            track.place.track = &track;
            track.place.stage = sums_tracks(track.kind) ? 1 : 0;
        }
    }
    for (RenderGraph* const graph : graphs) {
        for (TrackNode& track : graph->tracks()) {
            for (SendNode& send : track.sends) {
                connect_send(send, graphs, *graph, track, fade_frames);
            }
            if (track.gone_on && !track.leaving) {
                continue; // silent: it sounds in a newer graph
            }
            connect(track.place.output, track, sum_of(graphs, *graph, track.output));
            if (!track.playing.moved.settled()) {
                connect(track.place.former_output, track,
                        sum_of(graphs, *graph, track.playing.former_output));
            }
        }
    }
}

// Whether it is there to sum others, or does.
bool takes_in(const TrackNode& track) noexcept EVENFLOW_REALTIME
{
    return sums_tracks(track.kind) || track.place.first_input != nullptr
           || track.place.first_send != nullptr || track.place.first_sidechain != nullptr;
}

// Puts each Group, Return and Audio Track with an input after all that goes into it,
// and with `followed` each track that a follower moves after the one it listens to
// (TrackNode::followed_by). Returns false if there is no such order, as something
// goes into itself.
bool find_stages(std::span<RenderGraph* const> graphs, bool followed) noexcept EVENFLOW_REALTIME
{
    std::size_t sums = 0;
    for (RenderGraph* const graph : graphs) {
        for (TrackNode& track : graph->tracks()) {
            track.place.stage = sums_tracks(track.kind) ? 1 : 0;
            sums += (takes_in(track) ? 1 : 0) + (followed ? track.followed_by.size() : 0);
        }
    }
    // What is in a Group comes after it, so from the last track to the first one
    // pass finds them all, and another that nothing changes. Sends, inputs and routes
    // from one graph to another can take more, but not more than there are sums.
    for (std::size_t pass = 0; pass <= sums + 1; ++pass) {
        bool changed = false;
        const auto put_after = [&changed](const MixPlace& from,
                                          MixPlace& into) noexcept EVENFLOW_REALTIME {
            if (into.stage <= from.stage) {
                into.stage = from.stage + 1;
                changed = true;
            }
        };
        for (RenderGraph* const graph : graphs) {
            const std::span<TrackNode> nodes = graph->tracks();
            for (std::size_t n = nodes.size(); n-- > 0;) {
                const MixPlace& from = nodes[n].place;
                for (const MixRoute* const route : {&from.output, &from.former_output}) {
                    // Main and the hardware outputs come after all the stages.
                    if (route->to != nullptr && !route->to->last) {
                        put_after(from, *route->to);
                    }
                }
                for (const SendNode& send : nodes[n].sends) {
                    if (send.from != nullptr && send.needs_source() && !send.into->last
                        && !send.hears_own_input()) {
                        put_after(send.from->place, *send.into);
                    }
                }
                if (followed && !nodes[n].gone_on) {
                    for (TrackNode* const after : nodes[n].followed_by) {
                        put_after(from, after->place);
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

std::size_t connect_mix(std::span<RenderGraph* const> graphs, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    connect_all(graphs, fade_frames);
    // The followers' order is kept where it can be; where it cannot, they are late.
    if (!find_stages(graphs, true) && !find_stages(graphs, false)) {
        // Two edits at once turned Groups inside out: one that still fades out of
        // another now holds it; or the Sends between two Returns, or the input of an
        // Audio Track. Such tracks move, and the Sends and inputs that an edit took away
        // stop, at once.
        constexpr std::size_t to_the_end = std::numeric_limits<std::size_t>::max();
        for (RenderGraph* const graph : graphs) {
            for (TrackNode& track : graph->tracks()) {
                track.playing.moved.advance(to_the_end);
                for (SendNode& send : track.sends) {
                    if (send.leaving && send.needs_source()) {
                        send.stop(fade_frames);
                    }
                }
            }
        }
        connect_all(graphs, fade_frames);
        (void)find_stages(graphs, false);
    }
    std::size_t last = 0;
    for (RenderGraph* const graph : graphs) {
        for (const TrackNode& track : graph->tracks()) {
            last = std::max(last, track.place.stage);
        }
    }
    return last + 1;
}

bool takes_in_sound(const MixPlace& into) noexcept EVENFLOW_REALTIME
{
    for (const MixRoute* input = into.first_input; input != nullptr; input = input->next) {
        if (input->from->strip.state() != StripGains::State::silent) {
            return true;
        }
    }
    return false;
}

void fill_sides(const MixPlace& into, Chain& chain, std::size_t frames,
                std::size_t fade_frames) noexcept EVENFLOW_REALTIME
{
    chain.clear_sides(frames);
    for (SendNode* send = into.first_sidechain; send != nullptr; send = send->next) {
        const Chain::Side side = chain.side(send->listener);
        send->add_to(side.left, side.right, frames, fade_frames);
    }
}

void skip_sides(const MixPlace& into, std::size_t frames, std::size_t fade_frames) noexcept
    EVENFLOW_REALTIME
{
    for (SendNode* send = into.first_sidechain; send != nullptr; send = send->next) {
        send->skip(frames, fade_frames);
    }
}

void add_inputs(const MixPlace& into, double* left, double* right, std::size_t frames) noexcept
    EVENFLOW_REALTIME
{
    for (const MixRoute* input = into.first_input; input != nullptr; input = input->next) {
        const TrackBlock& block = input->from->block;
        const bool former = input == &input->from->place.former_output;
        if (former && !block.moving) {
            continue; // it has moved
        }
        // The gains are the strip's for a frame. While the track moves to another
        // sum, each of the two gets its part.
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
        input->from->strip.apply(add);
    }
}

} // namespace evenflow::engine
