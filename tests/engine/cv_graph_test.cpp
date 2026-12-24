// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/cv_graph.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <random>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace evenflow::engine;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::array<CvRange, 1> one_output{cv_bipolar};
constexpr std::array<CvInputPort, 1> one_input{};
constexpr std::array<CvInputPort, 1> one_gate{CvInputPort{.gate = true}};

// Its input, as it is.
class Through final : public CvModule {
public:
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.inputs = one_input, .outputs = one_output};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        ++runs;
        const CvReading in = stretch.in(0);
        stretch.out(0, in.from, in.to);
    }
    int runs = 0;
};

// Rises by `per_frame`, and starts anew every `period` frames.
class Saw final : public CvModule {
public:
    Saw(std::int64_t period, double per_frame, bool every_frame = false)
        : period_(period), per_frame_(per_frame), every_frame_(every_frame)
    {}
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.outputs = one_output, .every_frame = every_frame_};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        at_ = (at_ + stretch.elapsed()) % period_;
        stretch.cut(every_frame_ ? 1 : period_ - at_);
        stretch.out(0, static_cast<double>(at_) * per_frame_,
                    static_cast<double>(at_ + stretch.length()) * per_frame_);
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        at_ = static_cast<const Saw&>(previous).at_;
    }

private:
    std::int64_t period_;
    double per_frame_;
    bool every_frame_;
    std::int64_t at_ = 0;
};

// Gates at given frames, `length` long. One that starts while it is on is struck again.
class Gates final : public CvModule {
public:
    Gates(std::vector<std::int64_t> starts, std::int64_t length)
        : starts_(std::move(starts)), length_(length)
    {}
    [[nodiscard]] CvPorts ports() const noexcept override { return {.outputs = one_output}; }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        if (next_ < starts_.size() && starts_[next_] <= stretch.frame()) {
            if (on_ && !fallen_) {
                fallen_ = true;
                stretch.cut(0);
                stretch.out(0, 0.0);
                return;
            }
            on_ = true;
            fallen_ = false;
            off_at_ = stretch.frame() + length_;
            ++next_;
        } else if (on_ && stretch.frame() >= off_at_) {
            on_ = false;
        }
        stretch.out(0, on_ ? cv_gate_volts : 0.0);
    }
    [[nodiscard]] std::int64_t wakes_at() const noexcept EVENFLOW_REALTIME override
    {
        const std::int64_t start = next_ < starts_.size() ? starts_[next_] : never;
        return on_ ? std::min(start, off_at_) : start;
    }

private:
    std::vector<std::int64_t> starts_;
    std::int64_t length_;
    std::size_t next_ = 0;
    std::int64_t off_at_ = 0;
    bool on_ = false;
    bool fallen_ = false;
};

// Writes down when its gate went on and off.
class Listener final : public CvModule {
public:
    [[nodiscard]] CvPorts ports() const noexcept override
    {
        return {.inputs = one_gate, .outputs = one_output};
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        const CvReading in = stretch.in(0);
        if (in.fell && offs < off.size()) {
            off[offs++] = stretch.frame();
        }
        if (in.rose && ons < on.size()) {
            on[ons++] = stretch.frame();
        }
    }
    [[nodiscard]] std::vector<std::int64_t> starts() const
    {
        return {on.begin(), on.begin() + static_cast<std::ptrdiff_t>(ons)};
    }
    [[nodiscard]] std::vector<std::int64_t> ends() const
    {
        return {off.begin(), off.begin() + static_cast<std::ptrdiff_t>(offs)};
    }

private:
    std::array<std::int64_t, 256> on{};
    std::array<std::int64_t, 256> off{};
    std::size_t ons = 0;
    std::size_t offs = 0;
};

struct Built {
    CvPatch patch{};

