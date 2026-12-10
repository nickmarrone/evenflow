// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/audio_settings.hpp>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>
#include <system_error>

namespace evenflow::app {

namespace {

std::string trimmed(std::string_view text)
{
    const auto first = text.find_first_not_of(' ');
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(' ');
    return std::string(text.substr(first, last - first + 1));
}

constexpr std::string_view file_header = "evenflow-audio-settings";
constexpr int file_version = 1;

std::string escape(std::string_view text)
{
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\t': out += "\\t"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string unescape(std::string_view text)
{
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            ++i;
            switch (text[i]) {
            case 't': out += '\t'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            default: out += text[i]; break;
            }
        } else {
            out += text[i];
        }
    }
    return out;
}

std::vector<std::string_view> split(std::string_view text, char separator)
{
    std::vector<std::string_view> parts;
    while (true) {
        const auto at = text.find(separator);
        if (at == std::string_view::npos) {
            parts.push_back(text);
            return parts;
        }
        parts.push_back(text.substr(0, at));
        text.remove_prefix(at + 1);
    }
}

bool parse_uint(std::string_view text, std::uint64_t& value)
{
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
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
}

// What a settings file said about one direction's channels.
struct LayoutParts {
    bool given = false;
    std::vector<std::string> names;
    std::vector<StereoPair> pairs;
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
    for (std::size_t channel = 0; channel < names_.size(); ++channel) {
        const auto pair = std::ranges::find(pairs_, channel, &StereoPair::left);
        if (pair != pairs_.end()) {
            names.push_back(pair->name);
        } else if (!is_paired(channel)) {
            names.push_back(names_[channel]);
        }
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
    const std::string trimmed_name = trimmed(name);
    if (channel >= names_.size() || trimmed_name.empty()
        || !name_is_free(trimmed_name, channel, static_cast<std::size_t>(-1))) {
        return false;
    }
    names_[channel] = trimmed_name;
    return true;
}

bool ChannelLayout::rename_pair(std::size_t pair, std::string_view name)
{
    const std::string trimmed_name = trimmed(name);
    if (pair >= pairs_.size() || trimmed_name.empty()
        || !name_is_free(trimmed_name, static_cast<std::size_t>(-1), pair)) {
        return false;
    }
    pairs_[pair].name = trimmed_name;
    return true;
}

bool ChannelLayout::make_pair(std::size_t left, std::size_t right, std::string_view name)
{
    const std::string trimmed_name = trimmed(name);
    const std::size_t none = static_cast<std::size_t>(-1);
    if (left == right || left >= names_.size() || right >= names_.size() || is_paired(left)
        || is_paired(right) || trimmed_name.empty() || !name_is_free(trimmed_name, none, none)) {
        return false;
    }
    pairs_.push_back({trimmed_name, left, right});
    return true;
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

std::optional<std::string> AudioSettings::problem() const
{
    if (!is_supported_sample_rate(sample_rate)) {
        return "the sample rate " + std::to_string(sample_rate) + " Hz is not supported";
    }
    if (!is_supported_buffer_size(buffer_frames)) {
        return "the buffer size " + std::to_string(buffer_frames)
               + " frames is outside 16 to 4096";
    }
    if (auto found = inputs.problem()) {
        return "inputs: " + *found;
    }
    if (auto found = outputs.problem()) {
        return "outputs: " + *found;
    }
    return std::nullopt;
}

// ---- Persistence --------------------------------------------------------------

std::string to_text(const AudioSettings& settings)
{
    std::ostringstream out;
    out << file_header << '\t' << file_version << '\n';
    out << "device\t" << escape(settings.device) << '\n';
    out << "rate\t" << static_cast<std::uint64_t>(settings.sample_rate) << '\n';
    out << "buffer\t" << settings.buffer_frames << '\n';
    write_layout(out, "input", settings.inputs);
    write_layout(out, "output", settings.outputs);
    return out.str();
}

std::optional<AudioSettings> audio_settings_from_text(std::string_view text, std::string* error)
{
    const auto fail = [error](std::string message) -> std::optional<AudioSettings> {
        if (error != nullptr) {
            *error = std::move(message);
        }
        return std::nullopt;
    };

    AudioSettings settings;
    LayoutParts inputs;
    LayoutParts outputs;
    bool header_seen = false;

    for (auto line : split(text, '\n')) {
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.empty()) {
            continue;
        }
        const auto fields = split(line, '\t');
        const std::string_view key = fields[0];
        if (!header_seen) {
            std::uint64_t version = 0;
            if (key != file_header || fields.size() != 2 || !parse_uint(fields[1], version)) {
                return fail("not an Evenflow audio settings file");
            }
            if (version != file_version) {
                return fail("settings file version " + std::to_string(version)
                            + " is not supported");
            }
            header_seen = true;
            continue;
        }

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
        } else if (key == "input" || key == "output") {
            if (fields.size() != 2) {
                return fail("a channel line needs a name");
            }
            auto* parts = layout_for(key);
            parts->given = true;
            parts->names.push_back(unescape(fields[1]));
        } else if (key == "input_count" || key == "output_count") {
            layout_for(key)->given = true;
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
    if (!header_seen) {
        return fail("not an Evenflow audio settings file");
    }
    if (inputs.given) {
        settings.inputs = ChannelLayout(std::move(inputs.names), std::move(inputs.pairs));
    }
    if (outputs.given) {
        settings.outputs = ChannelLayout(std::move(outputs.names), std::move(outputs.pairs));
    }
    if (const auto found = settings.problem()) {
        return fail(*found);
    }
    return settings;
}

bool save_audio_settings(const std::filesystem::path& file, const AudioSettings& settings,
                         std::string* error)
{
    const auto fail = [error](const std::string& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };
    namespace fs = std::filesystem;
    std::error_code code;
    if (file.has_parent_path()) {
        fs::create_directories(file.parent_path(), code);
        if (code) {
            return fail("cannot create " + file.parent_path().string() + ": " + code.message());
        }
    }
    auto temporary = file;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << to_text(settings);
        out.flush();
        if (!out) {
            return fail("cannot write " + temporary.string());
        }
    }
    fs::rename(temporary, file, code);
    if (code) {
        fs::remove(temporary, code);
        return fail("cannot replace " + file.string());
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

std::optional<AudioSettings> load_audio_settings(const std::filesystem::path& file,
                                                 std::string* error)
{
    if (error != nullptr) {
        error->clear();
    }
    std::error_code code;
    if (!std::filesystem::exists(file, code)) {
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        if (error != nullptr) {
            *error = "cannot read " + file.string();
        }
        return std::nullopt;
    }
    std::ostringstream text;
    text << in.rdbuf();
    return audio_settings_from_text(text.str(), error);
}

} // namespace evenflow::app
