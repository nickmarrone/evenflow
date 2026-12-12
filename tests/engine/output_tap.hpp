// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the engine wrote to its outputs, sample by sample, for tests of CV
// outputs. A Tap sits between the loopback device and the engine and records
// what the device feeds back: the samples the engine wrote one block earlier.

#include <evenflow/engine/audio_callback.hpp>
#include <evenflow/engine/engine.hpp>

#include <cstddef>
#include <vector>

namespace evenflow::test {

class Tap final : public engine::AudioCallback {
public:
    explicit Tap(engine::Engine& engine) : engine_(engine) {}

    void prepare(const engine::AudioFormat& stream) override
    {
        heard.assign(stream.input_channels, {});
        latency_ = stream.max_block_frames;
        engine_.prepare(stream);
    }
    void process(const engine::AudioBlock& block) noexcept override
    {
        for (std::size_t c = 0; c < heard.size(); ++c) {
            heard[c].insert(heard[c].end(), block.inputs[c], block.inputs[c] + block.frames);
        }
        engine_.process(block);
    }
    void release() noexcept override { engine_.release(); }

    // What output channel `c` carried at device frame `frame` (the loopback's
    // latency is one block).
    [[nodiscard]] float output(std::size_t c, std::size_t frame) const
    {
        return heard[c].at(frame + latency_);
    }
    // Output `c` from device frame 0 on.
    [[nodiscard]] std::vector<float> output(std::size_t c) const
    {
        return {heard[c].begin() + static_cast<std::ptrdiff_t>(latency_), heard[c].end()};
    }

    std::vector<std::vector<float>> heard;

private:
    engine::Engine& engine_;
    std::size_t latency_ = 0;
};

} // namespace evenflow::test
