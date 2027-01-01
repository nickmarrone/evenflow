// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/tuning.hpp>

#include "json.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <system_error>
#include <type_traits>
#include <utility>

namespace evenflow::engine {
namespace {

constexpr int middle_c = 60;
constexpr int concert_a = 69;
constexpr int most_degrees = 4096; // more is no scale, but a wrong file

double cents_between(double from_hz, double to_hz)
{
    return 1200.0 * std::log2(to_hz / from_hz);
}

double equal_hz(int key)
{
    return Tuning::usual_reference * std::exp2((key - concert_a) / 12.0);
}

struct Line {
    std::size_t number = 0;
    std::string_view text;
};

// The lines that are no comments, one after the other. Scala's files can be of any system.
class Lines {
public:
    explicit Lines(std::string_view text) : rest_(text)
    {
        constexpr std::string_view mark = "\xEF\xBB\xBF";
        if (rest_.starts_with(mark)) {
            rest_.remove_prefix(mark.size());
        }
    }

    std::optional<Line> next()
    {
        while (!rest_.empty()) {
            const std::size_t end = std::min(rest_.find_first_of("\r\n"), rest_.size());
            const Line line{++number_, rest_.substr(0, end)};
            const bool pair = rest_.substr(end).starts_with("\r\n");
            rest_.remove_prefix(std::min(end + (pair ? 2 : 1), rest_.size()));
            if (!line.text.starts_with('!')) {
                return line;
            }
        }
        return std::nullopt;
    }
    Line next(const char* what)
    {
        if (const auto line = next()) {
            return *line;
        }
        throw TuningError(number_ + 1, std::string("the file ends before ") + what + ".");
    }

private:
    std::string_view rest_;
    std::size_t number_ = 0;
};

// The first word: what comes after it is for people.
std::string_view word_of(std::string_view line)
{
    constexpr std::string_view blank = " \t";
    const std::size_t from = line.find_first_not_of(blank);
    if (from == std::string_view::npos) {
        return {};
    }
    line.remove_prefix(from);
    return line.substr(0, line.find_first_of(blank));
}

// All of `text`, or nothing.
template <class Number>
std::optional<Number> number_of(std::string_view text)
{
    if (text.starts_with('+')) {
        text.remove_prefix(1);
    }
    Number value{};
    if constexpr (std::is_same_v<Number, double>) {
        // What json::to_double() is for, and no "inf" or "nan".
        if (text.find_first_not_of("0123456789.eE+-") != std::string_view::npos
            || text.find_first_of("0123456789") == std::string_view::npos
            || !json::to_double(text, value)) {
            return std::nullopt;
        }
    } else {
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc{} || end != text.data() + text.size()) {
            return std::nullopt;
        }
    }
    return value;
}

int whole(const Line& line, const char* what, int least, int most)
{
    const auto value = number_of<int>(word_of(line.text));
    if (!value || *value < least || *value > most) {
        throw TuningError(line.number, std::string(what) + " is to be a whole number from "
                                           + std::to_string(least) + " to " + std::to_string(most)
                                           + ".");
    }
    return *value;
}

// A pitch with a point is in cents, and any other is a ratio.
double cents_of(const Line& line)
{
    const std::string_view word = word_of(line.text);
    if (word.find('.') != std::string_view::npos) {
        const auto cents = number_of<double>(word);
        if (cents && std::isfinite(*cents)) {
            return *cents;
        }
        throw TuningError(line.number, "a pitch in cents is to be a number.");
    }
    const std::size_t slash = word.find('/');
    const auto above = number_of<std::int64_t>(word.substr(0, slash));
    const auto below = slash == std::string_view::npos ? std::optional<std::int64_t>(1)
                                                       : number_of<std::int64_t>(word.substr(slash + 1));
    if (!above || !below || *above <= 0 || *below <= 0) {
        throw TuningError(line.number,
                          "a pitch is to be in cents, as 701.955, or a ratio, as 3/2.");
    }
    return 1200.0 * std::log2(static_cast<double>(*above) / static_cast<double>(*below));
}

// How often `by` goes into `value`, downwards, and what is left.
struct Divided {
    int times = 0;
    int rest = 0;
};
Divided divided(int value, int by)
{
    const int rest = ((value % by) + by) % by;
    return {(value - rest) / by, rest};
}

// Where a degree is, in cents above the first.
double cents_at(const ScaleFile& scale, int degree)
{
    const Divided place = divided(degree, static_cast<int>(scale.cents.size()));
    return place.times * scale.cents.back()
           + (place.rest == 0 ? 0.0 : scale.cents[static_cast<std::size_t>(place.rest) - 1]);
}

// The degree that a key plays, if any.
std::optional<int> degree_of(const ScaleFile& scale, const KeyboardMapping& mapping, int key)
{
    if (mapping.degrees.empty()) {
        return key - mapping.middle;
    }
    const Divided place = divided(key - mapping.middle, static_cast<int>(mapping.degrees.size()));
    const std::optional<int> degree = mapping.degrees[static_cast<std::size_t>(place.rest)];
    if (!degree) {
        return std::nullopt;
    }
    const int octave = mapping.octave_degree != 0 ? mapping.octave_degree
                                                  : static_cast<int>(scale.cents.size());
    return *degree + place.times * octave;
}

} // namespace

