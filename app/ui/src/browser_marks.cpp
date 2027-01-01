// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/browser_marks.hpp>

#include "plain_text.hpp"
#include "settings_text.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace evenflow::app {
namespace {

constexpr SettingsFormat format{.header = "evenflow-tags", .version = 1, .name = "tags"};

} // namespace

BrowserMarks::BrowserMarks(std::filesystem::path file) : file_(std::move(file))
{
    const auto text = load_settings_text(file_, nullptr);
    const auto lines =
        text ? read_settings_lines(*text, format, nullptr) : std::nullopt;
    if (!lines) {
        return;
    }
    for (const SettingsLine& line : *lines) {
        if (line.size() < 3 || line[0] != "marks") {
            continue;
        }
        Marks marks{.favourite = line[2] == "favourite"};
        for (std::size_t n = 3; n < line.size(); ++n) {
            marks.tags.push_back(unescape(line[n]));
        }
        marks_.insert_or_assign(unescape(line[1]), std::move(marks));
    }
}

const BrowserMarks::Marks& BrowserMarks::of(const std::string& key) const
{
    static const Marks none;
    const auto found = marks_.find(key);
    return found != marks_.end() ? found->second : none;
}

std::string BrowserMarks::set_favourite(const std::string& key, bool on)
{
    Marks marks = of(key);
    marks.favourite = on;
    return set(key, std::move(marks));
}

std::string BrowserMarks::set_tags(const std::string& key, const std::vector<std::string>& tags)
{
    Marks marks{.favourite = of(key).favourite};
    std::set<std::string> each;
    for (const std::string& tag : tags) {
        if (const auto text = trimmed(tag); !text.empty()) {
            each.emplace(text);
        }
    }
    marks.tags.assign(each.begin(), each.end());
    return set(key, std::move(marks));
}

std::string BrowserMarks::set(const std::string& key, Marks marks)
{
    if (key.empty()) {
        return "It cannot be read, so it can have no tags.";
    }
    if (marks == of(key)) {
        return {};
    }
    if (marks == Marks{}) {
        marks_.erase(key);
    } else {
        marks_.insert_or_assign(key, std::move(marks));
    }
    ++version_;
    if (file_.empty()) {
        return {};
    }
    std::string text = settings_header(format);
    for (const auto& [each, has] : marks_) {
        text += "marks\t" + escape(each) + (has.favourite ? "\tfavourite" : "\t-");
        for (const std::string& tag : has.tags) {
            text += '\t' + escape(tag);
        }
        text += '\n';
    }
    std::string error;
    (void)save_settings_text(file_, text, &error);
    return error;
}

std::vector<std::string> BrowserMarks::tags() const
{
    std::set<std::string> all;
    for (const auto& [key, marks] : marks_) {
        all.insert(marks.tags.begin(), marks.tags.end());
    }
    return {all.begin(), all.end()};
}

} // namespace evenflow::app
