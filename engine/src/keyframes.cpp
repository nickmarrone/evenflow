// SPDX-License-Identifier: AGPL-3.0-or-later
#include <evenflow/engine/keyframes.hpp>

#include <evenflow/engine/lfo.hpp>

#include "kind_settings.hpp"
#include "setting_limits.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>

namespace evenflow::engine {
namespace {

constexpr std::array<EffectSettingChoice, keyframe_move_words.size()> move_choices{{
    {.word = "step", .name = "Step"},
    {.word = "straight", .name = "Straight"},
    {.word = "smooth", .name = "Smooth"},
    {.word = "bend", .name = "Bend"},
}};

constexpr std::array<EffectSetting, Keyframes::channel> own_settings{{
    {.key = "position", .name = "Position", .decimals = 3, .share = true},
}};
constexpr std::array<EffectSetting, Keyframes::Channel::count> channel_settings{{
    detail::volts_input("input", "Input", Keyframes::max_volts),
    {.key = "level", .name = "Level", .decimals = 2, .share = true},
    {.key = "move",
     .name = "Move",
     .type = EffectSetting::Type::list,
     .max = static_cast<double>(move_choices.size() - 1),
     .initial = 1.0,
     .choices = move_choices},
    detail::bend_setting("bend", "Bend"),
}};
constexpr auto channel_text = detail::numbered_text<Keyframes::max_channels>(channel_settings);
constexpr auto keyframes_settings =
    detail::joined(own_settings, detail::numbered(channel_settings, channel_text));

// How many keyframes are at that place or before it.
std::size_t so_far(std::span<const Keyframes::Keyframe> keyframes, double where) noexcept
    EVENFLOW_REALTIME
{
    return static_cast<std::size_t>(
        std::ranges::upper_bound(keyframes, where, {}, &Keyframes::Keyframe::position)
        - keyframes.begin());
}

// The level of a channel at a place of which `so_far` is known. There are some keyframes.
double level_at(std::span<const Keyframes::Keyframe> keyframes, std::size_t so_far, double where,
                std::size_t channel, KeyframeMove move, double bend) noexcept EVENFLOW_REALTIME
{
    const Keyframes::Keyframe& before = keyframes[std::max<std::size_t>(so_far, 1) - 1];
    const Keyframes::Keyframe& after = keyframes[std::min(so_far, keyframes.size() - 1)];
    const double from = before.levels[channel];
    if (move == KeyframeMove::step || after.position <= before.position) {
        return from;
    }
    const double part = std::clamp(
        (where - before.position) / (after.position - before.position), 0.0, 1.0);
    const double moved = move == KeyframeMove::smooth ? part * part * (3.0 - 2.0 * part)
                         : move == KeyframeMove::bend ? bent(part, bend)
                                                      : part;
    return from + (after.levels[channel] - from) * moved;
}

class CvKeyframes final : public detail::CvKindModule {
public:
    explicit CvKeyframes(const Keyframes& tool)
        : CvKindModule(tool), keyframes_(tool.keyframes), trying_(tool.trying),
          channels_(tool.channels.size())
    {
        for (std::size_t n = 0; n < channels_; ++n) {
            controls_[n] = tool.channels[n].level;
        }
    }

