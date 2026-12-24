// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/sound_source.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::engine {
namespace {

class TurnedSource final : public SoundSource {
public:
    explicit TurnedSource(std::shared_ptr<const SoundSource> source) : source_(std::move(source)) {}

    [[nodiscard]] std::uint32_t sample_rate() const noexcept override
    {
        return source_->sample_rate();
    }
    [[nodiscard]] std::size_t channel_count() const noexcept override
    {
        return source_->channel_count();
    }
    [[nodiscard]] std::size_t frames() const noexcept override { return source_->frames(); }

    void read(std::size_t first, std::size_t count, std::span<float* const> into) const override
    {
        source_->read(frames() - first - count, count, into);
        for (float* const channel : into) {
            std::reverse(channel, channel + count);
        }
    }

private:
    std::shared_ptr<const SoundSource> source_;
};

} // namespace

std::shared_ptr<const SoundSource> backwards(std::shared_ptr<const SoundSource> source)
{
    return std::make_shared<const TurnedSource>(std::move(source));
}

} // namespace evenflow::engine
