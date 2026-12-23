// SPDX-License-Identifier: AGPL-3.0-or-later

// The rows of tempo and time signature (TMP-9 to TMP-12), without a window.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/project_session.hpp>
#include <evenflow/app/tempo_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using Row = TempoModel::Row;
using State = TempoModel::State;

namespace {

constexpr Tick quarter = ticks_per_quarter_note;
constexpr Tick bar = 4 * quarter;

struct Rig {
    evenflow::test::TempFolder folder;
    Project project{folder.path()};
    Engine engine;
    ProjectEditor editor{project, engine};
    TempoModel tempo{editor, engine};
    OfflineRenderer renderer{
        engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};

    Rig()
    {
        engine.update(project);
        run();
    }
    void run(std::size_t frames = 960) { (void)renderer.render(frames); }
    [[nodiscard]] std::vector<Tick> ticks(Row row) const
    {
        std::vector<Tick> ticks;
        for (const auto& change : tempo.changes(row)) {
            ticks.push_back(change.tick);
        }
        return ticks;
    }
};

} // namespace

TEST_CASE("A change is added with what is heard there, and typed", "[app][TMP-9][TMP-12]")
{
    Rig rig;
    CHECK(rig.tempo.changes(Row::tempo).size() == 1);
    CHECK(rig.tempo.changes(Row::tempo)[0].text == "120.00");
    CHECK(rig.tempo.changes(Row::time_signature)[0].text == "4/4");

    CHECK(rig.tempo.add(Row::tempo, 4 * bar).empty());
    CHECK(rig.tempo.changes(Row::tempo)[1].text == "120.00");
    CHECK_FALSE(rig.tempo.add(Row::tempo, 4 * bar).empty()); // one is there
    CHECK(rig.tempo.set_text(Row::tempo, 4 * bar, " 90,5").empty());
    CHECK(rig.project.tempo_map().tempo_at(4 * bar) == Tempo::from_bpm(90.5));
    for (const char* const wrong : {"", "fast", "19.99", "1000", "-3", "90.x"}) {
        CAPTURE(wrong);
        CHECK_FALSE(rig.tempo.set_text(Row::tempo, 4 * bar, wrong).empty());
    }

    // In a ramp it has the tempo of its place, and the ramp goes on.
    CHECK(rig.tempo.set_ramps(0, true).empty());
    CHECK_FALSE(rig.tempo.set_ramps(4 * bar, true).empty()); // there is no next
    CHECK(rig.tempo.add(Row::tempo, 2 * bar).empty());
    CHECK(rig.tempo.changes(Row::tempo)[1].text == "105.25");
    CHECK(rig.tempo.changes(Row::tempo)[1].ramps);

    CHECK(rig.tempo.add(Row::time_signature, 3 * bar).empty());
    CHECK(rig.tempo.set_text(Row::time_signature, 3 * bar, "7 / 8").empty());
    CHECK(rig.project.tempo_map().meter_at(3 * bar).signature
          == TimeSignature{.numerator = 7, .denominator = 8});
    CHECK_FALSE(rig.tempo.set_text(Row::time_signature, 3 * bar, "7/9").empty());

    // The first ones are the Project's.
    CHECK(rig.tempo.set_text(Row::tempo, 0, "100").empty());
    CHECK(rig.project.tempo() == Tempo::from_bpm(100));
    CHECK_FALSE(rig.tempo.remove(Row::tempo, 0).empty());
    CHECK_FALSE(rig.tempo.remove(Row::time_signature, 0).empty());
    CHECK(rig.tempo.remove(Row::tempo, 4 * bar).empty());
    CHECK(rig.tempo.remove(Row::tempo, 2 * bar).empty());
    CHECK(rig.ticks(Row::tempo) == std::vector<Tick>{0});
    rig.run();
    CHECK(rig.engine.transport().state().tempo == Tempo::from_bpm(100)); // the engine too
    REQUIRE(rig.editor.undo());
    CHECK(rig.ticks(Row::tempo) == std::vector<Tick>{0, 2 * bar});
}

