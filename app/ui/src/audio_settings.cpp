// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/audio_settings.hpp>

#include "settings_text.hpp"

#include "plain_text.hpp"

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/metronome.hpp>
#include <evenflow/engine/worker_pool.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <limits>
#include <locale>
#include <set>
#include <sstream>

namespace evenflow::app {

namespace {

constexpr SettingsFormat file_format{"evenflow-audio-settings", 1, "audio settings"};

bool parse_uint(std::string_view text, std::uint64_t& value)
{
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

// The number of a channel, as far as it can be one of a device's.
bool parse_channel(std::string_view text, std::uint64_t& value)
{
    return parse_uint(text, value) && value <= std::numeric_limits<std::uint16_t>::max();
}

std::string exact_text(double value)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    out << value;
    return out.str();
}

bool parse_double(std::string_view text, double& value)
{
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    in >> value;
    return !in.fail() && in.eof() && std::isfinite(value);
}

void write_layout(std::ostringstream& out, std::string_view key, const ChannelLayout& layout)
{
    out << key << "_count\t" << layout.count() << '\n';
    for (const auto& name : layout.names()) {
        out << key << '\t' << escape(name) << '\n';
    }
    for (const auto& pair : layout.pairs()) {
        out << key << "_pair\t" << pair.left << '\t' << pair.right << '\t' << escape(pair.name)
            << '\n';
    }
    for (const auto& mark : layout.cv_marks()) {
        out << key << "_cv\t" << mark.channel << '\t' << exact_text(mark.span_volts)
            << (mark.passes == engine::CvInputPasses::changes_only ? "\tchanges" : "") << '\n';
    }
}

// What a settings file said about one direction's channels.
struct LayoutParts {
    bool given = false;
    std::vector<std::string> names;
    std::vector<StereoPair> pairs;
    std::vector<CvMark> cv_marks;
};

} // namespace

// ---- Rates and buffer sizes ---------------------------------------------------

bool is_supported_sample_rate(double rate) noexcept
{
    return std::ranges::any_of(supported_sample_rates,
                               [rate](std::uint32_t supported) { return rate == supported; });
}

bool is_supported_buffer_size(std::uint32_t frames) noexcept
{
    return frames >= min_buffer_frames && frames <= max_buffer_frames;
}

std::vector<double> supported_rates_among(std::span<const double> offered)
{
    std::vector<double> rates;
    std::ranges::copy_if(offered, std::back_inserter(rates), is_supported_sample_rate);
    std::ranges::sort(rates);
    rates.erase(std::ranges::unique(rates).begin(), rates.end());
    return rates;
}

std::vector<std::uint32_t> supported_buffer_sizes_among(std::span<const std::uint32_t> offered)
{
    std::vector<std::uint32_t> sizes;
    std::ranges::copy_if(offered, std::back_inserter(sizes), is_supported_buffer_size);
    std::ranges::sort(sizes);
    sizes.erase(std::ranges::unique(sizes).begin(), sizes.end());
    return sizes;
}

// ---- ChannelLayout ------------------------------------------------------------

ChannelLayout::ChannelLayout(std::string_view prefix, std::size_t count)
{
    set_count(count, prefix);
}

std::vector<std::string> ChannelLayout::selectable_names() const
{
    std::vector<std::string> names;
    for (engine::HardwareOutput& output : hardware_channels()) {
        names.push_back(std::move(output.name));
    }
    return names;
}

bool ChannelLayout::is_paired(std::size_t channel) const noexcept
{
    return std::ranges::any_of(pairs_, [channel](const StereoPair& pair) {
        return pair.left == channel || pair.right == channel;
    });
}

bool ChannelLayout::name_is_free(std::string_view name, std::size_t except_channel,
                                 std::size_t except_pair) const
{
    for (std::size_t i = 0; i < names_.size(); ++i) {
        if (i != except_channel && names_[i] == name) {
            return false;
        }
    }
    for (std::size_t i = 0; i < pairs_.size(); ++i) {
        if (i != except_pair && pairs_[i].name == name) {
            return false;
        }
    }
    return true;
}

void ChannelLayout::set_count(std::size_t count, std::string_view prefix)
{
    if (count < names_.size()) {
        names_.resize(count);
        std::erase_if(pairs_, [count](const StereoPair& pair) {
            return pair.left >= count || pair.right >= count;
        });
        std::erase_if(cv_marks_, [count](const CvMark& mark) { return mark.channel >= count; });
        return;
    }
    const std::size_t none = static_cast<std::size_t>(-1);
    while (names_.size() < count) {
        std::size_t number = names_.size() + 1;
        std::string name;
        do {
            name = std::string(prefix) + " " + std::to_string(number++);
        } while (!name_is_free(name, none, none));
        names_.push_back(std::move(name));
    }
}

bool ChannelLayout::rename_channel(std::size_t channel, std::string_view name)
{
    const std::string trimmed_name(trimmed(name));
    if (channel >= names_.size() || trimmed_name.empty()
        || !name_is_free(trimmed_name, channel, static_cast<std::size_t>(-1))) {
        return false;
    }
    names_[channel] = trimmed_name;
    return true;
}

bool ChannelLayout::rename_pair(std::size_t pair, std::string_view name)
{
    const std::string trimmed_name(trimmed(name));
    if (pair >= pairs_.size() || trimmed_name.empty()
        || !name_is_free(trimmed_name, static_cast<std::size_t>(-1), pair)) {
        return false;
    }
    pairs_[pair].name = trimmed_name;
    return true;
}

bool ChannelLayout::make_pair(std::size_t left, std::size_t right, std::string_view name)
{
    const std::string trimmed_name(trimmed(name));
    const std::size_t none = static_cast<std::size_t>(-1);
    if (left == right || left >= names_.size() || right >= names_.size() || is_paired(left)
        || is_paired(right) || is_cv(left) || is_cv(right)
        || trimmed_name.empty() || !name_is_free(trimmed_name, none, none)) {
        return false;
    }
    pairs_.push_back({trimmed_name, left, right});
    return true;
}

bool ChannelLayout::mark_cv(std::size_t channel, double span_volts)
{
    if (channel >= names_.size() || is_paired(channel) || !std::isfinite(span_volts)
        || span_volts <= 0.0) {
        return false;
    }
    const auto at = std::ranges::lower_bound(cv_marks_, channel, {}, &CvMark::channel);
    if (at != cv_marks_.end() && at->channel == channel) {
        at->span_volts = span_volts;
    } else {
        cv_marks_.insert(at, CvMark{.channel = channel, .span_volts = span_volts});
    }
    return true;
}

void ChannelLayout::clear_cv(std::size_t channel)
{
    std::erase_if(cv_marks_, [channel](const CvMark& mark) { return mark.channel == channel; });
}

bool ChannelLayout::is_cv(std::size_t channel) const noexcept
{
    return cv_span(channel).has_value();
}

std::optional<double> ChannelLayout::cv_span(std::size_t channel) const noexcept
{
    const auto found = std::ranges::find(cv_marks_, channel, &CvMark::channel);
    return found != cv_marks_.end() ? std::optional<double>(found->span_volts) : std::nullopt;
}

void ChannelLayout::set_cv_passes(std::size_t channel, engine::CvInputPasses passes)
{
    const auto found = std::ranges::find(cv_marks_, channel, &CvMark::channel);
    if (found != cv_marks_.end()) {
        found->passes = passes;
    }
}

engine::CvInputPasses ChannelLayout::cv_passes(std::size_t channel) const noexcept
{
    const auto found = std::ranges::find(cv_marks_, channel, &CvMark::channel);
    return found != cv_marks_.end() ? found->passes : engine::CvInputPasses::steady_voltages;
}

std::vector<engine::CvInput> ChannelLayout::cv_inputs() const
{
    std::vector<engine::CvInput> inputs;
    for (const CvMark& mark : cv_marks_) {
        inputs.push_back({.name = names_[mark.channel],
                          .channel = static_cast<std::uint32_t>(mark.channel),
                          .span_volts = mark.span_volts,
                          .passes = mark.passes});
    }
    return inputs;
}

std::vector<engine::CvOutput> ChannelLayout::cv_outputs() const
{
    std::vector<engine::CvOutput> outputs;
    for (const auto& mark : cv_marks_) {
        outputs.push_back({names_[mark.channel], static_cast<std::uint32_t>(mark.channel),
                           mark.span_volts});
    }
    return outputs;
}

std::vector<engine::HardwareOutput> ChannelLayout::hardware_channels() const
{
    std::vector<engine::HardwareOutput> outputs;
    for (std::size_t channel = 0; channel < names_.size(); ++channel) {
        const auto pair = std::ranges::find(pairs_, channel, &StereoPair::left);
        if (pair != pairs_.end()) {
            outputs.push_back({.name = pair->name,
                               .left = static_cast<std::uint32_t>(pair->left),
                               .right = static_cast<std::uint32_t>(pair->right)});
        } else if (!is_paired(channel) && !is_cv(channel)) {
            outputs.push_back({.name = names_[channel],
                               .left = static_cast<std::uint32_t>(channel),
                               .right = {}});
        }
    }
    return outputs;
}

void ChannelLayout::remove_pair(std::size_t pair)
{
    if (pair < pairs_.size()) {
        pairs_.erase(pairs_.begin() + static_cast<std::ptrdiff_t>(pair));
    }
}

std::optional<std::string> ChannelLayout::problem() const
{
    std::vector<std::string> seen;
    const auto note = [&](const std::string& name) -> std::optional<std::string> {
        if (name.empty()) {
            return "a channel or pair has no name";
        }
        if (std::ranges::find(seen, name) != seen.end()) {
            return "the name \"" + name + "\" is used twice";
        }
        seen.push_back(name);
        return std::nullopt;
    };
    for (const auto& name : names_) {
        if (auto found = note(name)) {
            return found;
        }
    }
    std::vector<bool> used(names_.size(), false);
    for (const auto& pair : pairs_) {
        if (auto found = note(pair.name)) {
            return found;
        }
        if (pair.left == pair.right || pair.left >= names_.size() || pair.right >= names_.size()) {
            return "the pair \"" + pair.name + "\" does not name two channels";
        }
        if (used[pair.left] || used[pair.right]) {
            return "a channel is in two pairs (\"" + pair.name + "\")";
        }
        used[pair.left] = used[pair.right] = true;
    }
    for (std::size_t i = 0; i < cv_marks_.size(); ++i) {
        const CvMark& mark = cv_marks_[i];
        if (mark.channel >= names_.size()) {
            return "a Hardware CV out or in is not a channel";
        }
        if (!std::isfinite(mark.span_volts) || mark.span_volts <= 0.0) {
            return "the span of \"" + names_[mark.channel] + "\" is not a positive voltage";
        }
        if (i > 0 && cv_marks_[i - 1].channel >= mark.channel) {
            return "\"" + names_[mark.channel] + "\" is marked as CV twice";
        }
        if (used[mark.channel]) {
            return "\"" + names_[mark.channel] + "\" is CV and in a pair";
        }
    }
    return std::nullopt;
}

// ---- AudioSettings ------------------------------------------------------------

AudioSettings::AudioSettings()
{
    // A stereo Main pair from the start, so a track has somewhere to go.
    outputs.rename_channel(0, "Main L");
    outputs.rename_channel(1, "Main R");
    outputs.make_pair(0, 1, "Main");
}

engine::CvCalibration AudioSettings::calibration_of(std::string_view name, bool is_input) const
{
    for (const auto& entry : cv_calibrations) {
        if (entry.device == device && entry.output == name && entry.is_input == is_input) {
            return entry.calibration;
        }
    }
    return {};
}

bool AudioSettings::keep_calibration(std::string_view name, bool is_input,
                                     const engine::CvCalibration& calibration)
{
    if (!engine::is_valid(calibration)) {
        return false;
    }
    for (auto& entry : cv_calibrations) {
        if (entry.device == device && entry.output == name && entry.is_input == is_input) {
            entry.calibration = calibration;
            return true;
        }
    }
    cv_calibrations.push_back({device, std::string(name), calibration, is_input});
    return true;
}

engine::CvCalibration AudioSettings::cv_calibration(std::string_view output) const
{
    return calibration_of(output, false);
}

bool AudioSettings::set_cv_calibration(std::string_view output,
                                       const engine::CvCalibration& calibration)
{
    return keep_calibration(output, false, calibration);
}

engine::CvCalibration AudioSettings::cv_input_calibration(std::string_view input) const
{
    return calibration_of(input, true);
}

bool AudioSettings::set_cv_input_calibration(std::string_view input,
                                             const engine::CvCalibration& calibration)
{
    return keep_calibration(input, true, calibration);
}

std::vector<engine::PitchTable> AudioSettings::pitch_tables_of(std::string_view output) const
{
    std::vector<engine::PitchTable> tables;
    for (const PitchTableEntry& entry : pitch_tables) {
        if (entry.device == device && entry.output == output) {
            tables.push_back(entry.table);
        }
    }
    return tables;
}

bool AudioSettings::set_pitch_table(std::string_view output, const engine::PitchTable& table)
{
    if (!engine::is_valid(table)) {
        return false;
    }
    for (PitchTableEntry& entry : pitch_tables) {
        if (entry.device == device && entry.output == output && entry.table.name == table.name) {
            entry.table = table;
            return true;
        }
    }
    pitch_tables.push_back({device, std::string(output), table});
    return true;
}

std::string AudioSettings::rename_pitch_table(std::string_view output, const std::string& from,
                                              const std::string& to)
{
    const auto named = [&](const std::string& name) {
        return std::ranges::find_if(pitch_tables, [&](const PitchTableEntry& entry) {
            return entry.device == device && entry.output == output && entry.table.name == name;
        });
    };
    const auto found = named(from);
    if (found == pitch_tables.end()) {
        return "That pitch table is no longer there.";
    }
    if (from != to && named(to) != pitch_tables.end()) {
        return "There is another pitch table \"" + to + "\" already.";
    }
    engine::PitchTable renamed = found->table;
    renamed.name = to;
    if (!engine::is_valid(renamed)) {
        return "A pitch table cannot be called that.";
    }
    found->table = std::move(renamed);
    return {};
}

std::string AudioSettings::remove_pitch_table(std::string_view output, const std::string& name)
{
    const auto gone = std::erase_if(pitch_tables, [&](const PitchTableEntry& entry) {
        return entry.device == device && entry.output == output && entry.table.name == name;
    });
    return gone > 0 ? std::string() : "That pitch table is no longer there.";
}

std::optional<LatencyCorrection> AudioSettings::latency_correction(double rate,
                                                                   std::uint32_t frames) const
{
    std::optional<LatencyCorrection> nearest;
    double least = 0.0;
    for (const LatencyCorrection& each : latency_corrections) {
        if (each.device != device) {
            continue;
        }
        // The converters' part goes by the rate, so that counts first.
        const double away =
            100.0 * std::fabs(std::log2(each.sample_rate / rate))
            + std::fabs(std::log2(static_cast<double>(each.buffer_frames) / frames));
        if (!nearest || away < least) {
            nearest = each;
            least = away;
        }
    }
    return nearest;
}

namespace {

bool is_valid(const LatencyCorrection& correction) noexcept
{
    // `<=` also refuses NaN.
    return std::fabs(correction.ms) <= LatencyCorrection::max_ms && correction.buffer_frames > 0
           && std::isfinite(correction.sample_rate) && correction.sample_rate > 0.0;
}

bool same_place(const LatencyCorrection& one, const LatencyCorrection& other) noexcept
{
    return one.device == other.device && one.sample_rate == other.sample_rate
           && one.buffer_frames == other.buffer_frames;
}

} // namespace

bool AudioSettings::set_latency_correction(double rate, std::uint32_t frames, double ms)
{
    const LatencyCorrection made{
        .device = device, .sample_rate = rate, .buffer_frames = frames, .ms = ms};
    if (!is_valid(made)) {
        return false;
    }
    std::erase_if(latency_corrections,
                  [&](const LatencyCorrection& each) { return same_place(each, made); });
    latency_corrections.push_back(made);
    return true;
}

std::vector<engine::CvOutput> AudioSettings::cv_outputs() const
{
    auto outputs_by_name = this->outputs.cv_outputs();
    for (auto& output : outputs_by_name) {
        output.calibration = cv_calibration(output.name);
        output.pitch_tables = pitch_tables_of(output.name);
    }
    return outputs_by_name;
}

std::vector<engine::CvInput> AudioSettings::cv_inputs() const
{
    std::vector<engine::CvInput> marked = inputs.cv_inputs();
    for (engine::CvInput& input : marked) {
        input.calibration = cv_input_calibration(input.name);
    }
    return marked;
}

std::optional<engine::CvClockSource> AudioSettings::clock_source() const
{
    if (!cv_clock || !inputs.is_cv(cv_clock->clock)) {
        return std::nullopt;
    }
    const auto named = [this](const std::optional<std::size_t>& channel) {
        return channel && inputs.is_cv(*channel) ? inputs.names()[*channel] : std::string();
    };
    return engine::CvClockSource{.clock = named(cv_clock->clock),
                                 .pulses = cv_clock->pulses,
                                 .reset = named(cv_clock->reset),
                                 .run = named(cv_clock->run),
                                 .starts = cv_clock->starts,
                                 .offset_ms = cv_clock->offset_ms};
}

std::vector<engine::Outboard>
AudioSettings::outboards_at(double rate,
                            const std::function<std::int64_t(std::size_t input)>& round_trip) const
{
    const auto channels = [](const std::vector<std::size_t>& chosen, const ChannelLayout& there) {
        std::vector<std::uint32_t> found;
        for (const std::size_t channel : chosen) {
            if (channel < there.count()) {
                found.push_back(static_cast<std::uint32_t>(channel));
            }
        }
        return found;
    };
    std::vector<engine::Outboard> all;
    for (const Outboard& each : outboards) {
        engine::Outboard made{.name = each.name,
                              .outputs = channels(each.outputs, outputs),
                              .inputs = channels(each.inputs, inputs),
                              .in_time = each.in_time};
        std::ranges::copy_if(each.midi_outputs, std::back_inserter(made.midi_outputs),
                             [this](const std::string& port) {
                                 return std::ranges::count(midi_outputs, port) > 0;
                             });
        std::int64_t trip = 0;
        for (const std::uint32_t input : made.inputs) {
            trip = std::max(trip, round_trip(input));
        }
        made.trip_frames =
            std::max<std::int64_t>(0, trip + std::llround(each.own_ms * rate / 1000.0));
        all.push_back(std::move(made));
    }
    return all;
}

std::vector<engine::HardwareInput> AudioSettings::hardware_inputs() const
{
    std::vector<engine::HardwareInput> made;
    for (engine::HardwareOutput& each : inputs.hardware_channels()) {
        made.push_back({.name = std::move(each.name), .left = each.left, .right = each.right});
    }
    return made;
}

std::vector<engine::HardwareOutput> AudioSettings::hardware_outputs() const
{
    return outputs.hardware_channels();
}

std::vector<StereoPair> AudioSettings::main_output_choices() const
{
    std::vector<StereoPair> choices;
    constexpr engine::MainOutputs first{};
    const auto is_first = [&](const StereoPair& pair) {
        return pair.left == first.left && pair.right == first.right;
    };
    if (!outputs.is_cv(first.left) && !outputs.is_cv(first.right)) {
        const auto pair = std::ranges::find_if(outputs.pairs(), is_first);
        if (pair != outputs.pairs().end()) {
            choices.push_back(*pair);
        } else if (outputs.count() > first.left) {
            std::string name = outputs.names()[first.left];
            if (outputs.count() > first.right) {
                name += " + " + outputs.names()[first.right];
            }
            choices.push_back({std::move(name), first.left, first.right});
        }
    }
    std::ranges::copy_if(outputs.pairs(), std::back_inserter(choices),
                         [&](const StereoPair& pair) { return !is_first(pair); });
    return choices;
}

engine::MainOutputs AudioSettings::main_outputs() const
{
    const bool is_pair = std::ranges::any_of(outputs.pairs(), [this](const StereoPair& pair) {
        return pair.left == main_output.left && pair.right == main_output.right;
    });
    return is_pair ? main_output : engine::MainOutputs{};
}

std::vector<StereoPair> AudioSettings::cue_output_choices() const
{
    const engine::MainOutputs main = main_outputs();
    std::vector<StereoPair> choices = main_output_choices();
    std::erase_if(choices, [&](const StereoPair& pair) {
        return pair.right >= outputs.count() || main.contains(static_cast<std::uint32_t>(pair.left))
               || main.contains(static_cast<std::uint32_t>(pair.right));
    });
    return choices;
}

std::optional<engine::MainOutputs> AudioSettings::cue_outputs() const
{
    if (!cue_output) {
        return std::nullopt;
    }
    const std::vector<StereoPair> choices = cue_output_choices();
    const bool is_choice = std::ranges::any_of(choices, [this](const StereoPair& pair) {
        return pair.left == cue_output->left && pair.right == cue_output->right;
    });
    return is_choice ? cue_output : std::nullopt;
}

std::int32_t AudioSettings::metronome_channel() const
{
    if (metronome_to_cue && cue_outputs()) {
        return engine::Metronome::cue_output;
    }
    if (!metronome_output || *metronome_output >= outputs.count()
        || outputs.is_cv(*metronome_output)) {
        return engine::Metronome::main_output;
    }
    return static_cast<std::int32_t>(*metronome_output);
}

std::optional<std::string> AudioSettings::problem() const
{
    if (cv_clock
        && (std::ranges::count(engine::CvClockSource::pulse_choices, cv_clock->pulses) == 0
            || !(std::abs(cv_clock->offset_ms) <= engine::max_midi_offset_ms))) {
        return "the clock from the modular has pulses or an offset that cannot be";
    }
    std::set<std::string> gear;
    std::set<std::size_t> gear_outputs;
    std::set<std::string> gear_ports;
    std::set<std::size_t> gear_inputs;
    for (const Outboard& each : outboards) {
        if (each.name.empty() || !gear.insert(each.name).second) {
            return "each Outboard needs a name of its own";
        }
        if (!(each.own_ms >= Outboard::min_own_ms && each.own_ms <= Outboard::max_own_ms)) {
            return "the time of the Outboard \"" + each.name + "\" is from -20 to 100 ms";
        }
        const auto twice = [](const auto& chosen, auto& taken) {
            return std::ranges::any_of(
                chosen, [&taken](const auto& one) { return !taken.insert(one).second; });
        };
        if (twice(each.outputs, gear_outputs) || twice(each.midi_outputs, gear_ports)
            || twice(each.inputs, gear_inputs)) {
            return "the Outboard \"" + each.name + "\" has an output or an input of another";
        }
    }
    for (std::size_t n = 0; n < cv_calibrations.size(); ++n) {
        const auto& entry = cv_calibrations[n];
        if (!engine::is_valid(entry.calibration)) {
            return "the calibration of \"" + entry.output + "\" needs a positive gain";
        }
        for (std::size_t other = 0; other < n; ++other) {
            if (cv_calibrations[other].device == entry.device
                && cv_calibrations[other].output == entry.output
                && cv_calibrations[other].is_input == entry.is_input) {
                return "\"" + entry.output + "\" is calibrated twice";
            }
        }
    }
    for (std::size_t n = 0; n < pitch_tables.size(); ++n) {
        const PitchTableEntry& entry = pitch_tables[n];
        if (!engine::is_valid(entry.table)) {
            return "a pitch table of \"" + entry.output + "\" cannot be used";
        }
        for (std::size_t other = 0; other < n; ++other) {
            if (pitch_tables[other].device == entry.device
                && pitch_tables[other].output == entry.output
                && pitch_tables[other].table.name == entry.table.name) {
                return "\"" + entry.output + "\" has two pitch tables called \""
                       + entry.table.name + "\"";
            }
        }
    }
    for (std::size_t n = 0; n < latency_corrections.size(); ++n) {
        const LatencyCorrection& entry = latency_corrections[n];
        if (!is_valid(entry)) {
            return "a latency correction is out of range";
        }
        for (std::size_t other = 0; other < n; ++other) {
            if (same_place(entry, latency_corrections[other])) {
                return "a latency was corrected twice";
            }
        }
    }
    if (!is_supported_sample_rate(sample_rate)) {
        return "the sample rate " + std::to_string(sample_rate) + " Hz is not supported";
    }
    if (!is_supported_buffer_size(buffer_frames)) {
        return "the buffer size " + std::to_string(buffer_frames)
               + " frames is outside 16 to 4096";
    }
    if (render_threads > engine::WorkerPool::max_threads) {
        return "more than " + std::to_string(engine::WorkerPool::max_threads)
               + " render threads";
    }
    if (auto found = inputs.problem()) {
        return "inputs: " + *found;
    }
    if (auto found = outputs.problem()) {
        return "outputs: " + *found;
    }
    // MIDI ports have names, and a JACK port's name is unique among all of the
    // client's ports, audio ports included.
    std::set<std::string_view> taken(inputs.names().begin(), inputs.names().end());
    taken.insert(outputs.names().begin(), outputs.names().end());
    for (const auto* ports : {&midi_outputs, &midi_inputs}) {
        const std::string kind = ports == &midi_outputs ? "MIDI output port" : "MIDI input port";
        for (const std::string& name : *ports) {
            if (name.empty() || name != trimmed(name)) {
                return "a " + kind + " needs a name without spaces around it";
            }
            if (!taken.insert(name).second) {
                return "the name \"" + name + "\" of a " + kind + " is used twice";
            }
        }
    }
    if (midi_inputs.size() > engine::DeviceConnections::max_midi_inputs) {
        return "more than " + std::to_string(engine::DeviceConnections::max_midi_inputs)
               + " MIDI input ports";
    }
    // Main's outputs carry audio (TRK-13).
    if (main_output.left == main_output.right) {
        return "outputs: Main needs two different outputs";
    }
    const engine::MainOutputs main = main_outputs();
    for (const auto& mark : outputs.cv_marks()) {
        if (main.contains(static_cast<std::uint32_t>(mark.channel))) {
            return "outputs: Main goes to \"" + outputs.names()[mark.channel]
                   + "\", so it cannot be a Hardware CV out";
        }
    }
    return std::nullopt;
}

// ---- Persistence --------------------------------------------------------------

std::string to_text(const AudioSettings& settings)
{
    std::ostringstream out;
    out << settings_header(file_format);
    out << "device\t" << escape(settings.device) << '\n';
    out << "rate\t" << static_cast<std::uint64_t>(settings.sample_rate) << '\n';
    out << "buffer\t" << settings.buffer_frames << '\n';
    out << "render_threads\t" << settings.render_threads << '\n';
    write_layout(out, "input", settings.inputs);
    write_layout(out, "output", settings.outputs);
    out << "main_output\t" << settings.main_output.left << '\t' << settings.main_output.right
        << '\n';
    if (settings.cue_output) {
        out << "cue_output\t" << settings.cue_output->left << '\t' << settings.cue_output->right
            << '\n';
    }
    if (settings.metronome_to_cue) {
        out << "metronome_to_cue\n";
    }
    if (settings.metronome_output) {
        out << "metronome_output\t" << *settings.metronome_output << '\n';
    }
    if (const auto& clock = settings.cv_clock) {
        const auto channel = [](const std::optional<std::size_t>& given) {
            return given ? std::to_string(*given) : std::string("none");
        };
        out << "cv_clock\t" << clock->clock << '\t' << clock->pulses << '\t'
            << channel(clock->reset) << '\t' << channel(clock->run) << '\t'
            << (clock->starts ? "starts" : "waits") << '\t' << exact_text(clock->offset_ms)
            << '\n';
    }
    for (const AudioSettings::Outboard& each : settings.outboards) {
        out << "outboard\t" << escape(each.name) << '\t' << (each.in_time ? "in_time" : "as_is")
            << '\t' << exact_text(each.own_ms) << '\n';
        for (const std::size_t output : each.outputs) {
            out << "outboard_output\t" << output << '\n';
        }
        for (const std::string& port : each.midi_outputs) {
            out << "outboard_midi\t" << escape(port) << '\n';
        }
        for (const std::size_t input : each.inputs) {
            out << "outboard_input\t" << input << '\n';
        }
    }
    for (const LatencyCorrection& entry : settings.latency_corrections) {
        out << "latency_correction\t" << escape(entry.device) << '\t'
            << exact_text(entry.sample_rate) << '\t' << entry.buffer_frames << '\t'
            << exact_text(entry.ms) << '\n';
    }
    for (const auto& entry : settings.cv_calibrations) {
        out << (entry.is_input ? "cv_input_calibration\t" : "cv_calibration\t")
            << escape(entry.device) << '\t' << escape(entry.output) << '\t'
            << exact_text(entry.calibration.offset_volts) << '\t'
            << exact_text(entry.calibration.gain) << '\n';
    }
    for (const PitchTableEntry& entry : settings.pitch_tables) {
        out << "pitch_table\t" << escape(entry.device) << '\t' << escape(entry.output) << '\t'
            << escape(entry.table.name);
        for (const engine::PitchTable::Point& point : entry.table.points) {
            out << '\t' << exact_text(point.volts) << '\t' << exact_text(point.added);
        }
        out << '\n';
    }
    const auto write_ports = [&out](const std::string& key, const std::vector<std::string>& names) {
        out << key << "_count\t" << names.size() << '\n';
        for (const auto& name : names) {
            out << key << '\t' << escape(name) << '\n';
        }
    };
    write_ports("midi_output", settings.midi_outputs);
    write_ports("midi_input", settings.midi_inputs);
    return out.str();
}

std::optional<AudioSettings> audio_settings_from_text(std::string_view text, std::string* error)
{
    const auto fail = [error](std::string message) -> std::optional<AudioSettings> {
        return settings_error(error, std::move(message));
    };

    const auto lines = read_settings_lines(text, file_format, error);
    if (!lines) {
        return std::nullopt;
    }
    AudioSettings settings;
    LayoutParts inputs;
    LayoutParts outputs;
    std::optional<std::vector<std::string>> midi_outputs;
    std::optional<std::vector<std::string>> midi_inputs;

    for (const SettingsLine& fields : *lines) {
        const std::string_view key = fields[0];

        const auto layout_for = [&](std::string_view name) -> LayoutParts* {
            if (name.starts_with("input")) {
                return &inputs;
            }
            return name.starts_with("output") ? &outputs : nullptr;
        };
        std::uint64_t number = 0;
        if (key == "device" && fields.size() == 2) {
            settings.device = unescape(fields[1]);
        } else if (key == "rate" && fields.size() == 2) {
            if (!parse_uint(fields[1], number)) {
                return fail("the sample rate is not a number");
            }
            settings.sample_rate = static_cast<double>(number);
        } else if (key == "buffer" && fields.size() == 2) {
            if (!parse_uint(fields[1], number) || number > max_buffer_frames * 16U) {
                return fail("the buffer size is not a number");
            }
            settings.buffer_frames = static_cast<std::uint32_t>(number);
        } else if (key == "render_threads" && fields.size() == 2) {
            if (!parse_uint(fields[1], number) || number > engine::WorkerPool::max_threads * 16U) {
                return fail("the render thread count is not a number");
            }
            settings.render_threads = static_cast<std::size_t>(number);
        } else if (key == "main_output") {
            std::uint64_t right = 0;
            if (fields.size() != 3 || !parse_channel(fields[1], number)
                || !parse_channel(fields[2], right)) {
                return fail("Main's outputs are not two channel numbers");
            }
            settings.main_output = {static_cast<std::uint32_t>(number),
                                    static_cast<std::uint32_t>(right)};
        } else if (key == "cue_output") {
            std::uint64_t right = 0;
            if (fields.size() != 3 || !parse_channel(fields[1], number)
                || !parse_channel(fields[2], right) || number == right) {
                return fail("the cue output is not two channel numbers");
            }
            settings.cue_output = {static_cast<std::uint32_t>(number),
                                   static_cast<std::uint32_t>(right)};
        } else if (key == "metronome_to_cue" && fields.size() == 1) {
            settings.metronome_to_cue = true;
        } else if (key == "metronome_output") {
            if (fields.size() != 2 || !parse_channel(fields[1], number)) {
                return fail("the metronome's output is not a channel number");
            }
            settings.metronome_output = static_cast<std::size_t>(number);
        } else if (key == "input" || key == "output") {
            if (fields.size() != 2) {
                return fail("a channel line needs a name");
            }
            auto* parts = layout_for(key);
            parts->given = true;
            parts->names.push_back(unescape(fields[1]));
        } else if (key == "midi_output_count" || key == "midi_output" || key == "midi_input_count"
                   || key == "midi_input") {
            auto& names = key.starts_with("midi_output") ? midi_outputs : midi_inputs;
            if (!names) {
                names.emplace();
            }
            if (!key.ends_with("_count")) {
                if (fields.size() != 2) {
                    return fail("a MIDI port line needs a name");
                }
                names->push_back(unescape(fields[1]));
            }
        } else if (key == "input_count" || key == "output_count") {
            layout_for(key)->given = true;
        } else if (key == "input_cv" || key == "output_cv") {
            std::uint64_t channel = 0;
            double span = 0.0;
            const bool changes = key == "input_cv" && fields.size() == 4 && fields[3] == "changes";
            if ((fields.size() != 3 && !changes) || !parse_uint(fields[1], channel)
                || !parse_double(fields[2], span)) {
                return fail("a CV line needs a channel number and a span in volts");
            }
            LayoutParts* const parts = layout_for(key);
            parts->given = true;
            parts->cv_marks.push_back({.channel = static_cast<std::size_t>(channel),
                                       .span_volts = span,
                                       .passes = changes ? engine::CvInputPasses::changes_only
                                                         : engine::CvInputPasses::steady_voltages});
        } else if (key == "cv_calibration" || key == "cv_input_calibration") {
            double offset = 0.0;
            double gain = 0.0;
            if (fields.size() != 5 || !parse_double(fields[3], offset)
                || !parse_double(fields[4], gain)) {
                return fail("a calibration line needs a device, an output, an offset and a gain");
            }
            settings.cv_calibrations.push_back(
                {unescape(fields[1]), unescape(fields[2]), {offset, gain},
                 key == "cv_input_calibration"});
        } else if (key == "pitch_table") {
            if (fields.size() < 4 || fields.size() % 2 != 0) {
                return fail("a pitch table line needs a device, an output, a name and points");
            }
            PitchTableEntry made{unescape(fields[1]), unescape(fields[2]),
                                 {.name = unescape(fields[3]), .points = {}}};
            for (std::size_t n = 4; n < fields.size(); n += 2) {
                engine::PitchTable::Point& point = made.table.points.emplace_back();
                if (!parse_double(fields[n], point.volts)
                    || !parse_double(fields[n + 1], point.added)) {
                    return fail("a point of a pitch table is two voltages");
                }
            }
            settings.pitch_tables.push_back(std::move(made));
        } else if (key == "outboard") {
            AudioSettings::Outboard made;
            if (fields.size() != 4 || !parse_double(fields[3], made.own_ms)) {
                return fail("an Outboard needs a name, whether it is in time and its time");
            }
            made.name = unescape(fields[1]);
            made.in_time = fields[2] == "in_time";
            settings.outboards.push_back(std::move(made));
        } else if (key == "outboard_output" || key == "outboard_input" || key == "outboard_midi") {
            const bool port = key == "outboard_midi";
            if (settings.outboards.empty() || fields.size() != 2
                || (!port && !parse_channel(fields[1], number))) {
                return fail("an Outboard has channels and ports, one a line");
            }
            AudioSettings::Outboard& of = settings.outboards.back();
            if (port) {
                of.midi_outputs.push_back(unescape(fields[1]));
            } else {
                (key == "outboard_input" ? of.inputs : of.outputs)
                    .push_back(static_cast<std::size_t>(number));
            }
        } else if (key == "cv_clock") {
            AudioSettings::CvClock made;
            std::uint64_t channel = 0;
            std::uint64_t pulses = 0;
            const auto other = [&](std::size_t field, std::optional<std::size_t>& into) {
                std::uint64_t given = 0;
                if (fields[field] == "none") {
                    return true;
                }
                if (!parse_uint(fields[field], given)) {
                    return false;
                }
                into = static_cast<std::size_t>(given);
                return true;
            };
            if (fields.size() != 7 || !parse_uint(fields[1], channel)
                || !parse_uint(fields[2], pulses) || pulses > 1000 || !other(3, made.reset)
                || !other(4, made.run) || !parse_double(fields[6], made.offset_ms)) {
                return fail("a clock from the modular needs an input, its pulses, a reset, a run, "
                            "whether it starts and an offset");
            }
            made.clock = static_cast<std::size_t>(channel);
            made.pulses = static_cast<int>(pulses);
            made.starts = fields[5] == "starts";
            settings.cv_clock = made;
        } else if (key == "latency_correction") {
            std::uint64_t frames = 0;
            LatencyCorrection made;
            if (fields.size() != 5 || !parse_double(fields[2], made.sample_rate)
                || !parse_uint(fields[3], frames)
                || frames > std::numeric_limits<std::uint32_t>::max()
                || !parse_double(fields[4], made.ms)) {
                return fail("a latency correction needs a device, a rate, a buffer size and "
                            "milliseconds");
            }
            made.device = unescape(fields[1]);
            made.buffer_frames = static_cast<std::uint32_t>(frames);
            settings.latency_corrections.push_back(std::move(made));
        } else if (key == "input_pair" || key == "output_pair") {
            std::uint64_t left = 0;
            std::uint64_t right = 0;
            if (fields.size() != 4 || !parse_uint(fields[1], left) || !parse_uint(fields[2], right)) {
                return fail("a pair line needs two channel numbers and a name");
            }
            auto* parts = layout_for(key);
            parts->given = true;
            parts->pairs.push_back({unescape(fields[3]), static_cast<std::size_t>(left),
                                    static_cast<std::size_t>(right)});
        }
        // Anything else is from a newer version: ignored.
    }
    if (inputs.given) {
        std::ranges::stable_sort(inputs.cv_marks, {}, &CvMark::channel);
        settings.inputs = ChannelLayout(std::move(inputs.names), std::move(inputs.pairs),
                                        std::move(inputs.cv_marks));
    }
    if (outputs.given) {
        std::ranges::stable_sort(outputs.cv_marks, {}, &CvMark::channel);
        settings.outputs = ChannelLayout(std::move(outputs.names), std::move(outputs.pairs),
                                      std::move(outputs.cv_marks));
    }
    // Settings from before MIDI ports keep the default ones; settings that say
    // so may have none.
    if (midi_outputs) {
        settings.midi_outputs = std::move(*midi_outputs);
    }
    if (midi_inputs) {
        settings.midi_inputs = std::move(*midi_inputs);
    } else if (settings.problem()) {
        // The user may have given a channel or an output the name of the
        // default input before there was one: theirs stays.
        settings.midi_inputs.clear();
    }
    if (const auto found = settings.problem()) {
        return fail(*found);
    }
    return settings;
}

bool save_audio_settings(const std::filesystem::path& file, const AudioSettings& settings,
                         std::string* error)
{
    return save_settings_text(file, to_text(settings), error);
}

std::optional<AudioSettings> load_audio_settings(const std::filesystem::path& file,
                                                 std::string* error)
{
    const auto text = load_settings_text(file, error);
    return text ? audio_settings_from_text(*text, error) : std::nullopt;
}

} // namespace evenflow::app
