// SPDX-License-Identifier: AGPL-3.0-or-later

// The random Modulator's settings (RND-1 to RND-8). How it moves is in cv_random_test.cpp.

#include "../support/samples.hpp"
#include "wav_writer.hpp"

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>
#include <evenflow/engine/random_modulator.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using Catch::Approx;
using namespace evenflow::engine;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::TempFolder;
using evenflow::test::largest_step;

TEST_CASE("A random Modulator starts drifting, synced to 1/2 notes", "[engine][RND-1][RND-2]")
{
    Project project("random-test", 1);
    const TrackId bass = project.add_midi_track("Bass");
    const Modulator& own = project.modulator(project.add_random());
    CHECK(own.name == "Project RND 1");
    CHECK_FALSE(own.range().unipolar());
    REQUIRE(own.random() != nullptr);
    CHECK(own.lfo() == nullptr);
    const RandomModulator settings = *own.random();
    CHECK(settings.algorithm == RandomAlgorithm::drift);
    CHECK(settings.synced);
    CHECK(settings.length == LfoCycle{.bars = 0, .note = 2});
    CHECK(settings.glide == 0.0);
    CHECK(settings.step_size == 0.25);
    CHECK(project.gates_into(own.id) == std::vector<ModulationSource>{TransportSource{}});
    CHECK(project.modulator(project.add_random(bass)).name == "RND 2");
}

TEST_CASE("A random Modulator's settings are checked and set by modulation",
          "[engine][RND-2][RND-3][RND-4][MOD-19]")
{
    const auto refused = [](RandomModulator broken) {
        CHECK_THROWS_AS(check_settings(broken), std::invalid_argument);
    };
    CHECK_NOTHROW(check_settings(RandomModulator{}));
    refused({.rate_hz = 0.009});
    refused({.rate_hz = 20.1});
    refused({.glide = 1.1});
    refused({.step_size = 0.0});
    refused({.step_size = 1.1});
    refused({.sequence = -1});

    Modulator modulator{.name = "RND 1", .kind = RandomModulator{}};
    REQUIRE(modulator_settings(modulator.kind).size() == RandomSetting::count);
    for (std::size_t n = 2; n < RandomSetting::count; ++n) {
        CAPTURE(n);
        if (n == RandomSetting::gate) { // it holds nothing: only a cable goes there
            continue;
        }
        const EffectSetting& setting = modulator_settings(modulator.kind)[n];
        CHECK(modulator_setting(modulator, n) == Approx(setting.initial));
        set_modulator_setting(*modulator.random(), n, 1.0e9);
        CHECK(modulator_setting(modulator, n) == Approx(setting.max));
        set_modulator_setting(*modulator.random(), n, std::numeric_limits<double>::quiet_NaN());
        CHECK(modulator_setting(modulator, n) == Approx(setting.min));
    }
}

TEST_CASE("A random Modulator is saved and opened, with its sequence",
          "[engine][RND-5][RND-8][PRJ-3]")
{
    TempFolder folder;
    Project project(folder.path(), 0);
    const TrackId bass = project.add_midi_track("Bass");
    Modulator changed = project.modulator(project.add_random(bass));
    changed.kind = RandomModulator{.algorithm = RandomAlgorithm::wander,
                                   .synced = false,
                                   .length = {.bars = 2},
                                   .rate_hz = 2.5,
                                   .glide = 0.25,
                                   .step_size = 0.5,
                                   .values = 64,
                                   .change = 0.75,
                                   .density = 1.0,
                                   .sequence = 2147483647};
    project.set_modulator(changed);
    const std::string document = project_document(project);
    CHECK_THAT(document, ContainsSubstring(R"("kind": "random")"));
    CHECK_THAT(document, ContainsSubstring(R"("algorithm": "wander")"));
    const Project opened = read_project_document(document, folder.path());
    CHECK(opened.modulator(changed.id) == changed);
    CHECK(project_document(opened) == document);

    const auto refused = [&](std::string_view from, std::string_view to) {
        std::string text = document;
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
        CHECK_THROWS_AS(read_project_document(text, folder.path()), ProjectFileError);
    };
    refused(R"("algorithm": "wander")", R"("algorithm": "lost")");
    refused(R"("values": 64)", R"("values": 65)");
    refused(R"("change": 0.75)", R"("change": 1.75)");
    refused(R"("step_size": 0.5)", R"("step_size": 0)");
    refused(R"("sequence": 2147483647)", R"("sequence": -1)");
}
