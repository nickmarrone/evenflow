// SPDX-License-Identifier: AGPL-3.0-or-later

// The cards, jacks and cables of the CV tab (TOOL-32, TOOL-33, TOOL-41).

#include "../engine/wav_writer.hpp"

#include <evenflow/app/cv_patch_model.hpp>
#include <evenflow/app/modulation_model.hpp>
#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/gate_sequencer.hpp>
#include <evenflow/engine/keyframes.hpp>
#include <evenflow/engine/modulator.hpp>
#include <evenflow/engine/segments.hpp>
#include <evenflow/engine/vca.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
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
    CHECK(last.inputs.size() == 2); // one for notes and CV both (TOOL-48)
    CHECK(last.inputs.at(input(last, "Gate")).signal == Signal::gate);
    CHECK(last.inputs.at(input(last, "Input")).signal == Signal::cv);
    CHECK(last.inputs.at(input(last, "Input")).tags
          == std::vector{view.card(hold)->tag});
    CHECK(last.outputs.front().signal == Signal::notes);
    CHECK(last.outputs.at(1).signal == Signal::gate);
    // Out to the notes of the track, and to its volume.
    const auto [from, to] = CvPatchModel::joined(last.outputs.front(), view.driven.at(0));
    CHECK(rig.patch.patch(from, to).empty());
    CHECK(rig.patch
              .patch(view.card(noise)->outputs.front().from,
                     ModulationDestination{TrackVolumeDestination{rig.id()}})
              .empty());

    view = rig.view();
    REQUIRE(view.cables.size() == 4);
    REQUIRE(view.driven.size() == 5); // with Pitch in, Gate in and Velocity in
    CHECK(view.cables[0].from == CvPatchModel::End{noise, 0});
    CHECK(view.cables[0].to.card == hold);
    CHECK(view.driven[0].name == "Notes in");
    CHECK(view.driven[0].group == "Keys");
    CHECK(view.driven[0].signal == Signal::notes);
    CHECK(view.driven[0].tags == std::vector{view.card(quantizer)->tag});
    CHECK(view.driven[4].name == "Volume");
    CHECK_FALSE(view.cables[3].to.card);
    CHECK(view.cables[3].to.jack == 0);

    // Each is one step, and a cable is taken out again.
    for (const CvPatchModel::Cable& cable : std::vector(view.cables)) {
        CHECK(rig.patch.unplug(cable.id).empty());
        CHECK_FALSE(rig.patch.unplug(cable.id).empty());
    }
    CHECK(rig.view().cables.empty());
    REQUIRE(rig.session.editor().undo());
    CHECK(rig.view().cables.size() == 1);
}

TEST_CASE("A cable from a module per voice into one that is not is marked mono",
          "[app][cv][TOOL-73][TOOL-74]")
{
    Rig rig;
    const ModulatorId slew = rig.add(Slew{});
    const ModulatorId hold = rig.add(Hold{});
    REQUIRE(rig.patch
                .patch(ModulationSource{ModuleOutput{slew}},
                       ModulationDestination{ModulatorSettingDestination{hold, Hold::signal}})
                .empty());
    CHECK(rig.view().card(slew)->can_be_per_voice);
    CHECK_FALSE(rig.view().card(slew)->per_voice);
    REQUIRE(rig.view().cables.size() == 1);
    CHECK_FALSE(rig.view().cables.front().mono);

    REQUIRE(rig.modulation.set_per_voice(rig.target, slew, true).empty());
    CHECK(rig.view().card(slew)->per_voice);
    CHECK(rig.view().cables.front().mono);
    REQUIRE(rig.modulation.set_per_voice(rig.target, hold, true).empty());
    CHECK_FALSE(rig.view().cables.front().mono);

    // Without the first's copies the second can have none, and says why.
    REQUIRE(rig.modulation.set_per_voice(rig.target, slew, false).empty());
    CHECK_FALSE(rig.view().card(hold)->per_voice);
    CHECK(rig.modulation.set_per_voice(rig.target, hold, true)
          == rig.view().card(slew)->name + " has one value for all notes, and is patched to it.");
}

