// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::app {

// Finds things by parts of names, folder names, tags, makers and kinds (BRW-3).
class BrowserSearch {
public:
    void clear() { items_.clear(); }
    void reserve(std::size_t count) { items_.reserve(count); }
    // `name` counts for more than what else is known of it. Items are numbered from 0 on.
    void add(std::string_view name, std::string_view others);
    [[nodiscard]] std::size_t size() const noexcept { return items_.size(); }

    // The items that have every word of the query somewhere, whatever the case and the accents:
    // first those whose name begins with the query, then those with all of it in the name, then
    // the others, each in the order they were added in. Without a word, all of them.
    [[nodiscard]] std::vector<std::size_t> find(std::string_view query) const;

private:
    struct Item {
        std::string text; // the name, and the rest after it
        std::size_t name = 0; // how long the name is
    };
    std::vector<Item> items_;
};

// The text as it is compared: without case and accents, as far as European letters go.
[[nodiscard]] std::string search_text(std::string_view text);

} // namespace evenflow::app
