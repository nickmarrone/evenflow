// SPDX-License-Identifier: AGPL-3.0-or-later

// The presets that come with the effects (DEV-7): each is one that can be set, does something,
// and plays sound that is finite and not out of hand.

#include "effect_measurements.hpp"

#include <evenflow/engine/built_in_presets.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <string_view>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;

TEST_CASE("Every preset that comes with an effect has a name of its own, and does something",
          "[engine][DEV-7]")
{
    for (const EffectType& type : effect_types()) {
        CAPTURE(type.name);
        if (type.hardware) {
            continue; // what suits it is up to the gear
        }
        std::set<std::string_view> names;
        CHECK(built_in_presets(type.kind).size() >= 3);
        for (const BuiltInPreset& preset : built_in_presets(type.kind)) {
            CAPTURE(preset.name);
            CHECK(names.insert(preset.name).second);
            const std::vector<double> values = settings_of(type.kind, preset, type.initial());
            CHECK(values != type.initial());
            REQUIRE(values.size() == type.settings.size());
            std::set<std::size_t> set;
            for (const BuiltInPreset::Value& each : preset.values) {
                CHECK(set.insert(each.setting).second);
                CHECK(type.settings[each.setting].key != "mix");
            }
            for (std::size_t n = 0; n < values.size(); ++n) {
                CAPTURE(type.settings[n].key);
                CHECK_FALSE(type.settings[n].refusal(values[n]));
            }
        }
    }
}

TEST_CASE("Every preset that comes with an effect plays finite sound", "[engine][DEV-7]")
{
    constexpr double rate = 48000.0;
    // Two seconds of sound, then one in which what rings does.
    std::vector<double> sound = noise(3, static_cast<std::size_t>(rate) * 2);
    sound.resize(static_cast<std::size_t>(rate) * 3, 0.0);
    for (const EffectType& type : effect_types()) {
        if (type.notes) {
            continue; // it has none
        }
        for (const BuiltInPreset& preset : built_in_presets(type.kind)) {
            CAPTURE(type.name, preset.name);
            MeasuredEffect effect(type.kind, rate);
            const std::vector<double> values = settings_of(type.kind, preset, type.initial());
            for (std::size_t n = 0; n < values.size(); ++n) {
                effect.set(n, values[n]);
            }
            const StereoSignal played = effect.run({.left = sound, .right = sound});
            double peak = 0.0;
            bool finite = true;
            for (const std::vector<double>* const side : {&played.left, &played.right}) {
                for (const double sample : *side) {
                    finite = finite && std::isfinite(sample);
                    peak = std::max(peak, std::abs(sample));
                }
            }
            CHECK(finite);
            CHECK(peak > 0.01);
            CHECK(peak < 4.0);
        }
    }
}
