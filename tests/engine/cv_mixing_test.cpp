// SPDX-License-Identifier: AGPL-3.0-or-later

// The VCA, Rectifier, Logic and Compare: every output against a table of inputs.

#include "cv_patches.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/attenuverter.hpp>
#include <evenflow/engine/bernoulli_gate.hpp>
#include <evenflow/engine/div_mult.hpp>
#include <evenflow/engine/gate_sequencer.hpp>
#include <evenflow/engine/hardware_cv_in.hpp>
#include <evenflow/engine/hold.hpp>
#include <evenflow/engine/keyframes.hpp>
#include <evenflow/engine/logic.hpp>
#include <evenflow/engine/noise.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/quantizer.hpp>
#include <evenflow/engine/rectifier.hpp>
#include <evenflow/engine/segments.hpp>
#include <evenflow/engine/slew.hpp>
#include <evenflow/engine/vca.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::array<std::size_t, 3> blocks{64, 1, 100};

// What a tool that nothing is patched to puts out.
template <ModuleKind Kind>
std::vector<double> outputs_of(const Kind& tool)
{
    Built built;
    built.add_tool(tool);
    const auto graph = built.graph();
    graph->run(100, 0);
    std::vector<double> all;
    for (std::size_t n = 0; n < tool.output_count(); ++n) {
        all.push_back(graph->at(0, n, 0));
        CHECK_THAT(graph->at(0, n, 99), WithinAbs(all.back(), 1e-12));
    }
    return all;
}

// One output of module `of`, over blocks of several lengths.
std::vector<double> frames_of(CvGraph& graph, std::size_t of, std::size_t output,
                              std::size_t frames)
{
    std::vector<double> all(frames);
    std::size_t at = 0;
    for (std::size_t n = 0; at < frames; ++n) {
        const std::size_t block = std::min(blocks[n % blocks.size()], frames - at);
        graph.run(block, static_cast<std::int64_t>(at));
        graph.read(of, output, std::span{all}.subspan(at, block));
        at += block;
    }
    return all;
}

// Puts a cable into another input than the first.
void join_to(Built& built, std::size_t from, std::size_t to, std::size_t input)
{
    built.join(from, to);
    built.patch.cables.back().input = input;
}

// The keys that describe() lists, for a tool with one item of each kind.
class Keys {
public:
    std::vector<std::string> all;

    template <typename... Rest>
    void whole(std::string_view key, Rest&&...)
    {
        all.emplace_back(key);
    }

    template <typename... Rest>
    void number(std::string_view key, Rest&&...)
    {
        all.emplace_back(key);
    }
    template <typename... Rest>
    void word(std::string_view key, Rest&&...)
    {
        all.emplace_back(key);
    }
    template <typename... Rest>
    void flag(std::string_view key, Rest&&...)
    {
        all.emplace_back(key);
    }
    template <typename Text>
    void text(std::string_view, Text&)
    {}
    template <typename Whole>
    void id(std::string_view, Whole&)
    {}
    template <typename Items>
    void any(std::string_view, Items&, std::size_t)
    {}
    template <typename Items>
    void each(std::string_view, const Items& items, std::size_t)
    {
        for (std::size_t n = 0; n < items.size(); ++n) {
            const std::size_t first = all.size();
            Items::value_type::describe(items[n], *this);
            for (std::size_t k = first; k < all.size(); ++k) {
                all[k] += "_" + std::to_string(n + 1);
            }
        }
    }
};

} // namespace