    void prepare(double sample_rate, std::size_t /*max_frames*/) override
    {
        pulse_.prepare(sample_rate);
    }
    void run(CvStretch& stretch) noexcept EVENFLOW_REALTIME override
    {
        pulse_.go_on(stretch);
        const double now = value(stretch, Keyframes::place).first;
        if (known_ && passed(now)) {
            pulse_.strike();
        }
        known_ = true;
        last_ = now;
        if (stands(stretch)) {
            stretch.lengthen();
        }
        until_the_next(stretch, now);
        const std::size_t mix = channels_;
        const std::size_t gate = channels_ + 1;
        stretch.out(gate, pulse_.volts(stretch));

        const double later = value(stretch, Keyframes::place).second;
        const std::size_t here = so_far(keyframes_, now);
        const bool by_keyframes = !keyframes_.empty() && !trying_;
        double sum_from = 0.0;
        double sum_to = 0.0;
        const bool sums = stands(stretch) && !pulse_.on() && stretch.sums();
        for (std::size_t n = 0; n < channels_; ++n) {
            const auto of = [&](std::size_t setting) noexcept EVENFLOW_REALTIME {
                return Keyframes::channel + n * Keyframes::Channel::count + setting;
            };
            const auto control = value(stretch, of(Keyframes::Channel::amount));
            double from = control.first;
            double to = control.second;
            if (by_keyframes) {
                const auto move = static_cast<KeyframeMove>(
                    std::lround(value(stretch, of(Keyframes::Channel::way)).first));
                const double bend = value(stretch, of(Keyframes::Channel::curve)).first;
                const auto heard = [&](double where, double moved) noexcept EVENFLOW_REALTIME {
                    // What moves the control moves the level by as much.
                    return std::clamp(level_at(keyframes_, here, where, n, move, bend) + moved
                                          - controls_[n],
                                      0.0, 1.0);
                };
                from = heard(now, control.first);
                to = heard(later, control.second);
            }
            const std::size_t signal = of(Keyframes::Channel::signal);
            const CvReading in = stretch.patched(signal)
                                     ? stretch.in(signal)
                                     : CvReading{.from = Keyframes::max_volts,
                                                 .to = Keyframes::max_volts};
            stretch.out(n, in.from * from, in.to * to);
            if (sums) {
                for (const std::size_t output : {n, mix}) {
                    if (stretch.patched(signal)) {
                        stretch.gain(output, signal, from);
                    } else {
                        stretch.add(output, in.from * from);
                    }
                }
            }
            sum_from += in.from * from;
            sum_to += in.to * to;
        }
        stretch.out(mix, sum_from, sum_to);
        if (!pulse_.on()) {
            stretch.rest();
        }
    }
    void take_over_from(const CvModule& previous) noexcept EVENFLOW_REALTIME override
    {
        const auto& was = static_cast<const CvKeyframes&>(previous);
        known_ = was.known_;
        last_ = was.last_;
        pulse_.take_over_from(was.pulse_);
    }
    // Those of the channels come first, and there can be more or fewer of them.
    [[nodiscard]] std::optional<std::size_t>
    output_before(std::size_t output, const CvModule& previous) const noexcept
        EVENFLOW_REALTIME override
    {
        const std::size_t were = static_cast<const CvKeyframes&>(previous).channels_;
        if (output >= channels_) {
            return output - channels_ + were;
        }
        return output < were ? std::optional(output) : std::nullopt;
    }

private:
    // Whether no level moves, and so nothing but the inputs.
    [[nodiscard]] bool stands(const CvStretch& stretch) const noexcept EVENFLOW_REALTIME
    {
        bool all = stretch.stands(Keyframes::place);
        for (std::size_t n = 0; all && n < channels_; ++n) {
            all = stretch.stands(Keyframes::channel + n * Keyframes::Channel::count
                                 + Keyframes::Channel::amount);
        }
        return all;
    }
    // Whether Position has come to a keyframe since the stretch before, or gone past one.
    [[nodiscard]] bool passed(double now) const noexcept EVENFLOW_REALTIME
    {
        return std::ranges::any_of(
            keyframes_, [&](const Keyframes::Keyframe& each) noexcept EVENFLOW_REALTIME {
                return now > last_ ? each.position > last_ && each.position <= now
                                   : each.position < last_ && each.position >= now;
            });
    }

    // Ends the stretch where Position gets to the next keyframe, or leaves this one downwards.
    void until_the_next(CvStretch& stretch, double now) const noexcept EVENFLOW_REALTIME
    {
        const double later = value(stretch, Keyframes::place).second;
        const std::size_t here = so_far(keyframes_, now);
        const bool up = later > now;
        if (later == now || (up ? here == keyframes_.size() : here == 0)) {
            return;
        }
        const double next = keyframes_[up ? here : here - 1].position;
        if (up ? later < next : later > next) {
            return;
        }
        const double part = (next - now) / (later - now);
        stretch.cut(std::max<std::int64_t>(
            1, static_cast<std::int64_t>(
                   std::ceil(part * static_cast<double>(stretch.length()) - 1.0e-6))));
    }

