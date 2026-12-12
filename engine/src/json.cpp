// SPDX-License-Identifier: AGPL-3.0-or-later

#include "json.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string>
#include <system_error>
#include <utility>
#include <version>

#if !(defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L)
#include <cerrno>
#include <clocale>
#include <cstdlib>
#if defined(__APPLE__)
#include <xlocale.h>
#endif
#endif

namespace evenflow::engine::json {

Value Value::boolean(bool value)
{
    Value result;
    result.kind_ = Kind::boolean;
    result.boolean_ = value;
    return result;
}

Value Value::number_text(std::string text)
{
    Value result;
    result.kind_ = Kind::number;
    result.text_ = std::move(text);
    return result;
}

Value Value::integer(std::uint64_t value)
{
    std::array<char, 24> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    (void)error; // 24 characters hold any 64-bit number
    return number_text(std::string(buffer.data(), end));
}

Value Value::number(double value)
{
    if (!std::isfinite(value)) {
        throw std::invalid_argument("json: a number must be finite");
    }
    // Shortest round-trip form, the same on every platform and in every
    // locale. 32 characters hold any double in it.
    std::array<char, 32> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (error != std::errc{}) {
        throw std::invalid_argument("json: a number could not be written");
    }
    return number_text(std::string(buffer.data(), end));
}

Value Value::string(std::string value)
{
    Value result;
    result.kind_ = Kind::string;
    result.text_ = std::move(value);
    return result;
}

Value Value::array(bool one_line)
{
    Value result;
    result.kind_ = Kind::array;
    result.one_line_ = one_line;
    return result;
}

Value Value::object(bool one_line)
{
    Value result;
    result.kind_ = Kind::object;
    result.one_line_ = one_line;
    return result;
}

Value& Value::push(Value item)
{
    items_.push_back(std::move(item));
    return items_.back();
}

Value& Value::add(std::string key, Value value)
{
    members_.push_back(Member{.key = std::move(key), .value = std::move(value)});
    return members_.back().value;
}

const Value* Value::find(std::string_view key) const noexcept
{
    for (const Member& member : members_) {
        if (member.key == key) {
            return &member.value;
        }
    }
    return nullptr;
}

Value* Value::find(std::string_view key) noexcept
{
    for (Member& member : members_) {
        if (member.key == key) {
            return &member.value;
        }
    }
    return nullptr;
}

bool to_unsigned(std::string_view text, std::uint64_t& value) noexcept
{
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

bool to_double(std::string_view text, double& value)
{
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
#else
    // Standard libraries without floating-point from_chars (Apple's libc++):
    // strtod_l in the "C" locale reads '.' as the decimal point whatever the
    // user's locale, and rounds correctly. A stream will not do: it refuses
    // any value that underflows, subnormals included. The text has already
    // passed the JSON number grammar, so strtod sees no hex, inf or spaces.
    static const locale_t c_locale = newlocale(LC_NUMERIC_MASK, "C", nullptr);
    if (c_locale == nullptr) {
        return false;
    }
    const std::string terminated(text);
    char* end = nullptr;
    errno = 0;
    const double read = strtod_l(terminated.c_str(), &end, c_locale);
    if (end != terminated.c_str() + terminated.size() || !std::isfinite(read)) {
        return false;
    }
    // Underflow reports ERANGE for subnormals too, which read back exactly;
    // refuse only what was rounded away to zero, as from_chars does.
    if (errno == ERANGE && read == 0.0) {
        return false;
    }
    value = read;
    return true;
#endif
}

namespace {

void write_string(std::string& out, std::string_view text)
{
    static constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out += "\\u00";
                out += hex[static_cast<unsigned char>(c) >> 4];
                out += hex[static_cast<unsigned char>(c) & 0xf];
            } else {
                out += c; // UTF-8 is written as it is
            }
        }
    }
    out += '"';
}

