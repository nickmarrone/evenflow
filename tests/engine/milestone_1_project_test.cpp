// SPDX-License-Identifier: AGPL-3.0-or-later

// A Project that milestone 1 saved opens and plays as it did there (PRJ-40). What is in
// it, and how it came to be, is in tests/fixtures/milestone_1/. Its Sources are written as they
// are now: until version 1 a change of the file does not carry old Projects along (ADR 0024).

#include "../fixtures/milestone_1/project.hpp"
#include "../support/mappings.hpp"

#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace evenflow::engine;
using evenflow::test::mappings_of;
namespace old = evenflow::test::milestone_1;

TEST_CASE("A Project of milestone 1 opens and plays as it did then",
          "[engine][PRJ-40][acceptance][scenario-22]")
{
    const std::filesystem::path made =
        std::filesystem::path(EVENFLOW_TEST_FIXTURES) / "milestone_1";
    evenflow::test::TempFolder folder;
    std::filesystem::create_directories(folder.path() / "media");
    std::filesystem::copy_file(made / "project.json", folder.path() / "project.json");
    evenflow::test::write_file(folder.path() / "media" / "loop.wav", old::sound());

    const Project project = open_project(folder.path());
    CHECK(project.offline_media().empty());
    REQUIRE(project.tracks().size() == 4);
    CHECK(project.tracks()[0].name == "Drums");
    CHECK(project.tracks()[2].kind == TrackKind::midi);
    CHECK(project.scenes().front().name == "First");
    CHECK(mappings_of(project).size() == 2);
    CHECK(project.tempo() == Tempo::from_bpm(100.0));

    std::ifstream file(made / "played.txt");
    std::vector<double> then;
    for (double number = 0.0; file >> number;) {
        then.push_back(number);
    }
    const std::vector<double> now = old::play(project);
    REQUIRE(then.size() == 2 * old::stretches * old::channels);
    REQUIRE(now.size() == then.size());
    double furthest = 0.0;
    double loudest = 0.0;
    for (std::size_t n = 0; n < now.size(); ++n) {
        furthest = std::max(furthest, std::abs(now[n] - then[n]));
        loudest = std::max(loudest, std::abs(then[n]));
    }
    CHECK(loudest > 1.0);
    CHECK(furthest < 1.0e-3); // of sums over 480 samples

    // Saved again it opens as the same.
    save_project(project);
    CHECK(project_document(open_project(folder.path())) == project_document(project));
}
