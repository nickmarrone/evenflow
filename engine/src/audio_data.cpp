// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/audio_data.hpp>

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

} // namespace evenflow::engine
