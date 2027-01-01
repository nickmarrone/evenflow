// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/sound_index.hpp>

#include "plain_text.hpp"
#include "settings_text.hpp"

#include <evenflow/engine/audio_file_info.hpp>
#include <evenflow/engine/durable_file.hpp>
#include <evenflow/engine/file_tempo.hpp>
#include <evenflow/engine/path_text.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <system_error>
#include <thread>
#include <utility>

namespace evenflow::app {
namespace {

namespace fs = std::filesystem;
using Files = std::vector<SoundFile>;

constexpr SettingsFormat format{.header = "evenflow-sounds", .version = 1, .name = "list of sounds"};

enum class Sort { other, audio, midi };
Sort sort_of(const fs::path& path)
{
    constexpr std::array audio{".wav", ".wave", ".aif", ".aiff", ".aifc",
                               ".flac", ".ogg", ".oga", ".mp3"};
    const std::string ending = lower(engine::utf8(path.extension()));
    return std::ranges::any_of(audio, [&ending](const char* each) { return ending == each; })
               ? Sort::audio
           : ending == ".mid" || ending == ".midi" ? Sort::midi
                                                   : Sort::other;
}

std::int64_t time_of(const fs::path& path)
{
    std::error_code error;
    const auto time = fs::last_write_time(path, error);
    return error ? 0 : static_cast<std::int64_t>(time.time_since_epoch().count());
}

template <class Number>
bool to_number(std::string_view text, Number& value)
{
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

} // namespace

std::string to_text(const Files& files)
{
    std::string text = settings_header(format);
    for (const SoundFile& file : files) {
        text += "file\t" + escape(engine::utf8(file.path)) + '\t' + std::to_string(file.bytes) + '\t'
                + std::to_string(file.changed) + '\t' + (file.midi ? "midi" : "audio") + '\t'
                + std::to_string(file.seconds) + '\t' + std::to_string(file.sample_rate) + '\t'
                + std::to_string(file.channels) + '\t' + std::to_string(file.bpm) + '\t'
                + file.content + '\n';
    }
    return text;
}

Files sound_files_from_text(const std::string& text)
{
    Files files;
    const auto lines = read_settings_lines(text, format, nullptr);
    if (!lines) {
        return files;
    }
    files.reserve(lines->size());
    for (const SettingsLine& line : *lines) {
        SoundFile file;
        if (line.size() != 10 || line[0] != "file" || !to_number(line[2], file.bytes)
            || !to_number(line[3], file.changed) || !to_number(line[5], file.seconds)
            || !to_number(line[6], file.sample_rate) || !to_number(line[7], file.channels)
            || !to_number(line[8], file.bpm)) {
            continue; // it is read again
        }
        file.path = engine::path_from_utf8(unescape(line[1]));
        file.midi = line[4] == "midi";
        file.content = line[9];
        files.push_back(std::move(file));
    }
    std::ranges::sort(files, {}, &SoundFile::path);
    return files;
}

// What a folder's thread works on. The thread holds it, and needs nothing else, so that nobody
// has to wait for one that is stuck in a drive that does not answer.
struct SoundIndex::Job {
    fs::path folder;
    fs::path cache; // of this folder; empty keeps nothing
    std::function<void(const fs::path&)> on_read;
    std::shared_ptr<const Files> known;                     // none: what the cache has
    std::map<fs::path, std::int64_t> times;                 // of the folders in it, when read
    std::atomic<bool> cancel{false};
    std::atomic<std::uint64_t> steps{0}; // as long as it goes up, the folder answers

    std::mutex mutex;
    // Under it, for the UI thread to take:
    std::shared_ptr<const Files> found{};
    bool finished = false;
    bool missing = false;
    bool same = false; // nothing has changed

