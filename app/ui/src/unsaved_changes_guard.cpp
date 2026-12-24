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
    session_.finish_recordings(); // what was played so far is a change too
    if (!session_.has_unsaved_changes()) {
        if (session_.autosaver().copied()) {
            session_.give_up_changes(); // of something that was undone
        }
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
        if (const double seconds = session_.unsaved_recordings();
            seconds > 0.0 && prompts_.confirm_loss) {
            prompts_.confirm_loss(seconds, [this, proceed = std::move(proceed)](bool confirmed) {
                if (confirmed) {
                    session_.give_up_changes();
                }
                finish(confirmed, proceed);
            });
            return;
        }
        session_.give_up_changes();
        finish(true, proceed);
        return;
    case Answer::save:
        break;
    }
    save_now([this, proceed = std::move(proceed)](bool saved) { finish(saved, proceed); });
}

bool UnsavedChangesGuard::save(std::function<void(bool saved)> done)
{
    if (waiting_) {
        return false;
    }
    waiting_ = true;
    save_now([this, done = std::move(done)](bool saved) {
        waiting_ = false;
        if (done) {
            done(saved);
        }
    });
    return true;
}

void UnsavedChangesGuard::write(const std::function<void(bool)>& done)
{
    try {
        session_.save();
    } catch (const std::exception& error) {
        prompts_.report_error(std::string("Could not save the Project: ") + error.what());
        done(false);
        return;
    }
    done(true);
}

void UnsavedChangesGuard::save_now(std::function<void(bool)> done)
{
    if (!session_.untitled()) {
        if (const auto from = session_.migrated_from()) {
            prompts_.confirm_overwrite(session_.title(), *from,
                                       [this, done = std::move(done)](bool confirmed) {
                                           if (confirmed) {
                                               write(done);
                                           } else {
                                               done(false);
                                           }
                                       });
            return;
        }
        write(done);
        return;
    }
    // Save As: the folder comes from the user, who may cancel.
    prompts_.choose_folder([this, done = std::move(done)](
                               std::optional<std::filesystem::path> folder) {
        if (!folder) {
            done(false);
            return;
        }
        try {
            session_.save_as(*folder);
        } catch (const std::exception& error) {
            prompts_.report_error(std::string("Could not save the Project: ") + error.what());
            done(false);
            return;
        }
        done(true);
    });
}

} // namespace evenflow::app
