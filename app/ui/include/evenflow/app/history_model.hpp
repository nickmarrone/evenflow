// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/app/project_session.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace evenflow::app {

// What the history list shows (PRJ-32): the undo history of the open Project as
// rows, oldest first, and a jump to any of them.
//
// Row 0 is the Project as it started (named "Start"); row n is the step that
// took the document from row n - 1 to its state, named as the Edit menu names
// it. A row is the document as it was after that many steps, so jumping to a
// row is what undoing or redoing step by step up to it would do, in one go.
// The rows of steps that have been undone stay listed after the current one,
// as redo would reach them, until an edit replaces them.
//
// The model follows the session, not one history: opening a Project replaces
// the history, and the next refresh() lists the new one. It holds nothing the
// history does not, so it is called again whenever the view looks (about as
// often as the other views poll); nothing here is a change notification.
//
// UI thread only. The session must outlive the model.
class HistoryModel {
public:
    struct Row {
        std::size_t position = 0; // the number of steps done at this row
        std::string name;
        bool done = false;    // the step is done (it is the current row or before it)
        bool current = false; // the document is as it was after this row
        bool saved = false;   // the document was last saved at this row (never, if untitled)
        friend bool operator==(const Row&, const Row&) = default;
    };

    explicit HistoryModel(ProjectSession& session) noexcept : session_(session) {}

    // The rows as of the last refresh(); empty before the first.
    [[nodiscard]] const std::vector<Row>& rows() const noexcept { return rows_; }

    // Lists the history as it is now. Returns whether the rows changed.
    bool refresh();

    // Puts the document back as it was at `row` (its Row::position), hands it
    // to the engine, and refreshes. An edit not yet recorded is recorded
    // first, as undo does, so a jump never loses one. Returns what to tell the
    // user, or an empty string: jumping to the current row does nothing, and
    // there is a problem only for a row the history no longer has (the list is
    // out of date) or one that cannot be restored. Never throws.
    [[nodiscard]] std::string jump_to(std::size_t row);

private:
    ProjectSession& session_;
    std::vector<Row> rows_;
};

} // namespace evenflow::app
