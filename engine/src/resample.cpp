// SPDX-License-Identifier: AGPL-3.0-or-later

// Sample-rate conversion with libsamplerate's best sinc converter (AUD-5,
// ADR 0012), applied to the whole clip in blocks so memory stays at one
// extra copy of the audio.

#include <evenflow/engine/resample.hpp>

#include <samplerate.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace evenflow::engine {
namespace {

struct StateDeleter {
    void operator()(SRC_STATE* state) const noexcept { src_delete(state); }
};

constexpr std::size_t block_frames = 8192;

} // namespace

AudioData resample(const AudioData& source, std::uint32_t target_rate)
{
    if (target_rate == 0) {
        throw std::invalid_argument("resample: the target rate must be positive");
    }
    const std::size_t channel_count = source.channel_count();
    const std::size_t frames = source.frames();
    if (source.sample_rate() == target_rate || frames == 0) {
        std::vector<std::vector<float>> copy(channel_count);
        for (std::size_t c = 0; c < channel_count; ++c) {
            copy[c].assign(source.channel(c).begin(), source.channel(c).end());
        }
        return AudioData(target_rate, std::move(copy));
    }

    const double ratio = static_cast<double>(target_rate) / static_cast<double>(source.sample_rate());
    if (src_is_valid_ratio(ratio) == 0) {
        throw std::invalid_argument("resample: the ratio of the rates is out of range");
    }
    const auto expected = static_cast<std::size_t>(std::llround(static_cast<double>(frames) * ratio));

    int error = 0;
    const std::unique_ptr<SRC_STATE, StateDeleter> state(
        src_new(SRC_SINC_BEST_QUALITY, static_cast<int>(channel_count), &error));
    if (!state) {
        throw std::runtime_error(std::string("resample: ") + src_strerror(error));
    }

    std::vector<std::vector<float>> output(channel_count);
    for (auto& channel : output) {
        channel.reserve(expected + 16);
    }
    std::vector<float> in(block_frames * channel_count);
    const std::size_t out_frames = static_cast<std::size_t>(static_cast<double>(block_frames) * ratio) + 256;
    std::vector<float> out(out_frames * channel_count);

    std::size_t read = 0;     // frames of the source copied into `in` so far
    std::size_t in_count = 0; // frames now in `in`
    std::size_t in_used = 0;  // of those, frames libsamplerate has taken
    for (;;) {
        if (in_used == in_count && read < frames) {
            in_count = std::min(block_frames, frames - read);
            for (std::size_t c = 0; c < channel_count; ++c) {
                const auto channel = source.channel(c);
                for (std::size_t n = 0; n < in_count; ++n) {
                    in[n * channel_count + c] = channel[read + n];
                }
            }
            read += in_count;
            in_used = 0;
        }
        const bool last = read == frames;

        SRC_DATA data{};
        data.data_in = in.data() + in_used * channel_count;
        data.input_frames = static_cast<long>(in_count - in_used);
        data.data_out = out.data();
        data.output_frames = static_cast<long>(out_frames);
        data.end_of_input = last ? 1 : 0;
        data.src_ratio = ratio;
        error = src_process(state.get(), &data);
        if (error != 0) {
            throw std::runtime_error(std::string("resample: ") + src_strerror(error));
        }
        in_used += static_cast<std::size_t>(data.input_frames_used);
        const auto generated = static_cast<std::size_t>(data.output_frames_gen);
        for (std::size_t c = 0; c < channel_count; ++c) {
            for (std::size_t n = 0; n < generated; ++n) {
                output[c].push_back(out[n * channel_count + c]);
            }
        }
        if (last && in_used == in_count && generated == 0) {
            break;
        }
    }

    // The filter's tail can add a frame or two; a short result is padded.
    for (auto& channel : output) {
        channel.resize(expected, 0.0f);
    }
    return AudioData(target_rate, std::move(output));
}

} // namespace evenflow::engine
