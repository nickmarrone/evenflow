// SPDX-License-Identifier: AGPL-3.0-or-later

// Holds tests/ui/controls.md to the app's sources: every control named in them
// is in the list, and every test the list names exists. It reads text only, so
// it runs where the window's tests do not.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

const fs::path source{EVENFLOW_SOURCE_DIR};

std::string text_of(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    REQUIRE(in);
    std::string text{std::istreambuf_iterator<char>(in), {}};
    std::erase(text, '\r');
    return text;
}

// The string literal that starts at `at`, without its quotes and escapes; then
// `at` is past it.
std::string literal(std::string_view text, std::size_t& at)
{
    std::string said;
    for (++at; at < text.size() && text[at] != '"'; ++at) {
        if (text[at] == '\\') {
            ++at;
        }
        said += text[at];
    }
    ++at;
    return said;
}

// What may stand between a call and the name it gives.
std::size_t skip_to_name(std::string_view text, std::size_t at)
{
    constexpr std::array between{std::string_view("juce::String::fromUTF8("),
                                 std::string_view("juce::String(")};
    const auto skip_space = [&] {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\n')) {
            ++at;
        }
    };
    skip_space();
    for (const std::string_view wrapper : between) {
        if (text.substr(at).starts_with(wrapper)) {
            at += wrapper.size();
        }
    }
    skip_space();
    return at;
}

// The names a source file gives to controls: its menus' items, the titles of its
// controls, the texts of its buttons, its commands, choosers and questions.
std::set<std::string> names_in(std::string_view text)
{
    std::set<std::string> names;
    constexpr std::array calls{
        std::string_view("addItem("),     std::string_view("addSubMenu("),
        std::string_view("setTitle("),    std::string_view("setInfo("),
        std::string_view("FileChooser("), std::string_view("FileChooser>("),
        std::string_view("withTitle("),   std::string_view("withButton(")};
    for (const std::string_view call : calls) {
        for (std::size_t at = text.find(call); at != std::string_view::npos;
             at = text.find(call, at + 1)) {
            std::size_t name = skip_to_name(text, at + call.size());
            if (name < text.size() && text[name] == '"') {
                names.insert(literal(text, name));
            }
        }
    }
    // Buttons: juce::TextButton play_{"Play"};
    for (std::size_t at = text.find("Button "); at != std::string_view::npos;
         at = text.find("Button ", at + 1)) {
        const std::size_t brace = text.find_first_of("{;(),=", at);
        if (brace != std::string_view::npos && text.substr(brace).starts_with("{\"")) {
            std::size_t name = brace + 1;
            names.insert(literal(text, name));
        }
    }
    names.erase("");
    return names;
}

// Every string literal of a source file, but those in its comments and its #includes.
std::vector<std::string> literals_in(std::string_view text)
{
    std::vector<std::string> all;
    for (std::size_t at = 0; at < text.size();) {
        if (text.substr(at).starts_with("//") || text[at] == '#') {
            at = std::min(text.find('\n', at), text.size());
        } else if (text[at] == '\''
                   && (at == 0 || text[at - 1] < '0' || text[at - 1] > '9')) { // not in 48'000
            at += at + 1 < text.size() && text[at + 1] == '\\' ? 4U : 3U;
        } else if (text[at] == '"') {
            all.push_back(literal(text, at));
        } else {
            ++at;
        }
    }
    return all;
}

std::string with_shortcuts_spelled(const std::string& key, const std::string& modifiers)
{
    const std::map<std::string, std::string> special{{"juce::KeyPress::spaceKey", "Space"},
                                                     {"juce::KeyPress::returnKey", "Return"},
                                                     {"juce::KeyPress::deleteKey", "Delete"},
                                                     {"juce::KeyPress::backspaceKey", "Backspace"},
                                                     {"juce::KeyPress::leftKey", "Left"},
                                                     {"juce::KeyPress::rightKey", "Right"},
                                                     {"juce::KeyPress::upKey", "Up"},
                                                     {"juce::KeyPress::downKey", "Down"},
                                                     {"juce::KeyPress::pageUpKey", "Page Up"},
                                                     {"juce::KeyPress::pageDownKey", "Page Down"},
                                                     {"juce::KeyPress::homeKey", "Home"},
                                                     {"juce::KeyPress::endKey", "End"}};
    std::string name;
    if (modifiers.find("command") != std::string::npos) {
        name += "Ctrl+";
    }
    if (modifiers.find("altModifier") != std::string::npos) {
        name += "Alt+";
    }
    if (modifiers.find("shiftModifier") != std::string::npos) {
        name += "Shift+";
    }
    if (const auto found = special.find(key); found != special.end()) {
        return name + found->second;
    }
    REQUIRE(key.size() == 3); // 'x'
    const char letter = key[1];
    return name + (letter >= 'a' && letter <= 'z' ? static_cast<char>(letter - 'a' + 'A') : letter);
}

