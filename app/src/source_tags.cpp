// SPDX-License-Identifier: AGPL-3.0-or-later

#include "source_tags.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"

#include <algorithm>

namespace evenflow::app {

namespace {

constexpr const char* list_tip =
    "What moves this; click for the list, which leads to each module";

juce::Font tag_font()
{
    return parts::font(look::smallest_text, parts::Weight::bold);
}

} // namespace

// ---- TagChip ------------------------------------------------------------------------

TagChip::TagChip()
{
    setTitle("Tag");
    setInterceptsMouseClicks(false, false);
}

void TagChip::show(look::Source kind, const juce::String& tag)
{
    if (kind != kind_ || tag != tag_) {
        kind_ = kind;
        tag_ = tag;
        setDescription(tag);
        repaint();
    }
}

void TagChip::paint(juce::Graphics& g)
{
    paint(g, getLocalBounds().toFloat(), kind_, tag_);
}

void TagChip::paint(juce::Graphics& g, juce::Rectangle<float> area, look::Source kind,
                    const juce::String& tag)
{
    g.setColour(parts::to_juce(look::source_colour(kind)));
    g.fillRoundedRectangle(area, 3.0F);
    g.setColour(parts::to_juce(look::ink_on_light));
    g.setFont(parts::font(look::usual_text, parts::Weight::bold));
    g.drawText(tag, area, juce::Justification::centred, false);
}

// ---- SourceTag ----------------------------------------------------------------------

SourceTag::SourceTag() : juce::Button({})
{
    keep_focus_away(*this);
    setTooltip(list_tip);
    setVisible(false);
    all_.push_back(this);
}

SourceTag::~SourceTag()
{
    std::erase(all_, this);
}

bool SourceTag::show(const ControlModulation& modulation)
{
    const auto* const guide = SourceGuide::current();
    const bool jack = guide != nullptr && modulation.destination && guide->shows_jacks(*this);
    if (jack == jack_ && modulation.sources == modulation_.sources && modulation.held == modulation_.held
        && modulation.automated == modulation_.automated && modulation.lane == modulation_.lane
        && modulation.destination == modulation_.destination) {
        return false;
    }
    const int before = isVisible() ? wanted_width() : 0;
    modulation_ = modulation;
    jack_ = jack;
    const bool to_lane = held() && modulation.automated;
    if (modulation.sources.empty() && !to_lane) {
        show(look::Source::note, {}, 0);
        setTitle(modulation.lane ? "Automation" : "Jack");
        setTooltip(modulation.lane ? "This has automation; click for its lane" : list_tip);
        setVisible(jack || modulation.lane);
        return (isVisible() ? wanted_width() : 0) != before;
    }
    juce::StringArray by;
    if (modulation.lane) {
        by.add("automation");
    }
    for (const ControlModulation::From& from : modulation.sources) {
        by.add(juce::String(from.tag));
    }
    juce::String title = "Moved by " + by.joinIntoString(", ");
    if (held()) {
        title = "Release "
                + juce::String(to_lane ? "automation" : modulation.sources.front().tag);
        setTooltip(juce::String("Taken over by hand; click to give it back to its ")
                   + (to_lane ? "automation" : "Range mapping"));
    } else {
        setTooltip(list_tip);
    }
    setTitle(title);
    if (modulation.sources.empty()) {
        show(look::Source::note, "Release", 0); // which is all it says
        return wanted_width() != before;
    }
    show(modulation.sources.front().kind, modulation.sources.front().tag,
         static_cast<int>(modulation.sources.size()) - 1);
    return wanted_width() != before;
}

void SourceTag::show(look::Source kind, const juce::String& tag, int more)
{
    if (getTitle().isEmpty()) {
        setTitle("Tag");
    }
    kind_ = kind;
    tag_ = tag;
    more_ = more;
    setVisible(tag.isNotEmpty());
    repaint();
}

juce::String SourceTag::more_text() const
{
    return more_ > 0 ? "+" + juce::String(more_) : juce::String();
}

int SourceTag::wanted_width() const
{
    if (is_jack()) {
        return jack_width;
    }
    if (held()) {
        return juce::roundToInt(parts::width_of(release_text(), tag_font())) + 8;
    }
    if (tag_.isEmpty()) {
        return sign_width;
    }
    const float more = (more_ > 0 ? parts::width_of(more_text(), tag_font()) + 3.0F : 0.0F)
                       + (modulation_.lane ? static_cast<float>(sign_width) : 0.0F);
    return juce::roundToInt(parts::width_of(tag_, tag_font()) + more) + 4;
}

void SourceTag::paintButton(juce::Graphics& g, bool over, bool)
{
    if (is_jack()) {
        return; // the PatchView paints it, over the cables' ends
    }
    auto area = getLocalBounds().toFloat().reduced(1.0F, 0.0F);
    const auto font = tag_font();
    g.setFont(font);
    if (held()) {
        const auto field = area.withSizeKeepingCentre(area.getWidth(), std::min(area.getHeight(), 18.0F));
        g.setColour(parts::to_juce(over ? look::muted : look::ink));
        g.fillRoundedRectangle(field, 3.0F);
        if (small_ && modulation_.automated) { // no room for the word
            parts::paint_bent_line(g, field.withSizeKeepingCentre(11.0F, 8.0F),
                                   look::ink_on_light);
            return;
        }
        g.setColour(parts::to_juce(look::ink_on_light));
        g.drawText(release_text(), field, juce::Justification::centred, false);
        return;
    }
    if (modulation_.lane) {
        const auto sign = area.removeFromLeft(static_cast<float>(sign_width));
        parts::paint_bent_line(g, sign.withSizeKeepingCentre(11.0F, 8.0F),
                               over || modulation_.automated ? look::ink : look::muted);
    }
    g.setColour(parts::to_juce(over ? look::ink : look::source_colour(kind_)));
    g.drawText(tag_, area.removeFromLeft(parts::width_of(tag_, font) + 1.0F),
               juce::Justification::centredLeft, false);
    g.setColour(parts::to_juce(look::ink));
    g.drawText(more_text(), area, juce::Justification::centredRight, false);
}

void SourceTag::clicked()
{
    if (auto* const guide = SourceGuide::current()) {
        if (held() && modulation_.destination) {
            const engine::ModulationDestination destination = *modulation_.destination;
            guide->release(destination);
            return;
        }
        if (modulation_.lane && modulation_.destination
            && (modulation_.sources.empty()
                || (isMouseOver() && getMouseXYRelative().x < sign_width))) {
            const engine::ModulationDestination destination = *modulation_.destination;
            guide->show_lane(destination);
            return;
        }
        guide->list_sources(*this, modulation_);
    }
}

// ---- MapButton ----------------------------------------------------------------------

MapButton::MapButton(const juce::String& title) : juce::Button(title)
{
    keep_focus_away(*this);
    setTitle(title);
    setVisible(false);
}

void MapButton::offer(bool can, const std::string& voices)
{
    const auto* const guide = can ? SourceGuide::current() : nullptr;
    offer(guide != nullptr ? guide->waiting_source() : std::nullopt, voices);
}

void MapButton::offer(const std::optional<SourceGuide::Waiting>& source, const std::string& voices)
{
    if (source && source->controllers) {
        const auto* const guide = SourceGuide::current();
        offer_controllers(true, guide != nullptr && destination_
                                    ? guide->controllers_of(*destination_)
                                    : std::string());
        return;
    }
    if (source) {
        kind_ = source->kind;
        controllers_ = false;
        juce::String sign = "+ " + juce::String(source->tag);
        if (!voices.empty()) {
            sign << " " << juce::String(voices);
        }
        show_sign(sign);
    }
    setVisible(source.has_value());
}

void MapButton::offer_controllers(bool on, const std::string& moved_by)
{
    if (on) {
        kind_ = look::Source::note;
        controllers_ = true;
        show_sign(juce::String(moved_by));
    }
    setVisible(on);
}

void MapButton::show_sign(const juce::String& sign)
{
    if (sign != getButtonText()) {
        setButtonText(sign);
        repaint();
    }
}

int MapButton::sign_width() const
{
    if (getButtonText().isEmpty()) {
        return 0;
    }
    return small_ ? 14 : juce::roundToInt(parts::width_of(getButtonText(), tag_font())) + 10;
}

void MapButton::paintButton(juce::Graphics& g, bool over, bool)
{
    const auto area = getLocalBounds().toFloat();
    auto style = look::can_be_mapped(kind_);
    if (controllers_ && getButtonText().isNotEmpty()) {
        style.line_width = 3.0F;
    }
    const auto colour = parts::to_juce(look::source_colour(kind_));
    if (over) {
        g.setColour(colour.withAlpha(0.25F));
        g.fillRoundedRectangle(area.reduced(1.0F), 3.0F);
    }
    parts::paint_shape(g, area, style);
    if (small_ || getButtonText().isEmpty()) {
        return;
    }
    const auto height = static_cast<float>(std::min(sign_height, getHeight()));
    const auto sign = area.withTrimmedLeft(area.getWidth() - static_cast<float>(sign_width()))
                          .withHeight(height);
    g.setColour(colour);
    g.fillRoundedRectangle(sign, 3.0F);
    g.setColour(parts::to_juce(look::ink_on_light));
    g.setFont(tag_font());
    g.drawText(getButtonText(), sign, juce::Justification::centred, false);
}

} // namespace evenflow::app
