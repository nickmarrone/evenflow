// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/project_editor.hpp>

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/project.hpp>

#include <optional>

namespace evenflow::app {

ProjectEditor::ProjectEditor(engine::Project& project, engine::Engine& engine, Clock clock)
    : project_(project),
      engine_(engine),
      history_(project),
      hand_over_([this] { engine_.update(project_); },
                 clock ? std::move(clock) : Clock([] { return std::chrono::steady_clock::now(); }))
{
}

std::string ProjectEditor::commit(std::string name, const std::function<std::string()>& make,
                                  Gesture gesture, Delivery delivery)
{
    try {
        std::string refused = make();
        if (!refused.empty()) {
            return refused;
        }
        std::optional<engine::ProjectSnapshot> after = history_.unrecorded();
        if (after) {
            deliver(delivery);
            history_.add(std::move(name), gesture, std::move(*after));
        }
        return {};
    } catch (...) {
        if (history_.revert()) {
            // The engine may have been given the edit, or part of it.
            hand_over_.later();
            engine_.transport().set_tempo(project_.tempo());
        }
        throw;
    }
}

void ProjectEditor::deliver(Delivery delivery)
{
    switch (delivery.reach_) {
    case Delivery::Reach::document:
        hand_over_.soon(delivery.interval_, delivery.settle_);
        break;
    case Delivery::Reach::mixer:
        engine_.update_mixer(project_);
        break;
    case Delivery::Reach::tempo:
        engine_.transport().set_tempo(project_.tempo());
        break;
    }
}

bool ProjectEditor::undo()
{
    if (!history_.undo()) {
        return false;
    }
    restored();
    return true;
}

bool ProjectEditor::redo()
{
    if (!history_.redo()) {
        return false;
    }
    restored();
    return true;
}

bool ProjectEditor::go_to(std::size_t position)
{
    if (!history_.go_to(position)) {
        return false;
    }
    restored();
    return true;
}

void ProjectEditor::restored()
{
    // One new render graph, as for any edit: what both documents hold keeps
    // its ids, so it plays on; plugins load and unload as the graph says.
    engine_.transport().set_tempo(project_.tempo());
    hand_over_.now();
}

} // namespace evenflow::app
