// SPDX-License-Identifier: AGPL-3.0-or-later

#include "../engine/wav_writer.hpp"

#include <evenflow/app/lanes_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/offline_renderer.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <variant>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using Catch::Approx;
using evenflow::test::TempFolder;
using State = LanesModel::State;

namespace {

struct Rig {
    TempFolder scratch;
    Engine engine;
    std::chrono::steady_clock::time_point now{};
    ProjectSession session{engine, scratch.path() / "Untitled", {}, [this] { return now; }};
    ModulationModel modulation{session, engine};
    LanesModel lanes{session, engine, modulation};
    OfflineRenderer renderer{engine, {.sample_rate = 48'000.0, .max_block_frames = 480, .output_channels = 2}};
    evenflow::engine::TrackId bass;
    evenflow::engine::TrackId keys;

    Rig()
    {
        GridModel& grid = session.grid();
        const auto first = grid.add_audio_track();
        const auto second = grid.add_audio_track();
        grid.rename_track(first, "Bass");
        grid.rename_track(second, "Keys");
        bass = grid.track_id(first);
        keys = grid.track_id(second);
    }
    Project& project() { return session.project(); }
    void play()
    {
        engine.update(project());
        (void)renderer.render(960);
    }
    std::vector<ModulationDestination> open(evenflow::engine::TrackId track)
    {
        std::vector<ModulationDestination> all;
        for (const auto& each : lanes.open(track)) {
            all.push_back(each.destination);
        }
        return all;
    }
};

} // namespace

TEST_CASE("Lanes open under their track, and are saved only with points", "[app][AUT-11][UI-126]")
{
    Rig rig;
    const ModulationDestination volume = TrackVolumeDestination{rig.bass};
    const ModulationDestination pan = TrackPanDestination{rig.bass};
    const ModulationDestination main = MainVolumeDestination{};
    REQUIRE(rig.lanes.show(pan).empty());
    REQUIRE(rig.lanes.show(volume).empty());
    REQUIRE(rig.lanes.show(pan).empty()); // once is enough
    REQUIRE(rig.lanes.show(main).empty());
    CHECK(rig.open(rig.bass) == std::vector{pan, volume});
    CHECK(rig.open(rig.keys).empty());
    CHECK(rig.open(main_track) == std::vector{main});
    CHECK(rig.project().lanes().empty());
    CHECK(rig.lanes.view(volume)->state == State::empty);

    rig.lanes.set_taller(volume, 30);
    CHECK(rig.lanes.open(rig.bass)[1].taller == 30);
    rig.lanes.close(pan);
    CHECK(rig.open(rig.bass) == std::vector{volume});

    // They go with their track.
    rig.project().remove_track(rig.bass);
    CHECK(rig.open(rig.bass).empty());
    CHECK_FALSE(rig.lanes.is_open(volume));
    CHECK_FALSE(rig.lanes.show(volume).empty());
}

TEST_CASE("The lanes of a track are folded away, and are as they were again", "[app][UI-126]")
{
    Rig rig;
    CHECK_FALSE(rig.lanes.unfolded(rig.bass));
    rig.lanes.switch_track(rig.bass); // it has none, but one can be opened
    CHECK(rig.lanes.unfolded(rig.bass));
    CHECK(rig.open(rig.bass).empty());
    rig.lanes.switch_track(rig.bass);
    const ModulationDestination volume = TrackVolumeDestination{rig.bass};
    const ModulationDestination main = MainVolumeDestination{};
    REQUIRE(rig.lanes.set_points(volume, {{.tick = 0, .value = -6.0}}, "Add Point").empty());
    REQUIRE(rig.lanes.set_points(main, {{.tick = 0, .value = -6.0}}, "Add Point").empty());
    CHECK(rig.lanes.automated(rig.bass) == 1);
    CHECK(rig.lanes.automated(rig.keys) == 0);
    rig.lanes.switch_track(rig.bass);
    CHECK(rig.open(rig.bass) == std::vector{volume});
    const ModulationDestination pan = TrackPanDestination{rig.bass};
    REQUIRE(rig.lanes.show(pan).empty());
    rig.lanes.switch_track(rig.bass);
    CHECK(rig.open(rig.bass).empty());
    CHECK_FALSE(rig.lanes.is_open(volume));
    rig.lanes.switch_track(rig.bass);
    CHECK(rig.open(rig.bass) == std::vector{volume, pan});
    rig.lanes.switch_track(rig.bass);

    // Main has no row to fold them under.
    CHECK(rig.lanes.without_row().empty());
    rig.lanes.show_all_automated();
    CHECK(rig.open(rig.bass) == std::vector{volume, pan});
    REQUIRE(rig.lanes.without_row().size() == 1);
    CHECK(rig.lanes.without_row()[0].destination == main);
}

TEST_CASE("Every parameter of a track is offered, those with automation first", "[app][UI-126]")
{
    Rig rig;
    const DeviceId filter = rig.project().add_device(rig.bass, EffectDevice::of(EffectKind::filter));
    const ModulatorId lfo = rig.project().add_lfo(rig.bass);
    rig.project().set_automation(TrackPanDestination{rig.bass}, {{.tick = 0, .value = 0.5}});
    const auto offers = rig.lanes.offers(rig.bass);
    REQUIRE(offers.size() > 10);
    CHECK(offers[0].name == "Pan");
    CHECK(offers[0].automated);
    CHECK(offers[1].name == "Volume");
    CHECK(offers[1].of.empty());
    CHECK_FALSE(offers[1].automated);
    const auto named = [&](const std::string& name, const std::string& of) {
        return std::ranges::any_of(offers, [&](const LanesModel::Offer& offer) {
            return offer.name == name && offer.of == of;
        });
    };
    CHECK(named("Frequency", "Filter"));
    CHECK(named("Rate", "LFO 1"));
    for (const LanesModel::Offer& offer : offers) {
        CAPTURE(offer.name, offer.of);
        CHECK(rig.project().has(offer.destination));
        CHECK(rig.lanes.track_of(offer.destination) == rig.bass);
        CHECK(rig.lanes.view(offer.destination).has_value());
    }
    (void)filter;
    (void)lfo;
}

TEST_CASE("A lane is offered for what the Classic Filter's character has, or had one already",
          "[app][CLF-1][CLF-2]")
{
    Rig rig;
    using S = evenflow::engine::ClassicFilterSetting;
    const DeviceId filter =
        rig.project().add_device(rig.bass, EffectDevice::of(EffectKind::classic_filter));
    const auto offered = [&](std::size_t setting) {
        const ModulationDestination wanted = evenflow::engine::EffectSettingDestination{filter, setting};
        const auto offers = rig.lanes.offers(rig.bass);
        return std::ranges::find(offers, wanted, &LanesModel::Offer::destination) != offers.end();
    };
    CHECK(offered(S::frequency));
    CHECK_FALSE(offered(S::open));
    rig.project().set_automation(evenflow::engine::EffectSettingDestination{filter, S::frequency},
                                 {{.tick = 0, .value = 1000.0}});
    rig.project().set_effect_setting(
        rig.bass, filter, S::character,
        static_cast<double>(evenflow::engine::ClassicFilterCharacter::low_pass_gate));
    CHECK(offered(S::open));
    CHECK(offered(S::frequency));
    CHECK_FALSE(offered(S::resonance));
}

TEST_CASE("A lane says whether it counts, rests, is held or is driven", "[app][UI-126][AUT-8][AUT-9]")
{
    Rig rig;
    const ModulationDestination volume = TrackVolumeDestination{rig.bass};
    REQUIRE(rig.lanes.set_points(volume, {{.tick = 0, .value = -6.0}}, "Add Point").empty());
    const auto view = [&] { return *rig.lanes.view(volume); };

    GridModel& grid = rig.session.grid();
    const bool with_grid = grid.side(*grid.track_position(rig.bass)).with_grid;
    rig.play();
    if (!with_grid) {
        CHECK(view().state == State::counts);
        CHECK(view().value == "-6.0 dB");
        CHECK(LanesModel::state_text(view()).empty());

        (void)rig.session.mixer().set_volume_db(*grid.track_position(rig.bass), -20.0);
        CHECK(view().state == State::held);
        CHECK(LanesModel::state_text(view()) == "Held");
        CHECK(view().now == Approx(-20.0));
        rig.lanes.release(volume);
        rig.play();
        CHECK(view().state == State::counts);
    }

    const ModulatorId lfo = rig.project().add_lfo(rig.bass);
    const AmountId amount = rig.project().add_offset(lfo, volume, 0.5);
    rig.project().set_amount_range(amount, -20.0, 0.0);
    rig.play();
    CHECK(view().state == State::driven);
    CHECK(LanesModel::state_text(view()) == "L1 drives it");
}

TEST_CASE("The points of a lane are edited in steps that can be undone", "[app][AUT-12][AUT-19]")
{
    Rig rig;
    const ModulationDestination volume = TrackVolumeDestination{rig.bass};
    rig.project().set_track_volume(rig.bass, -3.0);
    CHECK(rig.lanes.view(volume)->level == Approx(-3.0));
    REQUIRE(rig.lanes.set_points(volume, {{.tick = 0, .value = -6.0}}, "Add Point").empty());
    REQUIRE(rig.lanes.set_points(volume, {{.tick = 0, .value = -6.0}, {.tick = 9, .value = 0.0}},
                                 "Add Point")
                .empty());
    REQUIRE(rig.session.undo());
    CHECK(rig.lanes.view(volume)->points.size() == 1);

    // It leaves the control at its own value.
    REQUIRE(rig.lanes.remove(volume).empty());
    CHECK(rig.project().lane(volume) == nullptr);
    CHECK(rig.lanes.view(volume)->value == "-3.0 dB");
    REQUIRE(rig.session.undo());
    CHECK(rig.project().lane(volume) != nullptr);

    // Under Lock nothing is edited.
    rig.session.edit_lock().set(true);
    CHECK_FALSE(rig.lanes.remove(volume).empty());
    CHECK(rig.project().lane(volume) != nullptr);
}

TEST_CASE("A value is said and typed as the control has it", "[app][AUT-12]")
{
    Rig rig;
    const ModulationDestination volume = TrackVolumeDestination{rig.bass};
    CHECK(rig.lanes.text(volume, -6.0) == "-6.0 dB");
    CHECK(*rig.lanes.value(volume, "-12") == Approx(-12.0));
    CHECK_FALSE(rig.lanes.value(volume, "loud"));
    const ModulationDestination mute = TrackMuteDestination{rig.bass};
    CHECK(rig.lanes.text(mute, 1.0) == "On");
    CHECK(rig.lanes.value(mute, "on") == 1.0);
    CHECK(rig.lanes.value(mute, "Off") == 0.0);
    CHECK_FALSE(rig.lanes.value(mute, "2"));
}

TEST_CASE("Which lanes are open is remembered on the computer", "[app][PRJ-44][UI-125]")
{
    Rig rig;
    const ModulationDestination volume = TrackVolumeDestination{rig.bass};
    const ModulationDestination pan = TrackPanDestination{rig.keys};
    REQUIRE(rig.lanes.show(volume).empty());
    REQUIRE(rig.lanes.show(pan).empty());
    REQUIRE(rig.lanes.show(MainVolumeDestination{}).empty());
    rig.lanes.set_taller(volume, 30);
    rig.lanes.switch_track(rig.keys); // folded away
    auto lanes = rig.lanes.remembered();
    const auto unfolded = rig.lanes.remembered_unfolded();
    CHECK(lanes.size() == 3);
    CHECK(unfolded == std::vector{static_cast<std::uint64_t>(rig.bass)});

    LanesModel again(rig.session, rig.engine, rig.modulation);
    lanes.push_back({"track_volume 999"}); // has gone
    lanes.push_back({"something new 1 2"});
    again.open_again(lanes, unfolded);
    REQUIRE(again.open(rig.bass).size() == 1);
    CHECK(again.open(rig.bass)[0] == LanesModel::Open{volume, 30});
    CHECK(again.open(rig.keys).empty());
    again.switch_track(rig.keys);
    REQUIRE(again.open(rig.keys).size() == 1);
    CHECK(again.open(rig.keys)[0].destination == pan);
    CHECK(again.without_row().size() == 1);
    CHECK(again.remembered().size() == 3);
}

TEST_CASE("Every kind of parameter is a word for the computer to remember", "[app][PRJ-44]")
{
    using namespace evenflow::engine;
    const std::vector<ModulationDestination> all{
        TrackVolumeDestination{TrackId{3}},
        CvLevelDestination{DeviceId{4}},
        AmountDestination{AmountId{5}},
        PluginParameterDestination{DeviceId{6}, 4'000'000'000U},
        VoicePitchDestination{DeviceId{7}, 2},
        TrackPanDestination{TrackId{8}},
        TrackMuteDestination{TrackId{9}},
        SendLevelDestination{TrackId{10}, TrackId{11}},
        EffectSettingDestination{DeviceId{12}, 3},
        ModulatorSettingDestination{ModulatorId{13}, 1},
        LayerSettingDestination{LayerId{14}, LayerSetting::pan},
        LayerSelectorDestination{DeviceId{15}},
        MacroDestination{MacroId{16}},
        MainVolumeDestination{},
        NotesJackDestination{TrackId{17}, NotesJack::gate},
        NotesJackDestination{LayerId{18}, NotesJack::pitch},
        NotesJackDestination{ModulatorId{19}, NotesJack::velocity},
        CrossfaderDestination{},
        GrooveAmountDestination{},
    };
    REQUIRE(all.back().index() + 1 == std::variant_size_v<ModulationDestination>);
    for (const ModulationDestination& one : all) {
        // The voice is not said: it can have no Lane.
        if (!std::holds_alternative<VoicePitchDestination>(one)) {
            CAPTURE(LanesModel::text_of(one));
            CHECK(LanesModel::destination_from(LanesModel::text_of(one)) == one);
        }
    }
    for (const char* const none : {"", "track_volume", "track_volume x", "track_volume 1 2",
                                   "main_volume 1", "plugin_parameter 1 99999999999",
                                   "notes_jack 3 17 1"}) {
        CAPTURE(none);
        CHECK_FALSE(LanesModel::destination_from(none));
    }
}
