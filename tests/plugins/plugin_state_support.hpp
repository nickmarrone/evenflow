// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the tests of plugin state share: an engine with the recorder effect
// installed, run a block at a time on the calling thread, and the Project's
// state files.

#include <evenflow/engine/engine.hpp>
#include <evenflow/engine/plugin_scan.hpp>
#include <evenflow/engine/project.hpp>

#include "common/plugin_spec.hpp"
#include "host/plugin_paths.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace evenflow::test::plugin_state {

inline engine::PluginInfo recorder_effect(test_plugins::Format format = test_plugins::Format::clap)
{
    const test_plugins::PluginSpec spec = test_plugins::spec_for(test_plugins::Kind::recorder_effect);
    const bool clap = format == test_plugins::Format::clap;
    engine::PluginInfo info;
    info.format = clap ? engine::PluginFormat::clap : engine::PluginFormat::vst3;
    info.file = test_plugins::plugin_bundle(format, spec.slug);
    info.id = test_plugins::plugin_id(format, test_plugins::Kind::recorder_effect);
    info.name = std::string{spec.name};
    // The scan's words: CLAP's features, or VST3's subcategories.
    info.features = clap ? std::vector<std::string>{"audio-effect", "utility", "stereo"}
                         : std::vector<std::string>{"Fx", "Tools"};
    return info;
}

// An engine with the recorder effect installed, for `project`.
struct Rig {
    static constexpr std::uint32_t block = 512;
    engine::Engine engine;
    std::vector<std::vector<float>> storage{2, std::vector<float>(block)};
    std::vector<float*> outputs{storage[0].data(), storage[1].data()};

    explicit Rig(const engine::Project&,
                 engine::PluginLoading loading = engine::PluginLoading::blocking)
    {
        engine.set_plugin_hosting(engine::PluginHosting{.sandbox = EVENFLOW_SANDBOX,
                                                        .plugins = {recorder_effect(),
                                                                    recorder_effect(
                                                                        test_plugins::Format::vst3)},
                                                        .wait = std::chrono::seconds(10),
                                                        .loading = loading});
        engine.prepare(engine::AudioFormat{.sample_rate = 48000.0,
                                           .max_block_frames = block,
                                           .output_channels = 2});
    }
    ~Rig() { engine.release(); }
    Rig(const Rig&) = delete;
    Rig& operator=(const Rig&) = delete;

    void run_block()
    {
        engine.process(engine::AudioBlock{.inputs = {}, .outputs = outputs, .frames = block});
    }
};

// Where the state of `device` is kept in the Project folder `folder`.
inline std::filesystem::path state_file(const std::filesystem::path& folder, engine::DeviceId device)
{
    return folder / "state" / (std::to_string(static_cast<std::uint64_t>(device)) + ".bin");
}

// Writes `bytes` as the state file of `device`; `under_state` false: `folder`
// is already the folder that holds the files.
inline void write_state_file(const std::filesystem::path& folder, engine::DeviceId device,
                             std::string_view bytes, bool under_state = true)
{
    const std::filesystem::path file =
        under_state ? state_file(folder, device)
                    : folder / (std::to_string(static_cast<std::uint64_t>(device)) + ".bin");
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

inline std::string read_file(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

inline double gain_of(engine::Engine& engine, engine::DeviceId device)
{
    const auto parameters = engine.plugin_parameters(device);
    const auto found = std::ranges::find_if(parameters, [](const engine::PluginParameter& parameter) {
        return parameter.id == test_plugins::param_gain;
    });
    REQUIRE(found != parameters.end());
    return found->value;
}

} // namespace evenflow::test::plugin_state
