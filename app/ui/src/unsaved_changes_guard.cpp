// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/unsaved_changes_guard.hpp>

#include <exception>
#include <filesystem>
#include <system_error>
#include <utility>
#include <vector>

namespace evenflow::app {

UnsavedChangesGuard::UnsavedChangesGuard(ProjectSession& session, Prompts prompts,
                                         std::uintmax_t background_bytes, bool may_link)
    : session_(session), prompts_(std::move(prompts)), background_bytes_(background_bytes),
      may_link_(may_link)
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
    ask_folder(std::move(done));
}

void UnsavedChangesGuard::ask_folder(std::function<void(bool)> done)
{
    // Save As: the folder comes from the user, who may cancel.
    prompts_.choose_folder([this, done = std::move(done)](
                               std::optional<std::filesystem::path> folder) {
        if (!folder) {
            done(false);
            return;
        }
        save_into(*folder, done);
    });
}

bool UnsavedChangesGuard::save_as(std::function<void(bool saved)> done)
{
    if (waiting_) {
        return false;
    }
    waiting_ = true;
    ask_folder([this, done = std::move(done)](bool saved) {
        waiting_ = false;
        if (done) {
            done(saved);
        }
    });
    return true;
}

void UnsavedChangesGuard::save_into(const std::filesystem::path& folder,
                                    const std::function<void(bool)>& done)
{
    session_.finish_recordings(); // so that no file still grows
    std::vector<engine::MediaCopies::File> files = session_.files_to_save_as(folder);
    std::uintmax_t bytes = 0;
    std::erase_if(files, [&](const engine::MediaCopies::File& file) {
        std::error_code trouble;
        const std::uintmax_t size = std::filesystem::file_size(file.from, trouble);
        if (trouble || (may_link_ && engine::can_link(file.from, folder))) {
            return true;
        }
        bytes += size;
        return false;
    });
    if (files.empty() || bytes < background_bytes_) {
        write_into(folder, {}, done);
        return;
    }
    try {
        saving_ = std::make_unique<Saving>(Saving{
            folder, done, std::make_unique<const engine::MediaCopies>(std::move(files), folder)});
    } catch (const std::exception& error) {
        prompts_.report_error(std::string("Could not save the Project: ") + error.what());
        done(false);
    }
}

void UnsavedChangesGuard::write_into(const std::filesystem::path& folder,
                                     const std::set<std::filesystem::path>& copied,
                                     const std::function<void(bool)>& done)
{
    try {
        session_.save_as(folder, copied);
    } catch (const std::exception& error) {
        prompts_.report_error(std::string("Could not save the Project: ") + error.what());
        done(false);
        return;
    }
    done(true);
}

void UnsavedChangesGuard::poll()
{
    using State = engine::MediaCopies::State;
    if (!saving_ || saving_->copies->state() == State::running) {
        return;
    }
    const std::unique_ptr<Saving> ended = std::move(saving_);
    if (ended->copies->state() == State::failed) {
        prompts_.report_error("Could not save the Project: " + ended->copies->failure());
        ended->done(false);
        return;
    }
    write_into(ended->folder, ended->copies->copied(), ended->done);
}

std::optional<double> UnsavedChangesGuard::saving() const
{
    return saving_ ? std::optional(saving_->copies->progress()) : std::nullopt;
}

} // namespace evenflow::app