TEST_CASE("A VCA lets through as much as its level says, along its response", "[engine][cv][TOOL-37]")
{
    constexpr VcaResponse lin = VcaResponse::linear;
    constexpr VcaResponse exp = VcaResponse::exponential;
    constexpr VcaResponse log = VcaResponse::logarithmic;
    struct Row {
        double level;
        VcaResponse response;
        double out; // of 8 V
    };
    const double half = std::pow(10.0, -30.0 / 20.0); // 60 dB, halfway
    const std::array<Row, 10> table{{
        {1.0, lin, 8.0},
        {0.5, lin, 4.0},
        {0.0, lin, 0.0},
        {0.0, exp, 0.0},
        {0.5, exp, 8.0 * half},
        {0.9, exp, 8.0 * std::pow(10.0, -6.0 / 20.0)},
        {1.0, exp, 8.0},
        {0.0, log, 0.0},
        {0.5, log, 8.0 * (1.0 - half)},
        {1.0, log, 8.0},
    }};
    for (const Row& row : table) {
        CAPTURE(row.level, static_cast<int>(row.response));
        const std::vector<double> out = outputs_of(
            Vca{.channels = {{.input = 8.0, .level = row.level, .response = row.response}}});
        CHECK_THAT(out.at(Vca::output(0)), WithinAbs(row.out, 1e-9));
        CHECK_THAT(out.at(Vca::mix), WithinAbs(row.out, 1e-9));
    }
    const Vca made;
    CHECK(made.channels.size() == 4);
    CHECK(made.channels.front().level == 0.0); // closed
    CHECK_THROWS_AS(check_settings(Vca{.channels = {}}), std::invalid_argument);
    CHECK_THROWS_AS(check_settings(Vca{.channels = std::vector<Vca::Channel>(9)}),
                    std::invalid_argument);
}

TEST_CASE("The level of a VCA stops at its ends, whatever is patched to it",
          "[engine][cv][TOOL-37][TOOL-2]")
{
    struct Row {
        double level;
        double volts; // 10 V open it all the way
        double strength;
        double out; // of 8 V
    };
    constexpr std::array<Row, 6> table{{{0.0, 5.0, 1.0, 4.0},
                                        {0.25, 5.0, 1.0, 6.0},
                                        {1.0, 5.0, -1.0, 4.0},
                                        {0.0, 10.0, 0.5, 4.0},
                                        {0.5, 10.0, 1.0, 8.0},
                                        {0.5, -10.0, 1.0, 0.0}}};
    for (const Row& row : table) {
        CAPTURE(row.level, row.volts, row.strength);
        Built built;
        built.add_tool(Attenuverter{.offset = row.volts});
        built.add_tool(Vca{.channels = {{.input = 8.0, .level = row.level}}});
        join_to(built, 0, 1, Vca::Channel::opened);
        built.patch.cables.back().strength = row.strength;
        built.patch.cables.back().per_volt = 0.1; // as a Project has it for a control
        const auto graph = built.graph();
        graph->run(100, 0);
        CHECK_THAT(graph->at(1, Vca::mix, 99), WithinAbs(row.out, 1e-9));
    }
}

TEST_CASE("A gate opens a VCA on its own frame, and what goes through moves with it",
          "[engine][cv][TOOL-37][TOOL-39]")
{
    Built built;
    built.add<Saw>({}, 900, 0.01);
    built.add<Gates>({}, std::vector<std::int64_t>{333}, 150);
    built.add_tool(Vca{});
    join_to(built, 0, 2, Vca::Channel::signal);
    join_to(built, 1, 2, Vca::Channel::opened);
    built.patch.cables.back().per_volt = 0.1;
    const auto graph = built.graph();
    const std::vector<double> out = frames_of(*graph, 2, 0, 800);
    for (std::size_t n = 0; n < out.size(); ++n) {
        INFO(n);
        REQUIRE_THAT(out[n],
                     WithinAbs(n >= 333 && n < 483 ? 0.01 * static_cast<double>(n) : 0.0, 1e-9));
    }
}

TEST_CASE("Mix has the channels whose own output is not patched",
          "[engine][cv][TOOL-9][TOOL-36][TOOL-37]")
{
    const auto check = []<MixingKind Kind>(const Kind& tool, double offset) {
        for (std::size_t patched = 0; patched < 16; ++patched) {
            CAPTURE(patched);
            Built built;
            built.add_tool(tool);
            double mix = offset;
            for (std::size_t n = 0; n < 4; ++n) {
                const bool out = (patched >> n & 1U) != 0;
                built.patch.modules.back().settings.push_back(out ? 1.0 : 0.0);
                mix += out ? 0.0 : tool.channels[n].input * tool.channels[n].level;
            }
            const auto graph = built.graph();
            graph->run(100, 0);
            CHECK_THAT(graph->at(0, Kind::mix, 99), WithinAbs(mix, 1e-12));
            for (std::size_t n = 0; n < 4; ++n) {
                CHECK_THAT(graph->at(0, Kind::output(n), 99),
                           WithinAbs(tool.channels[n].input * tool.channels[n].level, 1e-12));
            }
        }
    };
    check(Vca{.channels = {{1.0, 1.0}, {2.0, 0.5}, {-3.0, 1.0}, {4.0, 0.25}}}, 0.0);
    check(Attenuverter{.offset = 0.5,
                       .channels = {{1.0, 1.0}, {2.0, 0.5}, {-3.0, 1.0}, {4.0, -0.25, true}}},
          0.5);
    // On the way the sum may go beyond the limit, but not out.
    const std::vector<double> out =
        outputs_of(Vca{.channels = {{9.0, 1.0}, {9.0, 1.0}, {-10.0, 1.0}}});
    CHECK(out.at(Vca::mix) == 8.0);
    CHECK(outputs_of(Vca{.channels = {{9.0, 1.0}, {9.0, 1.0}}}).at(Vca::mix) == 10.0);
}

