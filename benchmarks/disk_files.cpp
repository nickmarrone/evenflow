// SPDX-License-Identifier: AGPL-3.0-or-later

#include "disk_files.hpp"

#include <chrono>
#include <fstream>
#include <future>
#include <vector>

#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

namespace evenflow::benchmark {

bool forget_cached_files([[maybe_unused]] const std::filesystem::path& folder)
{
#ifdef __linux__
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const int file = ::open(entry.path().c_str(), O_RDONLY | O_CLOEXEC);
        if (file < 0) {
            return false;
        }
        const bool forgotten =
            ::fsync(file) == 0 && ::posix_fadvise(file, 0, 0, POSIX_FADV_DONTNEED) == 0;
        ::close(file);
        if (!forgotten) {
            return false;
        }
    }
    return true;
#else
    return false;
#endif
}

void wait_for(engine::BackgroundWorker& worker)
{
    std::promise<void> done;
    worker.post([&done] { done.set_value(); });
    done.get_future().wait();
}

double seconds_to_read(const std::filesystem::path& folder)
{
    std::vector<char> into(1U << 20U);
    const auto begin = std::chrono::steady_clock::now();
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) {
        if (entry.is_regular_file() && entry.path().extension() == ".wav") {
            std::ifstream file(entry.path(), std::ios::binary);
            while (file.read(into.data(), static_cast<std::streamsize>(into.size()))) {
            }
        }
    }
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
}

} // namespace evenflow::benchmark
