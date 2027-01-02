// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/controller_map_model.hpp>
#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <utility>

namespace evenflow::app {

namespace {

using engine::ControlKind;
using engine::ControlMessages;
using engine::ControllerMapping;
using engine::PadMapping;
using engine::PickUpMode;
using engine::StepCoding;
using Mode = ControllerMapModel::Mode;

constexpr const char* gone = "That mapping is gone.";

constexpr std::array step_modes{
    std::pair{StepCoding::twos_complement, Mode::steps_twos_complement},
    std::pair{StepCoding::sign_and_size, Mode::steps_sign_and_size},
    std::pair{StepCoding::around_64, Mode::steps_around_64}};
constexpr std::array pick_up_modes{std::pair{PickUpMode::wait, Mode::wait},
                                   std::pair{PickUpMode::jump, Mode::jump},
                                   std::pair{PickUpMode::scale, Mode::scale}};

// Whose message it is; none for one that no control sends, or that lets a note go.
std::optional<ControlMessages> control_in(const engine::MidiMessage& message)
{
    if (!message.is_channel_message()) {
        return std::nullopt;
    }
    ControlMessages control;
    control.channel = static_cast<std::uint8_t>(message.channel() + 1);
    if (message.is_control_change()) {
        control.number = message.data1;
    } else if (message.is_note_on() && message.data2 > 0) {
        control.kind = ControlKind::note;
        control.number = message.data1;
    } else if (message.is_pitch_bend()) {
        control.kind = ControlKind::pitch_bend;
    } else if (message.is_channel_pressure()) {
        control.kind = ControlKind::channel_pressure;
    } else if (message.is_program_change()) {
        control.kind = ControlKind::program_change;
        control.number = message.data1;
    } else {
        return std::nullopt;
    }
    return control;
}

// Whether the two hear the same messages, or some of the same.
bool same_control(const ControlMessages& a, const ControlMessages& b)
{
    const auto upper = [](const ControlMessages& each) {
        return each.kind == ControlKind::fine_control_change ? ControlKind::control_change
                                                             : each.kind;
    };
    return upper(a) == upper(b) && a.number == b.number
           && (!a.channel || !b.channel || a.channel == b.channel);
}

std::string port_text(const std::string& port, const ControlMessages& control)
{
    return port + (control.channel ? ", ch " + std::to_string(int{*control.channel}) : ", any ch");
}

bool stands_somewhere(ControlKind kind)
{
    return kind != ControlKind::note && kind != ControlKind::program_change;
}

std::string scene_name(const engine::Project& project, engine::SceneId id)
{
    const auto& scenes = project.scenes();
    const auto found = std::ranges::find(scenes, id, &engine::Scene::id);
    if (found == scenes.end()) {
        return "a Scene";
    }
    const std::string number = std::to_string(found - scenes.begin() + 1);
    return "Scene " + number + (found->name.empty() ? "" : " " + found->name);
}

const engine::Track* track_of(const engine::Project& project, engine::TrackId id)
{
    const auto found = std::ranges::find(project.tracks(), id, &engine::Track::id);
    return found != project.tracks().end() ? &*found : nullptr;
}

std::string with_more(const std::string& first, std::size_t count)
{
    return count < 2 ? first : first + " +" + std::to_string(count - 1);
}

} // namespace

std::string text_of(const ControlMessages& control)
{
    const std::string number = std::to_string(int{control.number});
    switch (control.kind) {
    case ControlKind::control_change:
        return "CC " + number;
    case ControlKind::fine_control_change:
        return "CC " + number + " fine";
    case ControlKind::note:
        return "Note " + pitch_name(control.number);
    case ControlKind::pitch_bend:
        return "Pitch bend";
    case ControlKind::channel_pressure:
        return "Pressure";
    case ControlKind::program_change:
        return "Program " + std::to_string(control.number + 1);
    }
    return {};
}

// ---- The switch -----------------------------------------------------------------------

void ControllerMapModel::start()
{
    if (on_ || session_.editor().holds_back()) {
        return;
    }
    on_ = true;
    picked_.reset();
    block_.reset();
    made_.reset();
    last_.reset();
    engine_.controllers().hear(true);
    (void)engine_.controllers().take_heard();
    modulation_.pick_with(
        [this](const engine::ModulationDestination& destination) { return pick(destination); });
}

void ControllerMapModel::end()
{
    if (!on_) {
        return;
    }
    on_ = false;
    picked_.reset();
    block_.reset();
    made_.reset();
    engine_.controllers().hear(false);
    modulation_.pick_with({});
}

// ---- What is to be moved --------------------------------------------------------------

std::string ControllerMapModel::picked(Picked what)
{
    if (!on_) {
        return "Switch Map controllers on first.";
    }
    if (session_.editor().holds_back()) {
        return {}; // it has said so
    }
    made_.reset(); // it is done with
    block_.reset();
    picked_ = std::move(what);
    return {};
}

std::string ControllerMapModel::pick(const engine::ModulationDestination& destination)
{
    if (!modulation_.control(destination)) {
        return "That is gone, or its plugin is not loaded.";
    }
    return picked(destination);
}

std::string ControllerMapModel::pick(const Slot& slot)
{
    if (track_of(session_.project(), slot.track) == nullptr) {
        return "That track is no longer in the Project.";
    }
    if (!block_) {
        return picked(slot);
    }
    if (!block_->first) {
        block_->first = slot;
    } else if (!block_->last) {
        block_->last = slot;
    }
    return {};
}

std::string ControllerMapModel::pick(engine::SceneId scene)
{
    return picked(scene);
}

std::string ControllerMapModel::pick(CommandId command)
{
    return picked(command);
}

std::string ControllerMapModel::pick(const engine::SwitchTarget& target)
{
    return session_.project().has(target) ? picked(target) : "That is no longer in the Project.";
}

void ControllerMapModel::pick_block()
{
    if (on_ && !session_.editor().holds_back()) {
        picked_.reset();
        made_.reset();
        block_ = Block{};
    }
}

std::string ControllerMapModel::follow()
{
    std::string said;
    if (!on_) {
        return said;
    }
    for (const engine::Controllers::Heard& heard : engine_.controllers().take_heard()) {
        if (std::string one = hear(heard); !one.empty()) {
            said = std::move(one);
        }
    }
    return said;
}

std::string ControllerMapModel::hear(const engine::Controllers::Heard& heard)
{
    const auto control = control_in(heard.message);
    if (!control) {
        return {};
    }
    const bool one_number = control->kind == ControlKind::channel_pressure
                            || control->kind == ControlKind::program_change;
    last_ = Moved{heard.port, *control, one_number ? heard.message.data1 : heard.message.data2};
    if (block_ && block_->last) {
        if (!block_->pad) {
            block_->pad = control;
            block_->port = heard.port;
            return {};
        }
        // The first one still, such as its pressure.
        if (same_control(*block_->pad, *control) || control->kind != block_->pad->kind) {
            return {};
        }
        return map_block(heard.port, *control);
    }
    if (picked_) {
        return map(heard, *control);
    }
    learn(heard);
    return {};
}

std::string ControllerMapModel::map(const engine::Controllers::Heard& heard,
                                    const ControlMessages& control)
{
    const Picked what = *std::exchange(picked_, std::nullopt);
    engine::Project& project = session_.project();
    if (const auto* const destination = std::get_if<engine::ModulationDestination>(&what)) {
        const auto there = modulation_.control(*destination);
        if (!there) {
            return "That is gone, or its plugin is not loaded.";
        }
        ControllerMapping mapping;
        mapping.port = heard.port;
        mapping.control = control;
        mapping.destination = *destination;
        mapping.minimum = there->range.setting_at(0.0);
        mapping.maximum = there->range.setting_at(1.0);
        if (std::ranges::any_of(project.controller_mappings(), [&](const ControllerMapping& each) {
                return each.port == mapping.port && same_control(each.control, control)
                       && each.destination == *destination;
            })) {
            return app::text_of(control) + " moves that already.";
        }
        Made made{.port = heard.port, .control = control, .gesture = Gesture::start()};
        std::string refused = session_.editor().edit(
            "Map Controller", [&] { made.id = project.add_controller_mapping(mapping); },
            made.gesture);
        if (refused.empty()) {
            made_ = std::move(made);
            learn(heard);
        }
        return refused;
    }
    if (const auto* const command = std::get_if<CommandId>(&what)) {
        if (commands_.mappings == nullptr) {
            return "Commands cannot be mapped here.";
        }
        std::string refused =
            commands_.mappings->add({.port = heard.port, .control = control, .command = *command});
        if (refused.empty() && commands_.changed) {
            commands_.changed();
        }
        return refused;
    }
    if (const auto* const target = std::get_if<engine::SwitchTarget>(&what)) {
        const engine::SwitchMapping mapping{
            .port = heard.port, .control = control, .target = *target};
        if (!project.has(*target)) {
            return "That is no longer in the Project.";
        }
        if (const auto refused = refusal(mapping)) {
            return "It cannot be mapped: " + *refused + ".";
        }
        return session_.editor().edit("Map Switch", [&] { project.add_switch_mapping(mapping); });
    }
    PadMapping pads;
    pads.port = heard.port;
    pads.control = control;
    pads.last = control.number;
    if (const auto* const slot = std::get_if<Slot>(&what)) {
        pads.track = slot->track;
        pads.scene = slot->scene;
    } else {
        pads.scene = std::get<engine::SceneId>(what);
    }
    if (const auto refused = refusal(pads)) {
        return "It cannot be mapped: " + *refused + ".";
    }
    return session_.editor().edit("Map Pad", [&] { project.add_pad_mapping(pads); });
}

std::string ControllerMapModel::map_block(const std::string& port, const ControlMessages& last)
{
    const Block block = *std::exchange(block_, std::nullopt);
    engine::Project& project = session_.project();
    if (port != block.port || last.channel != block.pad->channel) {
        return "The first and the last pad are not of one block.";
    }
    const auto track_place = [&project](engine::TrackId id) {
        return std::ranges::find(project.tracks(), id, &engine::Track::id)
               - project.tracks().begin();
    };
    const auto scene_place = [&project](engine::SceneId id) {
        return std::ranges::find(project.scenes(), id, &engine::Scene::id)
               - project.scenes().begin();
    };
    const auto tracks = std::ssize(project.tracks());
    const auto scenes = std::ssize(project.scenes());
    const auto left = track_place(block.first->track);
    const auto right = track_place(block.last->track);
    const auto top = scene_place(block.first->scene);
    const auto bottom = scene_place(block.last->scene);
    if (left == tracks || right == tracks || top == scenes || bottom == scenes) {
        return "Those Slots are no longer in the Project.";
    }
    if (right < left || bottom < top) {
        return "Click the first Slot at the top left and the last one at the bottom right.";
    }
    PadMapping pads;
    pads.port = port;
    pads.control = *block.pad;
    pads.last = last.number;
    pads.track = block.first->track;
    pads.scene = block.first->scene;
    pads.across = static_cast<int>(std::min<std::ptrdiff_t>(right - left + 1, 1000));
    pads.down = static_cast<int>(std::min<std::ptrdiff_t>(bottom - top + 1, 1000));
    if (const auto refused = refusal(pads)) {
        return "They cannot be mapped: " + *refused + ".";
    }
    return session_.editor().edit("Map Pads", [&] { project.add_pad_mapping(pads); });
}

void ControllerMapModel::learn(const engine::Controllers::Heard& heard)
{
    if (!made_ || heard.port != made_->port || !heard.message.is_control_change()
        || made_->control.kind != ControlKind::control_change
        || heard.message.channel() + 1 != made_->control.channel) {
        return;
    }
    const ControllerMapping* const mapping = find(made_->id);
    if (mapping == nullptr) { // removed, or undone
        made_.reset();
        return;
    }
    if (made_->control.number < 32 && heard.message.data1 == made_->control.number + 32) {
        // The lower half of 14 bits.
        (void)change(
            made_->id, "Map Controller",
            [](ControllerMapping& each) {
                each.control.kind = ControlKind::fine_control_change;
                return std::string();
            },
            made_->gesture);
        made_.reset();
        return;
    }
    if (heard.message.data1 != made_->control.number) {
        return;
    }
    const std::uint8_t value = heard.message.data2;
    made_->repeats = made_->repeats || made_->last == value;
    made_->last = value;
    made_->finder.hear(value);
    const auto coding = made_->finder.found();
    if (!coding || !made_->repeats || mapping->steps == coding) {
        return;
    }
    (void)change(
        made_->id, "Map Controller",
        [&](ControllerMapping& each) {
            each.steps = coding;
            return std::string();
        },
        made_->gesture);
}

std::string ControllerMapModel::slot_name(const Slot& slot) const
{
    const engine::Track* const track = track_of(session_.project(), slot.track);
    return (track != nullptr ? track->name : std::string("a track")) + ", "
           + scene_name(session_.project(), slot.scene);
}

std::string ControllerMapModel::name_of(const Picked& what) const
{
    if (const auto* const destination = std::get_if<engine::ModulationDestination>(&what)) {
        return modulation_.destination_name(*destination);
    }
    if (const auto* const slot = std::get_if<Slot>(&what)) {
        return slot_name(*slot);
    }
    if (const auto* const scene = std::get_if<engine::SceneId>(&what)) {
        return scene_name(session_.project(), *scene);
    }
    if (const auto* const target = std::get_if<engine::SwitchTarget>(&what)) {
        return switches_.name_of(*target);
    }
    const CommandId command = std::get<CommandId>(what);
    return commands_.name ? commands_.name(command)
                          : std::string(find_command_of(command)->word);
}

std::string ControllerMapModel::prompt() const
{
    if (block_) {
        return !block_->first  ? "Click the first Slot of the block, at the top left."
               : !block_->last ? "Click its last Slot, at the bottom right."
               : !block_->pad  ? "Press the pad for the first Slot."
                               : "Press the pad for the last Slot.";
    }
    if (picked_) {
        return "Move the control for " + name_of(*picked_) + ".";
    }
    return "Click what is to move, then move the control.";
}

std::string ControllerMapModel::last_moved() const
{
    return last_ ? port_text(last_->port, last_->control) + ", " + app::text_of(last_->control) + ": "
                       + std::to_string(last_->value)
                 : std::string();
}

std::string ControllerMapModel::moves_already() const
{
    if (!last_) {
        return {};
    }
    std::vector<std::string> names;
    for (const ControllerMapping& each : session_.project().controller_mappings()) {
        if (each.port == last_->port && same_control(each.control, last_->control)) {
            names.push_back(modulation_.destination_name(each.destination));
        }
    }
    for (const PadMapping& each : session_.project().pad_mappings()) {
        const std::size_t count =
            static_cast<std::size_t>(each.across) * static_cast<std::size_t>(each.down);
        for (std::size_t pad = 0; each.port == last_->port && pad < count; ++pad) {
            if (same_control(each.control_of(pad), last_->control)) {
                names.push_back(pads_text(each));
                break;
            }
        }
    }
    for (const engine::SwitchMapping& each : session_.project().switch_mappings()) {
        if (each.port == last_->port && same_control(each.control, last_->control)) {
            names.push_back(switches_.name_of(each.target));
        }
    }
    if (commands_.mappings != nullptr) {
        for (const CommandMappings::Entry& each : commands_.mappings->entries()) {
            if (each.mapping.port == last_->port
                && same_control(each.mapping.control, last_->control)) {
                names.push_back(name_of(each.mapping.command));
            }
        }
    }
    if (names.empty()) {
        return {};
    }
    return "It moves " + with_more(names.front(), names.size()) + ". Another click adds to it.";
}

// ---- The list -------------------------------------------------------------------------

std::string ControllerMapModel::text_of(Mode mode)
{
    switch (mode) {
    case Mode::wait:
        return "Wait";
    case Mode::jump:
        return "Jump";
    case Mode::scale:
        return "Scale";
    case Mode::steps_twos_complement:
        return "Steps 1 / 127";
    case Mode::steps_sign_and_size:
        return "Steps 1 / 65";
    case Mode::steps_around_64:
        return "Steps 65 / 63";
    case Mode::press:
        return "Press";
    case Mode::follow:
        return "While down";
    case Mode::fixed_scenes:
        return "These Scenes";
    case Mode::follow_selected:
        return "From selected";
    }
    return {};
}

std::vector<std::pair<CommandId, std::string>> ControllerMapModel::commands() const
{
    std::vector<std::pair<CommandId, std::string>> all;
    for (const Command& each : all_commands()) {
        all.emplace_back(each.id, name_of(each.id));
    }
    std::ranges::sort(all, {}, &std::pair<CommandId, std::string>::second);
    return all;
}

const ControllerMapping* ControllerMapModel::find(engine::ControllerMappingId id) const
{
    const auto& all = session_.project().controller_mappings();
    const auto found = std::ranges::find(all, id, &ControllerMapping::id);
    return found != all.end() ? &*found : nullptr;
}

bool ControllerMapModel::is_there(const std::string& port) const
{
    return std::ranges::any_of(
        engine_.connections().midi_inputs,
        [&port](const engine::MidiInputPort& each) { return each.name == port; });
}

std::string ControllerMapModel::pads_text(const PadMapping& pads) const
{
    const engine::Project& project = session_.project();
    const std::string scene =
        pads.scene ? scene_name(project, *pads.scene) : std::string("the selected Scene");
    const std::string rows = pads.down > 1 ? ", " + std::to_string(pads.down) + " Scenes" : "";
    if (!pads.track) {
        return pads.down > 1 ? std::to_string(pads.down) + " Scenes from " + scene : scene;
    }
    const auto first = std::ranges::find(project.tracks(), *pads.track, &engine::Track::id);
    if (first == project.tracks().end()) {
        return "Slots";
    }
    const auto last = std::min<std::ptrdiff_t>(pads.across, project.tracks().end() - first) - 1;
    return "Slots: " + first->name + (last > 0 ? " to " + first[last].name : "") + ", " + scene
           + rows;
}

std::string ControllerMapModel::waiting_text(const ControllerMapping& mapping) const
{
    for (const engine::WaitingControl& each : engine_.controllers().waiting()) {
        if (each.mapping != mapping.id) {
            continue;
        }
        const auto there = modulation_.control(mapping.destination);
        if (!there) {
            return {};
        }
        const bool value_is_above =
            there->value > modulation_.control_value(mapping.destination, each.at);
        const bool upside_down = modulation_.control_value(mapping.destination, mapping.minimum)
                                 > modulation_.control_value(mapping.destination, mapping.maximum);
        return value_is_above != upside_down ? "Waits, turn it up" : "Waits, turn it down";
    }
    return {};
}

std::vector<ControllerMapModel::Row> ControllerMapModel::rows() const
{
    std::vector<Row> all;
    const auto row = [this](Id id, const std::string& port, const ControlMessages& control) {
        Row made;
        made.id = id;
        made.control = app::text_of(control);
        made.port = port_text(port, control);
        made.missing = !is_there(port);
        if (made.missing) {
            made.now = "Its port is missing";
        }
        return made;
    };
    for (const ControllerMapping& each : session_.project().controller_mappings()) {
        Row made = row(each.id, each.port, each.control);
        made.moves = modulation_.destination_name(each.destination);
        made.passes_on = each.passes_on;
        if (const auto there = modulation_.control(each.destination)) {
            const ControlModel shown(there->control);
            made.from = shown.display(modulation_.control_value(each.destination, each.minimum));
            made.to = shown.display(modulation_.control_value(each.destination, each.maximum));
        }
        if (!stands_somewhere(each.control.kind)) {
            made.mode = Mode::press;
        } else if (each.steps) {
            made.mode = std::ranges::find(step_modes, *each.steps,
                                          &std::pair<StepCoding, Mode>::first)
                            ->second;
            made.step = 100.0 * each.step;
        } else {
            made.mode = std::ranges::find(pick_up_modes, each.pick_up,
                                          &std::pair<PickUpMode, Mode>::first)
                            ->second;
        }
        if (stands_somewhere(each.control.kind)) {
            made.modes = {Mode::wait, Mode::jump, Mode::scale};
        }
        if (each.control.kind == ControlKind::control_change) {
            for (const auto& [coding, mode] : step_modes) {
                made.modes.push_back(mode);
            }
        }
        if (!made.missing) {
            made.now = waiting_text(each);
        }
        all.push_back(std::move(made));
    }
    for (const PadMapping& each : session_.project().pad_mappings()) {
        Row made = row(each.id, each.port, each.control);
        if (each.last != each.control.number) {
            made.control += " to "
                            + (each.control.kind == ControlKind::note
                                   ? pitch_name(each.last)
                                   : std::to_string(int{each.last}));
        }
        made.moves = pads_text(each);
        made.passes_on = each.passes_on;
        made.mode = each.scene ? Mode::fixed_scenes : Mode::follow_selected;
        made.modes = {Mode::fixed_scenes, Mode::follow_selected};
        all.push_back(std::move(made));
    }
    for (const engine::SwitchMapping& each : session_.project().switch_mappings()) {
        Row made = row(each.id, each.port, each.control);
        made.moves = switches_.name_of(each.target);
        made.passes_on = each.passes_on;
        made.mode = each.follows ? Mode::follow : Mode::press;
        made.modes = {Mode::press};
        if (each.target.kind != engine::SwitchTarget::Kind::stop) {
            made.modes.push_back(Mode::follow);
        }
        all.push_back(std::move(made));
    }
    if (commands_.mappings != nullptr) {
        for (const CommandMappings::Entry& each : commands_.mappings->entries()) {
            Row made = row(each.id, each.mapping.port, each.mapping.control);
            made.moves = name_of(each.mapping.command);
            made.mode = each.mapping.follows ? Mode::follow : Mode::press;
            made.modes = {Mode::press};
            CommandMapping other = each.mapping;
            other.follows = true;
            if (!refusal(other)) {
                made.modes.push_back(Mode::follow);
            }
            made.computer = true;
            all.push_back(std::move(made));
        }
    }
    return all;
}

std::string ControllerMapModel::change(engine::ControllerMappingId id, const char* name,
                                       const std::function<std::string(ControllerMapping&)>& how,
                                       Gesture gesture)
{
    const ControllerMapping* const found = find(id);
    if (found == nullptr) {
        return gone;
    }
    ControllerMapping changed = *found;
    if (std::string refused = how(changed); !refused.empty()) {
        return refused;
    }
    if (changed == *found) {
        return {};
    }
    return session_.editor().edit(
        name, [&] { session_.project().set_controller_mapping(changed); }, gesture);
}

std::string ControllerMapModel::set_end(const Id& id, const std::string& typed, bool low)
{
    const auto* const mapping = std::get_if<engine::ControllerMappingId>(&id);
    if (mapping == nullptr) {
        return "It has no range.";
    }
    return change(*mapping, "Change Controller Range", [&](ControllerMapping& each) -> std::string {
        const auto there = modulation_.control(each.destination);
        if (!there) {
            return "Its plugin is not loaded.";
        }
        ControlModel value(there->control);
        if (!value.set_text(typed)) {
            return "That is not a value.";
        }
        (low ? each.minimum : each.maximum) =
            modulation_.own_value(each.destination, value.value());
        return {};
    });
}

std::string ControllerMapModel::set_step(const Id& id, const std::string& typed)
{
    const auto* const mapping = std::get_if<engine::ControllerMappingId>(&id);
    ControlModel share({.min = 0.1, .max = 100.0, .default_value = 1.0, .unit = "%", .decimals = 1});
    if (mapping == nullptr || !share.set_text(typed)) {
        return "A step is from 0.1 to 100 % of the way.";
    }
    return change(*mapping, "Change Controller Step", [&share](ControllerMapping& each) {
        each.step = share.value() / 100.0;
        return std::string();
    });
}

std::string ControllerMapModel::set_passes_on(const Id& id, bool passes_on)
{
    engine::Project& project = session_.project();
    const char* const name = passes_on ? "Pass Mapped Notes On" : "Keep Mapped Notes Back";
    const auto set = [&](const auto& all, auto which, auto put) -> std::string {
        using Each = std::remove_cvref_t<decltype(all.front())>;
        const auto found = std::ranges::find(all, which, &Each::id);
        if (found == all.end()) {
            return gone;
        }
        Each changed = *found;
        changed.passes_on = passes_on;
        return changed == *found ? std::string()
                                 : session_.editor().edit(name, [&] { (project.*put)(changed); });
    };
    if (const auto* const knob = std::get_if<engine::ControllerMappingId>(&id)) {
        return set(project.controller_mappings(), *knob, &engine::Project::set_controller_mapping);
    }
    if (const auto* const pads = std::get_if<engine::PadMappingId>(&id)) {
        return set(project.pad_mappings(), *pads, &engine::Project::set_pad_mapping);
    }
    if (const auto* const button = std::get_if<engine::SwitchMappingId>(&id)) {
        return set(project.switch_mappings(), *button, &engine::Project::set_switch_mapping);
    }
    return "What moves a command is never passed on.";
}

std::string ControllerMapModel::set_mode(const Id& id, Mode mode)
{
    if (const auto* const button = std::get_if<engine::SwitchMappingId>(&id)) {
        engine::Project& project = session_.project();
        const auto found =
            std::ranges::find(project.switch_mappings(), *button, &engine::SwitchMapping::id);
        if (found == project.switch_mappings().end()) {
            return gone;
        }
        engine::SwitchMapping changed = *found;
        changed.follows = mode == Mode::follow;
        return changed == *found
                   ? std::string()
                   : session_.editor().edit("Change Controller Mode",
                                            [&] { project.set_switch_mapping(changed); });
    }
    if (const auto* const mapping = std::get_if<engine::ControllerMappingId>(&id)) {
        return change(*mapping, "Change Controller Mode", [mode](ControllerMapping& each) {
            for (const auto& [coding, one] : step_modes) {
                if (one == mode) {
                    each.steps = coding;
                }
            }
            for (const auto& [pick_up, one] : pick_up_modes) {
                if (one == mode) {
                    each.steps.reset();
                    each.pick_up = pick_up;
                }
            }
            return std::string();
        });
    }
    if (const auto* const pads = std::get_if<engine::PadMappingId>(&id)) {
        engine::Project& project = session_.project();
        const auto found = std::ranges::find(project.pad_mappings(), *pads, &PadMapping::id);
        if (found == project.pad_mappings().end()) {
            return gone;
        }
        PadMapping changed = *found;
        if (mode == Mode::follow_selected) {
            changed.scene.reset();
        } else if (!changed.scene) { // from where it is now
            const bool there = std::ranges::any_of(
                project.scenes(), [this](const engine::Scene& each) {
                    return each.id == engine_.controllers().selected_scene();
                });
            changed.scene = there ? engine_.controllers().selected_scene() : project.scenes().front().id;
        }
        if (changed == *found) {
            return {};
        }
        return session_.editor().edit("Change Pads", [&] { project.set_pad_mapping(changed); });
    }
    if (session_.editor().holds_back()) {
        return {};
    }
    const std::uint32_t entry = std::get<std::uint32_t>(id);
    const auto& entries = commands_.mappings->entries();
    const auto found = std::ranges::find(entries, entry, &CommandMappings::Entry::id);
    if (found == entries.end()) {
        return gone;
    }
    CommandMapping changed = found->mapping;
    changed.follows = mode == Mode::follow;
    std::string refused = commands_.mappings->set(entry, changed);
    if (refused.empty() && commands_.changed) {
        commands_.changed();
    }
    return refused;
}

std::string ControllerMapModel::remove(const Id& id)
{
    engine::Project& project = session_.project();
    if (const auto* const mapping = std::get_if<engine::ControllerMappingId>(&id)) {
        return find(*mapping) == nullptr
                   ? gone
                   : session_.editor().edit("Remove Controller Mapping", [&] {
                         project.remove_controller_mapping(*mapping);
                     });
    }
    if (const auto* const pads = std::get_if<engine::PadMappingId>(&id)) {
        return std::ranges::find(project.pad_mappings(), *pads, &PadMapping::id)
                       == project.pad_mappings().end()
                   ? gone
                   : session_.editor().edit("Remove Pads",
                                            [&] { project.remove_pad_mapping(*pads); });
    }
    if (const auto* const button = std::get_if<engine::SwitchMappingId>(&id)) {
        return std::ranges::find(project.switch_mappings(), *button, &engine::SwitchMapping::id)
                       == project.switch_mappings().end()
                   ? gone
                   : session_.editor().edit("Remove Controller Mapping",
                                            [&] { project.remove_switch_mapping(*button); });
    }
    if (session_.editor().holds_back()) {
        return {};
    }
    commands_.mappings->remove(std::get<std::uint32_t>(id));
    if (commands_.changed) {
        commands_.changed();
    }
    return {};
}

// ---- What the window shows on its controls --------------------------------------------

std::string ControllerMapModel::mark_of(const engine::ModulationDestination& destination) const
{
    std::string first;
    std::size_t count = 0;
    for (const ControllerMapping& each : session_.project().controller_mappings()) {
        if (each.destination == destination && count++ == 0) {
            first = app::text_of(each.control);
        }
    }
    return with_more(first, count);
}

std::optional<int> ControllerMapModel::pad_of(const Slot& slot) const
{
    const engine::Project& project = session_.project();
    const auto place = [](const auto& all, auto id) {
        using Each = std::remove_cvref_t<decltype(all.front())>;
        return std::ranges::find(all, id, &Each::id) - all.begin();
    };
    for (const PadMapping& each : project.pad_mappings()) {
        if (!each.track) {
            continue;
        }
        const auto column =
            place(project.tracks(), slot.track) - place(project.tracks(), *each.track);
        const auto from = place(project.scenes(), each.scene.value_or(engine_.controllers().selected_scene()));
        const auto row = place(project.scenes(), slot.scene)
                         - (from == std::ssize(project.scenes()) ? 0 : from);
        if (column >= 0 && column < each.across && row >= 0 && row < each.down) {
            return static_cast<int>(row * each.across + column) + 1;
        }
    }
    return std::nullopt;
}

std::string ControllerMapModel::mark_of(engine::SceneId scene) const
{
    const auto& scenes = session_.project().scenes();
    const auto at = std::ranges::find(scenes, scene, &engine::Scene::id);
    for (const PadMapping& each : session_.project().pad_mappings()) {
        if (each.track) {
            continue;
        }
        auto from = std::ranges::find(scenes, each.scene.value_or(engine_.controllers().selected_scene()),
                                      &engine::Scene::id);
        if (from == scenes.end()) {
            from = scenes.begin();
        }
        if (at >= from && at - from < each.down) {
            return app::text_of(each.control_of(static_cast<std::size_t>(at - from)));
        }
    }
    return {};
}

std::string ControllerMapModel::mark_of(CommandId command) const
{
    std::string first;
    std::size_t count = 0;
    if (commands_.mappings != nullptr) {
        for (const CommandMappings::Entry& each : commands_.mappings->entries()) {
            if (each.mapping.command == command && count++ == 0) {
                first = app::text_of(each.mapping.control);
            }
        }
    }
    return with_more(first, count);
}

std::optional<double>
ControllerMapModel::waits_at(const engine::ModulationDestination& destination) const
{
    for (const engine::WaitingControl& each : engine_.controllers().waiting()) {
        if (each.destination == destination) {
            return modulation_.control_value(destination, each.at);
        }
    }
    return std::nullopt;
}

} // namespace evenflow::app
