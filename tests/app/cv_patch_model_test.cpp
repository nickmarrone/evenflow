// SPDX-License-Identifier: AGPL-3.0-or-later

// The cards, jacks and cables of the CV tab (TOOL-32, TOOL-33, TOOL-41).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/cv_patch_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/modulator.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <variant>
#include <vector>

using namespace evenflow::app;
using namespace evenflow::engine;
using evenflow::test::TempFolder;
using Signal = CvPatchModel::Signal;

namespace {

struct Rig {
    Rig()
    {
        track = session.grid().add_midi_track();
        session.grid().rename_track(track, "Keys");
        target = {session.generation(), id()};
    }
    [[nodiscard]] TrackId id() { return session.project().tracks().at(track).id; }
    // Adds one, and says which it is.
    ModulatorId add(const ModulatorKind& kind)
    {
        REQUIRE(patch.add(target, kind).empty());
        return session.project().tracks().at(track).modulators.back().id;
    }
    [[nodiscard]] CvPatchModel::View view() const { return patch.view(target); }

    TempFolder scratch;
    Engine engine;
    ProjectSession session{engine, scratch.path() / "Untitled"};
    ModulationModel modulation{session, engine};
    CvPatchModel patch{session, modulation};
    std::size_t track = 0;
    ModulationModel::Target target{};
};

std::size_t input(const CvPatchModel::Card& card, const std::string& name)
{
    const auto found = std::ranges::find(card.inputs, name, &CvPatchModel::Input::name);
    REQUIRE(found != card.inputs.end());
    return static_cast<std::size_t>(found - card.inputs.begin());
}

} // namespace

TEST_CASE("Random notes are patched from module to module, and out to the track",
          "[app][cv][TOOL-32][TOOL-33]")
{
    Rig rig;
    const ModulatorId noise = rig.add(Noise{});
    const ModulatorId hold = rig.add(Hold{});
    const ModulatorId quantizer = rig.add(Quantizer{});
    CvPatchModel::View view = rig.view();
    REQUIRE(view.cards.size() == 3);
    CHECK(view.cables.empty());

    const auto plug = [&](ModulatorId from, std::size_t output, ModulatorId to,
                          const std::string& name) {
        const CvPatchModel::View now = rig.view();
        const CvPatchModel::Card& onto = *now.card(to);
        CHECK(rig.patch
                  .patch(now.card(from)->outputs.at(output).from,
                         onto.inputs.at(input(onto, name)).to)
                  .empty());
    };
    plug(noise, 0, hold, "Input");
    plug(hold, 0, quantizer, "Input");
    view = rig.view();
    const CvPatchModel::Card& last = *view.card(quantizer);
    const CvPatchModel::Input& notes = view.card(quantizer)->inputs.at(input(last, "Notes"));
    CHECK(notes.signal == Signal::notes);
    CHECK(last.inputs.at(input(last, "Gate")).signal == Signal::gate);
    CHECK(last.inputs.at(input(last, "Input")).signal == Signal::cv);
    CHECK(last.inputs.at(input(last, "Input")).tags
          == std::vector{view.card(hold)->tag});
    CHECK(last.outputs.back().signal == Signal::notes);
    CHECK(last.outputs.at(1).signal == Signal::gate);
    // Out to the notes of the track, and to its volume.
    CHECK(rig.patch.patch(last.outputs.back().from, NotesInput{rig.id()}).empty());
    CHECK(rig.patch
              .patch(view.card(noise)->outputs.front().from,
                     ModulationDestination{TrackVolumeDestination{rig.id()}})
              .empty());

    view = rig.view();
    REQUIRE(view.cables.size() == 4);
    REQUIRE(view.driven.size() == 2);
    CHECK(view.comes_in.empty());
    CHECK(view.cables[0].from == CvPatchModel::End{noise, 0});
    CHECK(view.cables[0].to.card == hold);
    CHECK(view.driven[0].name == "Keys: Volume");
    CHECK(view.driven[1].name == "Keys: Notes");
    CHECK(view.driven[1].signal == Signal::notes);
    CHECK_FALSE(view.cables[3].to.card);
    CHECK(view.cables[3].to.jack == 1);

    // Each is one step, and a cable is taken out again.
    for (const CvPatchModel::Cable& cable : std::vector(view.cables)) {
        CHECK(rig.patch.unplug(cable.id).empty());
        CHECK_FALSE(rig.patch.unplug(cable.id).empty());
    }
    CHECK(rig.view().cables.empty());
    REQUIRE(rig.session.editor().undo());
    CHECK(rig.view().cables.size() == 1);
}

