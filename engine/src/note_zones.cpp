// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_zones.hpp"

#include <algorithm>
#include <cmath>

namespace evenflow::engine {
namespace {

bool within(const NoteZone& zone, std::uint8_t value) noexcept EVENFLOW_REALTIME
{
    return value >= zone.low && value <= zone.high;
}

// How far `value`, in the zone, is up its fades: 0 at the very end of one, 1 past both.
double up_the_fades(const NoteZone& zone, std::uint8_t value) noexcept EVENFLOW_REALTIME
{
    double level = 1.0;
    if (value - zone.low < zone.fade_low) {
        level *= static_cast<double>(value - zone.low) / zone.fade_low;
    }
    if (zone.high - value < zone.fade_high) {
        level *= static_cast<double>(zone.high - value) / zone.fade_high;
    }
    return level;
}

// The velocity `level` of the way from the softest to this one.
std::uint8_t faded(std::uint8_t velocity, double level) noexcept EVENFLOW_REALTIME
{
    constexpr double softest = MidiNote::min_velocity;
    return static_cast<std::uint8_t>(
        std::lround(softest + (static_cast<double>(velocity) - softest) * level));
}

std::uint8_t whole(double value) noexcept EVENFLOW_REALTIME
{
    return static_cast<std::uint8_t>(
        std::lround(std::clamp(value, 0.0, static_cast<double>(StackDevice::max_selector))));
}

} // namespace

std::uint8_t velocity_past(std::span<const NoteZones> through, std::uint8_t pitch,
                           std::uint8_t velocity) noexcept EVENFLOW_REALTIME
{
    for (const NoteZones& zones : through) {
        if (!within(zones.keys, pitch) || !within(zones.velocities, velocity)) {
            return 0;
        }
        velocity = faded(velocity, up_the_fades(zones.keys, pitch)
                                       * up_the_fades(zones.velocities, velocity));
    }
    return velocity;
}

bool plays_at(const NoteZone& zone, double value) noexcept EVENFLOW_REALTIME
{
    return within(zone, whole(value));
}

double level_at(const NoteZone& zone, double value) noexcept EVENFLOW_REALTIME
{
    const std::uint8_t at = whole(value);
    return within(zone, at) ? up_the_fades(zone, at) : 0.0;
}

std::uint8_t velocity_chosen(std::span<const LayerChoice> choices, const DestinationValues& values,
                             std::size_t frame, std::uint8_t velocity) noexcept EVENFLOW_REALTIME
{
    for (const LayerChoice& choice : choices) {
        const double selector = values.at(choice.selector).at(frame);
        if (!plays_at(choice.zone, selector)) {
            return 0;
        }
        velocity = faded(velocity, level_at(choice.zone, selector));
    }
    return velocity;
}

} // namespace evenflow::engine