TEST_CASE("Two cables into one channel add up, and one output goes to two channels",
          "[engine][cv][TOOL-2][TOOL-37]")
{
    Built built;
    built.add<Saw>({}, 900, 0.003);
    built.add<Saw>({}, 700, 0.002);
    built.add_tool(Vca{.channels = {{.level = 1.0}, {.level = 0.5}}});
    join_to(built, 0, 2, 0);
    join_to(built, 1, 2, 0);
    join_to(built, 0, 2, Vca::Channel::count);
    const auto graph = built.graph(1000);
    graph->run(600, 0);
    for (const std::size_t frame : {0U, 17U, 500U, 599U}) {
        const auto at = static_cast<double>(frame);
        CHECK_THAT(graph->at(2, Vca::output(0), frame), WithinAbs(0.005 * at, 1e-9));
        CHECK_THAT(graph->at(2, Vca::output(1), frame), WithinAbs(0.0015 * at, 1e-9));
        CHECK_THAT(graph->at(2, Vca::mix, frame), WithinAbs(0.0065 * at, 1e-9));
    }
}

TEST_CASE("A Rectifier has what is above its zero, what is below, and both", "[engine][cv][TOOL-10]")
{
    struct Row {
        Rectifier rectifier;
        std::array<double, 3> out; // positive, negative, full
    };
    constexpr std::array<Row, 6> table{{{{.input = 3.0}, {3.0, 0.0, 3.0}},
                                        {{.input = -3.0}, {0.0, 3.0, 3.0}},
                                        {{.input = 0.0}, {0.0, 0.0, 0.0}},
                                        {{.input = 3.0, .zero = 5.0}, {0.0, 2.0, 2.0}},
                                        {{.input = 3.0, .zero = -5.0}, {8.0, 0.0, 8.0}},
                                        {{.input = -9.0, .zero = 9.0}, {0.0, 10.0, 10.0}}}};
    for (const Row& row : table) {
        CAPTURE(row.rectifier.input, row.rectifier.zero);
        const std::vector<double> out = outputs_of(row.rectifier);
        REQUIRE(out.size() == row.out.size());
        for (std::size_t n = 0; n < out.size(); ++n) {
            CHECK_THAT(out[n], WithinAbs(row.out[n], 1e-12));
        }
    }

    // A slope is bent on the frame where it goes through zero.
    Built built;
    built.add<Saw>({}, 1000, 0.01);
    built.add_tool(Rectifier{.zero = 5.005});
    built.join(0, 1);
    const auto graph = built.graph();
    const std::vector<double> full = frames_of(*graph, 1, Rectifier::full, 2000);
    for (std::size_t n = 0; n < full.size(); ++n) {
        INFO(n);
        REQUIRE_THAT(full[n],
                     WithinAbs(std::abs(0.01 * static_cast<double>(n % 1000) - 5.005), 0.0051));
    }
}

TEST_CASE("Logic puts out what is on of its gates", "[engine][cv][TOOL-13][TOOL-3]")
{
    for (const bool a : {false, true}) {
        for (const bool b : {false, true}) {
            CAPTURE(a, b);
            // One from outside is on at 5 V too.
            const std::vector<double> out =
                outputs_of(Logic{.a = a ? 5.0 : 0.0, .b = b ? 10.0 : 0.5});
            const auto gate = [](bool is) { return is ? cv_gate_volts : 0.0; };
            CHECK(out.at(Logic::both) == gate(a && b));
            CHECK(out.at(Logic::either) == gate(a || b));
            CHECK(out.at(Logic::only_one) == gate(a != b));
            CHECK(out.at(Logic::not_both) == gate(!(a && b)));
            CHECK(out.at(Logic::neither) == gate(!(a || b)));
            CHECK(out.at(Logic::not_only_one) == gate(a == b));
        }
    }
}

