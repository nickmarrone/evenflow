// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Reads back a recorder log (format: common/recorder_log.hpp).

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace evenflow::test_plugins {

struct LoggedEvent
{
    std::string kind;
    std::map<std::string, std::string, std::less<>> fields;

    bool has(const std::string& name) const { return fields.contains(name); }
    // The accessors throw std::out_of_range for a missing field, failing the test.
    const std::string& text(const std::string& name) const;
    std::int64_t integer(const std::string& name) const;
    double real(const std::string& name) const;
};

// All events in the file, in order. A missing file gives none.
std::vector<LoggedEvent> read_recorder_log(const std::filesystem::path& path);

// The events of one kind, in order.
std::vector<LoggedEvent> events_of_kind(const std::vector<LoggedEvent>& events,
                                        const std::string& kind);

}  // namespace evenflow::test_plugins
