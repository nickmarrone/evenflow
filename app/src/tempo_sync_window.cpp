// SPDX-License-Identifier: AGPL-3.0-or-later

#include "tempo_sync_window.hpp"

#include "one_off.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <initializer_list>

namespace evenflow::app {
namespace {

constexpr int margin = 16;
constexpr int row_height = 34;
constexpr int field_height = 26;
constexpr int second_column = 210;

} // namespace

TempoSyncPage::TempoSyncPage(TempoSyncModel& model) : model_(model)
{
    on_.setTitle("Tempo sync");
    on_.onClick = [this] {
        const std::string said = model_.set_on(on_.getToggleState());
        message_.setText(utf8(said), juce::dontSendNotification);
        look();
    };
    together_.onClick = [this] { model_.set_together(together_.getToggleState()); };
    starts_.setTitle("Starts on every");
    starts_.on_choice = [this] {
        const auto at = static_cast<std::size_t>(starts_.getSelectedId() - 1);
        if (at < quanta_.size()) {
            model_.set_quantum(quanta_[at].beats);
        }
    };
    release_.setTitle("Release the tempo");
    release_.setToggleState(true, juce::dontSendNotification);
    release_.onClick = [this] { model_.release(); };
    others_.setTitle("Who is there");
    tempo_.setTitle("Tempo from the others");
    tempo_.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    message_.setTitle("About Tempo sync");
    for (juce::Label* const label : {&others_, &together_about_, &starts_about_}) {
        label->setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    }
    for (juce::Component* const part : std::initializer_list<juce::Component*>{
             &on_, &others_, &together_, &together_about_, &starts_caption_, &starts_,
             &starts_about_, &message_}) {
        addAndMakeVisible(*part);
    }
    for (juce::Component* const part :
         std::initializer_list<juce::Component*>{&tempo_, &held_, &release_}) {
        addChildComponent(*part);
    }
    setSize(620, 3 * row_height + 2 * row_height + row_height + 3 * margin);
    look();
    startTimerHz(5);
    set_refresh_ms(*this, 200);
}

void TempoSyncPage::look()
{
    on_.setToggleState(model_.on(), juce::dontSendNotification);
    others_.setText(utf8(model_.about()), juce::dontSendNotification);
    together_.setToggleState(model_.together(), juce::dontSendNotification);
    const auto quanta = model_.quanta();
    const auto same = [](const TempoSyncModel::Quantum& one, const TempoSyncModel::Quantum& other) {
        return one.name == other.name;
    };
    if (!starts_.isPopupActive()) {
        if (!std::ranges::equal(quanta, quanta_, same)) {
            quanta_ = quanta;
            starts_.clear(juce::dontSendNotification);
            for (std::size_t n = 0; n < quanta_.size(); ++n) {
                starts_.addItem(utf8(quanta_[n].name), static_cast<int>(n) + 1);
            }
        }
        const auto chosen = std::ranges::find(quanta_, model_.quantum(),
                                              &TempoSyncModel::Quantum::beats);
        starts_.follow(static_cast<int>(chosen - quanta_.begin()) + 1);
    }
    const std::string tempo = model_.tempo_from_others();
    const bool news = !tempo.empty();
    if (tempo_.isVisible() != news || held_.isVisible() != model_.held()) {
        tempo_.setVisible(news);
        held_.setVisible(model_.held());
        release_.setVisible(model_.held());
        repaint();
    }
    tempo_.setText(utf8(tempo), juce::dontSendNotification);
}

void TempoSyncPage::paint(juce::Graphics& g)
{
    if (tempo_.isVisible() || held_.isVisible()) {
        g.setColour(parts::to_juce(look::panel));
        g.fillRoundedRectangle(
            tempo_.getBounds().getUnion(release_.getBounds()).expanded(8, 4).toFloat(), 3.0F);
    }
}

void TempoSyncPage::resized()
{
    auto area = getLocalBounds().reduced(margin);
    const auto row = [&area] {
        return area.removeFromTop(row_height).withSizeKeepingCentre(area.getWidth(), field_height);
    };
    auto line = row();
    on_.setBounds(line.removeFromLeft(second_column));
    others_.setBounds(line);
    line = row();
    together_.setBounds(line.removeFromLeft(second_column));
    together_about_.setBounds(line);
    line = row();
    starts_caption_.setBounds(line.removeFromLeft(110));
    starts_.setBounds(line.removeFromLeft(150));
    line.removeFromLeft(8);
    starts_about_.setBounds(line);
    area.removeFromTop(8);
    area.reduce(8, 0);
    tempo_.setBounds(row());
    line = row();
    held_.setBounds(line.removeFromLeft(290));
    release_.setBounds(line.removeFromLeft(80));
    message_.setBounds(area.removeFromBottom(field_height));
}

} // namespace evenflow::app
