// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the tests that play through the test plugins share.

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/plugin_scan.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::test {

// What a scan would have found for a test plugin (PLG-1), without running one.
// `vendor` stands in for the one the scan reads, for tests that look at it.
inline engine::PluginInfo found_plugin(test_plugins::Kind kind,
                                       test_plugins::Format format = test_plugins::Format::clap,
                                       std::string vendor = {})
{
    const test_plugins::PluginSpec spec = test_plugins::spec_for(kind);
    const bool clap = format == test_plugins::Format::clap;
    engine::PluginInfo info;
    info.format = clap ? engine::PluginFormat::clap : engine::PluginFormat::vst3;
    info.file = test_plugins::plugin_bundle(format, spec.slug);
    info.id = test_plugins::plugin_id(format, kind);
    info.name = std::string{spec.name};
    info.vendor = std::move(vendor);
    // The scan's words: CLAP's features, or VST3's subcategories.
    if (clap) {
        info.features = spec.takes_audio_input
                            ? std::vector<std::string>{"audio-effect", "utility", "stereo"}
                            : std::vector<std::string>{"instrument", "synthesizer", "stereo"};
    } else {
        info.features = spec.takes_audio_input ? std::vector<std::string>{"Fx"}
                                               : std::vector<std::string>{"Instrument", "Synth"};
    }
    return info;
}

inline engine::PluginInfo recorder_effect(
    test_plugins::Format format = test_plugins::Format::clap)
{
    return found_plugin(test_plugins::Kind::recorder_effect, format);
}

// Stereo, one value throughout.
inline std::vector<std::vector<float>> constant(std::size_t frames, float value)
{
    return {std::vector<float>(frames, value), std::vector<float>(frames, value)};
}

// Stereo samples spread over the range, all exactly floats, different on each
// side. The same every time.
inline std::vector<std::vector<float>> test_clip(std::size_t frames)
{
    std::vector<std::vector<float>> channels(2, std::vector<float>(frames));
    std::uint32_t seed = 777;
    for (std::size_t n = 0; n < frames; ++n) {
        for (auto& channel : channels) {
            seed = seed * 1664525u + 1013904223u;
            channel[n] = static_cast<float>(seed >> 8) / static_cast<float>(1u << 24) * 1.6f - 0.8f;
        }
    }
    return channels;
}

// Bit for bit, so a zero of the other sign is a difference.
inline bool same_bits(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

// Takes every problem the engine has reported so far.
inline std::vector<engine::Problem> problems_of(engine::Engine& engine)
{
    std::vector<engine::Problem> problems;
    while (const auto problem = engine.pop_problem()) {
        problems.push_back(*problem);
    }
    return problems;
}

} // namespace evenflow::test