void write_value(std::string& out, const Value& value, std::size_t indent, bool one_line)
{
    switch (value.kind()) {
    case Value::Kind::null: out += "null"; return;
    case Value::Kind::boolean: out += value.as_boolean() ? "true" : "false"; return;
    case Value::Kind::number: out += value.text(); return;
    case Value::Kind::string: write_string(out, value.text()); return;
    case Value::Kind::array:
    case Value::Kind::object: break;
    }

    const bool is_array = value.kind() == Value::Kind::array;
    const std::size_t count = is_array ? value.items().size() : value.members().size();
    out += is_array ? '[' : '{';
    if (count == 0) {
        out += is_array ? ']' : '}';
        return;
    }
    one_line = one_line || value.one_line();
    for (std::size_t n = 0; n < count; ++n) {
        if (one_line) {
            if (n != 0) {
                out += ", ";
            }
        } else {
            out += n == 0 ? "\n" : ",\n";
            out.append(indent + 2, ' ');
        }
        if (is_array) {
            write_value(out, value.items()[n], indent + 2, one_line);
        } else {
            write_string(out, value.members()[n].key);
            out += ": ";
            write_value(out, value.members()[n].value, indent + 2, one_line);
        }
    }
    if (!one_line) {
        out += '\n';
        out.append(indent, ' ');
    }
    out += is_array ? ']' : '}';
}

} // namespace

std::string write(const Value& value)
{
    std::string out;
    write_value(out, value, 0, false);
    out += '\n';
    return out;
}

// Reads JSON (RFC 8259) strictly: no comments, no trailing commas, no
// duplicate keys, strings in valid UTF-8.
class Parser {
public:
    explicit Parser(std::string_view text) : text_(text)
    {
        // A byte order mark some editors add.
        if (text_.starts_with("\xEF\xBB\xBF")) {
            at_ = 3;
            line_start_ = 3;
        }
    }

    Value parse_document()
    {
        skip_space();
        Value value = parse_value(0);
        skip_space();
        if (at_ != text_.size()) {
            fail("unexpected text after the document");
        }
        return value;
    }

private:
    // Deep enough for any Project; shallow enough never to exhaust the stack.
    static constexpr int max_depth = 64;

    [[noreturn]] void fail(const std::string& message) const
    {
        throw ParseError("line " + std::to_string(line_) + ", column " +
                         std::to_string(at_ - line_start_ + 1) + ": " + message);
    }

    [[nodiscard]] bool done() const noexcept { return at_ >= text_.size(); }
    [[nodiscard]] char peek() const noexcept { return done() ? '\0' : text_[at_]; }

    void skip_space()
    {
        while (!done()) {
            const char c = text_[at_];
            if (c == '\n') {
                ++line_;
                line_start_ = at_ + 1;
            } else if (c != ' ' && c != '\t' && c != '\r') {
                return;
            }
            ++at_;
        }
    }

    void expect(char c)
    {
        if (peek() != c) {
            fail(std::string("expected '") + c + "'");
        }
        ++at_;
    }

    void expect_word(std::string_view word)
    {
        if (text_.substr(at_, word.size()) != word) {
            fail("expected a value");
        }
        at_ += word.size();
    }

    Value parse_value(int depth)
    {
        if (depth > max_depth) {
            fail("values are nested too deeply");
        }
        const std::size_t line = line_;
        Value value;
        switch (peek()) {
        case '{': value = parse_object(depth); break;
        case '[': value = parse_array(depth); break;
        case '"': value = Value::string(parse_string()); break;
        case 't': expect_word("true"); value = Value::boolean(true); break;
        case 'f': expect_word("false"); value = Value::boolean(false); break;
        case 'n': expect_word("null"); break;
        default:
            if (peek() == '-' || (peek() >= '0' && peek() <= '9')) {
                value = Value::number_text(parse_number());
            } else {
                fail(done() ? "the document ends where a value should be" : "expected a value");
            }
        }
        value.line_ = line;
        return value;
    }

    Value parse_object(int depth)
    {
        Value object = Value::object();
        expect('{');
        skip_space();
        if (peek() == '}') {
            ++at_;
            return object;
        }
        while (true) {
            skip_space();
            if (peek() != '"') {
                fail("expected a key in quotes");
            }
            std::string key = parse_string();
            if (object.find(key) != nullptr) {
                fail("the key \"" + key + "\" appears twice");
            }
            skip_space();
            expect(':');
            skip_space();
            object.add(std::move(key), parse_value(depth + 1));
            skip_space();
            if (peek() == ',') {
                ++at_;
                continue;
            }
            expect('}');
            return object;
        }
    }

    Value parse_array(int depth)
    {
        Value array = Value::array();
        expect('[');
        skip_space();
        if (peek() == ']') {
            ++at_;
            return array;
        }
        while (true) {
            skip_space();
            array.push(parse_value(depth + 1));
            skip_space();
            if (peek() == ',') {
                ++at_;
                continue;
            }
            expect(']');
            return array;
        }
    }

    bool digits()
    {
        const std::size_t start = at_;
        while (peek() >= '0' && peek() <= '9') {
            ++at_;
        }
        return at_ != start;
    }

