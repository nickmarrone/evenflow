// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/undo_history.hpp>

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
            open_ = false;
            return;
        }
        steps_.back().after = std::move(after);
        return;
    }

    steps_.resize(position_);
    if (saved_ && *saved_ > position_) {
        saved_.reset();
    }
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
    project_.restore(at(position));
    position_ = position;
    open_ = false;
    return true;
}

void UndoHistory::mark_saved() noexcept
{
    saved_ = position_;
}

} // namespace evenflow::app