TEST_CASE("What comes in from outside is there once, and cables that do not fit say why",
          "[app][cv][TOOL-32][TOOL-33]")
{
    Rig rig;
    const ModulatorId hold = rig.add(Hold{});
    const ModulatorId div_mult = rig.add(DivMult{});
    const ModulatorId lfo = rig.add(Lfo{});
    const CvPatchModel::From gate =
        ModulationSource{NoteValueSource{.track = rig.id(), .value = NoteValue::gate}};
    CvPatchModel::View view = rig.view();
    const auto& at_hold = *view.card(hold);
    const auto& at_div_mult = *view.card(div_mult);
    CHECK(at_div_mult.inputs.front().signal == Signal::gate);
    CHECK(at_div_mult.outputs.front().signal == Signal::gate);
    CHECK(at_div_mult.outputs.front().range == "0\u201310 V");
    CHECK(view.card(lfo)->outputs.front().range == "\u22125\u20135 V");
    // Of an LFO only its gate, until something is patched to more.
    CHECK(view.card(lfo)->inputs.size() == 1);

    CHECK(rig.patch.patch(gate, at_div_mult.inputs.front().to).empty());
    CHECK(rig.patch.patch(gate, at_hold.inputs.at(input(at_hold, "Input")).to).empty());
    CHECK_FALSE(rig.patch.patch(gate, at_div_mult.inputs.front().to).empty()); // is there
    CHECK_FALSE(rig.patch.patch(gate, NotesInput{rig.id()}).empty());
    CHECK_FALSE(rig.patch.patch(NotesSource{rig.id()}, at_div_mult.inputs.front().to).empty());
    CHECK(rig.patch
              .patch(at_div_mult.outputs.front().from,
                     ModulationDestination{
                         ModulatorSettingDestination{lfo, ModulatorSetting::level}})
              .empty());
    view = rig.view();
    // The transport starts the LFO and resets Div / Mult, as in every new one.
    REQUIRE(view.comes_in.size() == 2);
    CHECK(view.comes_in[0].name != view.comes_in[1].name);
    CHECK(view.comes_in[0].signal == Signal::gate);
    CHECK(view.comes_in[1].signal == Signal::gate);
    CHECK(view.cables.size() == 5);
    CHECK(view.card(lfo)->inputs.size() == 2);
    // Another target has none of it.
    CHECK(rig.patch.view({rig.session.generation(), std::nullopt}).cards.empty());
    CHECK(rig.patch.view({rig.session.generation() + 1, rig.id()}).cards.empty());
}

TEST_CASE("A strip goes into any row, or a new one below the last, as one undo step",
          "[app][cv][TOOL-41][TOOL-68]")
{
    Rig rig;
    const ModulatorId a = rig.add(Hold{});
    const ModulatorId b = rig.add(Slew{});
    const ModulatorId c = rig.add(Noise{});
    using Rows = std::vector<std::vector<ModulatorId>>;
    const auto rows = [&] { return rig.view().rows; };
    const auto move = [&](ModulatorId card, CvPatchModel::Place place) {
        CHECK(rig.patch.move_card(rig.target, card, place).empty());
    };
    CHECK(rows() == Rows{{a, b, c}});
    move(c, {.row = 0, .before = a});
    CHECK(rows() == Rows{{c, a, b}});
    move(a, {.row = 1});
    CHECK(rows() == Rows{{c, b}, {a}});
    REQUIRE(rig.session.editor().undo());
    CHECK(rows() == Rows{{c, a, b}});
    REQUIRE(rig.session.editor().redo());
    move(b, {.row = 1, .before = a});
    CHECK(rows() == Rows{{c}, {b, a}});
    // A row that nothing is left in goes, and the one below comes up.
    move(c, {.row = 1});
    CHECK(rows() == Rows{{b, a, c}});
    move(b, {.row = 7});
    CHECK(rows() == Rows{{a, c}, {b}});

    // A new one comes last, or where it is dropped.
    CHECK(rig.patch.add(rig.target, Slew{}).empty());
    CHECK(rows()[1].size() == 2);
    CHECK(rig.patch.add(rig.target, Slew{}, CvPatchModel::Place{.row = 0, .before = c}).empty());
    REQUIRE(rows()[0].size() == 3);
    CHECK(rows()[0][0] == a);
    CHECK(rows()[0][2] == c);
    REQUIRE(rig.session.editor().undo());
    CHECK(rows()[0] == std::vector{a, c});

    // Where it is already, nothing is done that could be undone.
    const std::string last = rig.session.history().undo_name();
    move(a, {.row = 0, .before = a});
    move(a, {.row = 0, .before = c});
    CHECK(rig.session.history().undo_name() == last);
    CHECK_FALSE(rig.patch.move_card(rig.target, ModulatorId{999}, {}).empty());
}

