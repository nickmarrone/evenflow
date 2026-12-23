// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::app::look {

namespace {

double linear(std::uint8_t channel) noexcept
{
    const double value = channel / 255.0;
    return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

// The relative luminance of WCAG 2.2.
double luminance(Colour colour) noexcept
{
    return 0.2126 * linear(colour.red) + 0.7152 * linear(colour.green)
           + 0.0722 * linear(colour.blue);
}

// What is there and does nothing now: only its outline, dashed.
PartStyle not_in_use() noexcept
{
    return {.outline = edge, .dashed = true, .text = muted};
}

} // namespace

Colour source_colour(Source source) noexcept
{
    switch (source) {
    case Source::lfo: return rgb(0xff7a5c);
    case Source::envelope: return rgb(0x5cc8ff);
    case Source::sequencer: return rgb(0xff8fd6);
    case Source::follower: return rgb(0xb6f06a);
    case Source::random: return rgb(0xc9a2ff);
    case Source::clip_modulation: return rgb(0x4fe0c8);
    case Source::macro: return rgb(0xffd27a);
    case Source::note: break;
    }
    return rgb(0xc6d1ca);
}

double contrast(Colour a, Colour b) noexcept
{
    const auto [darker, lighter] = std::minmax({luminance(a), luminance(b)});
    return (lighter + 0.05) / (darker + 0.05);
}

Colour mix(Colour a, Colour b, double part) noexcept
{
    const auto channel = [part](std::uint8_t from, std::uint8_t to) {
        const double value = from + (static_cast<double>(to) - from) * std::clamp(part, 0.0, 1.0);
        return static_cast<std::uint8_t>(std::lround(value));
    };
    return {.red = channel(a.red, b.red),
            .green = channel(a.green, b.green),
            .blue = channel(a.blue, b.blue)};
}

Colour text_on(Colour back) noexcept
{
    const auto better = [back](Colour dark, Colour light) {
        return contrast(dark, back) >= contrast(light, back) ? dark : light;
    };
    const Colour own = better(ink_on_light, ink);
    return contrast(own, back) >= least_for_text ? own : better(rgb(0x000000), rgb(0xffffff));
}

PartStyle button(bool on, bool in_use) noexcept
{
    if (!in_use) {
        return not_in_use();
    }
    return on ? PartStyle{.fill = ink, .text = ink_on_light, .bold = true}
              : PartStyle{.fill = field, .outline = edge, .text = ink};
}

PartStyle tab(bool chosen) noexcept
{
    return button(chosen);
}

PartStyle on_off_switch(bool on, bool in_use) noexcept
{
    if (!in_use) {
        return not_in_use();
    }
    return on ? PartStyle{.fill = live, .sign = Sign::knob_right, .sign_colour = ink_on_light}
              : PartStyle{.fill = well, .outline = edge, .sign = Sign::knob_left, .sign_colour = muted};
}

PartStyle field_style(FieldState state) noexcept
{
    switch (state) {
    case FieldState::typed_in:
        return {.fill = ink, .text = ink_on_light, .sign = Sign::caret, .sign_colour = ink_on_light};
    case FieldState::missing:
        return {.fill = well, .outline = warning, .text = ink, .sign = Sign::triangle, .sign_colour = warning};
    case FieldState::not_in_use: return not_in_use();
    case FieldState::shows: break;
    }
    return {.fill = well, .outline = edge, .text = ink};
}

SliderStyle slider(Mark mark, Source source, bool in_use) noexcept
{
    if (!in_use) {
        return {.groove = not_in_use(), .handle = {}, .mark = {}};
    }
    const Colour colour = source_colour(source);
    SliderStyle style{.groove = {.fill = well, .outline = edge},
                      .handle = PartStyle{.fill = ink},
                      .mark = {}};
    switch (mark) {
    case Mark::none: break;
    case Mark::offset:
        style.mark = PartStyle{.fill = colour};
        style.hatched = true;
        break;
    case Mark::range:
        style.mark = PartStyle{.fill = colour};
        style.ends = true;
        // Hollow: the hand does not set where it is.
        style.handle = PartStyle{.fill = ground, .outline = ink, .line_width = 2.0F};
        break;
    case Mark::held:
        style.mark = PartStyle{.outline = colour, .line_width = 1.5F, .dashed = true};
        break;
    case Mark::lane:
        style.mark = PartStyle{.outline = ink, .line_width = 2.0F, .dashed = true};
        style.place = true;
        break;
    }
    return style;
}

PartStyle can_be_mapped(Source source) noexcept
{
    return {.outline = source_colour(source), .line_width = 1.5F, .text = ink_on_light, .bold = true};
}

MeterStyle meter_style(bool clipped) noexcept
{
    return {.back = well,
            .level = meter,
            .clip_light = clipped ? PartStyle{.fill = warning, .sign = Sign::triangle, .sign_colour = ink_on_light}
                                  : PartStyle{.fill = well, .outline = line}};
}

CardStyle card(CardState state) noexcept
{
    const PartStyle face{.fill = panel};
    const PartStyle on{.fill = live, .sign = Sign::knob_right, .sign_colour = ink_on_light};
    const PartStyle bad{.fill = warning, .text = ink_on_light, .bold = true,
                        .sign = Sign::triangle, .sign_colour = ink_on_light};
    switch (state) {
    case CardState::off:
        return {.card = face, .name = muted, .power = {.outline = edge, .line_width = 2.0F},
                .note = PartStyle{.text = muted, .bold = true}, .words = "Off"};
    case CardState::frozen:
        return {.card = face, .name = ink, .power = on,
                .note = PartStyle{.fill = ink, .text = ink_on_light, .bold = true}, .words = "Frozen"};
    case CardState::loading:
        return {.card = face, .name = ink, .power = on,
                .note = PartStyle{.outline = edge, .dashed = true, .text = ink, .bold = true},
                .words = "Loading"};
    case CardState::crashed: return {.card = face, .name = ink, .power = on, .note = bad, .words = "Crashed"};
    case CardState::missing: return {.card = face, .name = ink, .power = on, .note = bad, .words = "Missing"};
    case CardState::on: break;
    }
    return {.card = face, .name = ink, .power = on, .note = {}, .words = ""};
}

} // namespace evenflow::app::look