ScaleFile read_scale_file(std::string_view text)
{
    Lines lines(text);
    ScaleFile scale;
    scale.description = std::string(lines.next("its description").text);
    const int count = whole(lines.next("the number of its notes"), "the number of notes", 1,
                            most_degrees);
    for (int n = 0; n < count; ++n) {
        scale.cents.push_back(cents_of(lines.next("all its notes are there")));
    }
    return scale;
}

KeyboardMapping read_keyboard_mapping(std::string_view text)
{
    constexpr int last_key = MidiNote::max_pitch;
    Lines lines(text);
    KeyboardMapping mapping;
    const int size = whole(lines.next("the size of the map"), "the size of the map", 0, most_degrees);
    mapping.first = whole(lines.next("the first key"), "the first key", 0, last_key);
    mapping.last = whole(lines.next("the last key"), "the last key", 0, last_key);
    mapping.middle = whole(lines.next("the middle key"), "the middle key", 0, last_key);
    mapping.reference_key = whole(lines.next("the reference key"), "the reference key", 0, last_key);
    const Line hertz = lines.next("the reference frequency");
    const auto frequency = number_of<double>(word_of(hertz.text));
    if (!frequency || !std::isfinite(*frequency) || *frequency <= 0.0) {
        throw TuningError(hertz.number, "the reference frequency is to be a number above 0.");
    }
    mapping.reference_hz = *frequency;
    mapping.octave_degree =
        whole(lines.next("the degree of the octave"), "the degree of the octave", 0, most_degrees);
    for (int n = 0; n < size; ++n) {
        const auto line = lines.next();
        if (!line) {
            break; // those at the end that are left out need not be there
        }
        const std::string_view word = word_of(line->text);
        mapping.degrees.push_back(word == "x" || word == "X"
                                      ? std::nullopt
                                      : std::optional(whole(*line, "a degree of the map",
                                                            -most_degrees, most_degrees)));
    }
    mapping.degrees.resize(static_cast<std::size_t>(size));
    return mapping;
}

Tuning::Tuning(double reference_hz) noexcept
{
    if (reference_hz != usual_reference) {
        offsets_.fill(cents_between(usual_reference, reference_hz) / 100.0);
    }
}

Tuning::Tuning(const ScaleFile& scale, const std::optional<KeyboardMapping>& mapping,
               double reference_hz)
{
    const KeyboardMapping keyboard =
        mapping.value_or(KeyboardMapping{.reference_key = middle_c,
                                         .reference_hz = equal_hz(middle_c) * reference_hz
                                                         / usual_reference});
    const auto reference = degree_of(scale, keyboard, keyboard.reference_key);
    if (!reference) {
        throw std::invalid_argument("The reference key of the mapping plays no degree.");
    }
    // Of the first degree, above its own key's pitch in equal temperament.
    const double base = cents_between(equal_hz(0), keyboard.reference_hz)
                        - cents_at(scale, *reference);
    for (int key = 0; key < static_cast<int>(keys); ++key) {
        const auto degree = key >= keyboard.first && key <= keyboard.last
                                ? degree_of(scale, keyboard, key)
                                : std::nullopt;
        const auto place = static_cast<std::size_t>(key);
        if (!degree) {
            silent_.set(place);
            continue;
        }
        const double offset = (base + cents_at(scale, *degree)) / 100.0 - key;
        // What is left of the sums for a note that is where it was is no tuning.
        offsets_[place] = std::abs(offset) < 1e-9 ? 0.0 : offset;
    }
}

double Tuning::frequency(std::uint8_t key) const noexcept
{
    return usual_reference * std::exp2((key - concert_a + offsets_[key]) / 12.0);
}

std::shared_ptr<const Tuning> tuning_of(const TuningSettings& settings)
{
    Tuning tuning = settings.scale
                        ? Tuning(read_scale_file(settings.scale->text),
                                 settings.mapping
                                     ? std::optional(read_keyboard_mapping(settings.mapping->text))
                                     : std::nullopt,
                                 settings.reference_hz)
                        : Tuning(settings.reference_hz);
    return tuning.changes_nothing() ? nullptr : std::make_shared<const Tuning>(std::move(tuning));
}

ChosenTuning::ChosenTuning(TuningSettings settings)
{
    if (!(settings.reference_hz >= Tuning::least_reference
          && settings.reference_hz <= Tuning::most_reference)) {
        throw std::invalid_argument("The reference is from 400 to 480 Hz.");
    }
    if (settings.mapping && !settings.scale) {
        throw std::invalid_argument("A keyboard mapping goes with a scale.");
    }
    tuning_ = tuning_of(settings);
    settings_ = std::make_shared<const TuningSettings>(std::move(settings));
}

bool Tuning::changes_nothing() const noexcept
{
    return silent_.none()
           && std::ranges::all_of(offsets_, [](double offset) { return offset == 0.0; });
}

} // namespace evenflow::engine
