// SPDX-License-Identifier: AGPL-3.0-or-later

#include "note_zones.hpp"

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

} // namespace

std::uint8_t velocity_past(std::span<const NoteZones> through, std::uint8_t pitch,
                           std::uint8_t velocity) noexcept EVENFLOW_REALTIME
{
    for (const NoteZones& zones : through) {
        if (!within(zones.keys, pitch) || !within(zones.velocities, velocity)) {
            return 0;
        }
        const double level =
            up_the_fades(zones.keys, pitch) * up_the_fades(zones.velocities, velocity);
        constexpr double softest = MidiNote::min_velocity;
        velocity = static_cast<std::uint8_t>(
            std::lround(softest + (static_cast<double>(velocity) - softest) * level));
    }
    return velocity;
}

} // namespace evenflow::engine