TEST_CASE("What comes in from outside is there once, and cables that do not fit say why",
          "[app][cv][TOOL-32][TOOL-33][TOOL-47]")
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
    CHECK(view.card(lfo)->outputs.front().range == "\u00b15 V");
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
    REQUIRE(view.comes_in.size() == 3);
    CHECK(view.comes_in[0].name == "Notes");
    CHECK(view.comes_in[1].name == "Launches");
    CHECK(view.comes_in[2].name == "Transport");
    CHECK(view.comes_in[2].signal == Signal::gate);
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
    CHECK(names(quantizer) == std::vector<std::string>{"Root", "Equal Steps", "By Tuning"});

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

TEST_CASE("A cable from the notes of a track carries what the input takes",
          "[app][cv][TOOL-48][TOOL-33]")
{
    Rig rig;
    const ModulatorId envelope = rig.add(Envelope{});
    const ModulatorId hold = rig.add(Hold{});
    const ModulatorId quantizer = rig.add(Quantizer{});
    const CvPatchModel::View view = rig.view();
    const CvPatchModel::Output& notes = view.comes_in.front();
    REQUIRE(notes.name == "Notes");
    const auto value = [&](ModulatorId id, const std::string& name) {
        const CvPatchModel::Card& card = *view.card(id);
        const auto [from, to] = CvPatchModel::joined(notes, card.inputs.at(input(card, name)));
        CHECK(std::holds_alternative<ModulationDestination>(to));
        return std::get<NoteValueSource>(std::get<ModulationSource>(from)).value;
    };
    CHECK(value(envelope, "Gate") == NoteValue::gate);
    CHECK(value(envelope, "Gate Velocity") == NoteValue::velocity);
    CHECK(value(hold, "Input") == NoteValue::pitch);
    // To what takes notes, the notes themselves.
    const CvPatchModel::Input& takes = view.card(quantizer)->inputs.front();
    CHECK(std::holds_alternative<NotesSource>(CvPatchModel::joined(notes, takes).first));
}

TEST_CASE("A cable moves to another input as one undo step, also where it then carries notes",
          "[app][cv][TOOL-41][TOOL-48]")
{
    Rig rig;
    const ModulatorId hold = rig.add(Hold{});
    const ModulatorId quantizer = rig.add(Quantizer{});
    const ModulatorId slew = rig.add(Slew{});
    CvPatchModel::View view = rig.view();
    const auto from_quantizer = view.card(quantizer)->outputs.front();
    const auto [from, to] =
        CvPatchModel::joined(from_quantizer, view.card(hold)->inputs.front());
    REQUIRE(rig.patch.patch(from, to).empty());
    const CvPatchModel::CableId cable = rig.view().cables.back().id;
    CHECK(rig.patch.move(cable, from_quantizer, view.card(slew)->inputs.front()).empty());
    view = rig.view();
    CHECK(view.cables.back().id == cable);
    CHECK(view.cables.back().to.card == slew);
    const std::size_t count = view.cables.size();
    CHECK(rig.patch.move(cable, from_quantizer, view.driven.front()).empty());
    view = rig.view();
    CHECK(view.cables.size() == count);
    CHECK(view.cables.back().signal == Signal::notes);
    REQUIRE(rig.session.editor().undo());
    CHECK(rig.view().cables.back().to.card == slew);
}

TEST_CASE("The outputs of the Project's modules stand at the left of every track's",
          "[app][cv][TOOL-70]")
{
    Rig rig;
    const ModulationModel::Target projects{rig.session.generation(), std::nullopt};
    REQUIRE(rig.patch.add(projects, Noise{}).empty());
    const CvPatchModel::View view = rig.view();
    const auto noise = std::ranges::find_if(view.comes_in, [](const CvPatchModel::Output& jack) {
        return jack.group == "Project" && jack.name != "Transport";
    });
    REQUIRE(noise != view.comes_in.end());
    const ModulatorId slew = rig.add(Slew{});
    const CvPatchModel::View with = rig.view();
    CHECK(rig.patch.patch(noise->from, with.card(slew)->inputs.front().to).empty());
    CHECK(rig.view().comes_in.size() == view.comes_in.size());
    CHECK(rig.patch.view(projects).comes_in.size() == 1); // the transport
}

