// SPDX-License-Identifier: AGPL-3.0-or-later

// Macros in the modulation panel and on a track's strip (MAC-1 to MAC-6). How they move
// what they drive is in tests/engine/macro_test.cpp.

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include "plugin_test_support.hpp"
#include "../support/mappings.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
using Catch::Approx;
using evenflow::test::TempFolder;
using evenflow::test::mappings_of;

namespace {

// The selected Audio Track, with an Effect Stack whose first Layer is shown.
struct Rig {
    TempFolder scratch;
    engine::Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    ModulationModel modulation{session, engine};
    MixerModel mixer{session.editor(), engine};

    Rig()
    {
        session.grid().select_track(0);
        REQUIRE(chain.add_effect_stack(chain.view().target).empty());
    }
    engine::Project& project() { return session.project(); }
    engine::TrackId track() { return project().tracks().front().id; }
    engine::LayerId layer() const { return chain.view().stack->layers.front().id; }
    std::vector<ModulationModel::MacroView> macros() const { return modulation.view().macros; }
    std::string map_macro(std::size_t n, const auto& click)
    {
        modulation.start_mapping(macros().at(n).id);
        return click();
    }
};

} // namespace

TEST_CASE("The first mapping of a Macro moves the Macro, and changes nothing else",
          "[app][MAC-3][MAC-2][MOD-10]")
{
    Rig rig;
    REQUIRE(rig.macros().size() == 8);
    CHECK(rig.macros()[0].name == "Macro 1");
    CHECK(rig.macros()[0].value == 0.0);
    rig.mixer.set_volume_db(0, -6.0);
    const auto volume = [&] { return rig.modulation.click_track_volume(rig.track()); };
    REQUIRE(rig.map_macro(0, volume).empty());

    // Over the whole range, with the Macro where the volume is on the fader's travel.
    REQUIRE(mappings_of(rig.project()).size() == 1);
    const engine::ModulationAmount amount = mappings_of(rig.project()).front();
    CHECK(amount.mode == engine::ModulationMode::range);
    CHECK(amount.minimum == engine::MixerStrip::min_volume_db);
    CHECK(amount.maximum == Approx(engine::MixerStrip::max_volume_db));
    const engine::DestinationRange range = engine::DestinationRange::volume();
    CHECK(range.setting_at(rig.macros()[0].value / 100.0) == Approx(-6.0));
    // Its name is the Destination's, without the track's in front.
    CHECK(rig.macros()[0].name == "Volume");
    CHECK(rig.macros()[0].own_name.empty());

    // The second leaves the Macro where it is.
    const double before = rig.macros()[0].value;
    REQUIRE(rig.map_macro(0, [&] { return rig.modulation.click_track_pan(rig.track()); }).empty());
    CHECK(rig.macros()[0].value == before);
    CHECK(rig.macros()[0].name == "Volume");

    // One Range mapping to a Destination (MOD-5), and none from a Macro to itself.
    CHECK_FALSE(rig.map_macro(1, volume).empty());
    CHECK_FALSE(
        rig.map_macro(1, [&] { return rig.modulation.click_macro(rig.macros()[1].id); }).empty());
    CHECK(mappings_of(rig.project()).size() == 2);

    // Mapping and moving the Macro were one step.
    rig.session.undo();
    rig.session.undo();
    CHECK(mappings_of(rig.project()).empty());
    CHECK(rig.macros()[0].value == 0.0);
}

