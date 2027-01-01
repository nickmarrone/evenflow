// SPDX-License-Identifier: AGPL-3.0-or-later

// Plays the Projects of PERF-1 and PERF-4 in the app, with its window in both layouts and in
// Patch view (TEST-12). Hidden, as it takes minutes and an idle machine:
// benchmarks/with_window.py writes the Projects and runs it.

#include "steps.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace evenflow::test::ui;

TEST_CASE("The targets hold with the window open", "[.][benchmark][ui][TEST-12][UI-23][sound]")
{
    const char* const folder = std::getenv("EVENFLOW_BENCHMARK_PROJECTS");
    if (folder == nullptr) {
        SKIP("EVENFLOW_BENCHMARK_PROJECTS names no folder; benchmarks/with_window.py does");
    }
    const char* const chosen = std::getenv("EVENFLOW_BENCHMARK_SECONDS");
    const std::chrono::seconds lasts(chosen != nullptr ? std::atoi(chosen) : 60);
    const std::string name = GENERATE("stretched-tracks", "grouped-mix");
    AppWindow app({.sound = true, .real_time = true, .prepare = [&](const AppWindow& window) {
                       std::filesystem::copy(std::filesystem::path(folder) / name,
                                             window.home() / name,
                                             std::filesystem::copy_options::recursive);
                   }});
    app.pick_from_menu({"File", "Open..."});
    app.answer_chooser("Open a Project folder", app.home() / name);
    app.wait_for({"Grid", "track:Loop"});
    launch(app, {"Grid", "scene:1"});
    app.wait_until("the Scene plays", [&app] { // on tracks that all have the same name
        const auto slots = app.look().find({"Grid", "slot:Loop, 1"});
        return !slots.empty()
               && std::ranges::all_of(slots, [](const Part& slot) { return slot.on; });
    });

    std::string before = app.value({"Status bar", "Dropouts"}); // from opening it
    const auto measure = [&](const char* what) {
        std::vector<double> waits;
        const auto end = std::chrono::steady_clock::now() + lasts;
        while (std::chrono::steady_clock::now() < end) {
            const auto asked = std::chrono::steady_clock::now();
            REQUIRE_FALSE(app.look_now().parts().empty());
            waits.push_back(std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - asked)
                                .count());
            std::this_thread::sleep_for(std::chrono::milliseconds(107));
        }
        std::ranges::sort(waits);
        const double nearly_all = waits[waits.size() * 95 / 100];
        const std::string after = app.value({"Status bar", "Dropouts"});
        const bool passed = after == before && nearly_all < 50.0;
        std::cout << (passed ? "PASS" : "FAIL") << " TEST-12 " << name << ", " << what
                  << ": dropouts " << before << " before and " << after << " after "
                  << lasts.count() << " s (target: none), an answer within " << nearly_all
                  << " ms for 95 % (target: under 50), load "
                  << app.value({"Status bar", "CPU load"}) << std::endl;
        CHECK(passed);
        before = after;
    };
    measure("Build");
    app.click({"Transport", "button:Perform"});
    measure("Perform");
    app.click({"Transport", "button:Build"});
    app.click({"Transport", "Patch view"});
    measure("Patch view");
}
