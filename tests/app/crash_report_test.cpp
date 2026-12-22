// SPDX-License-Identifier: AGPL-3.0-or-later

// What a report says of the app, and the folder the reports are kept in (UI-39, UI-40).

#include <evenflow/app/crash_report.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

namespace fs = std::filesystem;
using namespace evenflow;
using Catch::Matchers::ContainsSubstring;

// A folder of its own for each test, gone with it.
class Folder {
public:
    explicit Folder(const std::string& name) : path_(fs::temp_directory_path() / name)
    {
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~Folder()
    {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    [[nodiscard]] const fs::path& path() const { return path_; }
    void add(const std::string& name) const { std::ofstream(path_ / name) << "a report\n"; }
    [[nodiscard]] std::size_t count() const
    {
        return static_cast<std::size_t>(
            std::distance(fs::directory_iterator(path_), fs::directory_iterator()));
    }

private:
    fs::path path_;
};

app::Situation busy()
{
    app::Situation now;
    now.version = "0.2.0";
    now.commit = "abc123";
    now.system = "A system";
    now.audio = "JACK, 48 kHz, 128 frames";
    now.display = "1440 x 900, scale 1";
    now.cpu_load = 0.184;
    now.dropouts = 3;
    now.plugins = {"Synth 1.2, CLAP"};
    now.problems = {{1, {engine::ProblemKind::missing_media, 4, 0},
                     "Secret Song/drums.wav\nis missing", 2}};
    now.actions = {"Move Track", "Delete Clip"};
    return now;
}

} // namespace

TEST_CASE("A report says what the app was doing", "[app][UI-39][UI-40]")
{
    const std::string text = app::report_text(app::describe(busy()), true);
    for (const char* const part :
         {"0.2.0", "abc123", "A system", "JACK, 48 kHz, 128 frames", "scale 1", "18 %",
          "Dropouts: 3", "Synth 1.2, CLAP", "missing media, 2 times", "Secret Song/drums.wav",
          "Move Track"}) {
        CHECK_THAT(text, ContainsSubstring(part));
    }
    CHECK(text.find("Move Track") < text.find("Delete Clip"));
}

TEST_CASE("A report names no folder, file or track unless asked to", "[app][UI-39][UI-40]")
{
    const std::string text = app::report_text(app::describe(busy()), false);
    CHECK_THAT(text, !ContainsSubstring("Secret"));
    CHECK_THAT(text, !ContainsSubstring("is missing"));
    CHECK_THAT(text, ContainsSubstring("missing media"));
    CHECK_THAT(text, ContainsSubstring("Left out: 1 line"));
}

TEST_CASE("What the user wrote is at the top of a report", "[app][UI-39][UI-40]")
{
    CHECK(app::with_answers("Dragging a clip\nto Bass", "It crashed. \n\n", "Version: 1\n")
          == "What were you doing?\nDragging a clip\nto Bass\n\n"
             "What is broken?\nIt crashed.\n\nVersion: 1\n");
    CHECK(app::with_answers("", " \n", "Version: 1\n")
          == "What were you doing?\n(not answered)\n\n"
             "What is broken?\n(not answered)\n\nVersion: 1\n");
}

TEST_CASE("The report of a crash is offered until it is dealt with", "[app][UI-39]")
{
    const Folder folder("evenflow-crash-reports-offered");
    const app::CrashReports reports(folder.path());
    CHECK_FALSE(reports.waiting());
    folder.add("1000-7.txt");
    CHECK_FALSE(reports.waiting());
    folder.add("new-2000-8.txt");
    folder.add("new-3000-2.txt");
    CHECK(reports.waiting() == folder.path() / "new-3000-2.txt");
    reports.dealt_with();
    CHECK_FALSE(reports.waiting());
    CHECK(fs::exists(folder.path() / "3000-2.txt"));
    CHECK(folder.count() == 3); // kept, all the same
    CHECK_FALSE(app::CrashReports(folder.path() / "none").waiting());
}

TEST_CASE("The last ten reports are kept", "[app][UI-39]")
{
    const Folder folder("evenflow-crash-reports-kept");
    const app::CrashReports reports(folder.path());
    for (int n = 0; n < 12; ++n) {
        folder.add((n % 2 == 0 ? "new-" : "") + std::to_string(1000 + n) + "-1.txt");
    }
    reports.drop_old();
    CHECK(folder.count() == 10);
    CHECK_FALSE(fs::exists(folder.path() / "new-1000-1.txt"));
    CHECK_FALSE(fs::exists(folder.path() / "1001-1.txt"));
    CHECK(fs::exists(folder.path() / "1011-1.txt"));
}
