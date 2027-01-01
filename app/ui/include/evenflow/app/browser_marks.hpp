// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace evenflow::app {

// The user's tags and favourites for what is in the browser (BRW-5), kept in a file of the
// settings. A thing is known by a key: a sound by its content (SoundFile::content), so that it
// keeps them when it is moved, and what is no file by its kind and name.
class BrowserMarks {
public:
    explicit BrowserMarks(std::filesystem::path file); // read at once; none keeps nothing

    struct Marks {
        bool favourite = false;
        std::vector<std::string> tags{}; // in the order of the alphabet, each once
        friend bool operator==(const Marks&, const Marks&) = default;
    };
    [[nodiscard]] const Marks& of(const std::string& key) const;
    // Each saves. They return why that failed, or nothing.
    std::string set_favourite(const std::string& key, bool on);
    // Without the spaces around them; those that are empty or there already do not count.
    std::string set_tags(const std::string& key, const std::vector<std::string>& tags);
    // All tags there are, in the order of the alphabet.
    [[nodiscard]] std::vector<std::string> tags() const;
    // Goes up with each change.
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }

private:
    std::string set(const std::string& key, Marks marks);

    std::filesystem::path file_;
    std::map<std::string, Marks> marks_;
    std::uint64_t version_ = 0;
};

} // namespace evenflow::app