std::set<std::string> shortcuts_in(const std::string& text)
{
    std::set<std::string> shortcuts;
    const std::string call = "addDefaultKeypress(";
    for (std::size_t at = text.find(call); at != std::string::npos; at = text.find(call, at + 1)) {
        const std::size_t key = at + call.size();
        // The comma after the key, which can be a comma itself.
        const std::size_t comma = text.find(',', key + 2);
        shortcuts.insert(with_shortcuts_spelled(
            text.substr(key, comma - key), text.substr(comma, text.find(");", comma) - comma)));
    }
    return shortcuts;
}

struct Row {
    std::vector<std::string> names; // in backticks
    // The same, with what names one control together: `Loop`, `Ctrl+L`; or `Remove` (`X`).
    std::vector<std::vector<std::string>> controls;
    std::vector<std::string> tests;
    std::string none; // why no test works it
};

bool is_shortcut(std::string_view name)
{
    constexpr std::array keys{
        std::string_view("Home"),   std::string_view("End"),   std::string_view("Up"),
        std::string_view("Down"),   std::string_view("Left"),  std::string_view("Right"),
        std::string_view("Return"), std::string_view("Space"), std::string_view("Delete"),
        std::string_view("Backspace"), std::string_view("Page Up"),
        std::string_view("Page Down")};
    constexpr std::array modifiers{std::string_view("Ctrl+"), std::string_view("Shift+"),
                                   std::string_view("Alt+")};
    bool modified = false;
    for (bool more = true; more;) {
        more = false;
        for (const std::string_view modifier : modifiers) {
            if (name.starts_with(modifier)) {
                name.remove_prefix(modifier.size());
                modified = true;
                more = true;
            }
        }
    }
    return (modified && name.size() == 1) || std::ranges::find(keys, name) != keys.end();
}

// The rows of each source file's table.
std::map<std::string, std::vector<Row>> listed()
{
    std::map<std::string, std::vector<Row>> tables;
    std::ifstream in(source / "tests/ui/controls.md");
    REQUIRE(in);
    std::string file;
    for (std::string line; std::getline(in, line);) {
        std::erase(line, '\r');
        if (line.starts_with("## ")) {
            const std::size_t from = line.find("(`") + 2;
            file = line.substr(from, line.find("`)") - from);
            tables[file];
            continue;
        }
        if (!line.starts_with("| ") || line.starts_with("| Control |")
            || line.starts_with("| ---")) {
            continue;
        }
        INFO(line);
        const std::size_t middle = line.find(" | ", 2);
        REQUIRE(middle != std::string::npos);
        REQUIRE(line.ends_with(" |"));
        const std::string controls = line.substr(2, middle - 2);
        std::string tests = line.substr(middle + 3, line.size() - middle - 5);
        Row row;
        for (std::size_t at = controls.find('`'); at != std::string::npos;) {
            const std::size_t end = controls.find('`', at + 1);
            REQUIRE(end != std::string::npos);
            const std::string name = controls.substr(at + 1, end - at - 1);
            const bool in_brackets = at >= 3 && controls.substr(at - 3, 3) == "` ("
                                     && controls.substr(end + 1).starts_with(')');
            if (!row.controls.empty() && (in_brackets || is_shortcut(name))) {
                row.controls.back().push_back(name);
            } else {
                row.controls.push_back({name});
            }
            row.names.push_back(name);
            at = controls.find('`', end + 1);
        }
        if (tests.starts_with("None:")) {
            row.none = tests;
        } else {
            for (std::size_t end = 0; end != std::string::npos;) {
                end = tests.find("; ");
                row.tests.push_back(tests.substr(0, end));
                tests.erase(0, end == std::string::npos ? end : end + 2);
            }
        }
        tables[file].push_back(std::move(row));
    }
    return tables;
}

