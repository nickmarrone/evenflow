// SPDX-License-Identifier: AGPL-3.0-or-later

// Presets and defaults as the window's models have them, with a real plugin: the repo's
// recorder effect in the real Sandbox (DEV-3 to DEV-6).

#include "../plugins/plugin_state_support.hpp"
#include "plugin_test_support.hpp"

#include "module_views.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/cv_patch_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/presets_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace evenflow::app;
namespace engine = evenflow::engine;
namespace tp = evenflow::test_plugins;
using Catch::Matchers::ContainsSubstring;
using evenflow::test::found_plugin;
using evenflow::test::TempFolder;
using evenflow::test::plugin_state::gain_of;
using evenflow::test_plugins::Kind;


namespace {

constexpr std::uint32_t block = 64;

struct Rig {
    TempFolder files;
    engine::Engine engine;
    ProjectSession session{engine, files.path() / "Untitled"};
    PluginCatalog catalog;
    ChainModel chain{session, engine, catalog};
    ModulationModel modulation{session, engine};
    PresetsModel presets{session, engine, chain, files.path() / "Settings"};
    std::vector<std::vector<float>> storage{2, std::vector<float>(block)};
    std::vector<float*> outputs{storage[0].data(), storage[1].data()};

    Rig()
    {
        const auto defaults = [this](const std::string& kind) { return presets.default_for(kind); };
        chain.set_default_presets(defaults);
        modulation.set_default_presets(defaults);
        engine.plugins().set_hosting({.sandbox = EVENFLOW_SANDBOX,
                                      .plugins = {found_plugin(Kind::recorder_effect)},
                                      .wait = std::chrono::seconds(10),
                                      .loading = engine::PluginLoading::blocking});
        engine.prepare({.sample_rate = 48000.0, .max_block_frames = block, .output_channels = 2});
        PluginScanResult found;
        found.report.plugins = {found_plugin(Kind::recorder_effect)};
        catalog.scan_done(found);
        session.grid().select_track(0);
    }
    ~Rig() { engine.release(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    engine::Project& project() { return session.project(); }
    [[nodiscard]] ChainModel::Target target() const { return chain.view().target; }
    // Adds the plugin at the end.
    engine::DeviceId add_plugin()
    {
        const engine::PluginInfo info = found_plugin(Kind::recorder_effect);
        REQUIRE(chain.add_effect(target(), {.format = info.format, .id = info.id,
                                            .name = info.name, .vendor = info.vendor})
                == "");
        return chain.view().effects.back().id;
    }
    void set_gain(engine::DeviceId device, double value)
    {
        REQUIRE(session.editor().set_plugin_parameter(device, tp::param_gain, value));
    }
    double gain(engine::DeviceId device)
    {
        for (int n = 0; n < 4; ++n) {
            engine.process({.inputs = {}, .outputs = outputs, .frames = block});
        }
        return gain_of(engine, device);
    }
    double utility_gain(engine::DeviceId device)
    {
        return project().track_with(device)->device<engine::EffectDevice>(device)
            ->values[engine::UtilitySetting::gain];
    }
};

} // namespace

TEST_CASE("A preset is saved from a plugin and loaded onto another, as one undo step",
          "[app][plugins][DEV-3][DEV-4]")
{
    Rig rig;
    const engine::DeviceId first = rig.add_plugin();
    rig.set_gain(first, -9.0);
    CHECK(rig.gain(first) == -9.0);
    CHECK(rig.presets.presets_for(rig.presets.of(first)).empty());
    CHECK_FALSE(rig.presets.save(rig.presets.of(first), "a/b").empty());
    REQUIRE(rig.presets.save(rig.presets.of(first), "Quiet") == "");
    CHECK(rig.presets.exists(rig.presets.of(first), "Quiet"));

    const engine::DeviceId second = rig.add_plugin();
    rig.set_gain(second, 3.0);
    CHECK(rig.gain(second) == 3.0);
    const std::size_t steps = rig.session.history().size();
    REQUIRE(rig.presets.load(rig.presets.of(second), "Quiet") == "");
    CHECK(rig.gain(second) == -9.0);
    CHECK(rig.session.history().size() == steps + 1);
    CHECK(rig.session.has_unsaved_changes());
    REQUIRE(rig.session.undo());
    CHECK(rig.gain(second) == 3.0);
    REQUIRE(rig.session.redo());
    CHECK(rig.gain(second) == -9.0);

    // As a device of its own.
    REQUIRE(rig.presets.groups(PresetsModel::Of::instruments).empty());
    auto groups = rig.presets.groups(PresetsModel::Of::effects);
    std::erase_if(groups, [](const PresetsModel::Group& group) { return group.presets.empty(); });
    REQUIRE(groups.size() == 1);
    CHECK_THAT(groups[0].name, ContainsSubstring("(CLAP)"));
    REQUIRE(rig.presets.add(rig.target(), groups[0].kind, groups[0].presets.at(0).name) == "");
    REQUIRE(rig.chain.view().effects.size() == 3);
    CHECK(rig.gain(rig.chain.view().effects.back().id) == -9.0);
}

TEST_CASE("A Stack's preset brings the plugins in it, and undo those that were there",
          "[app][plugins][DEV-3][DEV-4]")
{
    Rig rig;
    const auto add_stack = [&](double gain) {
        rig.chain.show_layer({});
        REQUIRE(rig.chain.add_effect_stack(rig.target()) == "");
        rig.set_gain(rig.add_plugin(), gain);
        return rig.chain.open_stacks().back();
    };
    const auto inside = [&](engine::DeviceId stack) {
        const auto& layers =
            rig.project().track_with(stack)->device<engine::StackDevice>(stack)->layers;
        REQUIRE(layers.size() == 1);
        return engine::id_of(layers[0].devices.at(0));
    };
    const engine::DeviceId first = add_stack(-9.0);
    CHECK(rig.gain(inside(first)) == -9.0);
    REQUIRE(rig.presets.save(rig.presets.of(first), "Both") == "");
    const engine::DeviceId second = add_stack(3.0);
    const engine::DeviceId plugin = inside(second);
    CHECK(rig.gain(plugin) == 3.0);
    REQUIRE(rig.presets.load(rig.presets.of(second), "Both") == "");
    CHECK(inside(second) != plugin);
    CHECK(rig.gain(inside(second)) == -9.0);
    REQUIRE(rig.session.undo());
    REQUIRE(inside(second) == plugin);
    CHECK(rig.gain(plugin) == 3.0);
    REQUIRE(rig.session.redo());
    CHECK(rig.gain(inside(second)) == -9.0);
}

TEST_CASE("A plugin's preset and its default bring what its panel shows",
          "[app][plugins][PLG-72][DEV-3]")
{
    Rig rig;
    const ParameterSource source = rig.modulation.parameter_source();
    const std::vector<std::uint32_t> choice{tp::param_gain};
    const engine::DeviceId first = rig.add_plugin();
    REQUIRE(source.set_panel(first, choice) == "");
    CHECK(source.panel(first) == choice);
    REQUIRE(rig.session.undo());
    CHECK(source.panel(first).empty());
    REQUIRE(rig.session.redo());
    rig.set_gain(first, -9.0);
    REQUIRE(rig.presets.save(rig.presets.of(first), "Mine") == "");

    const engine::DeviceId second = rig.add_plugin();
    const std::size_t steps = rig.session.history().size();
    REQUIRE(rig.presets.load(rig.presets.of(second), "Mine") == "");
    CHECK(rig.session.history().size() == steps + 1);
    CHECK(source.panel(second) == choice);
    CHECK(rig.gain(second) == -9.0);
    REQUIRE(rig.session.undo());
    CHECK(source.panel(second).empty());
    CHECK(rig.gain(second) == 0.0);

    REQUIRE(rig.presets.save_as_default(rig.presets.of(first)) == "");
    CHECK(source.panel(rig.add_plugin()) == choice);
}

TEST_CASE("A preset that cannot be read changes nothing", "[app][DEV-5][DEV-8]")
{
    Rig rig;
    REQUIRE(rig.chain.add_effect(rig.target(), engine::EffectKind::utility) == "");
    const engine::DeviceId utility = rig.chain.view().effects[0].id;
    const auto subject = rig.presets.of(utility);
    REQUIRE(rig.presets.save(subject, "Plain") == "");
    std::ofstream(rig.files.path() / "Settings" / "Presets" / "utility" / "Plain" / "preset.json")
        << "{";
    const std::string before = engine::project_document(rig.project());
    const std::size_t steps = rig.session.history().size();
    CHECK_THAT(rig.presets.load(subject, "Plain"), ContainsSubstring("could not be loaded"));
    CHECK_THAT(rig.presets.load(subject, "None"), ContainsSubstring("could not be loaded"));
    CHECK_FALSE(rig.presets.add(rig.target(), "utility", "Plain").empty());
    CHECK(engine::project_document(rig.project()) == before);
    CHECK(rig.session.history().size() == steps);
    REQUIRE(rig.presets.presets_for(subject).size() == 1);
    CHECK_FALSE(rig.presets.presets_for(subject)[0].unreadable.empty());

    // Nor does one for a Project that is closed.
    rig.session.start_new(rig.files.path() / "New", {});
    CHECK_FALSE(rig.presets.save(subject, "Late").empty());
}

TEST_CASE("New devices and Modulators start with the user's defaults", "[app][plugins][DEV-6]")
{
    Rig rig;
    const engine::DeviceId plugin = rig.add_plugin();
    rig.set_gain(plugin, -9.0);
    REQUIRE(rig.presets.save_as_default(rig.presets.of(plugin)) == "");
    CHECK(rig.presets.has_default(rig.presets.of(plugin)));
    CHECK(rig.gain(rig.add_plugin()) == -9.0);
    REQUIRE(rig.presets.forget_default(rig.presets.of(plugin)) == "");
    CHECK_FALSE(rig.presets.has_default(rig.presets.of(plugin)));
    CHECK(rig.gain(rig.add_plugin()) == 0.0);

    const auto add_utility = [&] {
        REQUIRE(rig.chain.add_effect(rig.target(), engine::EffectKind::utility) == "");
        return rig.chain.view().effects.back().id;
    };
    const engine::DeviceId utility = add_utility();
    REQUIRE(rig.chain.set_effect_setting(rig.target(), utility, engine::UtilitySetting::gain, -6.0)
            == "");
    REQUIRE(rig.presets.save_as_default(rig.presets.of(utility)) == "");
    const engine::DeviceId next = add_utility();
    CHECK(rig.utility_gain(next) == -6.0);
    CHECK(rig.project().track_with(next)->device<engine::EffectDevice>(next)->other.empty());

    // A Stack, with its Layers.
    REQUIRE(rig.chain.add_effect_stack(rig.target()) == "");
    REQUIRE(rig.chain.add_effect(rig.target(), engine::EffectKind::utility) == "");
    const engine::DeviceId stack = rig.chain.open_stacks().back();
    REQUIRE(rig.presets.save_as_default(rig.presets.of(stack)) == "");
    rig.session.grid().select_track(0);
    rig.chain.show_layer({});
    REQUIRE(rig.chain.add_effect_stack(rig.target()) == "");
    CHECK(rig.chain.view().effects.size() == 1);

    // A Modulator.
    REQUIRE(rig.modulation.add_module(rig.modulation.view().project, engine::Lfo{}) == "");
    const engine::ModulatorId lfo = rig.project().modulators().at(0).id;
    rig.session.editor().edit("Set", [&] {
        engine::Modulator changed = rig.project().modulator(lfo);
        changed.level = 0.5;
        rig.project().set_modulator(changed);
    });
    REQUIRE(rig.presets.save_as_default(rig.presets.of(lfo)) == "");
    REQUIRE(rig.modulation.add_module(rig.modulation.view().project, engine::Lfo{}) == "");
    REQUIRE(rig.project().modulators().size() == 2);
    CHECK(rig.project().modulators()[1].level == 0.5);
    CHECK(rig.project().modulators()[1].name != rig.project().modulators()[0].name);

    // The same in the CV tab, where there are more kinds.
    CvPatchModel patch(rig.session, rig.modulation);
    const ModulationModel::Target of_project = rig.modulation.view().project;
    REQUIRE(patch.add(of_project, engine::Lfo{}) == "");
    REQUIRE(rig.project().modulators().size() == 3);
    CHECK(rig.project().modulators()[2].level == 0.5);
    REQUIRE(patch.add(of_project, engine::Slew{}) == "");
    const engine::ModulatorId slew = rig.project().modulators()[3].id;
    REQUIRE(rig.modulation.set_setting(slew, engine::Slew::rise, 2.0) == "");
    REQUIRE(rig.presets.save_as_default(rig.presets.of(slew)) == "");
    const std::size_t steps = rig.session.history().size();
    REQUIRE(patch.add(of_project, engine::Slew{}) == "");
    CHECK(std::get<engine::Slew>(rig.project().modulators()[4].kind).rise_s == 2.0);
    CHECK(rig.session.history().size() == steps + 1);
}

TEST_CASE("The presets that come with an effect are loaded and added, and stay as they are",
          "[app][DEV-7]")
{
    Rig rig;
    REQUIRE(rig.chain.add_effect(rig.target(), engine::EffectKind::delay) == "");
    const engine::DeviceId delay = rig.chain.view().effects[0].id;
    const auto subject = rig.presets.of(delay);
    const auto effect = [&](engine::DeviceId id) -> const engine::EffectDevice& {
        return *rig.project().track_with(id)->device<engine::EffectDevice>(id);
    };
    const std::vector<std::string> names = rig.presets.built_in_for(subject);
    REQUIRE(std::ranges::find(names, "Slapback") != names.end());
    REQUIRE(rig.chain.set_effect_setting(rig.target(), delay, engine::DelaySetting::freeze, 1.0)
            == "");
    REQUIRE(rig.presets.load_built_in(subject, "Slapback") == "");
    CHECK(effect(delay).values[engine::DelaySetting::left_time] == 95.0);
    CHECK(effect(delay).values[engine::DelaySetting::freeze] == 0.0);
    CHECK(effect(delay).values[engine::DelaySetting::mix] == 30.0); // as it was
    CHECK(effect(delay).other[engine::DelaySetting::freeze] == 1.0); // so is state B
    REQUIRE(rig.session.undo());
    CHECK(effect(delay).values[engine::DelaySetting::freeze] == 1.0);
    CHECK_FALSE(rig.presets.load_built_in(subject, "Nothing").empty());

    // One of the user's by the same name is another, beside it.
    REQUIRE(rig.presets.save(subject, "Slapback") == "");
    REQUIRE(rig.presets.load_built_in(subject, "Slapback") == "");
    CHECK(effect(delay).values[engine::DelaySetting::freeze] == 0.0);

    // Added, it is the preset and not the user's default.
    REQUIRE(rig.presets.load(subject, "Slapback") == "");
    REQUIRE(rig.presets.save_as_default(subject) == "");
    const auto groups = rig.presets.groups(PresetsModel::Of::effects);
    CHECK(groups.size()
          == static_cast<std::size_t>(
              std::ranges::count_if(engine::effect_types(), [](const engine::EffectType& type) {
                  return !type.instrument && !type.notes;
              })));
    const auto of_notes = rig.presets.groups(PresetsModel::Of::midi_effects);
    CHECK(std::ranges::count(of_notes, "Note length", &PresetsModel::Group::name) == 1);
    REQUIRE(rig.presets.add_built_in(rig.target(), "delay", "Slapback") == "");
    const engine::DeviceId added = rig.chain.view().effects.back().id;
    CHECK(effect(added).values[engine::DelaySetting::left_time] == 95.0);
    CHECK(effect(added).values[engine::DelaySetting::freeze] == 0.0);
    CHECK(effect(added).values[engine::DelaySetting::mix] == 30.0);
}
