// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// What the Scope shows (TOOL-61 to TOOL-64): keeps the last seconds of up to four signals, and
// says where each stands in every column of the picture. It draws nothing.

#include <evenflow/engine/scope_feed.hpp>
#include <evenflow/engine/scope_settings.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace evenflow::app {

using engine::ScopeSeconds;
using engine::ScopeSpan;
using engine::ScopeTicks;
using engine::ScopeTrigger;

class ScopeModel {
public:
    explicit ScopeModel(double sample_rate);

    // Forgets what it has where the rate is another.
    void set_sample_rate(double sample_rate);
    void set_span(const ScopeSpan& span);
    [[nodiscard]] const ScopeSpan& span() const noexcept { return span_; }
    // None: it runs freely. Over beats it goes by those instead.
    void set_trigger(const std::optional<ScopeTrigger>& trigger);
    [[nodiscard]] const std::optional<ScopeTrigger>& trigger() const noexcept { return trigger_; }

    // What came from the engine. Parts of other signals than those before begin anew; what the
    // engine left out stays empty.
    void take(const engine::ScopePart& part);
    // The picture stops where it is, and what comes meanwhile is not kept.
    void hold(bool on);
    [[nodiscard]] bool holds() const noexcept { return holds_; }

    // From the lowest to the highest voltage in a column, those of its neighbour's edge too, so
    // that the columns join up and no jump is missed, however short.
    struct Column {
        float low = 0.0F;
        float high = 0.0F;
        friend bool operator==(const Column&, const Column&) = default;
    };
    // Each is none where there is nothing to show.
    [[nodiscard]] std::vector<std::optional<Column>> columns(std::size_t trace,
                                                             std::size_t width) const;
    // At a place across, from 0 to 1.
    [[nodiscard]] std::optional<double> volts_at(std::size_t trace, double across) const;
    [[nodiscard]] double seconds_at(double across) const noexcept;
    // The least and the most in the picture, to fit it.
    [[nodiscard]] std::optional<Column> extent(std::size_t trace) const;
    // Where the newest is, while a picture over beats is drawn over the one before.
    [[nodiscard]] std::optional<double> front() const noexcept;

private:
    static constexpr std::int64_t block = 64;

    // A signal by its frames: the ring has as many as `room_`, and the ends of each block.
    struct Trace {
        std::vector<float> volts{}; // NaN where there is nothing
        std::vector<Column> ends{};
    };
    struct Place { // of the song, at a frame
        std::int64_t frame = 0;
        double tick = 0.0;
        double ticks_per_frame = 0.0;
        bool playing = false;
    };

    void make_room();
    void clear();
    void sweep();
    [[nodiscard]] std::int64_t span_frames() const noexcept;
    [[nodiscard]] float at(const Trace& trace, std::int64_t frame) const noexcept;
    void close_block(Trace& trace, std::int64_t number);
    [[nodiscard]] std::optional<std::int64_t> newest_rise(std::int64_t before,
                                                          std::int64_t after) const noexcept;
    [[nodiscard]] std::optional<std::int64_t> newest_start() const noexcept;
    // The least and the most from one frame to before another; NaN if there is nothing.
    [[nodiscard]] Column ends(const Trace& trace, std::int64_t from,
                              std::int64_t to) const noexcept;
    // The same of the picture, which can be drawn over the one before.
    [[nodiscard]] std::int64_t frame_of(std::int64_t in_picture) const noexcept;

    double sample_rate_;
    ScopeSpan span_ = ScopeSeconds{};
    std::optional<ScopeTrigger> trigger_{};
    bool holds_ = false;
    std::optional<std::uint32_t> number_{};
    std::array<Trace, engine::scope_traces> traces_{};
    std::int64_t room_ = 0;   // frames
    std::int64_t begin_ = 0;  // the oldest frame there is
    std::int64_t end_ = 0;    // after the newest
    std::int64_t looked_ = 0; // for rises, until there
    std::int64_t start_ = 0;  // of the picture
    std::int64_t width_ = 1;  // of the picture, in frames
    std::deque<Place> places_{};
};

} // namespace evenflow::app