    template <typename Module, typename... Arguments>
    Module& add(std::vector<double> settings, Arguments&&... arguments)
    {
        auto module = std::make_unique<Module>(std::forward<Arguments>(arguments)...);
        Module& made = *module;
        patch.modules.push_back({.id = patch.modules.size() + 1,
                                 .module = std::move(module),
                                 .settings = std::move(settings)});
        return made;
    }
    // By their places in the patch.
    void join(std::size_t from, std::size_t to, double strength = 1.0)
    {
        patch.cables.push_back({.id = 100 + patch.cables.size(),
                                .from = from + 1,
                                .to = to + 1,
                                .strength = strength});
    }
    [[nodiscard]] std::unique_ptr<CvGraph> graph(std::size_t max_frames = 128,
                                                 double limit = cv_default_limit)
    {
        return std::make_unique<CvGraph>(std::move(patch),
                                         CvGraph::Format{.sample_rate = 48000.0,
                                                         .max_frames = max_frames,
                                                         .limit = limit});
    }
};

// What the module puts out, run in blocks of the lengths given, over and over.
std::vector<double> heard(CvGraph& graph, std::size_t module, std::size_t frames,
                          std::span<const std::size_t> blocks, std::int64_t song = 0)
{
    std::vector<double> all(frames);
    std::size_t at = 0;
    for (std::size_t n = 0; at < frames; ++n) {
        const std::size_t block = std::min(blocks[n % blocks.size()], frames - at);
        graph.run(block, song + static_cast<std::int64_t>(at));
        graph.read(module, 0, std::span{all}.subspan(at, block));
        at += block;
    }
    return all;
}
std::vector<double> heard(CvGraph& graph, std::size_t module, std::size_t frames)
{
    constexpr std::array<std::size_t, 1> blocks{128};
    return heard(graph, module, frames, blocks);
}

} // namespace

TEST_CASE("An octave is 1 V at the end of any chain of modules", "[engine][cv][TOOL-42]")
{
    Built built;
    built.add<Through>({1.0 / 12.0});
    for (std::size_t n = 1; n < 40; ++n) {
        built.add<Through>({1.0 / 12.0});
        built.join(n - 1, n);
    }
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 39, 256);
    // Forty semitones, within a tenth of a cent, from the first frame on.
    CHECK_THAT(out.front(), WithinAbs(40.0 / 12.0, 1.0 / 12000.0));
    CHECK_THAT(out.back(), WithinAbs(40.0 / 12.0, 1.0 / 12000.0));
}

TEST_CASE("Cables into an input add up with its own voltage, each by its strength",
          "[engine][cv][TOOL-2]")
{
    Built built;
    built.add<Through>({3.0});
    built.add<Through>({2.0});
    built.add<Through>({0.5});
    built.join(0, 2);
    built.join(1, 2, -0.5);
    const auto graph = built.graph();
    CHECK_THAT(heard(*graph, 2, 64).back(), WithinAbs(0.5 + 3.0 - 1.0, 1e-12));
}

TEST_CASE("A cable moves the strength of another", "[engine][cv][TOOL-2]")
{
    Built built;
    built.add<Through>({4.0});
    built.add<Through>({5.0});
    built.add<Through>({0.0});
    built.join(0, 2, 0.25);
    // 5 V, of 10 V for all of the strength.
    built.patch.cables.push_back({.id = 7,
                                  .from = 2,
                                  .to = 100,
                                  .to_strength = true,
                                  .strength = 1.0,
                                  .per_volt = 0.1});
    const auto graph = built.graph();
    CHECK_THAT(heard(*graph, 2, 64).back(), WithinAbs(4.0 * 0.75, 1e-12));
}

TEST_CASE("CV goes in straight lines between points 16 frames apart", "[engine][cv][TOOL-38]")
{
    Built built;
    built.add<Saw>({}, 100000, 0.001);
    Through& through = built.add<Through>({0.0});
    built.join(0, 1);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 1, 1600);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE_THAT(out[n], WithinAbs(static_cast<double>(n) * 0.001, 1e-9));
    }
    CHECK(through.runs == 100);
}

TEST_CASE("The points lie on the same frames of the song wherever a block starts",
          "[engine][cv][TOOL-39]")
{
    Built built;
    Through& through = built.add<Through>({1.0});
    const auto graph = built.graph();
    // From frame 5 of the song: points at 16, 32 and 48.
    graph->run(11, 5);
    CHECK(through.runs == 1);
    graph->run(1, 16);
    CHECK(through.runs == 2);
    graph->run(15, 17);
    CHECK(through.runs == 2);
    graph->run(17, 32);
    CHECK(through.runs == 4);
}

