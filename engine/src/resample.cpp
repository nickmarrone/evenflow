// SPDX-License-Identifier: AGPL-3.0-or-later

// Sample-rate conversion with the filter of libsamplerate's best sinc converter
// (AUD-5, ADR 0012). libsamplerate allows for a ratio that changes all the time,
// so it works out every weight of its filter anew for every sample. Here the
// ratio is fixed, and between two usual rates the weights repeat after a few
// hundred samples: they are read off libsamplerate once (rate_filter()) and then
// only applied, some ten times as fast.

#include <evenflow/engine/resample.hpp>
#include <evenflow/engine/sound_source.hpp>

#include <evenflow/kernels/rate_filter.hpp>

#include <samplerate.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace evenflow::engine {
namespace {

struct StateDeleter {
    void operator()(SRC_STATE* state) const noexcept { src_delete(state); }
};

constexpr std::size_t block_frames = 8192;

using Channels = std::vector<std::vector<float>>;

// `source` converted by libsamplerate itself, to `expected` frames at `ratio`
// times the rate.
Channels convert_with_library(const AudioData& source, double ratio, std::size_t expected)
{
    const std::size_t channel_count = source.channel_count();
    const std::size_t frames = source.frames();
    int error = 0;
    const std::unique_ptr<SRC_STATE, StateDeleter> state(
        src_new(SRC_SINC_BEST_QUALITY, static_cast<int>(channel_count), &error));
    if (!state) {
        throw std::runtime_error(std::string("resample: ") + src_strerror(error));
    }

    Channels output(channel_count);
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
    return output;
}

// Whether to convert from a rate of `down` to one of `up`, which have no common
// divisor, with weights read beforehand. Between odd rates there are so many that
// they take too much memory, or longer to read than the audio to convert. It
// depends on the rates alone: the same audio always converts to the same bits.
bool reads_filter(std::uint64_t up, std::uint64_t down) noexcept
{
    // The second is in proportion to the audio read_filter() converts; 192 kHz to
    // 44.1 kHz, a third of a second's work, has 2,786.
    return up <= 1'000 && down * down / up <= 10'000;
}

// The filter that libsamplerate applies from a rate of `down` to one of `up`,
// which have no common divisor.
kernels::RateFilter read_filter(std::uint32_t up, std::uint32_t down)
{
    const double ratio = static_cast<double>(up) / static_cast<double>(down);
    // What libsamplerate's filter reaches to either side, in inputs, and a little
    // more. It widens as it must let less through.
    constexpr double library_reach = 146.0;
    const auto reach = static_cast<std::size_t>(std::ceil(library_reach / std::min(ratio, 1.0)));

    // What comes out around a lone 1 is what an input weighs in each output near
    // it. Each 1 is far enough from the one before that they do not meet, and at a
    // multiple of `down` and one more, so that `down` of them fall in every place
    // between the outputs that an input can. Each channel has half of them.
    std::size_t apart = (2 * reach + 2) / down * down + 1;
    if (apart < 2 * reach + 2) {
        apart += down;
    }
    const std::size_t each = (down + 1) / 2;
    const std::size_t frames = (each + 2) * apart + each;
    Channels ones(2, std::vector<float>(frames));
    const auto place = [&](std::size_t one) {
        return (1 + one % each) * apart + one / each * each;
    };
    for (std::size_t one = 0; one < 2 * each; ++one) {
        ones[one / each][place(one)] = 1.0F;
    }
    const auto out_frames = static_cast<std::size_t>(static_cast<double>(frames) * ratio);
    const Channels heard = convert_with_library(AudioData(down, std::move(ones)), ratio, out_frames);

    kernels::RateFilter filter(up, down, reach);
    for (std::size_t one = 0; one < 2 * each; ++one) {
        const std::size_t at = place(one);
        const std::vector<float>& channel = heard[one / each];
        // The outputs n whose input at or before, n * down / up, is in reach.
        const std::size_t first = ((at - reach) * up + down - 1) / down;
        for (std::size_t n = first; n < channel.size() && n * down / up <= at + reach; ++n) {
            filter.weight(n * down % up, at + reach - n * down / up) = channel[n];
        }
    }
    return filter;
}

// read_filter(), once for each pair of rates.
const kernels::RateFilter& rate_filter(std::uint32_t up, std::uint32_t down)
{
    static std::mutex mutex;
    static std::map<std::pair<std::uint32_t, std::uint32_t>, kernels::RateFilter> filters;
    const std::lock_guard lock(mutex);
    const auto known = filters.find({up, down});
    if (known != filters.end()) {
        return known->second;
    }
    return filters.emplace(std::pair{up, down}, read_filter(up, down)).first->second;
}

Channels convert_with_filter(const AudioData& source, const kernels::RateFilter& filter,
                             std::size_t expected)
{
    Channels output(source.channel_count(), std::vector<float>(expected));
    // Silence before and after the audio.
    const std::size_t before = filter.reach();
    std::vector<float> input(before + source.frames() + filter.taps() + 1);
    for (std::size_t c = 0; c < output.size(); ++c) {
        std::ranges::copy(source.channel(c), input.begin() + static_cast<std::ptrdiff_t>(before));
        filter.run(input.data() + before, output[c].data(), expected);
    }
    return output;
}

// The frames that `frames` of one rate make at another.
std::size_t frames_at(double ratio, std::size_t frames)
{
    return static_cast<std::size_t>(std::llround(static_cast<double>(frames) * ratio));
}

// What the converter makes of any stretch by itself: its weights are the same again every
// `up` outputs, which are `down` inputs.
class ConvertedSource final : public SoundSource {
public:
    ConvertedSource(std::shared_ptr<const SoundSource> source, std::uint32_t target_rate,
                    const kernels::RateFilter& filter)
        : source_(std::move(source)),
          rate_(target_rate),
          frames_(frames_at(static_cast<double>(target_rate)
                                / static_cast<double>(source_->sample_rate()),
                            source_->frames())),
          filter_(filter)
    {
    }