TEST_CASE("Channels and rows are added and removed at the end, each an undo step",
          "[app][cv][TOOL-41][TOOL-35][TOOL-22][TOOL-55]")
{
    Rig rig;
    const ModulatorId gates = rig.add(GateSequencer{});
    const ModulatorId keyframes = rig.add(Keyframes{});
    const ModulatorId vca = rig.add(Vca{});
    const ModulatorId noise = rig.add(Noise{});
    const auto kind = [&rig](ModulatorId id) -> const ModulatorKind& {
        return rig.session.project().modulator(id).kind;
    };
    const auto rows = [&] { return std::get<GateSequencer>(kind(gates)).rows.size(); };
    const auto channels = [&] { return std::get<Vca>(kind(vca)).channels.size(); };

    CHECK(CvPatchModel::part_name(kind(gates)) == std::string("Row"));
    CHECK(CvPatchModel::part_name(kind(keyframes)) == std::string("Channel"));
    CHECK(CvPatchModel::part_name(kind(noise)) == std::string());
    CHECK_FALSE(CvPatchModel::can_add_part(kind(noise)));
    CHECK_FALSE(CvPatchModel::can_remove_part(kind(noise)));

    const std::size_t before = rows();
    CHECK(rig.patch.add_part(gates).empty());
    CHECK(rows() == before + 1);
    CHECK(rig.session.undo());
    CHECK(rows() == before);
    while (CvPatchModel::can_add_part(kind(gates))) {
        REQUIRE(rig.patch.add_part(gates).empty());
    }
    CHECK(rows() == GateSequencer::max_rows);
    CHECK_FALSE(rig.patch.add_part(gates).empty());

    // With a channel go the cables from and to it, and undo brings all of it back.
    REQUIRE(channels() == 4);
    CvPatchModel::View view = rig.view();
    CHECK(rig.patch.patch(view.card(noise)->outputs[0].from, view.card(vca)->inputs[3].to).empty());
    CHECK(rig.view().cables.size() == 1);
    CHECK(rig.patch.remove_part(vca).empty());
    CHECK(channels() == 3);
    CHECK(rig.view().cables.empty());
    CHECK(rig.session.undo());
    CHECK(channels() == 4);
    CHECK(rig.view().cables.size() == 1);
    while (CvPatchModel::can_remove_part(kind(vca))) {
        REQUIRE(rig.patch.remove_part(vca).empty());
    }
    CHECK(channels() == 1);
    CHECK_FALSE(rig.patch.remove_part(vca).empty());
}

TEST_CASE("The segment that is picked stays one that is there", "[app][cv][TOOL-35]")
{
    Rig rig;
    const ModulatorId id = rig.add(Segments{});
    const std::size_t last =
        std::get<Segments>(rig.session.project().modulator(id).kind).segments.size() - 1;
    CHECK(rig.patch.picked(id) == 0);
    rig.patch.pick(id, last);
    CHECK(rig.patch.picked(id) == last);
    rig.patch.pick(id, last + 5);
    CHECK(rig.patch.picked(id) == last);
}