TEST_CASE("A jump keeps its frame through a chain that adds no delay",
          "[engine][cv][TOOL-39][TOOL-5]")
{
    Built built;
    built.add<Gates>({}, std::vector<std::int64_t>{3, 100, 133}, 21);
    built.add<Through>({0.0});
    built.add<Through>({0.0});
    built.join(0, 1);
    built.join(1, 2);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 2, 256);
    for (std::size_t n = 0; n < out.size(); ++n) {
        const bool on = (n >= 3 && n < 24) || (n >= 100 && n < 121) || (n >= 133 && n < 154);
        INFO(n);
        REQUIRE(out[n] == (on ? 10.0 : 0.0));
    }
}

TEST_CASE("The order of the patch does not matter", "[engine][cv][TOOL-5]")
{
    Built built;
    built.add<Through>({0.0});
    built.add<Through>({0.0});
    built.add<Saw>({}, 37, 0.1);
    built.join(1, 0);
    built.join(2, 1);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 0, 256);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE_THAT(out[n], WithinAbs(static_cast<double>(n % 37) * 0.1, 1e-9));
    }
}

TEST_CASE("A gate goes on above 2 V and off below 1 V, on the frame a line gets there",
          "[engine][cv][TOOL-3]")
{
    Built built;
    // Up by a tenth of a volt with each frame, to 5 V, and then down to 0.
    built.add<Saw>({}, 50, 0.1);
    Listener& listener = built.add<Listener>({0.0});
    built.join(0, 1);
    const auto graph = built.graph();
    (void)heard(*graph, 1, 110);
    CHECK(listener.starts() == std::vector<std::int64_t>{21, 71});
    CHECK(listener.ends() == std::vector<std::int64_t>{50, 100});
}

TEST_CASE("A gate struck again while it is on falls and rises on one frame",
          "[engine][cv][TOOL-3]")
{
    Built built;
    built.add<Gates>({}, std::vector<std::int64_t>{10, 40, 48}, 100);
    built.add<Through>({0.0});
    Listener& listener = built.add<Listener>({0.0});
    built.join(0, 1);
    built.join(1, 2);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 1, 256);
    CHECK(listener.starts() == std::vector<std::int64_t>{10, 40, 48});
    CHECK(listener.ends() == std::vector<std::int64_t>{40, 48, 148});
    // Which takes no time.
    CHECK(std::all_of(out.begin() + 10, out.begin() + 148, [](double v) { return v == 10.0; }));
}

TEST_CASE("A loop is one point late where it closes, and nothing else is",
          "[engine][cv][TOOL-5]")
{
    Built built;
    built.add<Gates>({}, std::vector<std::int64_t>{5}, 3);
    built.add<Through>({0.0});
    built.add<Through>({0.0});
    built.join(0, 1);
    built.join(1, 2);
    built.join(2, 1, 0.5);
    const auto graph = built.graph();
    const std::vector<double> out = heard(*graph, 2, 64);
    for (std::size_t n = 0; n < out.size(); ++n) {
        double expected = 0.0;
        for (std::size_t turn = 0; turn < 4; ++turn) {
            if (n >= 5 + 16 * turn && n < 8 + 16 * turn) {
                expected = 10.0 * std::pow(0.5, static_cast<double>(turn));
            }
        }
        INFO(n);
        REQUIRE(out[n] == expected);
    }
}

TEST_CASE("CV stops at the limit, so a loop cannot grow for ever", "[engine][cv][TOOL-42]")
{
    const auto make = [](double volts, double limit) {
        Built built;
        built.add<Through>({volts});
        // Into itself, twice.
        built.join(0, 0);
        built.join(0, 0);
        return built.graph(128, limit);
    };
    CHECK(heard(*make(1.0, cv_default_limit), 0, 4096).back() == 10.0);
    CHECK(heard(*make(-1.0, cv_default_limit), 0, 4096).back() == -10.0);
    CHECK(heard(*make(1.0, 5.0), 0, 4096).back() == 5.0);
    CHECK(heard(*make(1.0, 100.0), 0, 4096).back() == 100.0);
    CHECK_THROWS_AS(make(1.0, 4.9), std::invalid_argument);
    CHECK_THROWS_AS(make(1.0, 100.1), std::invalid_argument);
}