// Whether a name in the list is the one in the source, which can have more after
// it when the app runs: "Link \"" is listed as: Link "<file>"...
bool fits(const std::string& listed_name, const std::string& name)
{
    if (listed_name == name) {
        return true;
    }
    const std::size_t changing = listed_name.find('<');
    return changing != std::string::npos && changing > 0
           && listed_name.substr(0, changing) == name;
}

std::string lower_case(std::string text)
{
    std::ranges::transform(text, text.begin(), [](char letter) {
        return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
    });
    return text;
}

// The string literals of a piece of code, those the compiler joins joined, each on a line of
// its own and in lower case: tests write their keys so.
std::string said_in(std::string_view code)
{
    std::string said;
    bool joins = false;
    for (std::size_t at = 0; at < code.size();) {
        if (code.substr(at).starts_with("//") || code[at] == '#') {
            at = std::min(code.find('\n', at), code.size());
        } else if (code[at] == '\''
                   && (at == 0 || code[at - 1] < '0' || code[at - 1] > '9')) { // not in 48'000
            at += at + 1 < code.size() && code[at + 1] == '\\' ? 4U : 3U;
            joins = false;
        } else if (code[at] == '"') {
            said += (joins ? "" : "\n") + literal(code, at);
            joins = true;
        } else {
            joins = joins && (code[at] == ' ' || code[at] == '\n');
            ++at;
        }
    }
    return lower_case(said);
}

// What each test says: its own literals, and those its file has before its first test.
// Under no title, what the files without tests say, which every test can use.
std::map<std::string, std::string> said_by_tests()
{
    std::map<std::string, std::string> all;
    for (const auto& entry : fs::recursive_directory_iterator(source / "tests")) {
        const fs::path extension = entry.path().extension();
        const bool helpers = entry.path().parent_path().filename() == "ui";
        if (extension != ".cpp" && !(helpers && extension == ".hpp")) {
            continue;
        }
        const std::string text = text_of(entry.path());
        const std::string call = "\nTEST_CASE(";
        std::size_t at = text.find(call);
        const std::string before = said_in(std::string_view(text).substr(0, at));
        if (at == std::string::npos && helpers) {
            all[""] += before;
        }
        while (at != std::string::npos) {
            const std::size_t end = text.find(call, at + 1);
            std::size_t next = skip_to_name(text, at + call.size());
            std::string title;
            while (next < text.size() && text[next] == '"') {
                title += literal(text, next);
                next = skip_to_name(text, next);
            }
            all[title] += before + said_in(std::string_view(text).substr(next, end - next));
            at = end;
        }
    }
    return all;
}

// Whether every fixed part of a control's name is said: of Map <track> volume, "map " and
// " volume".
bool says(const std::string& said, const std::string& control)
{
    std::string name = lower_case(control);
    while (name.ends_with('.')) { // a menu's item is found without them
        name.pop_back();
    }
    for (std::size_t from = 0; from < name.size();) {
        const std::size_t open = std::min(name.find('<', from), name.size());
        if (said.find(name.substr(from, open - from)) == std::string::npos) {
            return false;
        }
        const std::size_t close = name.find('>', open);
        from = close == std::string::npos ? name.size() : close + 1;
    }
    return true;
}

std::set<std::string> test_titles()
{
    std::set<std::string> titles;
    for (const auto& entry : fs::recursive_directory_iterator(source / "tests")) {
        if (entry.path().extension() != ".cpp") {
            continue;
        }
        const std::string text = text_of(entry.path());
        const std::string call = "TEST_CASE(";
        for (std::size_t at = text.find(call); at != std::string::npos;
             at = text.find(call, at + 1)) {
            std::size_t next = skip_to_name(text, at + call.size());
            std::string title;
            while (next < text.size() && text[next] == '"') {
                title += literal(text, next);
                next = skip_to_name(text, next);
            }
            titles.insert(title);
        }
    }
    return titles;
}

} // namespace