    std::vector<Keyframes::Keyframe> keyframes_;
    bool trying_;
    std::size_t channels_;
    std::array<double, Keyframes::max_channels> controls_{};
    CvPulse pulse_;
    bool known_ = false;
    double last_ = 0.0; // Position, where the stretch before began
};

} // namespace

void check_settings(const Keyframes& tool)
{
    detail::check_for_project(tool);
    if (std::ranges::adjacent_find(tool.keyframes, std::ranges::greater_equal{},
                                   &Keyframes::Keyframe::position)
        != tool.keyframes.end()) {
        throw std::invalid_argument("Project: keyframes are in the order of their positions");
    }
}

std::optional<std::size_t> Keyframes::keyframe_at(double where) const noexcept
{
    const auto found = std::ranges::find_if(keyframes, [where](const Keyframe& each) {
        return std::abs(each.position - where) < same_place;
    });
    return found != keyframes.end()
               ? std::optional(static_cast<std::size_t>(found - keyframes.begin()))
               : std::nullopt;
}

std::array<double, Keyframes::max_channels> Keyframes::levels_at(double where) const noexcept
{
    std::array<double, max_channels> levels{};
    if (!keyframes.empty()) { // those of channels that there are not are kept too
        levels = keyframes[std::max<std::size_t>(so_far(keyframes, where), 1) - 1].levels;
    }
    for (std::size_t n = 0; n < channels.size(); ++n) {
        const Channel& each = channels[n];
        levels[n] = keyframes.empty() || trying ? each.level
                                                : level_at(keyframes, so_far(keyframes, where),
                                                           where, n, each.move, each.bend);
    }
    return levels;
}

void Keyframes::turn(std::size_t of_channel, double level)
{
    const std::optional<std::size_t> on = keyframe_at(position);
    if (!on && !keyframes.empty() && !trying) {
        // The others stay where they are heard.
        const auto levels = levels_at(position);
        for (std::size_t n = 0; n < channels.size(); ++n) {
            channels[n].level = levels[n];
        }
        trying = true;
    }
    channels.at(of_channel).level = std::clamp(level, 0.0, 1.0);
    if (on) {
        keyframes[*on].levels[of_channel] = channels[of_channel].level;
    }
}

void Keyframes::move_to(double to)
{
    position = std::clamp(to, 0.0, 1.0);
    trying = false;
}

bool Keyframes::put(const Keyframe& keyframe)
{
    if (keyframes.size() == max_keyframes || keyframe_at(keyframe.position)) {
        return false;
    }
    keyframes.insert(
        keyframes.begin()
            + static_cast<std::ptrdiff_t>(so_far(keyframes, keyframe.position)),
        keyframe);
    return true;
}

bool Keyframes::add()
{
    if (!put({.position = position, .levels = levels_at(position)})) {
        return false;
    }
    trying = false;
    return true;
}

bool Keyframes::move(std::size_t keyframe, double to)
{
    const std::vector<Keyframe> before = keyframes;
    Keyframe moved = keyframes.at(keyframe);
    moved.position = std::clamp(to, 0.0, 1.0);
    remove(keyframe);
    if (!put(moved)) {
        keyframes = before;
        return false;
    }
    return true;
}

bool Keyframes::copy(std::size_t keyframe, double to)
{
    Keyframe copied = keyframes.at(keyframe);
    copied.position = std::clamp(to, 0.0, 1.0);
    return put(copied);
}

void Keyframes::remove(std::size_t keyframe)
{
    keyframes.erase(keyframes.begin() + static_cast<std::ptrdiff_t>(keyframe));
}

std::span<const EffectSetting> Keyframes::settings() const noexcept
{
    return std::span<const EffectSetting>(keyframes_settings)
        .first(channel + channels.size() * Channel::count);
}

std::string Keyframes::output_name(std::size_t output) const
{
    if (output < channels.size() && !channels[output].name.empty()) {
        return channels[output].name;
    }
    return output < channels.size() ? "Out " + std::to_string(output + 1)
           : output == mix()        ? "Mix"
                                    : "Gate";
}

std::unique_ptr<CvModule> Keyframes::module(const ModuleMaking& /*making*/) const
{
    return std::make_unique<CvKeyframes>(*this);
}

} // namespace evenflow::engine
