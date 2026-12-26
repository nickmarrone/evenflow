// SPDX-License-Identifier: AGPL-3.0-or-later

// Every setting there is, of modules and effects: it can be set, is read back as it was set,
// and its text says what it is and can be typed again. The kinds and settings come from the
// engine's own tables, so new ones are in here without a line.

#include "../engine/wav_writer.hpp"
#include "../support/every_kind.hpp"

#include <evenflow/app/chain_model.hpp>
#include <evenflow/app/control_model.hpp>
#include <evenflow/app/cv_patch_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/effect_type.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulator.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <string>
#include <variant>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::every_kind_of_module;
using evenflow::test::TempFolder;

namespace {

using Type = EffectSetting::Type;

struct Rig {
    Rig()
    {
        track = session.grid().add_midi_track();
        target = {session.generation(), session.project().tracks().at(track).id};
    }

    TempFolder scratch;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    ModulationModel modulation{session, engine};
    CvPatchModel patch{session, modulation};
    std::size_t track = 0;
    ModulationModel::Target target{};
};

// What is shown can be typed, and is then shown again.
void check_texts(const ControlSpec& spec)
{
    const double span = spec.max - spec.min;
    for (const double value : {spec.min, spec.min + 0.23 * span, spec.default_value,
                               spec.min + 0.5 * span, spec.max}) {
        const std::string text = ControlModel(spec).display(value);
        INFO("shown as " << text);
        ControlModel typed(spec);
        CHECK(typed.set_text(text));
        CHECK(typed.display() == text);
    }
}

// The number a text begins with.
double number_in(const std::string& text) { return std::stod(text); }

} // namespace

TEST_CASE("Every setting of every kind of module can be set, and is shown as it is",
          "[app][cv][TOOL-41][MOD-19][UI-21]")
{
    Rig rig;
    for (const ModulatorKind& kind : every_kind_of_module()) {
        INFO(modulator_kind_name(kind));
        if (std::holds_alternative<ClipModulation>(kind)) {
            // That is added in a clip, where its controls are.
            CHECK_FALSE(rig.patch.add(rig.target, kind).empty());
            continue;
        }
        REQUIRE(rig.patch.add(rig.target, kind).empty());
        const ModulatorId id = rig.session.project().tracks().at(rig.track).modulators.back().id;
        for (std::size_t n = 0; n < modulator_settings(kind).size(); ++n) {
            const EffectSetting setting = modulator_settings(kind)[n];
            INFO(setting.name);
            if (n == gate_setting(kind) || n == gate_velocity_setting(kind)) {
                continue; // what is patched there
            }
            for (const double value : {setting.max, setting.min}) {
                CHECK(rig.modulation.set_setting(id, n, value).empty());
                CHECK(std::abs(modulator_setting(rig.session.project().modulator(id), n) - value)
                      < 1.0e-9);
                const CvPatchModel::View view = rig.patch.view(rig.target);
                const CvPatchModel::Card* const card = view.card(id);
                REQUIRE(card != nullptr);
                const CvPatchModel::Setting* const shown = card->setting(n);
                if (shown == nullptr || setting.type != Type::number) {
                    continue; // not on its strip as it is set, or no number
                }
                CHECK(std::abs(shown->shown.value - value) < 1.0e-9);
                if (setting.share) {
                    const std::string text =
                        ControlModel(shown->shown.control).display(shown->shown.value);
                    CHECK(text == std::to_string(std::lround(100.0 * value)) + "%");
                }
            }
            if (setting.type == Type::number || setting.type == Type::decibels) {
                check_texts(ChainModel::effect_setting_control(setting));
            }
        }
    }
}

TEST_CASE("The settings of a follower are shown in percent where they are shares",
          "[app][FOL-1][UI-21]")
{
    const ModulatorKind kind = Follower{};
    for (std::size_t n = 0; n < modulator_settings(kind).size(); ++n) {
        const EffectSetting setting = modulator_settings(kind)[n];
        INFO(setting.name);
        if (setting.type != Type::number) {
            continue;
        }
        const ControlSpec control = ModulationModel::follower_control(n);
        check_texts(control);
        if (setting.max <= 1.0 && control.unit == "%") {
            CHECK(number_in(ControlModel(control).display(control.max)) == 100.0 * setting.max);
        }
    }
}

TEST_CASE("Every setting of every effect is shown so that it can be typed again",
          "[app][FX-2][UI-21]")
{
    for (const EffectType& type : effect_types()) {
        INFO(type.name);
        for (const EffectSetting& setting : type.settings) {
            INFO(setting.name);
            if (setting.type != Type::number && setting.type != Type::decibels) {
                continue;
            }
            const ControlSpec control = ChainModel::effect_setting_control(setting);
            check_texts(control);
            // What the control has is what the setting has.
            for (const double value : {setting.initial, setting.max}) {
                CHECK(ChainModel::effect_setting_from_control(
                          setting, ChainModel::control_from_effect_setting(setting, value))
                      == value);
            }
        }
    }
}