TEST_CASE("A cable between two that can do both is switched from notes to CV and back",
          "[app][cv][TOOL-48][TOOL-50]")
{
    Rig rig;
    const ModulatorId first = rig.add(Quantizer{});
    const ModulatorId second = rig.add(Quantizer{});
    const ModulatorId slew = rig.add(Slew{});
    CvPatchModel::View view = rig.view();
    const CvPatchModel::Output from = view.card(first)->outputs.front();
    const CvPatchModel::Input to = view.card(second)->inputs.front();
    CHECK(CvPatchModel::can_switch(from, to));
    CHECK_FALSE(CvPatchModel::can_switch(from, view.card(slew)->inputs.front()));

    const auto ends = CvPatchModel::joined(from, to);
    REQUIRE(rig.patch.patch(ends.first, ends.second).empty());
    REQUIRE(rig.view().cables.size() == 1);
    CHECK(rig.view().cables.front().signal == Signal::notes);
    CHECK(rig.patch.switch_to(rig.view().cables.front().id, from, to, CvPatchModel::Carries::cv)
              .empty());
    view = rig.view();
    REQUIRE(view.cables.size() == 1);
    CHECK(view.cables.front().signal == Signal::cv);
    CHECK(view.cables.front().to.card == second);
    // The pitch goes in as it is, a volt for a volt.
    CHECK(rig.session.project().amounts().front().strength == ModulationAmount::max_strength);
    CHECK(rig.patch
              .switch_to(view.cables.front().id, from, to, CvPatchModel::Carries::either)
              .empty());
    CHECK(rig.view().cables.front().signal == Signal::notes);
    CHECK(rig.session.undo());
    CHECK(rig.view().cables.front().signal == Signal::cv);
}

TEST_CASE("Every kind of module has the jacks that it should",
          "[app][cv][TOOL-8][TOOL-9][TOOL-10][TOOL-11][TOOL-12][TOOL-13][TOOL-14][TOOL-15]"
          "[TOOL-16][TOOL-17][TOOL-18][TOOL-19][TOOL-21][TOOL-23][TOOL-25][TOOL-27][TOOL-29]"
          "[TOOL-30][TOOL-31][TOOL-36][TOOL-37][TOOL-54][TOOL-56][TOOL-57][TOOL-59][TOOL-60]"
          "[TOOL-66][TOOL-67][TOOL-71]")
{
    struct Kind {
        ModulatorKind kind;
        std::string called;
        std::vector<std::string> jacks;
    };
    const std::vector<Kind> kinds{
        {Attenuverter{}, "ATT 1", {"Mix"}},
        {Vca{}, "VCA 1", {"Mix"}},
        {Rectifier{}, "REC 1", {"Input"}},
        {Logic{}, "LOG 1", {"And"}},
        {Compare{}, "CMP 1", {"A", "B", "A above B", "Not above"}},
        {DivMult{}, "DIV 1", {"Gate"}},
        {BernoulliGate{}, "BRN 1", {"Heads", "Tails"}},
        {Noise{}, "NOI 1", {""}}, // the only one, which the strip calls Out
        {Hold{}, "HLD 1", {"Input", "Gate"}},
        {Slew{}, "SLW 1", {"Input"}},
        {Quantizer{}, "QNT 1", {"Input"}},
        {Segments::usual(), "SEG 1", {"Gate", "Rise", "Fall", "EOC"}},
        {GateSequencer{}, "GSQ 1", {"Gate", "Velocity"}},
        {NotesToCv{}, "NCV 1", {"Pitch", "Gate", "Velocity"}},
        {Lfo{}, "LFO 1", {"Rise", "Fall", "EOC"}},
        {Envelope{}, "ENV 1", {"Gate", "Rise", "Fall", "EOC"}},
        {RandomModulator{}, "RND 1", {""}}};
    Rig rig;
    for (const Kind& each : kinds) {
        const ModulatorId id = rig.add(each.kind);
        const CvPatchModel::View view = rig.view();
        const CvPatchModel::Card* const card = view.card(id);
        REQUIRE(card != nullptr);
        CHECK(card->name == each.called);
        std::vector<std::string> there;
        for (const auto& input : card->inputs) {
            there.push_back(input.name);
        }
        for (const auto& output : card->outputs) {
            there.push_back(output.name);
        }
        for (const std::string& jack : each.jacks) {
            CAPTURE(each.called, jack, there);
            CHECK(std::ranges::find(there, jack) != there.end());
        }
        CHECK_FALSE(card->outputs.empty());
    }
}