TEST_CASE("Every control of the window has a test", "[app][UI-20][UI-66]")
{
    const auto tables = listed();
    std::map<std::string, std::set<std::string>> in_source;
    for (const auto& entry : fs::directory_iterator(source / "app/src")) {
        const std::string text = text_of(entry.path());
        auto& names = in_source[entry.path().stem().string()];
        names.merge(names_in(text));
        names.merge(shortcuts_in(text));
    }
    REQUIRE(in_source["grid_view"].contains("Add Scene"));
    REQUIRE(in_source["main"].contains("Ctrl+Shift+S"));
    REQUIRE(in_source["transport_bar"].contains("Play"));

    for (const auto& [file, names] : in_source) {
        for (const std::string& name : names) {
            const auto table = tables.find(file);
            const bool found =
                table != tables.end()
                && std::ranges::any_of(table->second, [&name = name](const Row& row) {
                       return std::ranges::any_of(row.names, [&name](const std::string& one) {
                           return fits(one, name);
                       });
                   });
            if (!found) {
                FAIL_CHECK("tests/ui/controls.md does not say which test works `"
                           << name << "` of app/src/" << file);
            }
        }
    }
}

TEST_CASE("Every test the list of controls names exists", "[app][UI-20][UI-38][TEST-7]")
{
    const auto titles = test_titles();
    std::size_t rows = 0;
    for (const auto& [file, table] : listed()) {
        const bool there = fs::exists(source / "app/src" / (file + ".cpp"))
                           || fs::exists(source / "app/src" / (file + ".hpp"));
        if (!there) {
            FAIL_CHECK("there is no app/src/" << file << ".cpp or .hpp");
        }
        for (const Row& row : table) {
            ++rows;
            for (const std::string& test : row.tests) {
                if (!titles.contains(test)) {
                    FAIL_CHECK("there is no test \"" << test << '"');
                }
            }
            // The tests a reason names, in quotes.
            for (std::size_t at = row.none.find('"'); at != std::string::npos;
                 at = row.none.find('"', at)) {
                const std::string test = literal(row.none, at);
                if (!titles.contains(test)) {
                    FAIL_CHECK("there is no test \"" << test << '"');
                }
            }
        }
    }
    CHECK(rows > 50);
}

TEST_CASE("Every control is named by a test that the list says works it", "[app][UI-20][TEST-7]")
{
    const auto said = said_by_tests();
    REQUIRE(said.contains(""));
    REQUIRE(says(said.at("The Grid scrolls"), "Add Scene"));
    REQUIRE_FALSE(says(said.at("The Grid scrolls"), "Unstack"));
    for (const auto& [file, table] : listed()) {
        for (const Row& row : table) {
            std::string words = said.at("");
            std::string tests;
            for (const std::string& test : row.tests) {
                if (const auto found = said.find(test); found != said.end()) {
                    words += found->second;
                }
                tests += "\n  " + test;
            }
            if (row.tests.empty()) {
                continue; // the row says why there is none
            }
            for (const std::vector<std::string>& control : row.controls) {
                if (std::ranges::none_of(control, [&words](const std::string& name) {
                        return says(words, name);
                    })) {
                    FAIL_CHECK("no test that tests/ui/controls.md names for `"
                               << control.front() << "` of app/src/" << file << " says it:"
                               << tests);
                }
            }
        }
    }
}

TEST_CASE("The window says CV for what moves things, and Hardware CV out for a channel",
          "[app][TOOL-46]")
{
    std::size_t files = 0;
    for (const char* const folder : {"app/src", "app/ui/src"}) {
        for (const auto& entry : fs::directory_iterator(source / folder)) {
            const std::string extension = entry.path().extension().string();
            if (extension != ".cpp" && extension != ".hpp") {
                continue;
            }
            ++files;
            for (const std::string& said : literals_in(text_of(entry.path()))) {
                INFO(entry.path().filename().string() << ": " << said);
                CHECK(said.find("CV output") == std::string::npos);
                CHECK(said.find("CV Output") == std::string::npos);
                CHECK(said.find("CV input") == std::string::npos);
                // The tempo that a clip was recorded at is something else.
                const std::size_t word = said.find("Source");
                CHECK((word == std::string::npos || said.find("Source tempo") == word
                       || said.find("Source Tempo") == word));
            }
        }
    }
    CHECK(files > 50);
}