TEST_CASE("Gates go through Logic on their own frames, and one struck again strikes again",
          "[engine][cv][TOOL-13][TOOL-39]")
{
    Built built;
    built.add<Gates>({}, std::vector<std::int64_t>{101, 151}, 100); // on from 101 to 250
    built.add<Gates>({}, std::vector<std::int64_t>{133}, 300);
    built.add_tool(Logic{});
    join_to(built, 0, 2, 0);
    join_to(built, 1, 2, 1);
    const auto graph = built.graph(1000);
    graph->run(600, 0);
    std::vector<double> out(600);
    graph->read(2, Logic::both, out);
    for (std::size_t n = 0; n < out.size(); ++n) {
        INFO(n);
        REQUIRE(out[n] == (n >= 133 && n < 251 ? cv_gate_volts : 0.0));
    }
    std::array<std::size_t, 8> jumps{};
    REQUIRE(graph->jumps(2, Logic::both, jumps) >= 3);
    CHECK(jumps[0] == 133);
    CHECK(jumps[1] == 151); // off and on again
}

TEST_CASE("As CV, Logic puts out the lower, the higher and how far they are apart",
          "[engine][cv][TOOL-14]")
{
    constexpr LogicOutput cv = LogicOutput::cv;
    const std::vector<double> out = outputs_of(Logic{.a = 3.25, .b = -4.0, .puts_out = cv});
    CHECK(out == std::vector<double>{-4.0, 3.25, 7.25, 4.0, -3.25, -7.25});
    CHECK(outputs_of(Logic{.a = -4.0, .b = 3.25, .puts_out = cv}) == out);

    // A slope that crosses a steady voltage between two points.
    Built built;
    built.add<Saw>({}, 1000, 0.01);
    built.add_tool(Logic{.b = 3.333, .puts_out = cv});
    built.join(0, 1);
    const auto graph = built.graph(2000);
    graph->run(2000, 0);
    for (std::size_t n = 0; n < 2000; ++n) {
        INFO(n);
        const double a = 0.01 * static_cast<double>(n % 1000);
        REQUIRE_THAT(graph->at(1, Logic::either, n), WithinAbs(std::max(a, 3.333), 0.01));
        REQUIRE_THAT(graph->at(1, Logic::both, n), WithinAbs(std::min(a, 3.333), 0.01));
        REQUIRE_THAT(graph->at(1, Logic::only_one, n), WithinAbs(std::abs(a - 3.333), 0.01));
    }
}

TEST_CASE("Compare is on while A is above B, less the margin",
          "[engine][cv][TOOL-15][TOOL-39]")
{
    struct Row {
        double first;
        double second;
        bool on;
    };
    constexpr std::array<Row, 5> table{{{1.0, 0.0, true},
                                        {0.0, 1.0, false},
                                        {2.0, 2.0, false},
                                        {-1.0, -2.0, true},
                                        {-2.0, -1.0, false}}};
    for (const Row& row : table) {
        CAPTURE(row.first, row.second);
        const std::vector<double> out =
            outputs_of(Compare{.a = row.first, .b = row.second});
        CHECK(out.at(Compare::above) == (row.on ? cv_gate_volts : 0.0));
        CHECK(out.at(Compare::opposite) == (row.on ? 0.0 : cv_gate_volts));
    }

    // Down by 0.01 V a frame, and up again.
    for (const double margin : {0.0, 1.0}) {
        CAPTURE(margin);
        Built built;
        built.add<Saw>({}, 1000, 0.01);
        built.add_tool(Rectifier{.zero = 5.0}); // 5 V down to 0, and up to 5 V again
        built.add_tool(Compare{.b = 3.335, .margin = margin});
        built.join(0, 1);
        built.join(1, 2);
        built.patch.cables.back().output = Rectifier::full;
        const auto graph = built.graph();
        const std::vector<double> gate = frames_of(*graph, 2, Compare::above, 1000);
        // 5 - n / 100 falls below 3.335 - margin after frame 166 or 266, and is above again
        // from 834 on.
        const std::size_t off = margin == 0.0 ? 167 : 267;
        for (std::size_t n = 0; n < gate.size(); ++n) {
            INFO(n);
            REQUIRE(gate[n] == (n < off || n >= 834 ? cv_gate_volts : 0.0));
        }
    }
}

