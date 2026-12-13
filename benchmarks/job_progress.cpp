// SPDX-License-Identifier: AGPL-3.0-or-later

#include "job_progress.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <utility>

namespace evenflow::benchmark {

namespace {

// The pane's times are seconds since 1970.
double now()
{
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string quoted(const std::string& text)
{
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c == '\n' ? ' ' : c;
    }
    return out + '"';
}

std::filesystem::path progress_folder()
{
#ifdef _WIN32
    return {};
#else
    const char* const home = std::getenv("HOME");
    if (home == nullptr) {
        return {};
    }
    std::filesystem::path folder = std::filesystem::path(home) / ".claude" / "progress";
    std::error_code error;
    return std::filesystem::is_directory(folder, error) ? folder : std::filesystem::path{};
#endif
}

} // namespace

JobProgress::JobProgress(std::vector<std::string> names, bool report)
    : names_(std::move(names)), started_(now())
{
    if (const std::filesystem::path folder = progress_folder(); report && !folder.empty()) {
        file_ = folder / "evenflow-benchmarks.json";
    }
    write("running", {});
}

void JobProgress::update(double share)
{
    share_ = std::clamp(share, 0.0, 1.0);
    if (Clock::now() - written_ >= std::chrono::seconds(1)) {
        write("running", {});
    }
}

void JobProgress::next()
{
    ++current_;
    share_ = 0.0;
    write("running", {});
}

void JobProgress::finish(bool passed, const std::string& note)
{
    write(passed ? "finished" : "failed", note);
}

void JobProgress::write(const char* state, const std::string& note)
{
    if (file_.empty()) {
        return;
    }
    written_ = Clock::now();
    std::ostringstream json;
    json << std::fixed << std::setprecision(3) << "{\"title\": \"Evenflow benchmarks\", \"state\": \""
         << state << "\", \"project\": " << quoted(EVENFLOW_BENCHMARK_PROJECT)
         << ", \"started\": " << started_ << ", \"updated\": " << now()
         << ", \"done\": " << static_cast<double>(current_) + share_
         << ", \"total\": " << names_.size() << ", \"unit\": \"benchmarks\"";
    if (!note.empty()) {
        json << ", \"note\": " << quoted(note);
    }
    json << ", \"items\": [";
    for (std::size_t n = 0; n < names_.size(); ++n) {
        json << (n == 0 ? "" : ", ") << "{\"name\": " << quoted(names_[n])
             << ", \"done\": " << (n < current_ ? 1.0 : n == current_ ? share_ : 0.0)
             << ", \"total\": 1}";
    }
    json << "]}";

    // Whole or not at all: the pane may read it at any moment.
    std::filesystem::path part = file_;
    part += ".tmp";
    {
        std::ofstream out(part, std::ios::trunc);
        out << json.str();
    }
    std::error_code ignored;
    std::filesystem::rename(part, file_, ignored);
}

} // namespace evenflow::benchmark
