// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/undo_history.hpp>

#include <algorithm>
#include <ranges>
#include <stdexcept>
#include <utility>

namespace evenflow::app {

Gesture Gesture::start() noexcept
{
    // UI thread only, like everything that records.
    static std::uint64_t last = 0;
    return Gesture(++last);
}

UndoHistory::UndoHistory(engine::Project& project)
    : project_(project), start_(project.snapshot())
{
}

const engine::ProjectSnapshot& UndoHistory::at(std::size_t position) const
{
    return position == 0 ? start_ : steps_.at(position - 1).after;
}

std::optional<engine::ProjectSnapshot> UndoHistory::unrecorded() const
{
    const engine::ProjectSnapshot& current = at(position_);
    engine::ProjectSnapshot now = project_.snapshot(&current);
    if (now == current) {
        return std::nullopt;
    }
    return now;
}

void UndoHistory::record(std::string name, Gesture gesture)
{
    if (auto after = unrecorded()) {
        add(std::move(name), gesture, std::move(*after));
    }
}

void UndoHistory::add(std::string name, Gesture gesture, engine::ProjectSnapshot after)
{
    const bool joins = gesture && open_ && position_ == steps_.size() && !steps_.empty()
                       && steps_.back().gesture == gesture;
    if (joins) {
        // The step is made again from the document before it, so the gesture's
        // intermediate values are not kept.
        if (saved_ == position_) {
            saved_.reset(); // that step is no longer what was saved
        }
        if (after == at(position_ - 1)) {
            // Dragged back to where it started: no step at all.
            steps_.pop_back();
            --position_;
            plugins_saved_ = std::min(plugins_saved_, position_);
            open_ = false;
            return;
        }
        steps_.back().after = std::move(after);
        return;
    }

    discard_undone();
    steps_.push_back(Step{.name = std::move(name), .gesture = gesture, .after = std::move(after)});
    position_ = steps_.size();
    open_ = static_cast<bool>(gesture);
}

bool UndoHistory::revert()
{
    if (!unrecorded()) {
        return false;
    }
    project_.restore(at(position_));
    return true;
}

const std::string& UndoHistory::name(std::size_t step) const
{
    return steps_.at(step).name;
}

std::string UndoHistory::undo_name() const
{
    return can_undo() ? steps_[position_ - 1].name : std::string();
}

std::string UndoHistory::redo_name() const
{
    return can_redo() ? steps_[position_].name : std::string();
}

bool UndoHistory::undo()
{
    record("Edit");
    return position_ > 0 && go_to(position_ - 1);
}

bool UndoHistory::redo()
{
    record("Edit");
    return go_to(position_ + 1);
}

bool UndoHistory::go_to(std::size_t position)
{
    if (position > steps_.size() || position == position_) {
        return false;
    }
    to_restore_ = plugins_between(position_, position);
    if (!to_restore_.empty()) {
        ++plugin_revision_;
    }
    project_.restore(at(position));
    position_ = position;
    open_ = false;
    return true;
}

void UndoHistory::mark_saved() noexcept
{
    saved_ = position_;
    plugins_saved_ = position_;
    plugins_saved_gone_ = false;
}

void UndoHistory::discard_undone()
{
    if (saved_ && *saved_ > position_) {
        saved_.reset();
    }
    if (plugins_saved_ > position_) {
        plugins_saved_gone_ =
            plugins_saved_gone_ || !plugins_between(plugins_saved_, position_).empty();
        plugins_saved_ = position_;
    }
    steps_.resize(position_);
}

void UndoHistory::record_plugin(std::string name, const PluginChange& change, Gesture gesture,
                                const std::string& several)
{
    // An edit of the document that is not recorded yet is a step before it.
    record("Edit");
    if (change.changes_nothing()) {
        return;
    }
    ++plugin_revision_;
    // What is saved stays a step.
    const bool joins = gesture && open_ && position_ == steps_.size() && !steps_.empty()
                       && steps_.back().gesture == gesture && saved_ != position_;
    if (!joins) {
        discard_undone();
        steps_.push_back(Step{.name = std::move(name), .gesture = gesture, .after = at(position_),
                              .plugins = {change}});
        position_ = steps_.size();
        open_ = static_cast<bool>(gesture);
        return;
    }
    Step& step = steps_.back();
    const auto found = std::ranges::find_if(
        step.plugins, [&](const PluginChange& each) { return each.same_thing(change); });
    if (found == step.plugins.end()) {
        step.plugins.push_back(change);
        if (!several.empty()) {
            step.name = several;
        }
        return;
    }
    found->after = change.after;
    found->state_after = change.state_after;
    if (std::ranges::all_of(step.plugins, &PluginChange::changes_nothing)
        && step.after == at(position_ - 1)) {
        // Dragged back to where it started: no step at all.
        steps_.pop_back();
        --position_;
        plugins_saved_ = std::min(plugins_saved_, position_);
        open_ = false;
    }
}

std::vector<PluginChange> UndoHistory::plugins_between(std::size_t from, std::size_t to) const
{
    std::vector<PluginChange> changes;
    const auto add = [&changes](const PluginChange& change) {
        if (!change.parameter) {
            // The parameters are part of the state that takes their place.
            std::erase_if(changes, [&](const PluginChange& each) {
                return each.parameter && each.device == change.device && each.in_b == change.in_b;
            });
        }
        const auto found = std::ranges::find_if(
            changes, [&](const PluginChange& each) { return each.same_thing(change); });
        if (found == changes.end()) {
            changes.push_back(change);
        } else {
            found->after = change.after;
            found->state_after = change.state_after;
        }
    };
    for (std::size_t n = from; n < to; ++n) {
        std::ranges::for_each(steps_[n].plugins, add);
    }
    for (std::size_t n = from; n > to; --n) {
        for (PluginChange change : steps_[n - 1].plugins | std::views::reverse) {
            std::swap(change.before, change.after);
            std::swap(change.state_before, change.state_after);
            add(change);
        }
    }
    std::erase_if(changes, [](const PluginChange& each) { return each.changes_nothing(); });
    return changes;
}

bool UndoHistory::plugins_unsaved() const
{
    return plugins_saved_gone_ || !plugins_between(plugins_saved_, position_).empty();
}

} // namespace evenflow::app
