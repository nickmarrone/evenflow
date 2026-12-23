// SPDX-License-Identifier: AGPL-3.0-or-later

// What each track shows under Controls in Perform (PRJ-43): choosing, undo, copies and the
// document.

#include "wav_writer.hpp"

#include <evenflow/engine/effects.hpp>
#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>
#include <vector>

using namespace evenflow::engine;

namespace {

using Shown = std::vector<ModulationDestination>;

struct Rig {
    evenflow::test::TempFolder folder;
    Project project{folder.path()};
    TrackId track = project.add_audio_track("Pad");
    TrackId other = project.add_audio_track("Bass");
    DeviceId delay = project.add_device(track, EffectDevice::of(EffectKind::delay));

    ModulationDestination feedback() const
    {
        return EffectSettingDestination{.device = delay, .setting = DelaySetting::feedback};
    }
    const Shown& shown(TrackId on) const { return project.track(on).perform_controls; }
};

} // namespace

TEST_CASE("Controls are chosen for Perform, on their own track and in order", "[engine][PRJ-43]")
{
    Rig rig;
    Project& project = rig.project;
    const ModulationDestination volume = TrackVolumeDestination{rig.track};
    const ModulationDestination pan = TrackPanDestination{rig.other};
    CHECK(rig.shown(rig.track).empty());
    project.show_in_perform(rig.track, rig.feedback());
    project.show_in_perform(rig.track, volume);
    project.show_in_perform(rig.track, rig.feedback()); // already
    project.show_in_perform(rig.track, pan);            // goes to its own
    CHECK(rig.shown(rig.track) == Shown{rig.feedback(), volume});
    CHECK(rig.shown(rig.other) == Shown{pan});
    CHECK(project.shown_in_perform(pan));

    // The strength of a mapping is on the track of what it moves; the Project's own
    // Modulators are on none.
    const ModulatorId lfo = project.add_lfo(std::nullopt);
    const ModulationDestination strength =
        AmountDestination{project.add_offset(lfo, volume, 0.5)};
    const ModulationDestination level =
        ModulatorSettingDestination{.modulator = lfo, .setting = ModulatorSetting::level};
    CHECK(project.track_of(strength) == rig.track);
    CHECK_FALSE(project.track_of(level).has_value());
    project.show_in_perform(rig.other, strength);
    project.show_in_perform(rig.other, level);
    CHECK(rig.shown(rig.track) == Shown{rig.feedback(), volume, strength});
    CHECK(rig.shown(rig.other) == Shown{pan, level});

    project.hide_in_perform(volume);
    CHECK_FALSE(project.shown_in_perform(volume));
    CHECK(rig.shown(rig.track) == Shown{rig.feedback(), strength});
    CHECK_THROWS_AS(project.show_in_perform(rig.track, TrackVolumeDestination{TrackId{999}}),
                    std::out_of_range);
}

TEST_CASE("A track shows at most sixteen controls in Perform", "[engine][PRJ-43]")
{
    Rig rig;
    const std::size_t settings = effect_type(EffectKind::parametric_eq).settings.size();
    REQUIRE(settings > Project::max_perform_controls);
    const DeviceId eq =
        rig.project.add_device(rig.track, EffectDevice::of(EffectKind::parametric_eq));
    for (std::size_t n = 0; n < Project::max_perform_controls; ++n) {
        rig.project.show_in_perform(rig.track,
                                    EffectSettingDestination{.device = eq, .setting = n});
    }
    CHECK_THROWS_AS(rig.project.show_in_perform(rig.track, rig.feedback()),
                    std::invalid_argument);
    CHECK(rig.shown(rig.track).size() == 16);
    rig.project.show_in_perform(rig.other, TrackPanDestination{rig.other}); // has room of its own
}

TEST_CASE("A control goes from Perform with its Device, and undo brings both back",
          "[engine][PRJ-43][PRJ-30]")
{
    Rig rig;
    const ModulationDestination volume = TrackVolumeDestination{rig.track};
    rig.project.show_in_perform(rig.track, rig.feedback());
    rig.project.show_in_perform(rig.track, volume);
    const ProjectSnapshot before = rig.project.snapshot();
    rig.project.remove_device(rig.track, rig.delay);
    CHECK(rig.shown(rig.track) == Shown{volume});
    rig.project.restore(before);
    CHECK(rig.shown(rig.track) == Shown{rig.feedback(), volume});
}

TEST_CASE("A copy of a track shows its own controls in Perform", "[engine][PRJ-43][GRID-6]")
{
    Rig rig;
    const ModulatorId lfo = rig.project.add_lfo(rig.track);
    const ModulationDestination strength = AmountDestination{
        rig.project.add_offset(lfo, TrackVolumeDestination{rig.track}, 0.5)};
    rig.project.show_in_perform(rig.track, rig.feedback());
    rig.project.show_in_perform(rig.track, strength);
    const Shown original = rig.shown(rig.track);
    const TrackId copy = rig.project.duplicate_track(rig.track);
    CHECK(rig.shown(rig.track) == original);
    REQUIRE(rig.shown(copy).size() == 2);
    CHECK(rig.shown(copy) != original);
    for (const ModulationDestination& shown : rig.shown(copy)) {
        CHECK(rig.project.track_of(shown) == copy);
    }
}

TEST_CASE("The controls of Perform are saved and opened, Main's too", "[engine][PRJ-43][PRJ-3]")
{
    Rig rig;
    const std::string without = project_document(rig.project);
    CHECK(without.find("perform_controls") == std::string::npos);
    CHECK(read_project_document(without, rig.folder.path())
              .track(rig.track)
              .perform_controls.empty());

    const DeviceId reverb =
        rig.project.add_device(main_track, EffectDevice::of(EffectKind::reverb));
    rig.project.show_in_perform(rig.track, rig.feedback());
    rig.project.show_in_perform(rig.track, TrackMuteDestination{rig.track});
    rig.project.show_in_perform(
        main_track, EffectSettingDestination{.device = reverb, .setting = ReverbSetting::size});
    const std::string document = project_document(rig.project);
    const Project opened = read_project_document(document, rig.folder.path());
    CHECK(opened.track(rig.track).perform_controls == rig.shown(rig.track));
    CHECK(opened.main().perform_controls == rig.project.main().perform_controls);
    CHECK(opened.main().perform_controls.size() == 1);
    CHECK(project_document(opened) == document);
}
