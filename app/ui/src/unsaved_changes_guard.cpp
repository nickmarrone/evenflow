// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/unsaved_changes_guard.hpp>

#include <exception>
#include <utility>

namespace evenflow::app {

UnsavedChangesGuard::UnsavedChangesGuard(ProjectSession& session, Prompts prompts)
    : session_(session), prompts_(std::move(prompts))
{
}

bool UnsavedChangesGuard::request(std::function<void()> proceed)
{
    if (waiting_) {
        return false;
    }
    if (!session_.has_unsaved_changes()) {
        proceed();
        return true;
    }
    waiting_ = true;
    prompts_.ask(session_.title(), [this, proceed = std::move(proceed)](Answer answer) {
        answered(answer, proceed);
    });
    return true;
}

void UnsavedChangesGuard::finish(bool go_on, const std::function<void()>& proceed)
{
    // Free before going on, so `proceed` may ask again.
    waiting_ = false;
    if (go_on) {
        proceed();
    }
}

void UnsavedChangesGuard::answered(Answer answer, std::function<void()> proceed)
{
    switch (answer) {
    case Answer::cancel:
        finish(false, proceed);
        return;
    case Answer::discard:
        finish(true, proceed);
        return;
    case Answer::save:
        break;
    }
    if (!session_.untitled()) {
        try {
            session_.save();
        } catch (const std::exception& error) {
            prompts_.report_error(std::string("Could not save the Project: ") + error.what());
            finish(false, proceed);
            return;
        }
        finish(true, proceed);
        return;
    }
    // Save As: the folder comes from the user, who may cancel.
    prompts_.choose_folder([this, proceed = std::move(proceed)](
                               std::optional<std::filesystem::path> folder) {
        if (!folder) {
            finish(false, proceed);
            return;
        }
        try {
            session_.save_as(*folder);
        } catch (const std::exception& error) {
            prompts_.report_error(std::string("Could not save the Project: ") + error.what());
            finish(false, proceed);
            return;
        }
        finish(true, proceed);
    });
}

} // namespace evenflow::app