TEST_CASE("A strip has the settings that do something, each once, and what is chosen beside them",
          "[app][cv][TOOL-41]")
{
    Rig rig;
    const auto names = [&](ModulatorId id) {
        const CvPatchModel::View view = rig.view();
        std::vector<std::string> all;
        for (const CvPatchModel::Setting& setting : view.card(id)->settings) {
            all.push_back(setting.shown.name);
        }
        return all;
    };
    const auto has = [&](ModulatorId id, const std::string& name) {
        return std::ranges::count(names(id), name) == 1;
    };
    const ModulatorId div_mult = rig.add(DivMult{});
    CHECK(names(div_mult) == std::vector<std::string>{"Mode", "By", "Shift"});
    CHECK(rig.modulation.set_setting(div_mult, DivMult::does, 1.0).empty());
    CHECK(names(div_mult) == std::vector<std::string>{"Mode", "By", "Length"});

    const ModulatorId envelope = rig.add(Envelope{});
    CHECK(has(envelope, "Sustain"));
    CHECK_FALSE(has(envelope, "Delay"));
    CHECK_FALSE(has(envelope, "Gate")); // an input
    // What a cable goes to stays in sight, though it does nothing now.
    const ModulatorId noise = rig.add(Noise{});
    const ModulationDestination delay =
        ModulatorSettingDestination{envelope, EnvelopeSetting::delay};
    CHECK(rig.patch.patch(rig.view().card(noise)->outputs.front().from, delay).empty());
    CHECK(has(envelope, "Delay"));
    const CvPatchModel::View view = rig.view();
    const CvPatchModel::Input& patched = view.card(envelope)->inputs.back();
    CHECK(patched.name == "Gate Velocity");
    const auto jack = std::ranges::find(view.card(envelope)->inputs, "Delay",
                                        &CvPatchModel::Input::name);
    REQUIRE(jack != view.card(envelope)->inputs.end());
    CHECK(jack->setting == EnvelopeSetting::delay);

    // The notes of a Quantizer are its picture.
    const ModulatorId quantizer = rig.add(Quantizer{});
    CHECK(names(quantizer) == std::vector<std::string>{"Root", "Equal Steps"});

    const ModulatorId notes = rig.add(NotesToCv{});
    const CvPatchModel::View before = rig.view();
    REQUIRE(before.card(notes)->choices.size() == 1);
    CHECK(before.card(notes)->choices.front().value == 0);
    CHECK(before.card(notes)->choices.front().choose(2).empty());
    CHECK(rig.view().card(notes)->choices.front().value == 2);
    const ModulatorId steps = rig.add(StepSequencer{});
    CHECK(rig.view().card(steps)->choices.front().choose(11).empty());
    CHECK(rig.session.project().find_modulator(steps)->step_sequencer()->count == 12);
}

TEST_CASE("A strip of a mixer says which of its channels go into the mix",
          "[app][cv][TOOL-41][TOOL-8][TOOL-37]")
{
    Rig rig;
    const ModulatorId vca = rig.add(Vca{});
    const ModulatorId attenuverter = rig.add(Attenuverter{});
    CvPatchModel::View view = rig.view();
    for (const ModulatorId id : {vca, attenuverter}) {
        const CvPatchModel::Card& card = *view.card(id);
        REQUIRE(card.channels.size() == 4);
        CHECK(card.outputs.size() == 5);
        for (std::size_t n = 0; n < 4; ++n) {
            const CvPatchModel::Channel& channel = card.channels[n];
            CHECK(channel.input == n);
            CHECK(channel.output == n + 1);
            CHECK(channel.in_mix);
            REQUIRE(card.setting(channel.level) != nullptr);
            CHECK(card.setting(channel.level)->shown.name.starts_with("Level"));
            REQUIRE(card.setting(channel.way) != nullptr);
        }
    }
    CHECK(rig.patch
              .patch(view.card(vca)->outputs[2].from, view.card(attenuverter)->inputs[0].to)
              .empty());
    view = rig.view();
    CHECK(view.card(vca)->channels[0].in_mix);
    CHECK_FALSE(view.card(vca)->channels[1].in_mix);
}
