// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/colour.hpp>

#include <cstdint>
#include <optional>

// The approved look (docs/design): its colours, and how each common part of the
// window shows each of its states. Without widgets, so that a test can measure
// every state (TEST-10): the app paints from what is said here
// (app/src/parts.hpp), and from nothing else.
namespace evenflow::app::look {

using engine::Colour;

[[nodiscard]] constexpr Colour rgb(std::uint32_t code) noexcept
{
    return {.red = static_cast<std::uint8_t>(code >> 16U & 0xffU),
            .green = static_cast<std::uint8_t>(code >> 8U & 0xffU),
            .blue = static_cast<std::uint8_t>(code & 0xffU)};
}

// ---- Colours -------------------------------------------------------------------

// What things lie on.
inline constexpr Colour ground = rgb(0x12302a);
inline constexpr Colour bar = rgb(0x0d2620);
inline constexpr Colour panel = rgb(0x1a3d34);
inline constexpr Colour field = rgb(0x2a5245); // the face of a button
inline constexpr Colour well = rgb(0x0b211b); // what is typed in, grooves, meters

inline constexpr Colour line = rgb(0x3f6b5c); // divides areas; never the only sign of a control
inline constexpr Colour edge = rgb(0x6b9a88); // outlines a control

inline constexpr Colour ink = rgb(0xeef4e8);
inline constexpr Colour muted = rgb(0xa9c6b8);
inline constexpr Colour ink_on_light = rgb(0x10231d);

inline constexpr Colour live = rgb(0xf4e04d); // plays, is on, has the focus
inline constexpr Colour meter = rgb(0x74c796);
inline constexpr Colour nickel = rgb(0xc6d1ca); // a jack
inline constexpr Colour warning = rgb(0xffb9a3);
inline constexpr Colour stop_all = rgb(0xd0392e);

// What moves a control, each kind with a colour of its own (UI-90).
enum class Source : std::uint8_t {
    lfo,
    envelope,
    sequencer,
    follower,
    random,
    clip_modulation,
    macro,
    note
};
[[nodiscard]] Colour source_colour(Source source) noexcept;

// ---- Contrast ------------------------------------------------------------------

// Between two colours, as WCAG 2.2 measures it: from 1 to 21.
[[nodiscard]] double contrast(Colour a, Colour b) noexcept;

inline constexpr double least_for_text = 4.5; // UI-60
inline constexpr double least_for_signs = 3.0;

// `a`, with that part of `b` mixed in, from 0 to 1.
[[nodiscard]] Colour mix(Colour a, Colour b, double part) noexcept;

// Dark or light, whichever can be read better on a colour the user chose (UI-62).
// The look's own ink where that is enough, else black or white, one of which
// always is.
[[nodiscard]] Colour text_on(Colour back) noexcept;

// ---- Type ----------------------------------------------------------------------

inline constexpr float smallest_text = 12.0F; // UI-60, in points
inline constexpr float usual_text = 13.0F;

// ---- The parts and their states --------------------------------------------------

// What tells a state apart beside its colours (UI-61).
enum class Sign : std::uint8_t {
    none,
    triangle, // a warning
    knob_left, // a switch that is off
    knob_right, // and one that is on
    caret, // text is being typed
};

// How a part is painted. An empty colour leaves that out.
struct PartStyle {
    std::optional<Colour> fill{};
    std::optional<Colour> outline{};
    float line_width = 1.0F;
    bool dashed = false;
    std::optional<Colour> text{};
    bool bold = false;
    Sign sign = Sign::none;
    std::optional<Colour> sign_colour{};

    friend bool operator==(const PartStyle&, const PartStyle&) = default;
};

// A button that does something, or that stays on. Also one of several, as A | B.
[[nodiscard]] PartStyle button(bool on, bool in_use = true) noexcept;
// A tab, over what it shows.
[[nodiscard]] PartStyle tab(bool chosen) noexcept;
[[nodiscard]] PartStyle on_off_switch(bool on, bool in_use = true) noexcept;

// A choice, or a value to type.
enum class FieldState : std::uint8_t {
    shows,
    typed_in,
    missing, // what it names is not there
    not_in_use,
};
[[nodiscard]] PartStyle field_style(FieldState state) noexcept;

// What moves a slider beside the hand.
enum class Mark : std::uint8_t {
    none,
    offset, // hatched, which nothing else is
    range, // a band with ends, and a hollow handle
    held, // a Range that waits while the control is taken over (MOD-24)
    lane, // where a Lane has it, while that waits for the hand (UI-127)
};
struct SliderStyle {
    PartStyle groove;
    std::optional<PartStyle> handle; // none while the control is not in use
    std::optional<PartStyle> mark;
    bool hatched = false;
    bool ends = false; // the mark has an end stop on both sides
    bool place = false; // the mark is one place, and not a span
};
[[nodiscard]] SliderStyle slider(Mark mark, Source source, bool in_use = true) noexcept;
// The frame around a control that a Source, waiting to be mapped, can move.
[[nodiscard]] PartStyle can_be_mapped(Source source) noexcept;

struct MeterStyle {
    Colour back;
    Colour level;
    PartStyle clip_light; // over the scale; its sign is there once it has clipped
};
[[nodiscard]] MeterStyle meter_style(bool clipped) noexcept;

// The card of a Device (UI-82).
enum class CardState : std::uint8_t { on, off, frozen, loading, crashed, missing };
struct CardStyle {
    PartStyle card;
    Colour name;
    PartStyle power; // the round switch, filled while on
    std::optional<PartStyle> note; // the state in words, in place of the level
    const char* words; // of the note; empty when the card is on
};
[[nodiscard]] CardStyle card(CardState state) noexcept;

// Around, or on, any part. Both can be there at once (UI-63).
inline constexpr PartStyle selection{.outline = ink, .line_width = 2.0F};
inline constexpr PartStyle focus{.outline = live, .line_width = 2.0F};
inline constexpr PartStyle focus_gap{.outline = well, .line_width = 2.0F}; // within the focus line

} // namespace evenflow::app::look