TEST_CASE("Another limit is come to without a jump", "[engine][cv][TOOL-42]")
{
    const auto make = [](double limit) {
        Built built;
        built.add<Through>({8.0});
        built.add<Through>({8.0});
        built.add<Through>({0.0});
        built.join(0, 2);
        built.join(1, 2);
        return built.graph(128, limit);
    };
    const auto graph = make(10.0);
    double before = heard(*graph, 2, 1000).back();
    CHECK(before == 10.0);
    const auto next = make(20.0);
    next->take_over_from(*graph);
    for (const double value : heard(*next, 2, 1000)) {
        REQUIRE(std::abs(value - before) < 0.05);
        before = value;
    }
    CHECK(before == 16.0);
}

TEST_CASE("What comes out does not depend on the size of the blocks", "[engine][cv][TOOL-39]")
{
    const auto make = [] {
        Built built;
        built.add<Saw>({}, 777, 0.013);
        built.add<Gates>({}, std::vector<std::int64_t>{3, 170, 171, 400, 1300}, 57);
        built.add<Through>({0.3});
        built.add<Through>({-0.1});
        built.add<Saw>({}, 91, 0.05, true);
        built.join(0, 2);
        built.join(1, 2, 0.4);
        built.join(3, 2, -0.7);
        built.join(2, 3, 0.9);
        built.join(4, 3, 0.2);
        return built.graph(256);
    };
    const auto graph = make();
    constexpr std::array<std::size_t, 1> all{256};
    const std::vector<double> expected = heard(*graph, 3, 5000, all, 7);
    for (const std::vector<std::size_t>& blocks :
         {std::vector<std::size_t>{1}, {16}, {64}, {7, 211, 1, 33}, {128, 5}}) {
        const auto other = make();
        CHECK(heard(*other, 3, 5000, blocks, 7) == expected);
    }
}

TEST_CASE("A module may run on every frame", "[engine][cv][TOOL-38]")
{
    Built built;
    built.add<Saw>({}, 7, 0.5, true);
    built.add<Through>({0.0});
    built.join(0, 1);
    const auto graph = built.graph(1024);
    constexpr std::array<std::size_t, 1> blocks{1024};
    const std::vector<double> out = heard(*graph, 1, 4096, blocks);
    for (std::size_t n = 0; n < out.size(); ++n) {
        REQUIRE_THAT(out[n], WithinAbs(static_cast<double>(n % 7) * 0.5, 1e-9));
    }
}

TEST_CASE("Turning a setting glides, and a gate jumps", "[engine][cv]")
{
    Built built;
    built.add<Through>({0.0});
    Listener& listener = built.add<Listener>({0.0});
    const auto graph = built.graph();
    (void)heard(*graph, 0, 128);
    graph->set(0, 0, 8.0);
    graph->set(1, 0, 10.0);
    const std::vector<double> out = heard(*graph, 0, 480);
    double before = 0.0;
    for (const double value : out) {
        REQUIRE(value - before >= 0.0);
        REQUIRE(value - before < 0.05);
        before = value;
    }
    CHECK(out.back() == 8.0);
    CHECK(listener.starts() == std::vector<std::int64_t>{128});
}

