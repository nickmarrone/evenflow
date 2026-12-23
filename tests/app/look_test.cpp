// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/look.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace evenflow::app;
using Catch::Matchers::WithinAbs;
using look::Colour;
using look::PartStyle;

namespace {

// What a part can lie on.
constexpr Colour behind[] = {look::ground, look::bar, look::panel};
constexpr look::Source sources[] = {look::Source::lfo,      look::Source::envelope,
                                    look::Source::sequencer, look::Source::follower,
                                    look::Source::random,   look::Source::clip_modulation,
                                    look::Source::macro,    look::Source::note};

struct State {
    std::string name;
    std::vector<PartStyle> parts; // what tells it: all that is painted for it
};

using Kind = std::pair<std::string, std::vector<State>>;

State slider_state(std::string name, const look::SliderStyle& style)
{
    State state{std::move(name), {style.groove, style.handle.value_or(PartStyle{}),
                                  style.mark.value_or(PartStyle{})}};
    // Its hatching and its ends are shapes: a line of their own each.
    state.parts.push_back({.dashed = style.hatched, .bold = style.ends});
    return state;
}

State card_state(std::string name, look::CardState of)
{
    const auto style = look::card(of);
    return {std::move(name), {style.card, style.power, style.note.value_or(PartStyle{})}};
}

std::vector<Kind> every_state()
{
    using look::FieldState;
    using look::Mark;
    const auto lfo = look::Source::lfo;
    return {
        {"button", {{"off", {look::button(false)}}, {"on", {look::button(true)}},
                    {"not in use", {look::button(false, false)}}}},
        {"tab", {{"behind", {look::tab(false)}}, {"chosen", {look::tab(true)}}}},
        {"switch", {{"off", {look::on_off_switch(false)}}, {"on", {look::on_off_switch(true)}},
                    {"not in use", {look::on_off_switch(false, false)}}}},
        {"field", {{"shows", {look::field_style(FieldState::shows)}},
                   {"typed in", {look::field_style(FieldState::typed_in)}},
                   {"missing", {look::field_style(FieldState::missing)}},
                   {"not in use", {look::field_style(FieldState::not_in_use)}}}},
        {"slider", {slider_state("nothing moves it", look::slider(Mark::none, lfo)),
                    slider_state("an Offset", look::slider(Mark::offset, lfo)),
                    slider_state("a Range", look::slider(Mark::range, lfo)),
                    slider_state("taken over", look::slider(Mark::held, lfo)),
                    slider_state("not in use", look::slider(Mark::none, lfo, false))}},
        {"clip light", {{"dark", {look::meter_style(false).clip_light}},
                        {"clipped", {look::meter_style(true).clip_light}}}},
        {"card", {card_state("on", look::CardState::on), card_state("off", look::CardState::off),
                  card_state("frozen", look::CardState::frozen),
                  card_state("loading", look::CardState::loading),
                  card_state("crashed", look::CardState::crashed)}},
        {"line around", {{"none", {PartStyle{}}}, {"selected", {look::selection}},
                         {"focus", {look::focus, look::focus_gap}},
                         {"both", {look::selection, look::focus, look::focus_gap}}}},
    };
}

// Without any colour: whether two styles differ in shape, line or text, or in a
// fill so much lighter that it shows in grey.
bool differ_in_grey(const PartStyle& a, const PartStyle& b)
{
    const bool shape = a.dashed != b.dashed || a.bold != b.bold || a.sign != b.sign
                       || a.outline.has_value() != b.outline.has_value()
                       || a.fill.has_value() != b.fill.has_value();
    return shape || (a.fill && look::contrast(*a.fill, *b.fill) >= look::least_for_signs);
}

} // namespace

TEST_CASE("Contrast is measured as WCAG does", "[app][UI-60]")
{
    CHECK_THAT(look::contrast(look::rgb(0x000000), look::rgb(0xffffff)), WithinAbs(21.0, 1e-9));
    CHECK_THAT(look::contrast(look::ink, look::ink), WithinAbs(1.0, 1e-9));
    // A value worked out by hand from the definition: #767676 is the lightest
    // grey that text on white may have.
    CHECK(look::contrast(look::rgb(0x767676), look::rgb(0xffffff)) >= 4.5);
    CHECK(look::contrast(look::rgb(0x777777), look::rgb(0xffffff)) < 4.5);
}

