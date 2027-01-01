// SPDX-License-Identifier: AGPL-3.0-or-later

// Recording a voltage (REC-40 to REC-42, TOOL-73) through the models of Record and of its panel.

#include "../engine/wav_writer.hpp"

#include <evenflow/app/cv_patch_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/app/record_model.hpp>
#include <evenflow/app/voltage_model.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::TempFolder;
using As = VoltageModel::As;

namespace {

// An LFO on an Audio Track, patched to its volume.
struct Rig {
    TempFolder folder;
    Engine engine;
    Autosaver::Time now = std::chrono::steady_clock::now();
    ProjectSession session{engine, folder.path() / "scratch", {}, [this] { return now; },
                           LaunchQuantization::none()};
    OfflineRenderer renderer{
        engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};
    ModulationModel modulation{session, engine, {}};
    VoltageModel voltage{session, modulation};
    TrackId track = project().tracks().front().id;
    ModulatorId lfo{};
    AmountId cable{};

    explicit Rig(ModulatorKind kind = Lfo{.rate_hz = 2.0})
    {
        (void)session.editor().edit("Set up", [&] {
            lfo = project().add_module(std::move(kind), track);
            cable = project().add_offset(lfo, TrackVolumeDestination{track}, 0.3);
        });
        run();
    }
    Project& project() { return session.project(); }
    bool patched()
    {
        return std::ranges::find(project().amounts(), cable, &ModulationAmount::id)
               != project().amounts().end();
    }
    RecordModel& record() { return session.recorder(); }
    void run(std::size_t frames = 4'800)
    {
        for (; frames > 0; frames -= std::min<std::size_t>(frames, 4'800)) {
            session.editor().poll();
            (void)renderer.render(std::min<std::size_t>(frames, 4'800));
            record().poll();
        }
    }
    void open() { voltage.open(lfo, {.track = track}); }
    std::string record_for(std::size_t frames)
    {
        record().toggle();
        REQUIRE(engine.transport().play());
        run(frames);
        record().toggle();
        std::optional<RecordModel::Result> result;
        for (int n = 0; n < 400 && !(result = record().take_result()); ++n) {
            run();
            std::this_thread::sleep_for(std::chrono::milliseconds(5)); // for the disk
        }
        REQUIRE(result);
        (void)engine.transport().stop();
        return result->message;
    }
};

} // namespace

TEST_CASE("An armed output is recorded into the Lane of what it moves, as one undo step",
          "[app][REC-40][REC-41]")
{
    Rig rig;
    rig.open();
    CHECK(rig.voltage.as() == As::lane);
    REQUIRE(rig.voltage.into().size() == 1);
    CHECK_FALSE(rig.voltage.armed());
    REQUIRE(rig.voltage.set_armed(true).empty());
    CHECK(rig.voltage.armed());
    const std::size_t steps = rig.session.history().position();
    CHECK(rig.record_for(96'000).starts_with("Recorded into the Timeline: "));
    CHECK(rig.session.history().position() == steps + 1);
    const AutomationLane* const lane = rig.project().lane(TrackVolumeDestination{rig.track});
    REQUIRE(lane != nullptr);
    CHECK(lane->points().size() > 10);
    CHECK_FALSE(rig.patched());
    // It goes nowhere any more, and is not armed.
    CHECK_FALSE(rig.voltage.armed());
    REQUIRE(rig.session.undo());
    CHECK(rig.project().lane(TrackVolumeDestination{rig.track}) == nullptr);
    CHECK(rig.patched());
}

TEST_CASE("An armed output is recorded as sound, which a CV level plays back in volts",
          "[app][REC-42]")
{
    Rig rig(Lfo{.waveform = LfoWaveform::triangle, .rate_hz = 2.0});
    rig.open();
    rig.voltage.set_as(As::audio);
    REQUIRE(rig.voltage.into().size() == 1);
    REQUIRE(rig.voltage.set_armed(true).empty());
    CHECK(rig.record_for(96'000).starts_with("Recorded into the Timeline: "));
    CHECK(rig.voltage.armed()); // for the next
    const auto& placed = rig.project().track(rig.track).timeline;
    REQUIRE(placed.size() == 1);
    const AudioClip& clip = *placed.front().clip.audio();
    CHECK_FALSE(clip.stretch); // a voltage is not to be stretched
    REQUIRE(clip.audio != nullptr);
    CHECK(clip.audio->channel_count() == 1);
    // 5 V either way, with 10 V at full scale; and straight from top to bottom, 20 V a second.
    const auto samples = clip.audio->channel(0);
    double low = 0.0;
    double high = 0.0;
    double steepest = 0.0;
    for (std::size_t n = clip.start + 1; n < *clip.end; ++n) {
        low = std::min(low, 10.0 * static_cast<double>(samples[n]));
        high = std::max(high, 10.0 * static_cast<double>(samples[n]));
        steepest = std::max(steepest, 10.0 * std::abs(static_cast<double>(samples[n])
                                                      - static_cast<double>(samples[n - 1])));
    }
    CHECK(low == Approx(-5.0).margin(0.01));
    CHECK(high == Approx(5.0).margin(0.01));
    CHECK(steepest == Approx(40.0 / 48'000.0).margin(1e-4));
}

TEST_CASE("The panel offers what an output can be recorded into", "[app][REC-40][TOOL-73]")
{
    Rig rig;
    rig.open();
    CHECK_FALSE(rig.voltage.title().empty());
    CHECK(rig.voltage.into().front().find("Volume") != std::string::npos);
    rig.voltage.set_as(As::clip);
    CHECK(rig.voltage.into().size() == 1);
    CHECK_FALSE(rig.voltage.per_voice()); // there are no notes on an Audio Track

    // While it is armed, another way arms it for that.
    REQUIRE(rig.voltage.set_armed(true).empty());
    rig.voltage.set_as(As::audio);
    CHECK(rig.voltage.armed());
    REQUIRE(rig.record().armed_voltage(rig.lfo) != nullptr);
    CHECK(rig.record().armed_voltage(rig.lfo)->as == As::audio);
    REQUIRE(rig.voltage.set_armed(false).empty());
    CHECK(rig.record().armed_voltages().empty());

    // One that is patched to nothing has no Lane, and with its module the arming goes.
    (void)rig.session.editor().edit("Unplug", [&] {
        rig.project().remove_amount(rig.cable);
    });
    rig.voltage.set_as(As::lane);
    CHECK(rig.voltage.into().empty());
    CHECK_FALSE(rig.voltage.set_armed(true).empty());
    rig.voltage.set_as(As::audio);
    REQUIRE(rig.voltage.set_armed(true).empty());
    (void)rig.session.editor().edit("Remove", [&] { rig.project().remove_modulator(rig.lfo); });
    rig.run();
    CHECK(rig.record().armed_voltages().empty());
    CHECK(rig.voltage.title().empty());
}
