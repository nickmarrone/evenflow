// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace evenflow::benchmark {

// Reports a run of the benchmarks to the job-progress pane, which shows the
// JSON files in ~/.claude/progress. Where there is no such folder, or it
// cannot be written, it does nothing. The file stays when the run ends, saying
// how it went.
class JobProgress {
public:
    // `names` are the benchmarks that will run, one row each. Without `report`
    // it keeps the pane out of it.
    JobProgress(std::vector<std::string> names, bool report);

    // The benchmark that runs now, `share` (0 to 1) of the way through. Cheap
    // to call often: it writes at most once a second.
    void update(double share);
    // That benchmark is done; the next update() is about the next one.
    void next();
    // The whole run is over.
    void finish(bool passed, const std::string& note);

private:
    using Clock = std::chrono::steady_clock;

    void write(const char* state, const std::string& note);

    std::filesystem::path file_; // empty: nothing to report to
    std::vector<std::string> names_;
    std::size_t current_ = 0;
    double share_ = 0.0;
    double started_ = 0.0;
    Clock::time_point written_{};
};

} // namespace evenflow::benchmark
