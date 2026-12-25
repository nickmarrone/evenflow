// SPDX-License-Identifier: AGPL-3.0-or-later
#include "cv_patches.hpp"

#include <evenflow/engine/cv_notes_to_cv.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

using namespace evenflow::engine;
using namespace evenflow::test;
using Catch::Matchers::WithinAbs;

namespace {

// Counts the strikes of a gate, and where they are.
class Strikes final : public CvModule {
public:
    [[nodiscard]] CvPorts ports() const noexcept override { return {.inputs = one_gate}; }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        if (stretch.in(0).rose && count < at.size()) {
            at[count++] = stretch.frame();
        }
        stretch.rest();
    }
    [[nodiscard]] std::vector<std::int64_t> frames() const
    {
        return {at.begin(), at.begin() + static_cast<std::ptrdiff_t>(count)};
    }
    std::array<std::int64_t, 32> at{};
    std::size_t count = 0;
};

// One module, run for one block of 1,000 frames.
struct Heard {
    Built built;
    CvNotesToCv* notes = nullptr;
    Strikes* strikes = nullptr;
    std::unique_ptr<CvGraph> graph;

    explicit Heard(NoteChoice choice = NoteChoice::recent)
    {
        notes = &built.add<CvNotesToCv>({CvNotesToCv::setting_of({.which = choice})}, 7U);
        strikes = &built.add<Strikes>({0.0});
        built.join(0, 1);
        built.patch.cables.back().output = CvNotesToCv::gate;
        graph = built.graph(1000);
    }
    void run() { graph->run(1000, 0); }
    [[nodiscard]] double volts(CvNotesToCv::Output output, std::size_t frame) const
    {
        return graph->at(0, output, frame);
    }
    // The note it is at.
    [[nodiscard]] int note(std::size_t frame) const
    {
        return static_cast<int>(std::lround(60.0 + 12.0 * volts(CvNotesToCv::pitch, frame)));
    }
};

} // namespace

TEST_CASE("The most recent note is put out as pitch, gate and velocity",
          "[engine][cv][TOOL-54][TOOL-53]")
{
    Heard heard;
    heard.notes->note_on(100, 72, 127);
    heard.notes->note_off(300, 72);
    heard.notes->note_on(500, 61, 64, 0.5);
    heard.run();
    CHECK(heard.volts(CvNotesToCv::gate, 99) == 0.0);
    CHECK(heard.volts(CvNotesToCv::gate, 100) == cv_gate_volts);
    CHECK(heard.volts(CvNotesToCv::pitch, 100) == 1.0); // an octave
    CHECK(heard.volts(CvNotesToCv::velocity, 100) == 10.0);
    CHECK(heard.volts(CvNotesToCv::gate, 300) == 0.0);
    CHECK(heard.volts(CvNotesToCv::pitch, 400) == 1.0); // it stays
    const double random = heard.volts(CvNotesToCv::random, 200);
    CHECK(heard.volts(CvNotesToCv::random, 400) == random);
    CHECK(heard.volts(CvNotesToCv::random, 500) != random);
    CHECK_THAT(heard.volts(CvNotesToCv::pitch, 500), WithinAbs(1.5 / 12.0, 1e-12)); // TOOL-53
    CHECK_THAT(heard.volts(CvNotesToCv::velocity, 500), WithinAbs(5.0, 1e-12));
    CHECK(heard.strikes->frames() == std::vector<std::int64_t>{100, 500});
}

TEST_CASE("Of a chord one note is put out, and when it ends the next that is held",
          "[engine][cv][TOOL-54]")
{
    const auto play = [](Heard& heard) {
        heard.notes->note_on(100, 60, 100);
        heard.notes->note_on(200, 67, 100);
        heard.notes->note_on(300, 64, 100);
        heard.notes->note_off(400, 64);
        heard.notes->note_off(500, 67);
        heard.notes->note_off(600, 60);
        heard.run();
        CHECK(heard.volts(CvNotesToCv::gate, 599) == cv_gate_volts);
        CHECK(heard.volts(CvNotesToCv::gate, 600) == 0.0);
        std::vector<int> notes;
        for (const std::size_t frame : {150U, 250U, 350U, 450U, 550U}) {
            notes.push_back(heard.note(frame));
        }
        return notes;
    };
    SECTION("the most recent")
    {
        Heard heard;
        CHECK(play(heard) == std::vector<int>{60, 67, 64, 67, 60});
        CHECK(heard.strikes->frames() == std::vector<std::int64_t>{100, 200, 300});
    }
    SECTION("the lowest")
    {
        Heard heard(NoteChoice::lowest);
        CHECK(play(heard) == std::vector<int>{60, 60, 60, 60, 60});
        CHECK(heard.strikes->frames() == std::vector<std::int64_t>{100});
    }
    SECTION("the highest")
    {
        Heard heard(NoteChoice::highest);
        CHECK(play(heard) == std::vector<int>{60, 67, 67, 67, 60});
        CHECK(heard.strikes->frames() == std::vector<std::int64_t>{100, 200});
    }
}

TEST_CASE("Notes on one frame are each heard", "[engine][cv][TOOL-54][TOOL-47]")
{
    Heard heard;
    heard.notes->note_on(100, 60, 100);
    heard.notes->note_off(100, 60); // as long as nothing, and still a strike
    heard.notes->note_on(200, 60, 100);
    heard.notes->note_off(300, 60);
    heard.notes->note_on(300, 60, 100); // the same note again
    heard.notes->note_on(400, 62, 100); // a chord
    heard.notes->note_on(400, 65, 100);
    heard.run();
    CHECK(heard.volts(CvNotesToCv::gate, 100) == 0.0);
    CHECK(heard.strikes->frames() == std::vector<std::int64_t>{100, 200, 300, 400, 400});
    CHECK(heard.note(400) == 65);
}

TEST_CASE("No end is lost, however many notes come at once", "[engine][cv][TOOL-54]")
{
    Heard heard;
    for (std::int64_t n = 0; n < 3000; ++n) {
        heard.notes->note_on(n / 4, 60, 100);
        heard.notes->note_off(n / 4, 60);
    }
    heard.run();
    heard.graph->run(1000, 1000); // more than have room in one block
    CHECK(heard.volts(CvNotesToCv::gate, 999) == 0.0);
}