    void give(Files files)
    {
        auto made = std::make_shared<const Files>(std::move(files));
        const std::lock_guard lock(mutex);
        found = std::move(made);
    }
    void run() noexcept;

private:
    [[nodiscard]] bool unchanged();
    void read();
    [[nodiscard]] std::optional<SoundFile> read_file(const fs::directory_entry& entry, Sort sort,
                                                     const Files& before);
};

bool SoundIndex::Job::unchanged()
{
    return known != nullptr && !times.empty()
           && std::ranges::all_of(times, [this](const auto& each) {
                  ++steps;
                  return !cancel && time_of(each.first) == each.second;
              });
}

std::optional<SoundFile> SoundIndex::Job::read_file(const fs::directory_entry& entry, Sort sort,
                                                    const Files& before)
{
    SoundFile file;
    file.path = entry.path();
    std::error_code error;
    file.bytes = entry.file_size(error);
    if (error) {
        return std::nullopt;
    }
    file.changed = time_of(file.path);
    file.midi = sort == Sort::midi;
    const auto was = std::ranges::lower_bound(before, file.path, {}, &SoundFile::path);
    if (was != before.end() && was->path == file.path && was->bytes == file.bytes
        && was->changed == file.changed) {
        return *was;
    }
    if (!file.midi) {
        const auto info = engine::read_audio_file_info(file.path);
        if (!info) {
            return std::nullopt;
        }
        file.seconds = info->seconds();
        file.sample_rate = info->sample_rate;
        file.channels = info->channels;
        const engine::FileTempo tempo = engine::read_file_tempo(file.path);
        if (tempo.bpm) {
            file.bpm = *tempo.bpm;
        } else if (tempo.beats && *tempo.beats > 0.0 && file.seconds > 0.0) {
            file.bpm = *tempo.beats * 60.0 / file.seconds;
        }
    }
    file.content = engine::quick_content_id(file.path);
    return file;
}

void SoundIndex::Job::read()
{
    if (known == nullptr) {
        // What was known the last time is there at once.
        Files kept;
        if (!cache.empty()) {
            kept = sound_files_from_text(load_settings_text(cache, nullptr).value_or(""));
        }
        ++steps;
        known = std::make_shared<const Files>(kept);
        const std::lock_guard lock(mutex);
        found = known;
    }
    std::error_code error;
    if (!fs::is_directory(folder, error)) {
        const std::lock_guard lock(mutex);
        missing = true;
        return;
    }
    ++steps;
    if (unchanged()) {
        const std::lock_guard lock(mutex);
        same = true;
        return;
    }
    times.clear();
    Files files;
    std::set<fs::path> read; // by where they really are: a link may lead back up
    std::vector<fs::path> pending{folder};
    auto told = std::chrono::steady_clock::now();
    while (!pending.empty() && !cancel) {
        const fs::path at = std::move(pending.back());
        pending.pop_back();
        if (on_read) {
            on_read(at);
        }
        fs::path real = fs::canonical(at, error);
        if (error || !read.insert(std::move(real)).second) {
            continue;
        }
        times.emplace(at, time_of(at));
        for (fs::directory_iterator entry(at, fs::directory_options::skip_permission_denied, error);
             !error && entry != fs::directory_iterator() && !cancel; entry.increment(error)) {
            ++steps;
            std::error_code none;
            const std::string name = engine::utf8(entry->path().filename());
            if (name.starts_with('.')) {
                continue; // hidden
            }
            if (entry->is_directory(none)) {
                pending.push_back(entry->path());
            } else if (const Sort sort = sort_of(entry->path());
                       sort != Sort::other && entry->is_regular_file(none)) {
                if (auto file = read_file(*entry, sort, *known)) {
                    files.push_back(std::move(*file));
                }
            }
        }
        // A folder that is new shows what there is so far, now and then.
        if (const auto now = std::chrono::steady_clock::now();
            known->empty() && now - told > std::chrono::milliseconds(500)) {
            told = now;
            Files so_far = files;
            std::ranges::sort(so_far, {}, &SoundFile::path);
            give(std::move(so_far));
        }
    }
    if (cancel) {
        return;
    }
    std::ranges::sort(files, {}, &SoundFile::path);
    if (files == *known) {
        const std::lock_guard lock(mutex);
        same = true;
        return;
    }
    if (!cache.empty()) {
        (void)save_settings_text(cache, to_text(files), nullptr); // else it is read again
    }
    give(std::move(files));
}

void SoundIndex::Job::run() noexcept
{
    try {
        read();
    } catch (const std::exception&) {
        // Out of memory, or a name that cannot be written down: what was known stays.
    }
    const std::lock_guard lock(mutex);
    finished = true;
}

struct SoundIndex::Watched {
    std::shared_ptr<Job> job;                // null while there is nothing to do
    std::map<fs::path, std::int64_t> times;  // from the last one
    std::uint64_t steps = 0;                 // as far as was seen
    std::chrono::steady_clock::time_point answered; // when that last went up
    std::chrono::steady_clock::time_point ended;
};

SoundIndex::SoundIndex(fs::path cache) : cache_(std::move(cache)) {}

SoundIndex::~SoundIndex()
{
    for (const auto& each : watched_) {
        if (each->job) {
            each->job->cancel = true;
        }
    }
}

fs::path SoundIndex::cache_file(const fs::path& folder) const
{
    if (cache_.empty()) {
        return {};
    }
    std::uint64_t hash = 0xcbf29ce484222325ULL; // FNV-1a
    for (const char letter : engine::utf8(folder)) {
        hash = (hash ^ static_cast<unsigned char>(letter)) * 0x100000001b3ULL;
    }
    return cache_ / (std::to_string(hash) + ".sounds");
}

void SoundIndex::set_folders(const std::vector<fs::path>& folders)
{
    std::vector<Folder> now;
    std::vector<std::unique_ptr<Watched>> watched;
    for (const fs::path& path : folders) {
        if (std::ranges::count(now, path, &Folder::path) != 0) {
            continue;
        }
        const auto old = std::ranges::find(folders_, path, &Folder::path);
        if (old != folders_.end()) {
            watched.push_back(
                std::move(watched_[static_cast<std::size_t>(old - folders_.begin())]));
            now.push_back(*old);
            continue;
        }
        now.push_back({.path = path, .files = std::make_shared<const Files>()});
        watched.push_back(std::make_unique<Watched>());
    }
    for (const auto& left : watched_) {
        if (left && left->job) {
            left->job->cancel = true;
        }
    }
    folders_ = std::move(now);
    watched_ = std::move(watched);
    ++version_;
    const auto time = std::chrono::steady_clock::now();
    for (std::size_t n = 0; n < folders_.size(); ++n) {
        if (watched_[n]->job == nullptr && folders_[n].state == State::reading) {
            begin(n, time);
        }
    }
}

void SoundIndex::begin(std::size_t folder, std::chrono::steady_clock::time_point now)
{
    Watched& watched = *watched_[folder];
    auto job = std::make_shared<Job>();
    job->folder = folders_[folder].path;
    job->cache = cache_file(job->folder);
    job->on_read = on_read;
    if (watched.ended != std::chrono::steady_clock::time_point{}) {
        job->known = folders_[folder].files;
        job->times = watched.times;
    }
    watched.job = job;
    watched.steps = 0;
    watched.answered = now;
    try {
        std::thread([job] { job->run(); }).detach();
    } catch (const std::system_error&) {
        job->finished = true; // it is tried again
    }
}

void SoundIndex::look_again()
{
    const auto now = std::chrono::steady_clock::now();
    for (std::size_t n = 0; n < folders_.size(); ++n) {
        if (watched_[n]->job == nullptr) {
            begin(n, now);
        }
    }
}

void SoundIndex::poll(std::chrono::steady_clock::time_point now)
{
    for (std::size_t n = 0; n < folders_.size(); ++n) {
        Folder& folder = folders_[n];
        Watched& watched = *watched_[n];
        const auto become = [&](State state) {
            if (folder.state != state) {
                folder.state = state;
                ++version_;
            }
        };
        if (watched.job == nullptr) {
            if (now - watched.ended >= pause) {
                begin(n, now);
            }
            continue;
        }
        Job& job = *watched.job;
        std::shared_ptr<const Files> found;
        bool finished = false;
        {
            const std::lock_guard lock(job.mutex);
            found = std::exchange(job.found, nullptr);
            finished = job.finished;
        }
        if (found) {
            folder.files = std::move(found);
            ++version_;
        }
        if (finished) {
            become(job.missing ? State::missing : State::ready);
            if (!job.missing) {
                watched.times = std::move(job.times);
            }
            watched.ended = now;
            watched.job = nullptr;
            continue;
        }
        if (const std::uint64_t steps = job.steps.load(); steps != watched.steps) {
            watched.steps = steps;
            watched.answered = now;
            if (folder.state == State::silent) {
                become(State::reading);
            }
        } else if (now - watched.answered >= patience) {
            become(State::silent);
        }
    }
}

} // namespace evenflow::app
