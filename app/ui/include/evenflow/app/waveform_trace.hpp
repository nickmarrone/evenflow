// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/waveform_overview.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace evenflow::app {

// A waveform overview reduced to one lowest and highest value for each column
// of pixels, across the whole file or a part of it (AUD-4). The overview fills in from the
// start while a background thread computes it, so the trace is updated in
// steps: update() reads only the peaks that have become ready since the last
// call and says which columns that changed, so the view repaints those and
// nothing else.
//
// All channels are drawn as one: a column holds the lowest and highest value
// of any channel.
//
// UI thread only; the overview is read through its own lock-free interface.
class WaveformTrace {
public:
    // How a peak is read: `channel` and `index` are in range, and below the
    // `ready` count update() was given.
    using PeakAt = std::function<engine::Peak(std::size_t channel, std::size_t index)>;

    // Columns, as a half-open range.
    struct Columns {
        std::size_t first = 0;
        std::size_t last = 0;
        friend bool operator==(const Columns&, const Columns&) noexcept = default;
    };

    // Starts over for an overview of `peak_count` peaks in each of `channels`
    // channels, shown `width` columns wide. Nothing is drawn until update(). Of the file it
    // shows what is between two places, from 0 to 1.
    void reset(std::size_t channels, std::size_t peak_count, std::size_t width, double from = 0.0,
               double to = 1.0);

    // Takes the first `ready` peaks as they are, reading only those not read
    // already (the one column they may only partly fill is read again as it
    // grows). Returns the columns that changed, or nothing if none did.
    std::optional<Columns> update(std::size_t ready, const PeakAt& peak_at);
    // The same for an overview: starts over if it is not the shape this was
    // reset for, and reads what it has ready.
    std::optional<Columns> update(const engine::WaveformOverview& overview);

    [[nodiscard]] std::size_t width() const noexcept { return width_; }
    [[nodiscard]] bool shows(double from, double to) const noexcept
    {
        return from == from_ && to == to_;
    }
    // The columns, left to right; those from drawn() on have nothing yet.
    [[nodiscard]] const std::vector<engine::Peak>& columns() const noexcept { return columns_; }
    // How many columns, from the first, hold something: the finished ones and
    // the one that is partly filled.
    [[nodiscard]] std::size_t drawn() const noexcept { return drawn_; }
    // Whether every peak has been read.
    [[nodiscard]] bool complete() const noexcept { return peak_count_ != 0 && read_ == peak_count_; }

    // The peaks a column stands for: [first, last), at least one.
    [[nodiscard]] std::size_t first_peak(std::size_t column) const noexcept;
    [[nodiscard]] std::size_t end_peak(std::size_t column) const noexcept;

private:
    // Between which peaks a column begins.
    [[nodiscard]] std::size_t edge_of(std::size_t column) const noexcept;
    [[nodiscard]] engine::Peak read_column(std::size_t column, std::size_t ready,
                                           const PeakAt& peak_at) const;

    std::size_t channels_ = 0;
    std::size_t peak_count_ = 0;
    std::size_t width_ = 0;
    double from_ = 0.0;
    double to_ = 1.0;
    std::vector<engine::Peak> columns_;
    // Columns whose every peak has been read, and the peaks read in all.
    std::size_t final_ = 0;
    std::size_t read_ = 0;
    std::size_t drawn_ = 0;
};

} // namespace evenflow::app