TEST_CASE("Macros are set, named, coloured, added and removed", "[app][MAC-1][MAC-2][MAC-4]")
{
    Rig rig;
    const engine::MacroId macro = rig.macros()[1].id;
    REQUIRE(rig.modulation.set_macro_value(macro, 40.0).empty());
    REQUIRE(rig.modulation.set_macro_default(macro).empty());
    REQUIRE(rig.modulation.set_macro_value(macro, 140.0).empty());
    CHECK(rig.macros()[1].value == 100.0);
    CHECK(rig.macros()[1].default_value == Approx(40.0));
    REQUIRE(rig.modulation.rename_macro(macro, "Air").empty());
    const engine::Colour red{.red = 200, .green = 0, .blue = 0};
    REQUIRE(rig.modulation.set_macro_colour(macro, red).empty());
    CHECK(rig.macros()[1].name == "Air");
    CHECK(rig.macros()[1].colour == red);

    // Driven by another, a hand on it takes it over (MOD-24), and the Project keeps its value.
    REQUIRE(rig.map_macro(0, [&] { return rig.modulation.click_macro(macro); }).empty());
    CHECK(rig.macros()[0].name == "Air");
    CHECK(rig.macros()[0].value == 100.0);
    CHECK(rig.macros()[1].modulation.driven);
    REQUIRE(rig.modulation.set_macro_value(macro, 10.0).empty());
    CHECK(rig.macros()[1].modulation.held);
    CHECK(rig.project().macro(macro)->value == 1.0);
    rig.modulation.release_all();
    CHECK_FALSE(rig.macros()[1].modulation.held);
    REQUIRE(rig.modulation.remove_macro(macro).empty());
    CHECK(rig.macros().size() == 7);
    CHECK(mappings_of(rig.project()).empty());
    CHECK_FALSE(rig.modulation.remove_macro(macro).empty());

    const engine::DeviceId stack = rig.chain.view().stack->id;
    for (int n = 0; n < 9; ++n) {
        REQUIRE(rig.modulation.add_macro(stack).empty());
    }
    CHECK_FALSE(rig.modulation.add_macro(stack).empty());
    CHECK(rig.macros().size() == 16);
    CHECK(rig.modulation.view().selected == engine::ModulationSource{rig.macros().back().id});
}

TEST_CASE("The Macros of one Stack are told by themselves, by their own names",
          "[app][MAC-1][UI-84]")
{
    Rig rig;
    const engine::DeviceId outer = rig.chain.view().stack->id;
    REQUIRE(rig.modulation.rename_macro(rig.macros()[1].id, "Air").empty());
    REQUIRE(rig.chain.add_effect_stack(rig.chain.view().target).empty());
    const engine::DeviceId inner = rig.chain.view().stack->id;
    REQUIRE(rig.modulation.remove_macro(rig.modulation.macros_of(rig.track(), inner)[0].id).empty());

    const auto of_outer = rig.modulation.macros_of(rig.track(), outer);
    REQUIRE(of_outer.size() == 8);
    CHECK(of_outer[0].name == "Macro 1"); // without its Stack's name, though there are two
    CHECK(of_outer[1].name == "Air");
    CHECK(rig.modulation.macros_of(rig.track(), inner).size() == 7);
    CHECK(rig.modulation.macros_of(rig.track(), engine::DeviceId{}).empty());
    CHECK(rig.modulation.macros_of(engine::TrackId{987654}, outer).empty());
}

TEST_CASE("The Macros of every Stack on the track are listed, and a strip has the first Stack's",
          "[app][MAC-6][UI-32][UI-90]")
{
    Rig rig;
    const auto outer = rig.chain.view().target;
    REQUIRE(rig.chain.add_effect_stack(outer).empty());
    REQUIRE(rig.macros().size() == 16);
    CHECK(rig.macros()[0].name == "Effect Stack: Macro 1");
    CHECK(rig.modulation.strip_macros(rig.track()).empty());

    // One in the inner Stack is not on the strip; one of the outer is once it moves something.
    const auto inner = rig.macros()[8].id;
    const auto pan = [&] { return rig.modulation.click_track_pan(rig.track()); };
    REQUIRE(rig.map_macro(8, pan).empty());
    CHECK(rig.modulation.strip_macros(rig.track()).empty());
    REQUIRE(rig.map_macro(2, [&] { return rig.modulation.click_macro(inner); }).empty());
    const auto on_strip = rig.modulation.strip_macros(rig.track());
    REQUIRE(on_strip.size() == 1);
    CHECK(on_strip[0].id == rig.macros()[2].id);
    CHECK(on_strip[0].value == Approx(50.0)); // where the pan was, in the middle

    // Whatever the lower area shows.
    rig.chain.show_layer({});
    CHECK(rig.macros().size() == 16);
}
