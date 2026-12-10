// SPDX-License-Identifier: AGPL-3.0-or-later

#include "host/recorder_log_reader.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace evenflow::test_plugins {

const std::string& LoggedEvent::text(const std::string& name) const
{
    return fields.at(name);
}

std::int64_t LoggedEvent::integer(const std::string& name) const
{
    return std::strtoll(text(name).c_str(), nullptr, 10);
}

double LoggedEvent::real(const std::string& name) const
{
    return std::strtod(text(name).c_str(), nullptr);
}

std::vector<LoggedEvent> read_recorder_log(const std::filesystem::path& path)
{
    std::vector<LoggedEvent> events;
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream words(line);
        LoggedEvent event;
        if (!(words >> event.kind)) {
            continue;
        }
        std::string word;
        while (words >> word) {
            const auto equals = word.find('=');
            if (equals != std::string::npos) {
                event.fields.emplace(word.substr(0, equals), word.substr(equals + 1));
            }
        }
        events.push_back(std::move(event));
    }
    return events;
}

std::vector<LoggedEvent> events_of_kind(const std::vector<LoggedEvent>& events,
                                        const std::string& kind)
{
    std::vector<LoggedEvent> selected;
    for (const LoggedEvent& event : events) {
        if (event.kind == kind) {
            selected.push_back(event);
        }
    }
    return selected;
}

}  // namespace evenflow::test_plugins
