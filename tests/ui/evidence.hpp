// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What a test of the window leaves when it fails: every step with its time and what it saw
// last, and a folder with what the app showed and wrote. It is there before the app starts and
// until after the last check, so that an app lost at its start leaves as much as any other.

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::test::ui {

class Evidence {
public:
    // How many runs of a test are kept, the last ones.
    static constexpr std::size_t runs_kept = 5;

    // Each test has a folder in `root`, and in it one for each run that failed.
    explicit Evidence(std::filesystem::path root) : root_(std::move(root)) {}

    // That of the test that runs: in the build's ui-failures, or where
    // EVENFLOW_UI_FAILURES says.
    static Evidence& of_this_test();

    // Forgets the test before.
    void begin(const std::string& test);

    // A step of the test, until it goes. One within another is a part of it.
    class Step {
    public:
        explicit Step(Evidence& of) : of_(of), number_(of.open_.back()) {}
        ~Step();
        Step(const Step&) = delete;
        Step& operator=(const Step&) = delete;

    private:
        Evidence& of_;
        std::size_t number_;
    };
    [[nodiscard]] Step step(std::string what);
    // What the step that goes on saw last of what it waits for.
    void saw(std::string what);

    // Writes one thing into the folder: a picture, a log. One that throws costs only itself.
    using Writer = std::function<void(const std::filesystem::path& folder)>;
    // Who knows what runs: asked for its writers when something is kept. None for nobody.
    void set_source(std::function<std::vector<Writer>()> source) { source_ = std::move(source); }

    // Keeps it all now. What ran is kept as it was the first time; after that only the steps
    // are written anew. Returns the folder, or none if there can be none.
    std::optional<std::filesystem::path> keep(const std::string& why);

    // The steps, a line each: when it began, how long it took, what it was.
    [[nodiscard]] std::string steps() const;

private:
    using Clock = std::chrono::steady_clock;
    struct Taken {
        std::string what;
        std::string saw;
        std::size_t within = 0; // how many others
        Clock::time_point from;
        std::optional<Clock::time_point> until;
    };
    void leave_out_old(const std::filesystem::path& runs) const;

    std::filesystem::path root_;
    std::string test_;
    Clock::time_point began_ = Clock::now();
    std::vector<Taken> taken_;
    std::vector<std::size_t> open_;
    std::vector<std::string> why_;
    std::function<std::vector<Writer>()> source_;
    std::optional<std::filesystem::path> folder_;
};

} // namespace evenflow::test::ui