TEST_CASE("A change moves between its neighbours, and leaves them at their ticks", "[app][TMP-9]")
{
    Rig rig;
    for (const Row row : {Row::tempo, Row::time_signature}) {
        CAPTURE(row == Row::tempo);
        CHECK(rig.tempo.add(row, 4 * bar).empty());
        CHECK(rig.tempo.add(row, 8 * bar).empty());
        const std::size_t steps = rig.editor.history().position();
        const Gesture drag = Gesture::start();
        CHECK(rig.tempo.move(row, 4 * bar, 5 * bar, drag) == 5 * bar);
        CHECK(rig.tempo.move(row, 5 * bar, 9 * bar, drag) == 5 * bar); // not past the next
        CHECK(rig.tempo.move(row, 5 * bar, 8 * bar, drag) == 5 * bar);
        CHECK(rig.tempo.move(row, 5 * bar, 2 * bar + 7, drag) == 2 * bar + 7);
        CHECK(rig.tempo.move(row, 0, bar, drag) == 0); // the first stays
        CHECK(rig.ticks(row) == std::vector<Tick>{0, 2 * bar + 7, 8 * bar});
        CHECK(rig.editor.history().position() == steps + 1);
    }
    // To the starts of the bars that are there.
    CHECK(rig.tempo.set_text(Row::time_signature, 8 * bar, "3/4").empty());
    CHECK(rig.tempo.to_bar(8 * bar + 2 * quarter) == 8 * bar + 3 * quarter);
    CHECK(rig.tempo.to_bar(8 * bar - quarter) == 8 * bar);
}

TEST_CASE("With changes a typed tempo is held, and not the Project's", "[app][TMP-10][TMP-11]")
{
    evenflow::test::TempFolder folder;
    Engine engine;
    ProjectSession session(engine, folder.path());
    TempoModel tempo(session.editor(), engine);
    OfflineRenderer renderer(
        engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2});
    const auto run = [&] { (void)renderer.render(960); };

    // Without changes it is the Project's.
    session.set_tempo(Tempo::from_bpm(100), {});
    session.set_time_signature({.numerator = 3, .denominator = 4});
    CHECK(session.project().tempo() == Tempo::from_bpm(100));
    CHECK(session.project().time_signature().numerator == 3);

    CHECK(tempo.add(Row::tempo, 8 * bar).empty());
    CHECK(tempo.add(Row::time_signature, 9 * quarter).empty());
    session.editor().poll();
    run();
    const std::string document = project_document(session.project());
    const std::size_t steps = session.editor().history().position();
    session.set_tempo(Tempo::from_bpm(140), {});
    run();
    CHECK(tempo.state(Row::tempo) == State::held);
    CHECK(tempo.state(Row::time_signature) == State::counts); // by itself
    CHECK(tempo.heard(Row::tempo) == "140.00");
    session.set_time_signature({.numerator = 5, .denominator = 8});
    run();
    CHECK(tempo.state(Row::time_signature) == State::held);
    CHECK(tempo.heard(Row::time_signature) == "5/8");
    CHECK(project_document(session.project()) == document);
    CHECK(session.editor().history().position() == steps);

    // One that is added at the position has what is heard there.
    REQUIRE(engine.transport().locate(4 * bar));
    run();
    CHECK(tempo.add(Row::tempo, 4 * bar).empty());
    CHECK(tempo.changes(Row::tempo)[1].text == "140.00");

    tempo.release(Row::tempo);
    tempo.release(Row::time_signature);
    run();
    CHECK(tempo.state(Row::tempo) == State::counts);
    CHECK(tempo.state(Row::time_signature) == State::counts);
    CHECK(tempo.heard(Row::time_signature) == "3/4");
}
