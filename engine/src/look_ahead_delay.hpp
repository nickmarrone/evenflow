// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The delay of an effect that looks ahead (CMP-5, GAT-2): the sound comes out as late as it
// looks ahead, which is its latency (FX-7). Another look-ahead is gone over to in a fade.

#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace evenflow::engine {

class LookAheadDelay {
public:
    using Frame = std::array<double, 2>;

    // `milliseconds`: what the setting can be, of which it starts with the one at `place`.
    LookAheadDelay(double sample_rate, std::span<const double> milliseconds, double place,
                   std::size_t fade_frames);

    // UI thread, before it plays.
    [[nodiscard]] std::size_t latency() const noexcept { return latency_; }

    // Audio thread. Before a block: the setting as it is now.
    void aim(double place) noexcept EVENFLOW_REALTIME;
    // Takes a frame in and gives the one that is due.
    [[nodiscard]] Frame next(const Frame& in) noexcept EVENFLOW_REALTIME;
    // As many frames of silence, which cost nothing once it holds nothing else.
    void skip(std::size_t frames) noexcept EVENFLOW_REALTIME;
    // The longest delay that is heard: either of the two while it goes over.
    [[nodiscard]] std::size_t longest() const noexcept EVENFLOW_REALTIME;
    [[nodiscard]] bool rings() const noexcept EVENFLOW_REALTIME { return quiet_ < longest(); }
    void reset() noexcept EVENFLOW_REALTIME;

private:
    [[nodiscard]] std::size_t frames_of(double place) const noexcept EVENFLOW_REALTIME;

    double sample_rate_;
    std::span<const double> milliseconds_;
    std::size_t fade_frames_;
    // As many of the last frames as the longest look-ahead needs, whatever it is set to:
    // another one then has its sound at once.
    std::vector<Frame> ring_{};
    std::size_t write_ = 0;
    std::size_t quiet_ = 0; // how many of the last ones are silent, at most all
    std::size_t latency_ = 0;
    // While it goes over to that: from which, and how much is left.
    std::size_t former_ = 0;
    std::size_t fade_left_ = 0;
    bool started_ = false;
};

} // namespace evenflow::engine
