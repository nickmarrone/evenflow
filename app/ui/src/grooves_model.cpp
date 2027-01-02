// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grooves_model.hpp>

#include <evenflow/app/project_session.hpp>
#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/groove_file.hpp>
#include <evenflow/engine/project.hpp>

#include <algorithm>
#include <filesystem>

namespace evenflow::app {

// But for the id, which is the Project's.
bool GroovesModel::Choice::is(const engine::Groove& its) const
{
    return groove.name == its.name && groove.step == its.step && groove.steps == its.steps;
}

std::string GroovesModel::Choice::label() const
{
    return from == From::project ? groove.name + " (this Project)" : groove.name;
}

GroovesModel::GroovesModel(ProjectSession& session, engine::Engine& engine)
    : session_(session), engine_(engine)
{
}

std::vector<GroovesModel::Choice> GroovesModel::choices() const
{
    std::vector<Choice> all;
    const auto add = [&all](const std::vector<engine::Groove>& more, From from) {
        for (const engine::Groove& each : more) {
            if (std::ranges::none_of(all, [&](const Choice& there) { return there.is(each); })) {
                all.push_back({.groove = each, .from = from});
            }
        }
    };
    add(engine::factory_grooves(), From::evenflow);
    if (!folder_.empty()) {
        add(engine::grooves_in(folder_), From::user);
    }
    add(session_.project().grooves(), From::project);
    return all;
}

const engine::Groove* GroovesModel::in_project(const Choice& choice) const
{
    const std::vector<engine::Groove>& all = session_.project().grooves();
    const auto found =
        std::ranges::find_if(all, [&](const engine::Groove& each) { return choice.is(each); });
    return found != all.end() ? &*found : nullptr;
}

std::string GroovesModel::take(engine::ClipId clip, engine::Tick step,
                               const std::string& grid)
{
    if (folder_.empty()) {
        return "There is no folder for grooves.";
    }
    const engine::Project& project = session_.project();
    const auto place = project.find_clip(clip);
    if (!place) {
        return "That clip is no longer in the Project.";
    }
    // As the name of a file, on any system.
    std::string name;
    for (const char each : place->basics().name + " " + grid) {
        name += std::string_view("/\\:*?\"<>|").find(each) != std::string_view::npos ? '-' : each;
    }
    const std::vector<Choice> there = choices();
    std::string free = name;
    for (int n = 2; std::ranges::any_of(
             there, [&](const Choice& each) { return each.groove.name == free; });
         ++n) {
        free = name + " (" + std::to_string(n) + ")";
    }
    try {
        engine::write_groove_file(folder_, project.groove_from_clip(clip, step, free));
        folder_changed();
    } catch (const std::invalid_argument&) {
        return std::string("The clip has no ") + (place->midi != nullptr ? "notes" : "transients")
               + " to take a groove from, or its bars are not whole steps of that grid.";
    } catch (const std::exception& failed) {
        return std::string("The groove could not be saved: ") + failed.what();
    }
    return "Saved as the groove \"" + free + "\".";
}

std::string GroovesModel::question(const Choice& choice) const
{
    const engine::Groove* const its = in_project(choice);
    const std::size_t clips = its != nullptr ? session_.project().clips_with_groove(its->id) : 0;
    std::string text;
    if (clips > 0) {
        text = clips == 1 ? "One clip of this Project plays with it, and then plays without."
                          : std::to_string(clips)
                                + " clips of this Project play with it, and then play without.";
    }
    if (choice.from == From::user) {
        text += text.empty() ? "" : " ";
        text += "An undo does not bring its file back.";
    }
    return text;
}

std::string GroovesModel::remove(const Choice& choice)
{
    if (!can_remove(choice)) {
        return "The grooves of Evenflow stay.";
    }
    try {
        return session_.editor().edit("Remove Groove", [&] {
            if (const engine::Groove* const its = in_project(choice)) {
                session_.project().remove_groove(its->id);
            }
            if (choice.from == From::user) {
                engine::remove_groove_file(folder_, choice.groove.name);
                folder_changed();
            }
        });
    } catch (const std::filesystem::filesystem_error& failed) {
        return std::string("The groove could not be removed: ") + failed.what();
    }
}

double GroovesModel::amount() const { return session_.project().groove_amount(); }

void GroovesModel::set_amount(double amount, Gesture gesture)
{
    if (take_over(session_.project(), engine_, engine::GrooveAmountDestination{}, amount)) {
        return;
    }
    session_.editor().edit(
        played("Change Groove Amount"), [&] { session_.project().set_groove_amount(amount); },
        gesture);
}

ControlModulation GroovesModel::amount_modulation() const
{
    return control_modulation(session_.project(), engine_, engine::GrooveAmountDestination{});
}

double GroovesModel::heard_amount() const
{
    const ControlModulation moved = amount_modulation();
    return moved.any() && moved.now ? *moved.now : moved.shown(amount());
}

} // namespace evenflow::app
