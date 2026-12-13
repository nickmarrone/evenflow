// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The timers, and on Linux and macOS the file descriptors, a plugin asks its host
// to look after on the main thread; its editor lives off them. The Sandbox's main
// loop comes round to run() every few milliseconds while there are any.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <poll.h>
#endif

namespace evenflow::sandbox {

class MainLoopWork {
public:
    using Id = std::uint32_t;
    using Clock = std::chrono::steady_clock;

    [[nodiscard]] bool empty() const noexcept { return timers_.empty() && files_.empty(); }

    // Calls `call` every `period`.
    Id add_timer(std::chrono::milliseconds period, std::function<void()> call)
    {
        period = std::max(period, std::chrono::milliseconds(1));
        timers_.push_back({.id = ++last_id_,
                           .period = period,
                           .due = Clock::now() + period,
                           .call = std::move(call)});
        return last_id_;
    }

    bool remove_timer(Id id)
    {
        return std::erase_if(timers_, [id](const Timer& each) { return each.id == id; }) != 0;
    }

#ifndef _WIN32
    // Calls `call` with what `file` is ready for, of the poll() events `events`.
    Id add_file(int file, short events, std::function<void(short)> call)
    {
        files_.push_back(
            {.id = ++last_id_, .file = file, .events = events, .call = std::move(call)});
        return last_id_;
    }

    bool remove_file(Id id)
    {
        return std::erase_if(files_, [id](const File& each) { return each.id == id; }) != 0;
    }
#endif

    // Calls what is due. A call may add and remove any of them, and may come back
    // here from a menu it opens: it is not called again before it returns.
    void run()
    {
        const Clock::time_point now = Clock::now();
        std::vector<Id> due;
        for (const Timer& each : timers_) {
            if (!each.running && each.due <= now) {
                due.push_back(each.id);
            }
        }
        for (const Id id : due) {
            const auto found = std::ranges::find(timers_, id, &Timer::id);
            if (found != timers_.end() && !found->running) {
                // From now, not from when it was due: a loop that was held up does not
                // make up for it.
                found->due = now + found->period;
                call(timers_, *found);
            }
        }
#ifndef _WIN32
        std::vector<pollfd> waits;
        std::vector<Id> ids;
        for (const File& each : files_) {
            if (!each.running) {
                ids.push_back(each.id);
                waits.push_back({.fd = each.file, .events = each.events, .revents = 0});
            }
        }
        if (waits.empty() || ::poll(waits.data(), static_cast<nfds_t>(waits.size()), 0) <= 0) {
            return;
        }
        for (std::size_t n = 0; n < waits.size(); ++n) {
            const auto found = std::ranges::find(files_, ids[n], &File::id);
            if (waits[n].revents != 0 && found != files_.end() && !found->running) {
                call(files_, *found, waits[n].revents);
            }
        }
#endif
    }

private:
    // Calls that of `entry`, which may be gone from `list` afterwards.
    template <typename Entry, typename... Arguments>
    static void call(std::vector<Entry>& list, Entry& entry, Arguments... arguments)
    {
        const Id id = entry.id;
        const auto function = entry.call;
        entry.running = true;
        function(arguments...);
        const auto found = std::ranges::find(list, id, &Entry::id);
        if (found != list.end()) {
            found->running = false;
        }
    }

    struct Timer {
        Id id = 0;
        std::chrono::milliseconds period{};
        Clock::time_point due{};
        std::function<void()> call{};
        bool running = false;
    };
    std::vector<Timer> timers_;
    // Ids are not used again, as plugins may be late to let go of one.
    Id last_id_ = 0;
#ifndef _WIN32
    struct File {
        Id id = 0;
        int file = -1;
        short events = 0;
        std::function<void(short)> call{};
        bool running = false;
    };
#else
    struct File {};
#endif
    std::vector<File> files_;
};

} // namespace evenflow::sandbox
