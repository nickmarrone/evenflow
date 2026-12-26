// SPDX-License-Identifier: AGPL-3.0-or-later

// What every kind of CV module says of itself (module_kind.hpp), whichever it is: the rest of
// the engine and the window go by nothing else.

#include "../support/every_kind.hpp"

#include <evenflow/engine/cv.hpp>
#include <evenflow/engine/cv_curves.hpp>
#include <evenflow/engine/modulator.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::every_kind_of_module;

namespace {

// The keys that a describe() lists as settings with a place in the table, in its order.
class Keys {
public:
    std::vector<std::string> all{};

    template <typename Value, typename... Limits>
    void number(std::string_view key, const Value&, Limits...)
    {
        add(key);
    }
    template <typename Value>
    void whole(std::string_view key, const Value&, int, int)
    {
        add(key);
    }
    template <typename Value>
    void whole_or_off(std::string_view key, const Value&, int, int)
    {
        add(key);
    }
    template <typename Value>
    void flag(std::string_view key, const Value&, bool)
    {
        add(key);
    }
    template <typename Value, typename Words>
    void word(std::string_view key, const Value&, const Words&)
    {
        add(key);
    }
    template <typename Items>
    void each(std::string_view, const Items& items, std::size_t)
    {
        for (const auto& item : items) {
            std::remove_cvref_t<decltype(item)>::describe(item, *this);
        }
    }
    template <typename... Rest>
    void numbers(std::string_view, const Rest&...)
    {}
    template <typename Value>
    void track(std::string_view, const Value&)
    {}
    template <typename Value>
    void text(std::string_view, const Value&)
    {}
    template <typename Value>
    void id(std::string_view, const Value&)
    {}
    template <typename Items>
    void any(std::string_view, const Items&, std::size_t)
    {}

private:
    void add(std::string_view key) { all.emplace_back(key); }
};

} // namespace

TEST_CASE("Every kind of module lists its settings in the order of its table",
          "[engine][cv][MOD-19]")
{
    for (const ModulatorKind& each : every_kind_of_module()) {
        INFO(modulator_kind_name(each));
        std::visit(
            []<typename Kind>(const Kind& kind) {
                Keys keys;
                Kind::describe(kind, keys);
                std::size_t at = 0;
                for (std::size_t n = first_own_setting<Kind>; n < kind.settings().size(); ++n) {
                    const std::string_view key = kind.settings()[n].key;
                    INFO(key);
                    bool patched = n == gate_setting(kind) || n == gate_velocity_setting(kind);
                    if (patched && (at >= keys.all.size() || !key.starts_with(keys.all[at]))) {
                        continue; // a gate that is only ever patched
                    }
                    REQUIRE(at < keys.all.size());
                    CHECK(key.starts_with(keys.all[at])); // "level_2" is of the second channel
                    ++at;
                }
            },
            each);
    }
}

TEST_CASE("What starts a module has no value of its own, and setting it changes nothing",
          "[engine][cv][TOOL-47][MOD-20]")
{
    for (const ModulatorKind& each : every_kind_of_module()) {
        INFO(modulator_kind_name(each));
        std::visit(
            []<typename Kind>(const Kind& kind) {
                if constexpr (shaped<Kind>) {
                    for (std::size_t n = 0; n < kind.settings().size(); ++n) {
                        if (n >= first_own_setting<Kind> && !kind.settings()[n].volts) {
                            continue;
                        }
                        INFO(kind.settings()[n].key);
                        CHECK(setting_of(kind, n) == 0.0);
                        Kind changed = kind;
                        set_modulator_setting(changed, n, 1.0);
                        CHECK(changed == kind);
                    }
                }
            },
            each);
    }
}

TEST_CASE("Every kind of module is made with an input for each setting and all its outputs",
          "[engine][cv][TOOL-4][TOOL-43]")
{
    const std::vector<CurveOfClip> clips;
    const std::vector<CvInput> inputs;
    for (const ModulatorKind& each : every_kind_of_module()) {
        INFO(modulator_kind_name(each));
        std::visit(
            [&]<typename Kind>(const Kind& kind) {
                const std::unique_ptr<CvModule> module =
                    kind.module({.clips = &clips, .device_inputs = &inputs});
                const std::vector<double> set = cv_inputs_of(kind);
                const CvPorts ports = module->ports();
                std::size_t further = 0;
                if constexpr (MixingKind<Kind>) {
                    further = kind.channels.size(); // whether each goes into the mix
                }
                CHECK(ports.inputs.size() == set.size() + further);
                CHECK(ports.outputs.size() == kind.output_count());
                std::set<std::size_t> used;
                for (std::size_t n = 0; n < kind.settings().size(); ++n) {
                    const std::size_t input = cv_input_for<Kind>(n, set.size());
                    CHECK(input < set.size());
                    CHECK(used.insert(input).second);
                    CHECK((ports.inputs[input].kind == CvInputKind::gate
                           || ports.inputs[input].kind == CvInputKind::voltage)
                          == kind.settings()[n].volts);
                }
                for (std::size_t n = 0; n < kind.output_count(); ++n) {
                    CHECK((!kind.is_gate(n) || kind.one_way(n))); // 0 or 10 V (TOOL-43)
                }
            },
            each);
    }
}

TEST_CASE("Every kind of module has a word, a stem and a letter of its own", "[engine][MOD-23]")
{
    std::set<std::string> words;
    std::set<std::string> stems;
    std::set<char> letters;
    for (const ModulatorKind& each : every_kind_of_module()) {
        CHECK(words.insert(modulator_kind_word(each)).second);
        CHECK(stems.insert(modulator_stem(each, false)).second);
        CHECK(letters.insert(modulator_letter(each)).second);
        REQUIRE(modulator_kind_for(modulator_kind_word(each)));
        CHECK(modulator_kind_for(modulator_kind_word(each))->index() == each.index());
    }
    CHECK(words.size() == std::variant_size_v<ModulatorKind>);
}
