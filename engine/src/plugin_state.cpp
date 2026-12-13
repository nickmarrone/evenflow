// SPDX-License-Identifier: AGPL-3.0-or-later

#include "plugin_state.hpp"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace evenflow::engine {

namespace {

// A file with values begins with this, how many there are in 4 bytes, and each
// one's parameter in 4 bytes and value in 8, all little-endian. No plugin's own
// bytes are going to begin like it.
constexpr std::string_view mark = "evenflow values\n";

void put(std::string& out, std::uint64_t number, int bytes)
{
    for (int n = 0; n < bytes; ++n) {
        out.push_back(static_cast<char>(static_cast<unsigned char>(number >> (8 * n))));
    }
}

// Takes `bytes` bytes, which there are, off the front of `from`.
std::uint64_t take(std::string_view& from, std::size_t bytes)
{
    std::uint64_t number = 0;
    for (std::size_t n = 0; n < bytes; ++n) {
        number |= std::uint64_t{static_cast<unsigned char>(from[n])} << (8 * n);
    }
    from.remove_prefix(bytes);
    return number;
}

} // namespace

std::string write_plugin_state(const PluginState& state)
{
    if (state.values.empty()) {
        return state.bytes;
    }
    std::string file(mark);
    put(file, state.values.size(), 4);
    for (const ParameterValue& each : state.values) {
        put(file, each.parameter, 4);
        put(file, std::bit_cast<std::uint64_t>(each.value), 8);
    }
    return file + state.bytes;
}

std::optional<PluginState> read_plugin_state(std::string_view file)
{
    if (!file.starts_with(mark)) {
        return PluginState{.bytes = std::string(file)};
    }
    file.remove_prefix(mark.size());
    if (file.size() < 4) {
        return std::nullopt;
    }
    const std::uint64_t count = take(file, 4);
    if (file.size() / 12 < count) {
        return std::nullopt;
    }
    PluginState state;
    for (std::uint64_t n = 0; n < count; ++n) {
        const auto parameter = static_cast<std::uint32_t>(take(file, 4));
        const auto value = std::bit_cast<double>(take(file, 8));
        if (!std::isfinite(value)) {
            return std::nullopt;
        }
        state.values.push_back({.parameter = parameter, .value = value});
    }
    state.bytes = std::string(file);
    return state;
}

} // namespace evenflow::engine
