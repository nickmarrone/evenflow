// SPDX-License-Identifier: AGPL-3.0-or-later

#include "evidence.hpp"

#include "../support/processes.hpp"

#include <catch2/catch_test_case_info.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <system_error>
#include <utility>

namespace evenflow::test::ui {

namespace fs = std::filesystem;

namespace {

std::string as_folder_name(const std::string& test)
{
    std::string name;
    for (const char c : test) {
        name += std::isalnum(static_cast<unsigned char>(c)) != 0 ? c : '-';
    }
    return name.empty() ? "unnamed" : name;
}

// Sorts by time, and is no other run's.
std::string name_of_run()
{
    static int count = 0;
    const auto now = std::chrono::system_clock::now();
    const auto millis =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    std::tm parts{};
    ::gmtime_r(&seconds, &parts);
    std::ostringstream name;
    name << std::put_time(&parts, "%Y%m%d-%H%M%S-") << std::setw(3) << std::setfill('0')
         << millis % 1000 << '-' << ::getpid() << '-' << std::setw(3) << count++;
    return name.str();
}

std::string last_lines(const std::string& text, int count)
{
    std::size_t from = text.size();
    for (; from > 0; --from) {
        if (text[from - 1] == '\n' && from != text.size() && --count == 0) {
            break;
        }
    }
    return text.substr(from);
}

// Keeps the evidence at the moment a check fails, before the test unwinds.
class EvidenceKeeper final : public Catch::EventListenerBase {
public:
    using EventListenerBase::EventListenerBase;

    void testCaseStarting(const Catch::TestCaseInfo& info) override
    {
        // Only those of the window have any.
        is_ui_ = std::ranges::any_of(info.tags, [](const Catch::Tag& tag) {
            return std::string(tag.original.data(), tag.original.size()) == "ui";
        });
        Evidence::of_this_test().begin(info.name);
        told_ = false;
    }
    void assertionEnded(const Catch::AssertionStats& stats) override
    {
        const auto& result = stats.assertionResult;
        if (!is_ui_ || result.isOk() || result.getResultType() == Catch::ResultWas::ExplicitSkip) {
            return;
        }
        std::ostringstream where;
        where << result.getSourceInfo().file << ':' << result.getSourceInfo().line;
        Evidence& evidence = Evidence::of_this_test();
        const auto folder = evidence.keep("a check failed at " + where.str());
        if (!std::exchange(told_, true)) {
            std::cerr << "The last steps were:\n" << last_lines(evidence.steps(), 30);
            if (folder) {
                std::cerr << "What there was is in " << folder->string() << '\n';
            }
        }
    }
    void testCaseEnded(const Catch::TestCaseStats&) override
    {
        if (is_ui_ && std::getenv("EVENFLOW_UI_STEPS") != nullptr) { // to see what takes long
            std::cerr << Evidence::of_this_test().steps();
        }
    }

private:
    bool is_ui_ = false;
    bool told_ = false;
};

CATCH_REGISTER_LISTENER(EvidenceKeeper)

} // namespace

Evidence& Evidence::of_this_test()
{
    static Evidence evidence = [] {
        const char* const elsewhere = std::getenv("EVENFLOW_UI_FAILURES");
        return Evidence(elsewhere != nullptr ? elsewhere : EVENFLOW_UI_FAILURES);
    }();
    return evidence;
}

void Evidence::begin(const std::string& test)
{
    test_ = test;
    began_ = Clock::now();
    taken_.clear();
    open_.clear();
    why_.clear();
    folder_.reset();
}

Evidence::Step Evidence::step(std::string what)
{
    taken_.push_back({.what = std::move(what),
                      .saw = {},
                      .within = open_.size(),
                      .from = Clock::now(),
                      .until = std::nullopt});
    open_.push_back(taken_.size() - 1);
    return Step(*this);
}

Evidence::Step::~Step()
{
    // A test can begin while one of the last goes: then it is no longer there.
    if (!of_.open_.empty() && of_.open_.back() == number_) {
        of_.taken_[number_].until = Clock::now();
        of_.open_.pop_back();
    }
}

void Evidence::saw(std::string what)
{
    if (!open_.empty()) {
        taken_[open_.back()].saw = std::move(what);
    }
}

std::string Evidence::steps() const
{
    const auto seconds = [](Clock::duration time) {
        return std::chrono::duration<double>(time).count();
    };
    std::ostringstream out;
    out << std::fixed << std::setprecision(3);
    for (const Taken& each : taken_) {
        out << std::setw(9) << seconds(each.from - began_) << " s  ";
        if (each.until) {
            out << std::setw(7) << seconds(*each.until - each.from) << " s  ";
        } else {
            out << std::setw(7) << seconds(Clock::now() - each.from) << " s, not done  ";
        }
        out << std::string(2 * each.within, ' ') << each.what;
        if (!each.saw.empty()) {
            out << "  [saw " << each.saw << ']';
        }
        out << '\n';
    }
    return out.str();
}

void Evidence::leave_out_old(const fs::path& runs) const
{
    std::vector<fs::path> there;
    for (const fs::directory_entry& each : fs::directory_iterator(runs)) {
        if (each.is_directory()) {
            there.push_back(each.path());
        }
    }
    std::ranges::sort(there);
    for (std::size_t n = 0; n + runs_kept < there.size(); ++n) {
        fs::remove_all(there[n]);
    }
}

std::optional<fs::path> Evidence::keep(const std::string& why)
{
    why_.push_back(why);
    try {
        if (!folder_) {
            const fs::path runs = root_ / as_folder_name(test_);
            const fs::path folder = runs / name_of_run();
            fs::create_directories(folder);
            folder_ = folder;
            std::string lacks;
            for (const Writer& write : source_ ? source_() : std::vector<Writer>{}) {
                try {
                    write(folder);
                } catch (const std::exception& trouble) {
                    lacks += std::string(trouble.what()) + '\n';
                }
            }
            if (!lacks.empty()) {
                support::write_file(folder / "lacks.txt", lacks);
            }
            leave_out_old(runs);
        }
        std::string text = test_ + '\n';
        for (const std::string& each : why_) {
            text += each + '\n';
        }
        support::write_file(*folder_ / "steps.txt", text + '\n' + steps());
    } catch (const std::exception&) {
        // The failure itself is what matters.
    }
    return folder_;
}

} // namespace evenflow::test::ui