TEST_CASE("The texts of the window can be read on what is behind them", "[app][UI-60][TEST-10]")
{
    for (const Colour back : {look::ground, look::bar, look::panel, look::field, look::well}) {
        for (const Colour text : {look::ink, look::muted, look::warning}) {
            CHECK(look::contrast(text, back) >= look::least_for_text);
        }
    }
    for (const Colour back : {look::ink, look::live, look::warning}) {
        CHECK(look::contrast(look::ink_on_light, back) >= look::least_for_text);
    }
    CHECK(look::contrast(look::rgb(0xffffff), look::stop_all) >= look::least_for_text);
    for (const auto source : sources) {
        CHECK(look::contrast(look::ink_on_light, look::source_colour(source)) >= look::least_for_text);
        // The tag beside a control's name, and its marks.
        for (const Colour back : behind) {
            CHECK(look::contrast(look::source_colour(source), back) >= look::least_for_text);
        }
        CHECK(look::contrast(look::source_colour(source), look::well) >= look::least_for_signs);
    }
}

TEST_CASE("Every state of every part has enough contrast", "[app][UI-60][TEST-10]")
{
    for (const auto& [kind, states] : every_state()) {
        for (const State& state : states) {
            for (const PartStyle& part : state.parts) {
                for (const Colour back : behind) {
                    INFO(kind << ", " << state.name);
                    const Colour under = part.fill.value_or(back);
                    if (part.text) {
                        CHECK(look::contrast(*part.text, under) >= look::least_for_text);
                    }
                    if (part.sign_colour) {
                        CHECK(look::contrast(*part.sign_colour, under) >= look::least_for_signs);
                    }
                    // Its shape: the outline, or the fill where it has none. A
                    // card is an area, the clip light is dark until it clips,
                    // and the gap is only there to keep two lines apart.
                    const bool area = part.fill == look::panel || part.outline == look::line
                                      || part == look::focus_gap || !(part.fill || part.outline);
                    if (!area) {
                        const Colour shape = part.outline ? *part.outline : *part.fill;
                        CHECK(look::contrast(shape, back) >= look::least_for_signs);
                    }
                }
            }
        }
    }
}

TEST_CASE("Two states of a part are told apart without colour", "[app][UI-61][TEST-10]")
{
    for (const auto& [kind, states] : every_state()) {
        for (std::size_t a = 0; a < states.size(); ++a) {
            for (std::size_t b = a + 1; b < states.size(); ++b) {
                INFO(kind << ": " << states[a].name << " and " << states[b].name);
                bool differ = states[a].parts.size() != states[b].parts.size();
                for (std::size_t n = 0; !differ && n < states[a].parts.size(); ++n) {
                    differ = differ_in_grey(states[a].parts[n], states[b].parts[n]);
                }
                CHECK(differ);
            }
        }
    }
    // What is not there and what crashed look the same but for the words.
    CHECK(std::string(look::card(look::CardState::missing).words)
          != look::card(look::CardState::crashed).words);
}

TEST_CASE("Only an Offset is hatched", "[app][UI-61]")
{
    for (const auto source : sources) {
        CHECK(look::slider(look::Mark::offset, source).hatched);
        for (const auto mark : {look::Mark::none, look::Mark::range, look::Mark::held}) {
            CHECK_FALSE(look::slider(mark, source).hatched);
        }
    }
}

TEST_CASE("Focus and selection are two lines that can be seen at once", "[app][UI-63][TEST-10]")
{
    REQUIRE(look::focus.outline);
    REQUIRE(look::focus_gap.outline);
    REQUIRE(look::selection.outline);
    CHECK(*look::focus.outline != *look::selection.outline);
    // The gap parts the focus line from the selection, and from a bright part.
    CHECK(look::contrast(*look::focus_gap.outline, *look::focus.outline) >= look::least_for_signs);
    CHECK(look::contrast(*look::focus_gap.outline, *look::selection.outline) >= look::least_for_signs);
}

TEST_CASE("Text on a colour the user chose is dark or light, whichever reads better",
          "[app][UI-62][TEST-10]")
{
    CHECK(look::text_on(look::rgb(0xffffff)) == look::ink_on_light);
    CHECK(look::text_on(look::rgb(0x000000)) == look::ink);
    // The nine to choose from, and their tints on the ground (GRID-3).
    for (const NamedColour& named : colour_choices()) {
        INFO(named.name);
        CHECK(look::contrast(look::text_on(named.colour), named.colour) >= look::least_for_text);
    }
    // And any other that a file may hold.
    double least = 21.0;
    for (int red = 0; red < 256; red += 5) {
        for (int green = 0; green < 256; green += 5) {
            for (int blue = 0; blue < 256; blue += 5) {
                const Colour back{.red = static_cast<std::uint8_t>(red),
                                  .green = static_cast<std::uint8_t>(green),
                                  .blue = static_cast<std::uint8_t>(blue)};
                least = std::min(least, look::contrast(look::text_on(back), back));
            }
        }
    }
    CHECK(least >= look::least_for_text);
}
