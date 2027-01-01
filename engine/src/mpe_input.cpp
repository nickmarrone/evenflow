// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/engine/mpe_input.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::engine {
namespace {

constexpr std::uint8_t data_entry = 6;
constexpr std::uint8_t data_entry_fine = 38;
constexpr std::uint16_t bend_range_setting = 0;
constexpr std::uint16_t zone_setting = 6;

} // namespace

MpeInput::MpeInput(bool mpe) noexcept
{
    lower_players_.fill(nobody);
    upper_players_.fill(nobody);
    if (mpe) {
        lower_.channels = 15;
    }
}

const MpeInput::Zone* MpeInput::zone_of(std::uint8_t channel) const noexcept EVENFLOW_REALTIME
{
    if (lower_.channels > 0 && channel <= lower_.channels) {
        return &lower_;
    }
    if (upper_.channels > 0 && channel >= upper_channel - upper_.channels) {
        return &upper_;
    }
    return nullptr;
}

bool MpeInput::sets_something(const MidiMessage& in) noexcept EVENFLOW_REALTIME
{
    return in.is_control_change()
           && (in.data1 == data_entry || in.data1 == data_entry_fine
               || (in.data1 >= 96 && in.data1 <= 101));
}

bool MpeInput::follow_settings(const MidiMessage& in) noexcept EVENFLOW_REALTIME
{
    if (!sets_something(in)) {
        return false;
    }
    Channel& state = channels_[in.channel()];
    const auto value = static_cast<std::uint16_t>(in.data2);
    switch (in.data1) {
    case 101:
        state.setting = static_cast<std::uint16_t>((state.setting & 0x7FU) | (static_cast<unsigned>(value) << 7U));
        return false;
    case 100:
        state.setting = static_cast<std::uint16_t>((state.setting & 0x3F80U) | value);
        return false;
    case 99: // one that is not registered
    case 98:
        state.setting = no_setting;
        return false;
    case data_entry:
    case data_entry_fine:
        break;
    default:
        return false;
    }
    if (state.setting == zone_setting && in.data1 == data_entry
        && (in.channel() == lower_channel || in.channel() == upper_channel)) {
        set_zone(in.channel() == upper_channel,
                 static_cast<std::uint8_t>(std::min<std::uint16_t>(value, 15)));
        return true;
    }
    if (state.setting == bend_range_setting) {
        if (const Zone* const of = zone_of(in.channel())) {
            Zone& zone = of == &lower_ ? lower_ : upper_;
            double& range = in.channel() == first_of(zone) ? zone.zone_range : zone.note_range;
            const double whole = std::floor(range);
            range = std::min(in.data1 == data_entry ? static_cast<double>(value)
                                                    : whole + value / 100.0,
                             max_note_bend);
        }
    }
    return false;
}

void MpeInput::set_zone(bool upper, std::uint8_t channels) noexcept EVENFLOW_REALTIME
{
    Zone& zone = upper ? upper_ : lower_;
    Zone& other = upper ? lower_ : upper_;
    zone = Zone{.channels = channels};
    // The one that was set last has its channels: the other keeps those that are left.
    const int left = channels == 0 ? 15 : 14 - channels;
    other.channels = static_cast<std::uint8_t>(std::clamp<int>(other.channels, 0, std::max(left, 0)));
    for (std::size_t n = 0; n < channels_.size(); ++n) {
        channels_[n].bend = 0.0;
        channels_[n].pressure = 0;
        channels_[n].slide = 64;
    }
}

} // namespace evenflow::engine
