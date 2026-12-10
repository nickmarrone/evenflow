// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/offline_renderer.hpp>

#include <algorithm>
#include <limits>

namespace evenflow::engine {

OfflineRenderer::OfflineRenderer(AudioCallback& callback, const AudioFormat& format)
    : callback_(callback),
      block_capacity_(std::max<std::size_t>(format.max_block_frames, 1)),
      input_storage_(format.input_channels, std::vector<float>(block_capacity_, 0.0f)),
      output_storage_(format.output_channels, std::vector<float>(block_capacity_))
{
    for (const auto& channel : input_storage_) {
        inputs_.push_back(channel.data());
    }
    for (auto& channel : output_storage_) {
        outputs_.push_back(channel.data());
    }
    callback_.prepare(format);
}

OfflineRenderer::~OfflineRenderer()
{
    callback_.release();
}

RenderedChannels OfflineRenderer::render(std::size_t frames)
{
    RenderedChannels rendered(output_storage_.size());
    for (auto& channel : rendered) {
        channel.reserve(frames);
    }

    for (std::size_t done = 0; done < frames;) {
        const auto block_frames =
            static_cast<std::uint32_t>(std::min(block_capacity_, frames - done));
        for (auto& channel : output_storage_) {
            std::fill_n(channel.begin(), block_frames, std::numeric_limits<float>::quiet_NaN());
        }

        callback_.process(
            AudioBlock{.inputs = inputs_, .outputs = outputs_, .frames = block_frames});

        for (std::size_t c = 0; c < rendered.size(); ++c) {
            rendered[c].insert(rendered[c].end(), output_storage_[c].begin(),
                               output_storage_[c].begin() + block_frames);
        }
        done += block_frames;
    }
    frames_rendered_ += frames;
    return rendered;
}

RenderedChannels render_offline(AudioCallback& callback, const AudioFormat& format,
                                std::size_t frames)
{
    OfflineRenderer renderer(callback, format);
    return renderer.render(frames);
}

} // namespace evenflow::engine
