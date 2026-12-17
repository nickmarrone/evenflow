// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// The compressor's static gain computer (CMP-1, CMP-4), shared by the audio
// thread and the panel's curve (CMP-7). It is the soft-knee gain computer of
// D. Giannoulis, M. Massberg, J. D. Reiss, "Digital Dynamic Range Compressor
// Design - A Tutorial and Analysis", JAES 60(6), 2012, in decibels.
//
// The input and threshold are in dBFS, the knee in dB, and the ratio in :1;
// a ratio of infinity is a limiter. The result is the gain change in dB, zero
// or negative (g_c = y - x).

#include <evenflow/engine/realtime.hpp>

#include <cmath>
#include <limits>

namespace evenflow::engine {

[[nodiscard]] inline double compressor_gain_reduction_db(double input_db,
                                                         double threshold_db,
                                                         double ratio,
                                                         double knee_db) noexcept
    EVENFLOW_REALTIME
{
    const double slope =
        std::isinf(ratio) ? 0.0 : ratio > 0.0 ? 1.0 / ratio : 1.0;
    if (!(knee_db > 0.0)) {
        if (!(input_db > threshold_db)) {
            return 0.0;
        }
        return (slope - 1.0) * (input_db - threshold_db);
    }
    const double over_threshold = input_db - threshold_db;
    if (2.0 * over_threshold < -knee_db) {
        return 0.0;
    }
    if (2.0 * std::abs(over_threshold) <= knee_db) {
        const double over = over_threshold + 0.5 * knee_db;
        return (slope - 1.0) * over * over / (2.0 * knee_db);
    }
    return (slope - 1.0) * over_threshold;
}

// What an input at 0 dBFS loses under the static curve: half of it is the
// automatic make-up (CMP-4).
[[nodiscard]] inline double compressor_auto_makeup_db(double threshold_db, double ratio,
                                                       bool limit, double knee_db) noexcept
    EVENFLOW_REALTIME
{
    const double effective =
        limit ? std::numeric_limits<double>::infinity() : ratio;
    return -0.5 * compressor_gain_reduction_db(0.0, threshold_db, effective, knee_db);
}

} // namespace evenflow::engine