TEST_CASE("Every kind of CV module says its settings once, and is saved and opened with them",
          "[engine][cv][document][TOOL-1][TOOL-2][TOOL-4][TOOL-43][PRJ-3]")
{
    const TempFolder folder;
    Project project(folder.path(), 0);
    std::set<char> letters;
    const auto check = [&]<ModuleKind Kind>(const Kind& tool, const std::string& tag,
                                        const std::string& name) {
        CAPTURE(name);
        CHECK(letters.insert(modulator_letter(tool)).second);
        const std::span<const EffectSetting> settings = tool.settings();
        Keys keys;
        Kind::describe(tool, keys);
        REQUIRE(keys.all.size() >= settings.size()); // after them, what is no input
        Kind changed = tool;
        for (std::size_t n = 0; n < settings.size(); ++n) {
            CAPTURE(settings[n].key);
            CHECK(settings[n].key == keys.all[n]);
            CHECK(setting_of(tool, n) == settings[n].initial);
            // The range of one can go by another that was set before.
            const EffectSetting now = changed.settings()[n];
            for (const double beyond : {now.min - 1.0, now.max + 1.0}) {
                set_modulator_setting(changed, n, beyond);
                CHECK(setting_of(changed, n) == (beyond < now.min ? now.min : now.max));
            }
        }
        check_settings(changed);

        const ModulatorId id = project.add_module(changed);
        CHECK(project.modulator(id).name == name);
        CHECK(project.tag_of(ModuleOutput(id)) == tag);
        std::set<std::string> names;
        for (std::size_t n = 0; n < tool.output_count(); ++n) {
            CHECK(project.has(ModuleOutput(id, n)));
            names.insert(module_output_name(tool, n));
        }
        CHECK(names.size() == tool.output_count());
        CHECK_FALSE(project.has(ModuleOutput(id, tool.output_count())));
        // Any of its inputs can be patched, from itself too.
        if (!settings.empty()) {
            (void)project.add_offset(ModuleOutput(id, 0),
                                     ModulatorSettingDestination{id, settings.size() - 1}, 1.0);
        }
        CHECK_THROWS(project.add_offset(ModuleOutput(id, 0),
                                        ModulatorSettingDestination{id, settings.size()}, 1.0));

        const std::string document = project_document(project);
        const Project read = read_project_document(document, folder.path());
        CHECK(project_document(read) == document);
        CHECK(read.modulator(id) == project.modulator(id));
    };
    check(Attenuverter{.channels = {{}, {}}}, "A1", "Project ATT 1");
    check(NotesToCv{}, "K1", "Project NCV 1");
    check(Vca{}, "V1", "Project VCA 1");
    check(Rectifier{}, "W1", "Project REC 1");
    check(Logic{}, "G1", "Project LOG 1");
    check(Compare{}, "P1", "Project CMP 1");
    check(DivMult{}, "D1", "Project DIV 1");
    check(BernoulliGate{.sequence = 5}, "B1", "Project BRN 1");
    check(Noise{.sequence = 3}, "Z1", "Project NOI 1");
    check(Hold{}, "H1", "Project HLD 1");
    check(Slew{}, "S1", "Project SLW 1");
    check(Quantizer{}, "U1", "Project QNT 1");
    check(HardwareCvIn{}, "J1", "Project CVI 1");
    check(HardwareCvOut{}, "O1", "Project CVO 1");
    check(GateSequencer{}, "T1", "Project GSQ 1");
    check(Segments{}, "I1", "Project SEG 1");
    check(Keyframes{.channels = std::vector<Keyframes::Channel>(Keyframes::max_channels)}, "Y1",
          "Project KEY 1");
    CHECK(Modulator{.kind = Logic{}}.range(Logic::both) == cv_unipolar);
    CHECK(Modulator{.kind = Logic{.puts_out = LogicOutput::cv}}.range(Logic::both) == cv_bipolar);
    CHECK(is_gate_output(Logic{}, Logic::both));
    CHECK_FALSE(is_gate_output(Logic{.puts_out = LogicOutput::cv}, Logic::both));
}
