// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/graphs_in_play.hpp>
#include <evenflow/engine/realtime.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace {

// A graph that plays nothing: it counts up from the graph it replaced, and says
// when it is freed.
struct CountingGraph {
    CountingGraph(int graph_id, std::vector<int>& freed_ids) : id(graph_id), freed(freed_ids) {}
    ~CountingGraph() { freed.push_back(id); }
    CountingGraph(const CountingGraph&) = delete;
    CountingGraph& operator=(const CountingGraph&) = delete;

    void take_over_from(CountingGraph& previous, std::size_t fade_frames) noexcept EVENFLOW_REALTIME
    {
        count = previous.count;
        took_over = previous.id;
        fade = fade_frames;
    }

    int id;
    std::vector<int>& freed;
    int count = 0;
    int took_over = 0;
    std::size_t fade = 0;
};

using Graphs = evenflow::engine::GraphsInPlay<CountingGraph>;

constexpr std::size_t fade_frames = 100;

// One block of `frames` frames, on the audio thread: the ids of the graphs that
// sounded in it.
std::vector<int> play(Graphs& graphs, std::size_t frames)
{
    std::array<int, Graphs::replaced_capacity + 1> sounded{};
    std::size_t count = 0;
    graphs.take_offered(fade_frames);
    graphs.for_each([&](CountingGraph& graph) noexcept EVENFLOW_REALTIME {
        ++graph.count;
        sounded[count++] = graph.id;
    });
    graphs.rendered(frames);
    return {sounded.begin(), sounded.begin() + static_cast<std::ptrdiff_t>(count)};
}

} // namespace

TEST_CASE("A graph offered plays from the next block, where the one before was",
          "[engine][RT-2]")
{
    std::vector<int> freed;
    Graphs graphs;
    CHECK(play(graphs, 64).empty());
    CHECK(graphs.playing() == nullptr);

    graphs.offer(std::make_unique<CountingGraph>(1, freed));
    CHECK(graphs.seen_playing() == nullptr);
    CHECK(play(graphs, 64) == std::vector{1});
    CHECK(play(graphs, 64) == std::vector{1});

    graphs.offer(std::make_unique<CountingGraph>(2, freed));
    CHECK(play(graphs, 64) == std::vector{2, 1});
    REQUIRE(graphs.playing() != nullptr);
    CHECK(graphs.seen_playing() == graphs.playing());
    CHECK(graphs.playing()->took_over == 1);
    CHECK(graphs.playing()->fade == fade_frames);
    CHECK(graphs.playing()->count == 3);
}

TEST_CASE("A replaced graph sounds until its fades are over, and the UI thread frees it",
          "[engine][RT-1][RT-2]")
{
    std::vector<int> freed;
    Graphs graphs;
    graphs.offer(std::make_unique<CountingGraph>(1, freed));
    play(graphs, 64);
    graphs.offer(std::make_unique<CountingGraph>(2, freed));
    CHECK(play(graphs, 64) == std::vector{2, 1});
    CHECK(play(graphs, 64) == std::vector{2, 1}); // frame 100 is in this block
    CHECK(play(graphs, 64) == std::vector{2});
    CHECK(freed.empty());
    graphs.reclaim();
    CHECK(freed == std::vector{1});
}

TEST_CASE("A graph replaced before it was taken never plays", "[engine][RT-2]")
{
    std::vector<int> freed;
    Graphs graphs;
    graphs.offer(std::make_unique<CountingGraph>(1, freed));
    graphs.offer(std::make_unique<CountingGraph>(2, freed));
    CHECK(freed == std::vector{1});
    CHECK(play(graphs, 64) == std::vector{2});
}

TEST_CASE("An edit waits while too many replaced graphs fade out, and then plays",
          "[engine][RT-2]")
{
    std::vector<int> freed;
    Graphs graphs;
    int next = 1;
    graphs.offer(std::make_unique<CountingGraph>(next, freed));
    play(graphs, 1);
    for (std::size_t n = 0; n < Graphs::replaced_capacity; ++n) {
        graphs.offer(std::make_unique<CountingGraph>(++next, freed));
        play(graphs, 1);
    }
    const int playing = next;
    graphs.offer(std::make_unique<CountingGraph>(++next, freed));
    CHECK(play(graphs, 1).size() == Graphs::replaced_capacity + 1);
    CHECK(graphs.playing()->id == playing);

    play(graphs, fade_frames);
    play(graphs, 1);
    CHECK(graphs.playing()->id == next);
    CHECK(graphs.playing()->took_over == playing);
}

TEST_CASE("A change to the latest graphs reaches the one offered and the one playing",
          "[engine][RT-2]")
{
    std::vector<int> freed;
    Graphs graphs;
    const auto latest = [&] {
        std::vector<int> ids;
        graphs.for_each_latest([&](CountingGraph& graph) { ids.push_back(graph.id); });
        return ids;
    };
    CHECK(latest().empty());
    graphs.offer(std::make_unique<CountingGraph>(1, freed));
    CHECK(latest() == std::vector{1});
    play(graphs, 64);
    graphs.offer(std::make_unique<CountingGraph>(2, freed));
    CHECK(latest() == std::vector{2, 1});
    play(graphs, 64);
    CHECK(latest() == std::vector{2}); // 1 fades out as it was
}

TEST_CASE("Every graph is freed with what holds them", "[engine][RT-2]")
{
    std::vector<int> freed;
    {
        Graphs graphs;
        graphs.offer(std::make_unique<CountingGraph>(1, freed));
        play(graphs, 64);
        graphs.offer(std::make_unique<CountingGraph>(2, freed));
        play(graphs, 64);
        graphs.offer(std::make_unique<CountingGraph>(3, freed));
        std::vector<int> held;
        graphs.for_each_held([&](CountingGraph& graph) { held.push_back(graph.id); });
        CHECK(held == std::vector{3, 2, 1});
    }
    CHECK(freed == std::vector{3, 2, 1});
}
