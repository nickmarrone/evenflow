// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/control_model.hpp>
#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <utility>
#include <vector>

namespace evenflow::app {

namespace {

std::string_view trim(std::string_view text)
{
    const auto is_space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool equal_ignoring_case(std::string_view a, std::string_view b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x))
               == std::tolower(static_cast<unsigned char>(y));
    });
}

// The multiplier an SI prefix letter stands for, or nothing.
std::optional<double> prefix_scale(char letter)
{
    switch (letter) {
    case 'k': return 1.0e3;
    case 'M': return 1.0e6;
    case 'm': return 1.0e-3;
    case 'u': return 1.0e-6;
    default: return std::nullopt;
    }
}

// Reads the number at the start of `text`, and says how many characters it
// used. Only plain decimal numbers: no hex, "nan", "inf" or exponents, which
// would clash with unit letters.
std::optional<std::pair<double, std::size_t>> read_number(std::string_view text)
{
    std::size_t i = 0;
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
        ++i;
    }
    std::size_t digits = 0;
    bool dot = false;
    while (i < text.size()) {
        const char c = text[i];
        if (std::isdigit(static_cast<unsigned char>(c)) != 0) {
            ++digits;
        } else if (c == '.' && !dot) {
            dot = true;
        } else {
            break;
        }
        ++i;
    }
    if (digits == 0) {
        return std::nullopt;
    }
    const std::string copy(text.substr(0, i));
    const double number = std::strtod(copy.c_str(), nullptr);
    if (!std::isfinite(number)) {
        return std::nullopt;
    }
    return std::pair{number, i};
}

// Between a number and its unit: these sit against it.
const char* gap_before(const std::string& unit)
{
    return unit.empty() || unit == "%" || unit == "\u00b0" || unit == ":1" ? "" : " ";
}

} // namespace

ControlModel::ControlModel(ControlSpec spec) : spec_(std::move(spec)), value_(0.0)
{
    if (spec_.max < spec_.min) {
        std::swap(spec_.min, spec_.max);
    }
    spec_.default_value = std::clamp(spec_.default_value, spec_.min, spec_.max);
    value_ = spec_.default_value;
}

void ControlModel::set_value(double value) noexcept
{
    if (!std::isnan(value)) {
        value_ = std::clamp(value, spec_.min, spec_.max);
    }
}

bool ControlModel::set_text(std::string_view text)
{
    text = trim(text);
    if (spec_.notes) {
        if (const auto pitch = pitch_named(text)) {
            set_value(*pitch);
            return true;
        }
    }
    if (!spec_.min_text.empty() && text.size() >= spec_.min_text.size()
        && equal_ignoring_case(text.substr(0, spec_.min_text.size()), spec_.min_text)) {
        // The lowest value's name, alone or with the unit.
        const std::string_view after = trim(text.substr(spec_.min_text.size()));
        if (after.empty() || equal_ignoring_case(after, spec_.unit)) {
            set_value(spec_.min);
            return true;
        }
    }
    const auto number = read_number(text);
    if (!number) {
        return false;
    }
    const std::string_view rest = trim(text.substr(number->second));

    double scale = 1.0;
    if (spec_.per_sample > 0.0
        && (equal_ignoring_case(rest, "samples") || equal_ignoring_case(rest, "sample")
            || equal_ignoring_case(rest, "smp"))) {
        scale = spec_.per_sample;
    } else if (!rest.empty() && !equal_ignoring_case(rest, spec_.unit)) {
        // Not the bare unit, so a prefix must come first. A unit that itself
        // starts with a prefix letter ("ms") was matched above.
        const auto prefix = prefix_scale(rest.front());
        if (!prefix) {
            return false;
        }
        const std::string_view after = trim(rest.substr(1));
        if (!after.empty() && !equal_ignoring_case(after, spec_.unit)) {
            return false;
        }
        scale = *prefix;
    }

    const double value = number->first * scale / (spec_.share ? 100.0 : 1.0);
    if (!std::isfinite(value)) {
        return false;
    }
    set_value(value);
    return true;
}

std::string ControlModel::display(double value) const
{
    if (spec_.notes) {
        return pitch_name(static_cast<int>(std::lround(std::clamp(value, 0.0, 127.0))));
    }
    if (!spec_.min_text.empty() && value <= spec_.min) {
        return spec_.min_text + gap_before(spec_.unit) + spec_.unit;
    }
    int decimals = std::clamp(spec_.decimals, 0, 9);
    double shown_value = spec_.share ? value * 100.0 : value;
    std::string unit = spec_.unit;
    if (spec_.unit == "Hz" && std::abs(value) >= 1000.0) {
        // Whole kilohertz would hide most of what a drag changes.
        shown_value = value / 1000.0;
        unit = "kHz";
        decimals = 2;
    }
    // snprintf returns the length the text needs, which can exceed any fixed
    // buffer (1e100 has 101 digits), so ask first, then write.
    const int length = std::snprintf(nullptr, 0, "%.*f", decimals, shown_value);
    if (length <= 0) {
        return {};
    }
    std::vector<char> buffer(static_cast<std::size_t>(length) + 1);
    std::snprintf(buffer.data(), buffer.size(), "%.*f", decimals, shown_value);
    std::string text(buffer.data(), static_cast<std::size_t>(length));
    // "-0.0" reads badly.
    if (text.find_first_not_of("-0.") == std::string::npos && text.front() == '-') {
        text.erase(0, 1);
    }
    return text + gap_before(unit) + unit;
}

} // namespace evenflow::app
