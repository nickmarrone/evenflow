// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// A small JSON value, reader and writer for the Project document (ADR 0013).
// Internal.
//
// Objects keep their keys in the order they were added, so the writer's
// output is fixed by the code that builds the value (PRJ-3). Numbers keep
// their text, so a 64-bit id or a double is converted exactly once, by the
// code that knows what it is. Each array and object is written one item per
// line, or, if marked one_line, all on one line.

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::engine::json {

// Text that is not JSON. The message gives the line and column.
class ParseError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Member;

class Value {
public:
    enum class Kind : std::uint8_t { null, boolean, number, string, array, object };

    Value() = default; // null

    [[nodiscard]] static Value boolean(bool value);
    // `text` must be a JSON number.
    [[nodiscard]] static Value number_text(std::string text);
    [[nodiscard]] static Value integer(std::uint64_t value);
    // The shortest text that reads back as exactly `value`; finite only.
    [[nodiscard]] static Value number(double value);
    [[nodiscard]] static Value string(std::string value);
    [[nodiscard]] static Value array(bool one_line = false);
    [[nodiscard]] static Value object(bool one_line = false);

    [[nodiscard]] Kind kind() const noexcept { return kind_; }
    [[nodiscard]] bool is_null() const noexcept { return kind_ == Kind::null; }

    // The value as each kind; only valid for that kind.
    [[nodiscard]] bool as_boolean() const noexcept { return boolean_; }
    [[nodiscard]] const std::string& text() const noexcept { return text_; } // number or string
    [[nodiscard]] const std::vector<Value>& items() const noexcept { return items_; }
    [[nodiscard]] std::vector<Value>& items() noexcept { return items_; }
    [[nodiscard]] const std::vector<Member>& members() const noexcept { return members_; }

    // Adds to an array.
    Value& push(Value item);
    // Adds to an object, after the keys already there.
    Value& add(std::string key, Value value);
    // The member of an object with this key, or null if there is none.
    [[nodiscard]] const Value* find(std::string_view key) const noexcept;
    [[nodiscard]] Value* find(std::string_view key) noexcept;

    // Whether the writer puts this array or object on one line.
    [[nodiscard]] bool one_line() const noexcept { return one_line_; }

    // Where the value began in the text it was parsed from, from 1.
    [[nodiscard]] std::size_t line() const noexcept { return line_; }

private:
    friend class Parser;

    Kind kind_ = Kind::null;
    bool boolean_ = false;
    bool one_line_ = false;
    std::size_t line_ = 0;
    std::string text_;
    std::vector<Value> items_;
    std::vector<Member> members_;
};

struct Member {
    std::string key;
    Value value;
};

// The number `text` (as Value::text() holds it) as a whole number from 0 up;
// false if it is not one or does not fit.
[[nodiscard]] bool to_unsigned(std::string_view text, std::uint64_t& value) noexcept;
// The number `text` as the nearest double; false if it is out of range.
[[nodiscard]] bool to_double(std::string_view text, double& value);

// `value` as text: two-space indents, `\n` line endings, and a final newline.
[[nodiscard]] std::string write(const Value& value);

// Parses one JSON value, with nothing but white space around it. Throws
// ParseError. Strings must be UTF-8; keys of one object must differ.
[[nodiscard]] Value parse(std::string_view text);

} // namespace evenflow::engine::json
