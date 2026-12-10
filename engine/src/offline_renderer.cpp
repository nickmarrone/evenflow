// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/offline_renderer.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>

namespace evenflow::engine {

RenderedChannels render_offline(AudioCallback& callback, const AudioFormat& format,
                                std::size_t frames)
{
    const std::size_t block_capacity = std::max<std::size_t>(format.max_block_frames, 1);

    // Buffers the callback sees, allocated once like a device's.
    std::vector<std::vector<float>> input_storage(format.input_channels,
                                                  std::vector<float>(block_capacity, 0.0f));
    std::vector<std::vector<float>> output_storage(format.output_channels,
                                                   std::vector<float>(block_capacity));
    std::vector<const float*> inputs;
    for (const auto& channel : input_storage) {
        inputs.push_back(channel.data());
    }
    std::vector<float*> outputs;
    for (auto& channel : output_storage) {
        outputs.push_back(channel.data());
    }

    RenderedChannels rendered(format.output_channels);
    for (auto& channel : rendered) {
        channel.reserve(frames);
    }

    callback.prepare(format);
    for (std::size_t done = 0; done < frames;) {
        const auto block_frames = static_cast<std::uint32_t>(
            std::min(block_capacity, frames - done));
        for (auto& channel : output_storage) {
            std::fill_n(channel.begin(), block_frames, std::numeric_limits<float>::quiet_NaN());
        }

        callback.process(AudioBlock{.inputs = inputs, .outputs = outputs, .frames = block_frames});

        for (std::size_t c = 0; c < rendered.size(); ++c) {
            rendered[c].insert(rendered[c].end(), output_storage[c].begin(),
                               output_storage[c].begin() + block_frames);
        }
        done += block_frames;
    }
    callback.release();

    return rendered;
}

} // namespace evenflow::engine
