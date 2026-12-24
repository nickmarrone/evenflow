// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/autosave.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/path_text.hpp>
#include <evenflow/engine/project_file.hpp>

#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <system_error>
#include <utility>

namespace evenflow::engine {

namespace fs = std::filesystem;

fs::path autosave_document_path(const fs::path& project_folder)
{
    return project_folder / "autosave" / std::string(autosave_document_name);
}

fs::path autosave_state_folder(const fs::path& project_folder)
{
    return project_folder / "autosave" / "state";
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
    Project project = read_project_document(document, project_folder, std::move(services));
    skip_ids_with_state(project, project_folder / "state");
    skip_ids_with_state(project, autosave_state_folder(project_folder));
    return project;
}

void discard_recovery(const fs::path& project_folder) noexcept
{
    std::error_code ec;
    fs::remove(autosave_document_path(project_folder), ec);
    fs::remove_all(autosave_state_folder(project_folder), ec);
}

Autosaver::Autosaver(BackgroundWorker& worker, Time now, std::chrono::seconds interval)
    : worker_(worker), interval_(interval), next_(now + interval)
{
}

void Autosaver::set_interval(std::chrono::seconds interval)
{
    next_ += interval - interval_;
    interval_ = interval;
}

Autosaver::~Autosaver()
{
    wait_idle();
}

void Autosaver::watch(fs::path folder, std::string saved_document, Time now,
                      std::uint64_t revision)
{
    wait_idle(); // a write for the previous folder must not land after this
    folder_ = std::move(folder);
    last_revision_ = revision;
    last_document_ = std::move(saved_document);
    states_held_.clear();
    copied_ = false;
    next_ = now + interval_;
    next_while_recording_ = now;
    clear_error();
}

void Autosaver::unwatch()
{
    wait_idle();
    folder_.reset();
    last_document_.clear();
    states_held_.clear();
}

void Autosaver::saved(std::string saved_document, Time now, std::uint64_t revision)
{
    last_revision_ = revision;
    last_document_ = std::move(saved_document);
    states_held_.clear();
    copied_ = false;
    next_ = now + interval_;
    // Everything is in the saved document, so a failed recovery copy no
    // longer matters; one still being written tells by itself if it fails.
    clear_error();
    if (folder_) {
        // Queued behind any write still pending, so the stale copy is gone.
        worker_.post([folder = *folder_] { discard_recovery(folder); });
    }
}

void Autosaver::given_up(Time now)
{
    states_held_.clear();
    copied_ = false;
    next_ = now + interval_;
    clear_error();
    if (folder_) {
        // Behind any write still pending, which could still say that it failed.
        worker_.post([folder = *folder_] { discard_recovery(folder); });
        wait_idle();
        failed_ = true; // so the next poll writes, though nothing has changed since
    }
}

bool Autosaver::poll(const Project& project, Time now, const PluginStateSource& states,
                     std::uint64_t revision)
{
    if (!due(now)) {
        return false;
    }
    next_ = now + interval_;
    std::string document = project_document(project);
    if (document == last_document_ && revision == last_revision_ && !failed_) {
        return false;
    }
    failed_ = false;
    copied_ = true;
    last_document_ = document;
    last_revision_ = revision;
    // The plugins' state is asked for here, where the Sandbox may be spoken
    // to; the worker only writes it.
    std::vector<std::pair<std::string, std::string>> state_files;
    std::set<std::string> wanted;
    for (PluginStateFile& file : plugin_state_files(project)) {
        wanted.insert(file.name);
        if (const auto& give = file.present ? states.current : states.other) {
            if (std::optional<std::string> state = give(file.device)) {
                state_files.emplace_back(std::move(file.name), std::move(*state));
                if (file.present) {
                    states_held_.insert(file.device);
                }
            }
        }
    }
    worker_.post([this, path = autosave_document_path(*folder_),
                  state_folder = autosave_state_folder(*folder_), document = std::move(document),
                  state_files = std::move(state_files), wanted = std::move(wanted)] {
        try {
            make_folders_durably(path.parent_path());
            // The state first: the document is what makes the copy newer.
            if (!state_files.empty()) {
                make_folders_durably(state_folder);
            }
            for (const auto& [name, bytes] : state_files) {
                write_file_durably(state_folder / name, bytes);
            }
            std::error_code ignored;
            for (const auto& entry : fs::directory_iterator(state_folder, ignored)) {
                if (!wanted.contains(utf8(entry.path().filename()))) {
                    fs::remove(entry.path(), ignored);
                }
            }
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

void Autosaver::copy_while_recording(std::unique_ptr<const Project> so_far,
                                     std::vector<ListedRecording> recordings, Time now)
{
    if (!folder_) {
        return;
    }
    next_while_recording_ = now + recording_copy_interval;
    last_document_.clear(); // whatever poll() has next is another one
    copied_ = true;
    *writes_recording_ = true;
    worker_.post([this, folder = *folder_, so_far = std::shared_ptr(std::move(so_far)),
                  recordings = std::move(recordings), writes = writes_recording_] {
        try {
            // The list first: with it the files are found, whatever comes of the copy.
            write_recording_list(folder, recordings);
            const fs::path path = autosave_document_path(folder);
            make_folders_durably(path.parent_path());
            write_file_durably(path, project_document(*so_far));
            const std::scoped_lock lock(error_mutex_);
            error_.reset();
        } catch (const std::exception& e) {
            const std::scoped_lock lock(error_mutex_);
            error_ = e.what();
            failed_ = true;
        }
        *writes = false;
    });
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
