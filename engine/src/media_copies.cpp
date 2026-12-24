// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/media_copies.hpp>

#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace evenflow::engine {
namespace {

namespace fs = std::filesystem;

struct Cancelled {};

} // namespace

void require_new_folder(const fs::path& folder)
{
    if (fs::exists(folder) && !(fs::is_directory(folder) && fs::is_empty(folder))) {
        throw fs::filesystem_error("a new Project needs a new or empty folder", folder,
                                   std::make_error_code(std::errc::directory_not_empty));
    }
}

bool can_link(const fs::path& file, const fs::path& folder) noexcept
{
    try {
        std::error_code trouble;
        fs::path there = fs::absolute(folder);
        while (!fs::is_directory(there, trouble) && there.has_relative_path()) {
            there = there.parent_path();
        }
        // A name that nobody else has: two apps can save at once.
        fs::path trial;
        for (int n = 0; trial.empty() || fs::exists(trial, trouble); ++n) {
            trial = there / (".evenflow-link-" + std::to_string(n));
        }
        fs::create_hard_link(file, trial, trouble);
        if (trouble) {
            return false;
        }
        fs::remove(trial, trouble);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

MediaCopies::MediaCopies(std::vector<File> files, fs::path folder)
    : files_(std::move(files)), folder_(std::move(folder)), existed_(fs::exists(folder_))
{
    require_new_folder(folder_);
    std::erase_if(files_, [this](const File& file) {
        std::error_code trouble;
        const auto size = fs::file_size(file.from, trouble);
        bytes_ += trouble ? 0 : size;
        return static_cast<bool>(trouble);
    });
    thread_ = std::thread([this] { run(); });
}

MediaCopies::~MediaCopies()
{
    cancelled_.store(true, std::memory_order_relaxed);
    thread_.join();
}

double MediaCopies::progress() const noexcept
{
    const auto done = static_cast<double>(done_.load(std::memory_order_relaxed));
    return bytes_ == 0 ? 1.0 : std::min(done / static_cast<double>(bytes_), 1.0);
}

void MediaCopies::run() noexcept
{
    State ended = State::done;
    try {
        for (const File& file : files_) {
            copy(file);
        }
    } catch (const Cancelled&) {
        ended = State::failed;
    } catch (const std::exception& problem) {
        ended = State::failed;
        try {
            failure_ = problem.what();
        } catch (const std::exception&) {
            // It failed all the same.
        }
    }
    if (ended == State::failed) {
        take_away();
    }
    state_.store(ended, std::memory_order_release);
}

void MediaCopies::copy(const File& file)
{
    make_folders_durably(file.to.parent_path());
    copied_.insert(file.to); // also half of it, to take away
    {
        std::ifstream in(file.from, std::ios::binary);
        std::ofstream out(file.to, std::ios::binary | std::ios::trunc);
        std::vector<char> bytes(std::size_t{1} << 20U);
        while (in && out) {
            if (cancelled_.load(std::memory_order_relaxed)) {
                throw Cancelled{};
            }
            in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            out.write(bytes.data(), in.gcount());
            done_.fetch_add(static_cast<std::uint64_t>(in.gcount()), std::memory_order_relaxed);
        }
        out.close();
        if (!in.eof() || in.bad() || !out) {
            throw std::runtime_error("\"" + utf8(file.from.filename()) + "\" could not be copied");
        }
    }
    flush_file(file.to);
}

void MediaCopies::take_away() noexcept
{
    std::error_code ignored;
    for (const fs::path& file : copied_) {
        fs::remove(file, ignored);
        // Its folders, as far as nothing else is in them.
        for (fs::path folder = file.parent_path();
             folder != folder_ && folder.has_relative_path() && fs::remove(folder, ignored);
             folder = folder.parent_path()) {
        }
    }
    copied_.clear();
    if (!existed_) {
        fs::remove(folder_, ignored);
    }
}

} // namespace evenflow::engine