    std::string parse_number()
    {
        const std::size_t start = at_;
        if (peek() == '-') {
            ++at_;
        }
        if (peek() == '0') {
            ++at_;
        } else if (!digits()) {
            fail("a number needs digits");
        }
        if (peek() == '.') {
            ++at_;
            if (!digits()) {
                fail("a number needs digits after its point");
            }
        }
        if (peek() == 'e' || peek() == 'E') {
            ++at_;
            if (peek() == '+' || peek() == '-') {
                ++at_;
            }
            if (!digits()) {
                fail("a number needs digits in its exponent");
            }
        }
        return std::string(text_.substr(start, at_ - start));
    }

    unsigned hex_digit()
    {
        const char c = peek();
        ++at_;
        if (c >= '0' && c <= '9') {
            return static_cast<unsigned>(c - '0');
        }
        if (c >= 'a' && c <= 'f') {
            return static_cast<unsigned>(c - 'a' + 10);
        }
        if (c >= 'A' && c <= 'F') {
            return static_cast<unsigned>(c - 'A' + 10);
        }
        --at_;
        fail("expected four hex digits after \\u");
    }

    unsigned hex4()
    {
        unsigned value = 0;
        for (int n = 0; n < 4; ++n) {
            value = value * 16 + hex_digit();
        }
        return value;
    }

    static void append_utf8(std::string& out, std::uint32_t code)
    {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    // One escape after the backslash, appended to `out`.
    void parse_escape(std::string& out)
    {
        const char c = peek();
        ++at_;
        switch (c) {
        case '"': out += '"'; return;
        case '\\': out += '\\'; return;
        case '/': out += '/'; return;
        case 'b': out += '\b'; return;
        case 'f': out += '\f'; return;
        case 'n': out += '\n'; return;
        case 'r': out += '\r'; return;
        case 't': out += '\t'; return;
        case 'u': break;
        default: --at_; fail("not a valid escape");
        }
        std::uint32_t code = hex4();
        if (code >= 0xDC00 && code <= 0xDFFF) {
            fail("a low surrogate without a high one");
        }
        if (code >= 0xD800 && code <= 0xDBFF) {
            if (text_.substr(at_, 2) != "\\u") {
                fail("a high surrogate without a low one");
            }
            at_ += 2;
            const std::uint32_t low = hex4();
            if (low < 0xDC00 || low > 0xDFFF) {
                fail("a high surrogate without a low one");
            }
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        }
        append_utf8(out, code);
    }

    // One UTF-8 sequence starting with a byte of 0x80 or more, checked and
    // appended to `out`.
    void parse_utf8(std::string& out)
    {
        const auto lead = static_cast<unsigned char>(text_[at_]);
        std::size_t length = 0;
        std::uint32_t code = 0;
        std::uint32_t least = 0;
        if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
            code = lead & 0x1Fu;
            least = 0x80;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            code = lead & 0x0Fu;
            least = 0x800;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            code = lead & 0x07u;
            least = 0x10000;
        } else {
            fail("text that is not UTF-8");
        }
        if (at_ + length > text_.size()) {
            fail("text that is not UTF-8");
        }
        for (std::size_t n = 1; n < length; ++n) {
            const auto next = static_cast<unsigned char>(text_[at_ + n]);
            if ((next & 0xC0) != 0x80) {
                fail("text that is not UTF-8");
            }
            code = (code << 6) | (next & 0x3Fu);
        }
        if (code < least || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
            fail("text that is not UTF-8");
        }
        out.append(text_.substr(at_, length));
        at_ += length;
    }

    std::string parse_string()
    {
        expect('"');
        std::string out;
        while (true) {
            if (done()) {
                fail("a string is not closed");
            }
            const char c = text_[at_];
            if (c == '"') {
                ++at_;
                return out;
            }
            if (c == '\\') {
                ++at_;
                parse_escape(out);
            } else if (static_cast<unsigned char>(c) < 0x20) {
                fail("a control character inside a string");
            } else if (static_cast<unsigned char>(c) >= 0x80) {
                parse_utf8(out);
            } else {
                out += c;
                ++at_;
            }
        }
    }

    std::string_view text_;
    std::size_t at_ = 0;
    std::size_t line_ = 1;
    std::size_t line_start_ = 0;
};

Value parse(std::string_view text)
{
    return Parser(text).parse_document();
}

} // namespace evenflow::engine::json
