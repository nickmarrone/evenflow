// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/history_model.hpp>

#include <evenflow/app/undo_history.hpp>

#include <exception>
#include <optional>
#include <utility>

namespace evenflow::app {

bool HistoryModel::refresh()
{
    const UndoHistory& history = session_.history();
    // The history counts a new Project's start as its saved state (nothing
    // is unsaved yet), but that Project was never saved: no row says so.
    const auto saved = session_.untitled() ? std::optional<std::size_t>() : history.saved_position();
    std::vector<Row> rows;
    rows.reserve(history.size() + 1);
    for (std::size_t position = 0; position <= history.size(); ++position) {
        rows.push_back(Row{.position = position,
                           .name = position == 0 ? std::string("Start") : history.name(position - 1),
                           .done = position <= history.position(),
                           .current = position == history.position(),
                           .saved = saved == position});
    }
    if (rows == rows_) {
        return false;
    }
    rows_ = std::move(rows);
    return true;
}

std::string HistoryModel::jump_to(std::size_t row)
{
    try {
        UndoHistory& history = session_.history();
        history.record("Edit");
        if (row > history.size()) {
            (void)refresh();
            return "There is no such step in the history any more.";
        }
        if (row != history.position() && !session_.go_to(row)) {
            (void)refresh();
            return "The history could not go back to that step.";
        }
        (void)refresh();
        return {};
    } catch (const std::exception& problem) {
        return std::string("The history could not go to that step: ") + problem.what();
    }
}

} // namespace evenflow::app
