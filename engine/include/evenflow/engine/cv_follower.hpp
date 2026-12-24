// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/cv_kept_settings.hpp>
#include <evenflow/engine/cv_module.hpp>
#include <evenflow/engine/follower.hpp>
#include <evenflow/engine/follower_player.hpp>
#include <evenflow/engine/realtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evenflow::engine {

// The follower as a CV module (FOL-1 to FOL-6): how loud a sound is. On each point it has
// measured the sound up to there, and its output gets there on the next: a third of a
// millisecond later, whatever the buffer. That counts as part of its delay.
class CvFollower final : public CvModule {
public:
    enum Input : std::size_t {
        gain, low_cut, low_cut_hz, high_cut, high_cut_hz, detect, rise, fall, scale,
        floor, ceiling, delay_synced, delay, delay_note,
        level, bias,
        inputs
    };

    explicit CvFollower(CvRange range);

    [[nodiscard]] static std::vector<double> settings_of(const Follower& follower,
                                                         double level = 1.0, double bias = 0.0);

    // Before each run() of the graph: the sound of its frames, or null for silence.
    void hear(const double* left, const double* right, std::size_t frames) noexcept
        EVENFLOW_REALTIME;

    [[nodiscard]] CvPorts ports() const noexcept override;
    void prepare(double sample_rate, std::size_t max_frames) override;
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override;
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override;

private:
    // The sound of so many frames, which the follower goes through.
    void measure(std::int64_t frames) noexcept EVENFLOW_REALTIME;
    // Its output that many frames before the last it has measured.
    [[nodiscard]] double ago(double frames) const noexcept EVENFLOW_REALTIME;

    CvRange range_;
    CvKeptSettings<Follower> settings_{};
    double sample_rate_ = 48000.0;
    FollowerPlayer player_;

    // The sound that is not measured yet, in a ring.
    std::vector<std::array<double, 2>> sound_{};
    std::size_t next_sound_ = 0;
    std::size_t waiting_ = 0;

    // Its output, from 0 to 1, after every so many frames, for as long as it can be held back:
    // a ring too.
    std::vector<float> outputs_{};
    std::int64_t measured_ = 0;

    // Its last line, before Level and Bias.
    double from_ = 0.0;
    double to_ = 0.0;
    std::int64_t length_ = 0;
};

} // namespace evenflow::engine