TEST_CASE("The range of an output is chosen, but not that of a pitch", "[app][cv][TOOL-43]")
{
    Rig rig;
    const ModulatorId noise = rig.add(Noise{});
    const ModulatorId quantizer = rig.add(Quantizer{});
    const auto output = [&](ModulatorId id) { return rig.view().card(id)->outputs.front(); };
    CHECK(output(noise).range == "\u00b15 V");
    CHECK(output(noise).chosen == OutputRange::usual);
    CHECK_FALSE(output(quantizer).chosen);
    CHECK(rig.modulation.set_output_range(noise, 0, OutputRange::up_8).empty());
    CHECK(output(noise).range == "0\u20138 V");
    CHECK(rig.session.undo());
    CHECK(output(noise).chosen == OutputRange::usual);
    // A new curve of segments goes from 0 to 10 V, unlike the other shapes.
    CHECK(output(rig.add(Segments::usual())).range == "0\u201310 V");
    CHECK(CvPatchModel::ranges().size() == 6);
    CHECK(CvPatchModel::ranges().back().second == "\u00b110 V");
}

TEST_CASE("Notes are made of a pitch and a gate that are patched into a track",
          "[app][cv][TOOL-51][TOOL-53]")
{
    Rig rig;
    const ModulatorId slew = rig.add(Slew{});
    CvPatchModel::View view = rig.view();
    const auto driven = [&view](const std::string& name) {
        const auto found = std::ranges::find(view.driven, name, &CvPatchModel::Input::name);
        REQUIRE(found != view.driven.end());
        return *found;
    };
    const std::size_t jacks = view.driven.size();
    CHECK(driven("Gate in").signal == Signal::gate);
    const auto [from, to] =
        CvPatchModel::joined(view.card(slew)->outputs.front(), driven("Pitch in"));
    CHECK(rig.patch.patch(from, to).empty());
    // A volt for a volt, and its jack is there once.
    CHECK(rig.session.project().amounts().front().strength == ModulationAmount::max_strength);
    view = rig.view();
    CHECK(view.driven.size() == jacks);
    REQUIRE(view.cables.size() == 1);
    CHECK(view.driven.at(view.cables.front().to.jack).name == "Pitch in");
    // Hardware plays semitones, unlike a plugin.
    CHECK_FALSE(driven("Pitch in").rounds);
    rig.session.project().set_track_midi_output(rig.id(), MidiOutputTarget{.port = "Synth"});
    view = rig.view();
    CHECK(driven("Pitch in").rounds);
    CHECK(driven("Notes in").rounds);
    CHECK_FALSE(driven("Gate in").rounds);
}

TEST_CASE("Each Layer of an Instrument Stack takes notes of its own", "[app][cv][TOOL-51]")
{
    Rig rig;
    const ModulatorId quantizer = rig.add(Quantizer{});
    Project& project = rig.session.project();
    (void)project.add_device(rig.id(), StackDevice{.role = StackRole::instrument,
                                                   .layers = {{.name = "Low"}, {.name = "High"}}});
    CvPatchModel::View view = rig.view();
    const auto high = std::ranges::find_if(view.driven, [](const CvPatchModel::Input& input) {
        return input.group == "High" && input.name == "Notes in";
    });
    REQUIRE(high != view.driven.end());
    CHECK(std::ranges::count(view.driven, "Low", &CvPatchModel::Input::group) == 4);
    const auto [from, to] =
        CvPatchModel::joined(view.card(quantizer)->outputs.front(), *high);
    CHECK(rig.patch.patch(from, to).empty());
    REQUIRE(project.notes_cables().size() == 1);
    const auto* const layer = std::get_if<LayerId>(&project.notes_cables().front().to);
    REQUIRE(layer != nullptr);
    CHECK(project.layer(*layer)->name == "High");
}
