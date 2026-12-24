// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/audio_data.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace evenflow::engine {

AudioData::AudioData(std::uint32_t sample_rate, std::vector<std::vector<float>> channels)
    : sample_rate_(sample_rate), channels_(std::move(channels))
{
    if (sample_rate_ == 0) {
        throw std::invalid_argument("AudioData: the sample rate must be positive");
    }
    if (channels_.empty() || channels_.size() > 2) {
        throw std::invalid_argument("AudioData: there must be one or two channels");
    }
    if (channels_.size() == 2 && channels_[0].size() != channels_[1].size()) {
        throw std::invalid_argument("AudioData: the channels must be equally long");
    }
}

AudioData::AudioData(std::shared_ptr<const SoundSource> source, std::shared_ptr<DiskReader> reader)
    : sample_rate_(source->sample_rate()),
      reader_(std::move(reader)),
      disk_(std::make_shared<const DiskSound>(std::move(source)))
{
    reader_->add(disk_);
}

void AudioData::read(std::size_t first, std::size_t count, std::span<float* const> into) const
{
    if (disk_) {
        disk_->source()->read(first, count, into);
        return;
    }
    for (std::size_t channel = 0; channel < into.size(); ++channel) {
        std::copy_n(channels_[channel].data() + first, count, into[channel]);
    }
}

} // namespace evenflow::engine
