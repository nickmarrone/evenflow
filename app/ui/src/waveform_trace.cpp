// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/waveform_trace.hpp>

#include <algorithm>

namespace evenflow::app {

void WaveformTrace::reset(std::size_t channels, std::size_t peak_count, std::size_t width)
{
    channels_ = channels;
    peak_count_ = peak_count;
    width_ = width;
    columns_.assign(peak_count == 0 ? 0 : width, engine::Peak{});
    final_ = 0;
    read_ = 0;
    drawn_ = 0;
}

std::size_t WaveformTrace::first_peak(std::size_t column) const noexcept
{
    return column * peak_count_ / columns_.size();
}

std::size_t WaveformTrace::end_peak(std::size_t column) const noexcept
{
    // A file with fewer peaks than columns gives several columns one peak.
    return std::max(first_peak(column) + 1, (column + 1) * peak_count_ / columns_.size());
}

engine::Peak WaveformTrace::read_column(std::size_t column, std::size_t ready,
                                        const PeakAt& peak_at) const
{
    engine::Peak result{};
    bool first = true;
    const std::size_t to = std::min(end_peak(column), ready);
    for (std::size_t channel = 0; channel < channels_; ++channel) {
        for (std::size_t index = first_peak(column); index < to; ++index) {
            const engine::Peak peak = peak_at(channel, index);
            result.min = first ? peak.min : std::min(result.min, peak.min);
            result.max = first ? peak.max : std::max(result.max, peak.max);
            first = false;
        }
    }
    return result;
}

std::optional<WaveformTrace::Columns> WaveformTrace::update(std::size_t ready, const PeakAt& peak_at)
{
    ready = std::min(ready, peak_count_);
    if (columns_.empty() || ready == read_) {
        return std::nullopt;
    }
    read_ = ready;

    // Columns from the first not final up to the one `ready` reaches into.
    const std::size_t from = final_;
    std::size_t to = from;
    while (to < columns_.size() && first_peak(to) < ready) {
        columns_[to] = read_column(to, ready, peak_at);
        if (end_peak(to) <= ready) {
            final_ = to + 1;
        }
        ++to;
    }
    drawn_ = to;
    return Columns{from, to};
}

std::optional<WaveformTrace::Columns> WaveformTrace::update(const engine::WaveformOverview& overview)
{
    if (overview.channel_count() != channels_ || overview.peak_count() != peak_count_) {
        reset(overview.channel_count(), overview.peak_count(), width_);
    }
    return update(overview.ready(), [&overview](std::size_t channel, std::size_t index) {
        return overview.peak(channel, index);
    });
}

} // namespace evenflow::app