TEST_CASE("An edit while CV runs is heard without a jump", "[engine][cv]")
{
    const auto make = [](bool joined, bool other) {
        Built built;
        built.add<Saw>({}, 100000, 0.0001);
        built.add<Through>({0.0});
        built.add<Through>({other ? 5.0 : 0.0});
        built.join(0, 1);
        if (joined) {
            built.join(2, 1);
        }
        return built.graph();
    };
    auto graph = make(true, true);
    std::vector<double> all = heard(*graph, 1, 1000);
    CHECK_THAT(all.back(), WithinAbs(5.0999, 1e-9));

    SECTION("of something else, which changes nothing")
    {
        auto next = make(true, true);
        next->take_over_from(*graph);
        CHECK(next->now() == 1000);
        const std::vector<double> after = heard(*next, 1, 100);
        for (std::size_t n = 0; n < after.size(); ++n) {
            REQUIRE_THAT(after[n], WithinAbs(5.1 + 0.0001 * static_cast<double>(n), 1e-9));
        }
    }
    SECTION("that takes a cable away")
    {
        auto next = make(false, true);
        next->take_over_from(*graph);
        const std::vector<double> after = heard(*next, 1, 1000);
        double before = all.back();
        for (const double value : after) {
            REQUIRE(std::abs(value - before) < 0.05);
            before = value;
        }
        CHECK_THAT(after.back(), WithinAbs(0.1999, 1e-9));
    }
}

TEST_CASE("Gates more often than there is room for do no harm", "[engine][cv]")
{
    // On every frame for as long as eight blocks, struck again each time.
    std::vector<std::int64_t> starts;
    for (std::int64_t n = 0; n < 8192; ++n) {
        starts.push_back(n);
    }
    Built built;
    built.add<Gates>({}, starts, 3);
    built.add<Through>({0.0});
    built.join(0, 1);
    const auto graph = built.graph(1024);
    constexpr std::array<std::size_t, 1> blocks{1024};
    const std::vector<double> out = heard(*graph, 1, 10240, blocks);
    CHECK(std::ranges::all_of(out, [](double v) { return v >= 0.0 && v <= 10.0; }));
    CHECK(out.back() == 0.0);
}

TEST_CASE("Any patch of modules runs, and is the same in blocks of any size", "[engine][cv]")
{
    for (unsigned seed = 0; seed < 60; ++seed) {
        const auto make = [seed] {
            std::mt19937 random{seed};
            const auto any = [&](int from, int to) {
                return std::uniform_int_distribution<int>{from, to}(random);
            };
            Built built;
            const int modules = any(2, 14);
            for (int n = 0; n < modules; ++n) {
                switch (any(0, 3)) {
                case 0: built.add<Saw>({}, any(3, 900), 0.001 * any(-20, 20)); break;
                case 1: {
                    std::vector<std::int64_t> starts;
                    for (std::int64_t at = any(0, 90); at < 3000; at += any(1, 300)) {
                        starts.push_back(at);
                    }
                    built.add<Gates>({}, std::move(starts), any(1, 80));
                    break;
                }
                default: built.add<Through>({0.1 * any(-20, 20)});
                }
            }
            const int cables = any(1, 24);
            for (int n = 0; n < cables; ++n) {
                const auto to = static_cast<std::size_t>(any(0, modules - 1));
                if (!built.patch.modules[to].module->ports().inputs.empty()) {
                    built.join(static_cast<std::size_t>(any(0, modules - 1)), to,
                               0.05 * any(-20, 20));
                }
            }
            return built;
        };
        Built built = make();
        const std::size_t modules = built.patch.modules.size();
        const auto graph = built.graph(256);
        const auto other = make().graph(256);
        constexpr std::array<std::size_t, 1> whole{256};
        constexpr std::array<std::size_t, 4> parts{19, 1, 130, 64};
        const std::size_t module = seed % modules;
        INFO("seed " << seed);
        CHECK(heard(*graph, module, 3000, whole) == heard(*other, module, 3000, parts));
    }
}

TEST_CASE("A patch that goes nowhere is refused", "[engine][cv]")
{
    Built built;
    built.add<Through>({0.0});
    SECTION("from no module") { built.join(4, 0); }
    SECTION("to no module") { built.join(0, 4); }
    SECTION("to no input")
    {
        built.join(0, 0);
        built.patch.cables.back().input = 1;
    }
    SECTION("from no output")
    {
        built.join(0, 0);
        built.patch.cables.back().output = 1;
    }
    SECTION("an id twice")
    {
        built.add<Through>({0.0});
        built.patch.modules.back().id = 1;
    }
    SECTION("a strength that hangs on itself")
    {
        built.patch.cables.push_back({.id = 5, .from = 1, .to = 5, .to_strength = true});
    }
    CHECK_THROWS_AS(built.graph(), std::invalid_argument);
}