    [[nodiscard]] std::uint32_t sample_rate() const noexcept override { return rate_; }
    [[nodiscard]] std::size_t channel_count() const noexcept override
    {
        return source_->channel_count();
    }
    [[nodiscard]] std::size_t frames() const noexcept override { return frames_; }
    [[nodiscard]] const SoundSource* made_from() const noexcept override { return source_.get(); }

    void read(std::size_t first, std::size_t count, std::span<float* const> into) const override
    {
        const std::size_t round = first / filter_.up();
        const std::size_t before = first - round * filter_.up(); // converted for nothing
        const std::size_t outputs = before + count;
        // The inputs from `from` - reach on, silent where there are none.
        const std::size_t from = round * filter_.down();
        const std::size_t reach = filter_.reach();
        const std::size_t inputs =
            reach + outputs * filter_.down() / filter_.up() + filter_.taps() + 2;
        const std::size_t there = from > reach ? from - reach : 0;
        const std::size_t silent = there + reach - from;
        const std::size_t end = std::min(source_->frames(), from + inputs - reach);
        Channels in(into.size(), std::vector<float>(inputs));
        std::vector<float*> to;
        for (std::vector<float>& channel : in) {
            to.push_back(channel.data() + silent);
        }
        if (there < end) {
            source_->read(there, end - there, to);
        }
        std::vector<float> out(outputs);
        for (std::size_t c = 0; c < into.size(); ++c) {
            filter_.run(in[c].data() + reach, out.data(), outputs);
            std::copy_n(out.data() + before, count, into[c]);
        }
    }

private:
    std::shared_ptr<const SoundSource> source_;
    std::uint32_t rate_;
    std::size_t frames_;
    const kernels::RateFilter& filter_; // rate_filter() keeps it
};

} // namespace

std::shared_ptr<const SoundSource> at_rate(std::shared_ptr<const SoundSource> source,
                                           std::uint32_t target_rate)
{
    const std::uint32_t source_rate = source->sample_rate();
    if (source_rate == target_rate) {
        return source;
    }
    const std::uint32_t divisor = std::gcd(source_rate, target_rate);
    const std::uint32_t up = target_rate / divisor;
    const std::uint32_t down = source_rate / divisor;
    if (src_is_valid_ratio(static_cast<double>(target_rate) / static_cast<double>(source_rate)) == 0
        || !reads_filter(up, down)) {
        return nullptr;
    }
    return std::make_shared<const ConvertedSource>(std::move(source), target_rate,
                                                   rate_filter(up, down));
}

AudioData resample(const AudioData& source, std::uint32_t target_rate)
{
    if (target_rate == 0) {
        throw std::invalid_argument("resample: the target rate must be positive");
    }
    if (source.disk() != nullptr) {
        if (auto converted = at_rate(source.disk()->source(), target_rate)) {
            return {std::move(converted), source.reader()};
        }
        Channels whole(source.channel_count(), std::vector<float>(source.frames()));
        std::vector<float*> into;
        for (std::vector<float>& channel : whole) {
            into.push_back(channel.data());
        }
        source.read(0, source.frames(), into);
        return resample(AudioData(source.sample_rate(), std::move(whole)), target_rate);
    }
    const std::uint32_t source_rate = source.sample_rate();
    const std::size_t frames = source.frames();
    if (source_rate == target_rate || frames == 0) {
        Channels copy(source.channel_count());
        for (std::size_t c = 0; c < copy.size(); ++c) {
            copy[c].assign(source.channel(c).begin(), source.channel(c).end());
        }
        return AudioData(target_rate, std::move(copy));
    }

    const double ratio = static_cast<double>(target_rate) / static_cast<double>(source_rate);
    if (src_is_valid_ratio(ratio) == 0) {
        throw std::invalid_argument("resample: the ratio of the rates is out of range");
    }
    const std::size_t expected = frames_at(ratio, frames);
    const std::uint32_t divisor = std::gcd(source_rate, target_rate);
    const std::uint32_t up = target_rate / divisor;
    const std::uint32_t down = source_rate / divisor;
    return AudioData(target_rate, reads_filter(up, down)
                                      ? convert_with_filter(source, rate_filter(up, down), expected)
                                      : convert_with_library(source, ratio, expected));
}

std::vector<std::shared_ptr<const AudioData>>
resample_all(std::span<const std::shared_ptr<const AudioData>> sources, std::uint32_t target_rate)
{
    std::vector<std::shared_ptr<const AudioData>> results(sources.size());
    std::atomic<std::size_t> next{0};
    const auto convert = [&] {
        for (std::size_t n = next++; n < sources.size(); n = next++) {
            results[n] = std::make_shared<const AudioData>(resample(*sources[n], target_rate));
        }
    };
    const std::size_t threads = std::min<std::size_t>(
        std::max(1U, std::thread::hardware_concurrency()), sources.size());
    std::vector<std::future<void>> helpers;
    for (std::size_t n = 1; n < threads; ++n) {
        helpers.push_back(std::async(std::launch::async, convert));
    }
    // A future of std::async waits for its thread when it goes, should this throw.
    convert();
    for (std::future<void>& helper : helpers) {
        helper.get();
    }
    return results;
}

} // namespace evenflow::engine
