// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/round_trip.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace evenflow::app {

namespace {

// Tenths of a millisecond, without the locale's decimal sign.
long tenths_of(std::int64_t frames, double sample_rate) noexcept
{
    return sample_rate > 0.0
               ? std::lround(10'000.0 * static_cast<double>(std::abs(frames)) / sample_rate)
               : 0;
}

std::string ms_text(std::int64_t frames, double sample_rate)
{
    const long tenths = tenths_of(frames, sample_rate);
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " ms";
}

} // namespace

std::int64_t RoundTrip::device_frames() const noexcept
{
    return std::int64_t{output_frames} + std::int64_t{input_frames};
}

std::int64_t RoundTrip::correction_frames() const noexcept
{
    return correction ? std::llround(correction->ms * sample_rate / 1000.0) : 0;
}

std::int64_t RoundTrip::total_frames() const noexcept
{
    return std::max<std::int64_t>(0, device_frames() + correction_frames());
}

std::int64_t RoundTrip::corrected_input_frames() const noexcept
{
    return total_frames() - std::int64_t{output_frames};
}

bool RoundTrip::is_measured() const noexcept
{
    return correction && correction->sample_rate == sample_rate
           && correction->buffer_frames == buffer_frames;
}

std::string frames_text(std::int64_t frames, double sample_rate, bool with_sign)
{
    const std::int64_t count = std::abs(frames);
    const std::string sign = frames < 0 ? "-" : with_sign && frames > 0 ? "+" : "";
    return sign + ms_text(frames, sample_rate) + ", " + std::to_string(count)
           + (count == 1 ? " sample" : " samples");
}

std::string round_trip_text(const RoundTrip& trip)
{
    std::string text = frames_text(trip.total_frames(), trip.sample_rate);
    const std::int64_t correction = trip.correction_frames();
    if (correction == 0) {
        return text;
    }
    text += ". The device says " + ms_text(trip.device_frames(), trip.sample_rate)
            + ", and the correction " + (correction > 0 ? "adds " : "takes off ")
            + ms_text(correction, trip.sample_rate);
    if (!trip.is_measured()) {
        text += ", as at " + std::to_string(std::lround(trip.correction->sample_rate)) + " Hz and "
                + std::to_string(trip.correction->buffer_frames) + " frames";
    }
    return text;
}

} // namespace evenflow::app
