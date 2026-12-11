// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/autosave.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/project_file.hpp>

#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <system_error>
#include <utility>

namespace evenflow::engine {

namespace fs = std::filesystem;

fs::path autosave_document_path(const fs::path& project_folder)
{
    return project_folder / "autosave" / std::string(autosave_document_name);
}

bool recovery_available(const fs::path& project_folder)
{
    std::error_code ec;
    const auto copy_time = fs::last_write_time(autosave_document_path(project_folder), ec);
    if (ec) {
        return false;
    }
    const auto saved_time =
        fs::last_write_time(project_folder / std::string(project_document_name), ec);
    return ec || copy_time > saved_time;
}

Project read_recovery(const fs::path& project_folder, MediaServices services)
{
    std::ifstream in(autosave_document_path(project_folder), std::ios::binary);
    if (!in) {
        throw ProjectFileError("There is no recovery copy to restore");
    }
    const std::string document((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
    return read_project_document(document, project_folder, std::move(services));
}

void discard_recovery(const fs::path& project_folder) noexcept
{
    std::error_code ec;
    fs::remove(autosave_document_path(project_folder), ec);
}

Autosaver::Autosaver(BackgroundWorker& worker, Time now, std::chrono::seconds interval)
    : worker_(worker), interval_(interval), next_(now + interval)
{
}

Autosaver::~Autosaver()
{
    wait_idle();
}

void Autosaver::watch(fs::path folder, std::string saved_document, Time now)
{
    wait_idle(); // a write for the previous folder must not land after this
    folder_ = std::move(folder);
    last_document_ = std::move(saved_document);
    next_ = now + interval_;
    clear_error();
}

void Autosaver::unwatch()
{
    wait_idle();
    folder_.reset();
    last_document_.clear();
}

void Autosaver::saved(std::string saved_document, Time now)
{
    last_document_ = std::move(saved_document);
    next_ = now + interval_;
    // Everything is in the saved document, so a failed recovery copy no
    // longer matters; one still being written tells by itself if it fails.
    clear_error();
    if (folder_) {
        // Queued behind any write still pending, so the stale copy is gone.
        worker_.post([folder = *folder_] { discard_recovery(folder); });
    }
}

bool Autosaver::poll(const Project& project, Time now)
{
    if (!folder_ || now < next_) {
        return false;
    }
    next_ = now + interval_;
    std::string document = project_document(project);
    if (document == last_document_ && !failed_) {
        return false;
    }
    failed_ = false;
    last_document_ = document;
    worker_.post([this, path = autosave_document_path(*folder_), document = std::move(document)] {
        try {
            make_folders_durably(path.parent_path());
            write_file_durably(path, document);
            const std::scoped_lock lock(error_mutex_);
            error_.reset();
        } catch (const std::exception& e) {
            const std::scoped_lock lock(error_mutex_);
            error_ = e.what();
            failed_ = true;
        }
    });
    return true;
}

void Autosaver::wait_idle()
{
    auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    worker_.post([done] { done->set_value(); });
    finished.wait();
}

void Autosaver::clear_error()
{
    failed_ = false;
    const std::scoped_lock lock(error_mutex_);
    error_.reset();
}

std::optional<std::string> Autosaver::last_error() const
{
    const std::scoped_lock lock(error_mutex_);
    return error_;
}

} // namespace evenflow::engine
