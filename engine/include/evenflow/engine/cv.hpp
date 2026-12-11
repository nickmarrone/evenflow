// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

namespace evenflow::engine {

// The voltage a CV output produces at digital full scale unless the user says
// otherwise (CV-2; proposed).
inline constexpr double default_cv_span_volts = 10.0;

// An output channel of the audio device that the user marked as a CV output
// (CV-1): its name, which Projects refer to it by (CV-3), the channel number
// counted from 0, and its span (CV-2). These are device settings: they belong
// to the user's settings, never to a Project (PRJ-5), and the app hands them
// to the engine with Engine::set_cv_outputs().
struct CvOutput {
    std::string name;
    std::uint32_t channel = 0;
    double span_volts = default_cv_span_volts;

    friend bool operator==(const CvOutput&, const CvOutput&) = default;
};

} // namespace evenflow::engine
