// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/browser_search.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace evenflow::app {
namespace {

using namespace std::string_view_literals;

// What U+00C0 to U+00FF are without case and accents; '\0' for those that are no letters.
constexpr std::string_view latin_1 = "aaaaaaaceeeeiiiidnooooo\0ouuuuyts"
                                     "aaaaaaaceeeeiiiidnooooo\0ouuuuyty"sv;
static_assert(latin_1.size() == 64);
// And U+0100 to U+017F.
constexpr std::string_view latin_a = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllll"
                                     "nnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
static_assert(latin_a.size() == 128);

} // namespace

std::string search_text(std::string_view text)
{
    std::string plain;
    plain.reserve(text.size());
    for (std::size_t n = 0; n < text.size(); ++n) {
        const auto byte = static_cast<unsigned char>(text[n]);
        if (byte >= 'A' && byte <= 'Z') {
            plain += static_cast<char>(byte - 'A' + 'a');
            continue;
        }
        if (byte >= 0xc3 && byte <= 0xc5 && n + 1 < text.size()) {
            const std::uint32_t code =
                (byte & 0x1fU) << 6 | (static_cast<unsigned char>(text[n + 1]) & 0x3fU);
            const char letter = code >= 0x100 ? latin_a[code - 0x100] : latin_1[code - 0xc0];
            if (letter != '\0') {
                plain += letter;
                ++n;
                continue;
            }
        }
        plain += static_cast<char>(byte);
    }
    return plain;
}

void BrowserSearch::add(std::string_view name, std::string_view others)
{
    Item item{.text = search_text(name)};
    item.name = item.text.size();
    item.text += '\n'; // which no query has
    item.text += search_text(others);
    items_.push_back(std::move(item));
}

std::vector<std::size_t> BrowserSearch::find(std::string_view query) const
{
    const std::string plain = search_text(query);
    std::vector<std::string_view> words;
    for (std::size_t from = plain.find_first_not_of(' '); from != std::string::npos;) {
        const std::size_t to = std::min(plain.find(' ', from), plain.size());
        words.push_back(std::string_view(plain).substr(from, to - from));
        from = plain.find_first_not_of(' ', to);
    }
    // The longest first: it is in the fewest, so that most are passed over at once.
    std::ranges::stable_sort(words, std::ranges::greater{}, &std::string_view::size);
    const std::size_t begins = plain.find_first_not_of(' ');
    const std::string_view whole =
        begins == std::string::npos
            ? std::string_view()
            : std::string_view(plain).substr(begins, plain.find_last_not_of(' ') - begins + 1);

    std::array<std::vector<std::size_t>, 3> found;
    for (std::size_t n = 0; n < items_.size(); ++n) {
        const std::string_view text = items_[n].text;
        if (!std::ranges::all_of(words, [text](std::string_view word) {
                return text.find(word) != std::string_view::npos;
            })) {
            continue;
        }
        const std::string_view name = text.substr(0, items_[n].name);
        found[words.empty() || name.starts_with(whole)           ? 0
              : std::ranges::all_of(words, [name](std::string_view word) {
                    return name.find(word) != std::string_view::npos;
                }) ? 1
                   : 2]
            .push_back(n);
    }
    std::vector<std::size_t> all = std::move(found[0]);
    all.insert(all.end(), found[1].begin(), found[1].end());
    all.insert(all.end(), found[2].begin(), found[2].end());
    return all;
}

} // namespace evenflow::app
