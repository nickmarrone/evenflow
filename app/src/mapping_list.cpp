// SPDX-License-Identifier: AGPL-3.0-or-later

#include "mapping_list.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"
#include "remove_button.hpp"
#include "source_tags.hpp"
#include "track_text.hpp"
#include "value_slider.hpp"

#include <evenflow/app/look.hpp>

#include <utility>

namespace evenflow::app {

class MappingList::Row final : public juce::Component {
public:
    Row(ModulationModel& model, const ModulationModel::Incoming& mapping,
                std::function<void(std::string)> done)
        : id_(mapping.id), strength_(ModulationModel::strength_control())
    {
        setInterceptsMouseClicks(false, true);
        name_.setFont(parts::font(look::usual_text));
        name_.setMinimumHorizontalScale(0.8F);
        name_.setBorderSize({});
        strength_.setSliderStyle(juce::Slider::LinearHorizontal);
        strength_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 52, 24);
        strength_.setTooltip("Strength: how much of the voltage gets there (double-click to reset)");
        strength_.setScrollWheelEnabled(false); // it scrolls the list
        strength_.onValueChange = [this, &model, done] {
            done(model.set_strength(
                id_, ModulationModel::strength_from_control(strength_.getValue()),
                strength_.gesture()));
        };
        invert_.setTooltip("Turns the voltage over");
        invert_.onClick = [this, &model, done] { done(model.invert(id_)); };
        remove_.setTooltip("Removes this mapping");
        remove_.onClick = [this, &model, done] { done(model.remove_amount(id_)); };
        octaves_.setTooltip("Each volt moves it by exactly one octave");
        octaves_.onClick = [this, &model, done] {
            done(model.set_mode(id_, octaves_.getToggleState() ? engine::ModulationMode::offset
                                                               : engine::ModulationMode::octaves));
        };
        keep_focus_away(octaves_);
        keep_focus_away(invert_);
        for (juce::Component* const part :
             std::initializer_list<juce::Component*>{&tag_, &name_, &strength_, &octaves_, &invert_, &remove_}) {
            addAndMakeVisible(part);
        }
    }

    void show(const ModulationModel::Incoming& mapping)
    {
        const juce::String name = utf8(mapping.name);
        tag_.show(mapping.kind, utf8(mapping.tag));
        name_.setText(name, juce::dontSendNotification);
        name_.setTooltip(name);
        const bool offset = mapping.mode == engine::ModulationMode::offset;
        strength_.setVisible(offset); // a Range has two ends, which its module shows
        strength_.setTitle(name + " strength");
        strength_.follow(ModulationModel::control_from_strength(mapping.strength));
        invert_.setTitle("Invert " + name);
        invert_.setEnabled(mapping.mode != engine::ModulationMode::octaves);
        invert_.setToggleState(mapping.inverted, juce::dontSendNotification);
        remove_.setTitle("Remove " + name);
        octaves_.setVisible(mapping.pitched);
        octaves_.setTitle(name + " by octaves");
        octaves_.setToggleState(mapping.mode == engine::ModulationMode::octaves,
                                juce::dontSendNotification);
        resized();
    }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedBottom(2).reduced(4, 1);
        tag_.setBounds(area.removeFromLeft(28).withSizeKeepingCentre(28, 20));
        area.removeFromLeft(8);
        remove_.setBounds(area.removeFromRight(24));
        area.removeFromRight(4);
        invert_.setBounds(area.removeFromRight(58));
        area.removeFromRight(6);
        if (octaves_.isVisible()) {
            octaves_.setBounds(area.removeFromRight(56));
            area.removeFromRight(6);
        }
        strength_.setBounds(area.removeFromRight(octaves_.isVisible() ? 110 : 150));
        area.removeFromRight(4);
        name_.setBounds(area);
    }
    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::ground));
        g.fillRect(getLocalBounds().withTrimmedBottom(2));
    }

private:
    engine::AmountId id_;
    TagChip tag_;
    juce::Label name_;
    ValueSlider strength_;
    juce::TextButton octaves_{"1 V/oct"};
    juce::TextButton invert_{"Invert"};
    RemoveButton remove_;
};

MappingList::MappingList(ModulationModel& modulation, std::function<void(std::string)> done)
    : modulation_(modulation), done_(std::move(done))
{
}

MappingList::~MappingList() = default;

void MappingList::show(const std::vector<ModulationModel::Incoming>& now)
{
    std::vector<engine::AmountId> ids;
    for (const ModulationModel::Incoming& mapping : now) {
        ids.push_back(mapping.id);
    }
    if (ids != ids_) {
        ids_ = std::move(ids);
        rows_.clear();
        for (const ModulationModel::Incoming& mapping : now) {
            rows_.push_back(
                std::make_unique<Row>(modulation_, mapping, [this](std::string message) {
                    // Later: the row may go with what was done.
                    juce::MessageManager::callAsync(
                        [self = juce::Component::SafePointer<MappingList>(this),
                         message = std::move(message)]() mutable {
                            if (self != nullptr) {
                                self->done_(std::move(message));
                            }
                        });
                }));
            addAndMakeVisible(*rows_.back());
            rows_.back()->setBounds(0, static_cast<int>(rows_.size() - 1) * row_height, width,
                                    row_height);
        }
        setSize(width, static_cast<int>(rows_.size()) * row_height);
    }
    for (std::size_t n = 0; n < now.size(); ++n) {
        rows_[n]->show(now[n]);
    }
}

} // namespace evenflow::app
