// SPDX-License-Identifier: AGPL-3.0-or-later

#include "tuner_window.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int margin = 16;
constexpr int gap = 8;
constexpr int row_height = 28;
constexpr int button_height = 34;
constexpr float large_text = 92.0F;
constexpr double most_cents = 50.0;
constexpr int polls_per_second = 60;

} // namespace

class TunerPage::Needle final : public juce::Component {
public:
    Needle() { setInterceptsMouseClicks(false, false); }
    void show(std::optional<double> cents)
    {
        if (cents != cents_) {
            cents_ = cents;
            repaint();
        }
    }
    void paint(juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();
        const auto scale = area.removeFromBottom(18.0F);
        const auto well = area.reduced(1.0F);
        const auto x = [&well](double cents) {
            return well.getX()
                   + well.getWidth()
                         * static_cast<float>((std::clamp(cents, -most_cents, most_cents) + most_cents)
                                              / (2.0 * most_cents));
        };
        parts::paint_shape(g, well, {.fill = look::well, .outline = look::edge}, 0.0F);
        // Near enough to go on.
        g.setColour(parts::to_juce(look::field));
        g.fillRect(juce::Rectangle<float>::leftTopRightBottom(
            x(-VoiceTuner::near_cents), well.getY() + 1.0F, x(VoiceTuner::near_cents),
            well.getBottom() - 1.0F));
        g.setColour(parts::to_juce(look::edge));
        for (int cents = -40; cents <= 40; cents += 10) {
            const float height = cents == 0 ? well.getHeight() : 7.0F;
            g.fillRect(x(cents), well.getBottom() - height, 1.0F, height);
        }
        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::muted));
        g.drawText("-50", scale, juce::Justification::centredLeft);
        g.drawText("0", scale, juce::Justification::centred);
        g.drawText("+50 cents", scale, juce::Justification::centredRight);
        if (cents_) {
            g.setColour(parts::to_juce(look::live));
            g.fillRect(juce::Rectangle<float>(6.0F, area.getHeight() + 2.0F)
                           .withCentre({x(*cents_), area.getCentreY()}));
        }
    }

private:
    std::optional<double> cents_;
};

class TunerPage::Curve final : public juce::Component {
public:
    explicit Curve(const TunerModel& model) : model_(model)
    {
        setInterceptsMouseClicks(false, false);
    }
    void paint(juce::Graphics& g) override
    {
        const VoiceTuner::Voice* const voice = model_.shown_voice();
        auto area = getLocalBounds().toFloat();
        const auto scale = area.removeFromBottom(18.0F);
        g.setColour(parts::to_juce(look::well));
        g.fillRect(area);
        if (voice == nullptr || voice->points.empty()) {
            return;
        }
        const auto& points = voice->points;
        double most = 10.0 / 1'200.0; // so that a small error looks small
        for (const VoiceTuner::Point& point : points) {
            most = std::max(most, point.is_cents ? std::abs(point.added) : 0.0);
        }
        const auto inside = area.reduced(14.0F, 12.0F);
        const auto place = [&](std::size_t n, double added) {
            const float along = points.size() > 1 ? static_cast<float>(n)
                                                        / static_cast<float>(points.size() - 1)
                                                  : 0.0F;
            return juce::Point<float>{inside.getX() + along * inside.getWidth(),
                                      inside.getCentreY()
                                          - static_cast<float>(added / most) * inside.getHeight()
                                                / 2.0F};
        };
        g.setColour(parts::to_juce(look::line));
        g.fillRect(area.getX(), area.getCentreY(), area.getWidth(), 1.0F);
        juce::Path line;
        bool begun = false;
        for (std::size_t n = 0; n < points.size(); ++n) {
            if (points[n].is_cents) {
                const auto at = place(n, points[n].added);
                if (!std::exchange(begun, true)) {
                    line.startNewSubPath(at);
                } else {
                    line.lineTo(at);
                }
            }
        }
        g.setColour(parts::to_juce(look::ink));
        g.strokePath(line, juce::PathStrokeType(2.0F));
        const bool measures =
            model_.stage() == TunerModel::Stage::measures && !model_.note_text().empty();
        for (std::size_t n = 0; n < points.size(); ++n) {
            const bool now = measures && n == model_.tuner()->point();
            const auto dot = [&](float size) {
                return juce::Rectangle<float>(size, size)
                    .withCentre(place(n, points[n].is_cents ? points[n].added : 0.0));
            };
            if (now) {
                g.setColour(parts::to_juce(look::live));
                g.fillEllipse(dot(10.0F));
            } else if (points[n].is_cents) {
                g.setColour(parts::to_juce(look::ink));
                g.fillEllipse(dot(7.0F));
            } else {
                g.setColour(parts::to_juce(look::edge));
                g.drawEllipse(dot(5.0F), 1.0F);
            }
        }
        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::muted));
        g.drawText(juce::String(pitch_name(points.front().note)), scale,
                   juce::Justification::centredLeft);
        g.drawText(juce::String(pitch_name(points.back().note)), scale,
                   juce::Justification::centredRight);
    }

private:
    const TunerModel& model_;
};

TunerPage::TunerPage(engine::Engine& engine, TunerModel::Links links,
                     const std::vector<std::string>& inputs)
    : model_(engine, std::move(links)), needle_(std::make_unique<Needle>()),
      curve_(std::make_unique<Curve>(model_))
{
    setTitle("Tuner");
    setWantsKeyboardFocus(true);
    const auto add = [this](juce::Component& child) {
        keep_focus_away(child);
        addAndMakeVisible(child);
    };
    for (std::size_t voice = 0; voice < model_.voice_count(); ++voice) {
        auto* const button =
            voices_.add(std::make_unique<juce::TextButton>(juce::String(voice + 1)));
        button->setTitle("Voice " + juce::String(voice + 1));
        button->setTooltip(model_.can_tune(voice) ? "Tunes this voice"
                                                  : "This voice has no pitch output");
        button->setEnabled(model_.can_tune(voice));
        button->onClick = [this, voice] {
            model_.choose(voice, !model_.is_chosen(voice));
            show();
        };
        add(*button);
    }
    for (std::size_t n = 0; n < inputs.size(); ++n) {
        input_.addItem(utf8(inputs[n]), static_cast<int>(n) + 1);
    }
    input_.setSelectedId(static_cast<int>(model_.input()) + 1, juce::dontSendNotification);
    input_.setTitle("Heard on");
    input_.setTooltip("The input that the oscillator comes in on");
    input_.onChange = [this] {
        model_.set_input(static_cast<std::uint32_t>(std::max(0, input_.getSelectedId() - 1)));
        show();
    };
    step_.addItem("Every 3 semitones", 3);
    step_.addItem("Every semitone", 1);
    step_.setTitle("Notes measured");
    step_.setSelectedId(model_.semitones(), juce::dontSendNotification);
    step_.onChange = [this] {
        model_.set_semitones(step_.getSelectedId());
        show();
    };
    const auto note_editor = [this](juce::TextEditor& editor, const char* title,
                                    bool (TunerModel::*set)(const std::string&)) {
        editor.setTitle(title);
        editor.setSelectAllWhenFocused(true);
        const auto commit = [this, &editor, set] {
            (void)(model_.*set)(editor.getText().trim().toStdString());
            show();
        };
        editor.onReturnKey = [this, commit] {
            commit();
            grabKeyboardFocus();
        };
        editor.onEscapeKey = [this] {
            show();
            grabKeyboardFocus();
        };
        editor.onFocusLost = commit;
    };
    note_editor(from_, "Lowest note", &TunerModel::set_lowest);
    note_editor(to_, "Highest note", &TunerModel::set_highest);
    name_.setTitle("Table name");
    name_.setSelectAllWhenFocused(true);
    name_.setText(utf8(model_.name()), false);
    name_.onReturnKey = [this] { grabKeyboardFocus(); };
    name_.onEscapeKey = [this] {
        name_.setText(utf8(model_.name()), false);
        grabKeyboardFocus();
    };
    name_.onFocusLost = [this] {
        model_.set_name(name_.getText().trim().toStdString());
        name_.setText(utf8(model_.name()), false);
    };
    for (const auto& [label, title] :
         {std::pair{&progress_, "Voice measured"}, std::pair{&note_, "Note measured"},
          std::pair{&large_, "Tuning"}, std::pair{&below_, "What it is"},
          std::pair{&heard_, "Heard"}, std::pair{&headline_, "Now"},
          std::pair{&advice_, "What to do"}, std::pair{&text_, "About the tuning"}}) {
        label->setTitle(title);
        label->setMinimumHorizontalScale(1.0F);
        add(*label);
    }
    const juce::Font strong = parts::font(15.0F, parts::Weight::semi_bold);
    progress_.setFont(strong);
    note_.setFont(strong);
    note_.setJustificationType(juce::Justification::centredRight);
    large_.setFont(parts::font(large_text, parts::Weight::semi_bold));
    large_.setJustificationType(juce::Justification::centred);
    large_.setBorderSize({});
    below_.setFont(parts::font(18.0F, parts::Weight::semi_bold));
    below_.setJustificationType(juce::Justification::centred);
    heard_.setFont(strong);
    heard_.setJustificationType(juce::Justification::centredRight);
    headline_.setFont(strong);
    advice_.setJustificationType(juce::Justification::topLeft);
    text_.setJustificationType(juce::Justification::topLeft);
    for (juce::Component* const child : std::initializer_list<juce::Component*>{
             &voices_caption_, &input_caption_, &input_, needle_.get(), curve_.get(), &curve_caption_,
             &from_caption_, &from_, &to_caption_, &to_, &step_, &name_caption_, &name_}) {
        add(*child);
    }
    for (juce::TextEditor* const editor : {&from_, &to_, &name_}) {
        editor->setWantsKeyboardFocus(true);
        editor->setMouseClickGrabsKeyboardFocus(true);
        editor->setJustification(juce::Justification::centredLeft);
    }
    for (juce::TextButton& button : others_) {
        add(button);
    }
    // Bright, as the one that goes on.
    bright_.setToggleState(true, juce::dontSendNotification);
    add(bright_);
    setSize(470, 540);
    show();
    startTimerHz(polls_per_second);
}

TunerPage::~TunerPage() = default;

void TunerPage::stop()
{
    stopTimer();
    model_.close();
}

void TunerPage::timerCallback()
{
    if (model_.poll()) {
        show();
    }
}

bool TunerPage::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::spaceKey || key == juce::KeyPress::returnKey) {
        if (bright_.isEnabled()) {
            press(model_.bright().press);
        }
        return true;
    }
    if (key == juce::KeyPress::escapeKey) {
        close();
        return true;
    }
    return false;
}

void TunerPage::press(TunerModel::Press press)
{
    grabKeyboardFocus(); // from the name, which is taken with that
    if (press == TunerModel::Press::close) {
        close();
        return;
    }
    model_.press(press);
    if (press == TunerModel::Press::keep && !model_.has_trouble()) {
        close();
        return;
    }
    show();
}

void TunerPage::show()
{
    using Stage = TunerModel::Stage;
    const Stage stage = model_.stage();
    const bool by_hand = stage == Stage::by_hand;
    const bool measures = stage == Stage::measures;
    for (int n = 0; n < voices_.size(); ++n) {
        voices_[n]->setToggleState(model_.is_chosen(static_cast<std::size_t>(n)),
                                   juce::dontSendNotification);
        voices_[n]->setVisible(by_hand);
    }
    for (juce::Component* const child : std::initializer_list<juce::Component*>{
             &voices_caption_, &input_caption_, &input_, needle_.get(), &heard_, &from_caption_,
             &from_, &to_caption_, &to_, &step_}) {
        child->setVisible(by_hand);
    }
    for (juce::Component* const child : std::initializer_list<juce::Component*>{&progress_, &note_}) {
        child->setVisible(measures);
    }
    const auto say = [](juce::Label& label, const std::string& text) {
        label.setText(utf8(text), juce::dontSendNotification);
    };
    say(progress_, model_.progress_text());
    say(note_, model_.note_text());
    say(large_, model_.large());
    say(below_, model_.below());
    say(heard_, model_.heard_text());
    say(headline_, model_.headline());
    say(advice_, model_.advice());
    say(text_, model_.text());
    headline_.setVisible(!model_.headline().empty());
    advice_.setVisible(model_.has_trouble());
    text_.setColour(juce::Label::textColourId, parts::to_juce(look::muted));
    needle_->show(model_.cents());
    // The curve of a voice that has notes measured; not while it is compared or says why not.
    const VoiceTuner::Voice* const voice = model_.shown_voice();
    curve_->setVisible(!by_hand && voice != nullptr && !voice->points.empty()
                       && !(measures && model_.has_trouble()));
    curve_->repaint();
    curve_caption_.setVisible(curve_->isVisible());
    if (!from_.hasKeyboardFocus(true)) {
        from_.setText(utf8(pitch_name(model_.lowest())), false);
    }
    if (!to_.hasKeyboardFocus(true)) {
        to_.setText(utf8(pitch_name(model_.highest())), false);
    }
    name_.setVisible(model_.asks_for_name());
    name_caption_.setVisible(model_.asks_for_name());

    const std::vector<TunerModel::Button> others = model_.others();
    for (std::size_t n = 0; n < others_.size(); ++n) {
        others_[n].setVisible(n < others.size());
        if (n < others.size()) {
            others_[n].setButtonText(utf8(others[n].text));
            others_[n].setEnabled(others[n].enabled);
            others_[n].onClick = [this, what = others[n].press] { press(what); };
        }
    }
    const TunerModel::Button bright = model_.bright();
    bright_.setButtonText(utf8(bright.text));
    bright_.setEnabled(bright.enabled);
    bright_.onClick = [this] { press(model_.bright().press); };
    resized();
    repaint();
}

void TunerPage::close()
{
    if (auto* const window = findParentComponentOfClass<juce::DocumentWindow>()) {
        window->closeButtonPressed();
    }
}

void TunerPage::paint(juce::Graphics& g)
{
    // The three steps, the one it is at in full.
    auto area = getLocalBounds().reduced(margin).removeFromTop(row_height).toFloat();
    int number = 1;
    for (const auto& [stage, name] : {std::pair{TunerModel::Stage::by_hand, "By hand"},
                                      std::pair{TunerModel::Stage::measures, "Measures"},
                                      std::pair{TunerModel::Stage::done, "Done"}}) {
        const bool here = stage == model_.stage();
        const auto circle = area.removeFromLeft(22.0F).withSizeKeepingCentre(20.0F, 20.0F);
        const juce::Font font =
            parts::font(look::usual_text, here ? parts::Weight::semi_bold : parts::Weight::regular);
        g.setFont(font);
        g.setColour(parts::to_juce(here ? look::ink : look::edge));
        if (here) {
            g.fillEllipse(circle);
        } else {
            g.drawEllipse(circle.reduced(0.5F), 1.0F);
        }
        g.setColour(parts::to_juce(here ? look::ink_on_light : look::muted));
        g.drawText(juce::String(number++), circle, juce::Justification::centred);
        area.removeFromLeft(6.0F);
        g.setColour(parts::to_juce(here ? look::ink : look::muted));
        const float width = parts::width_of(name, font) + 4.0F;
        g.drawText(name, area.removeFromLeft(width), juce::Justification::centredLeft);
        area.removeFromLeft(18.0F);
    }
    if (model_.stage() == TunerModel::Stage::measures) {
        const auto bar = progress_.getBounds().getUnion(note_.getBounds()).translated(0, row_height);
        const auto well = bar.withHeight(10).toFloat();
        parts::paint_shape(g, well, {.fill = look::well, .outline = look::edge}, 0.0F);
        g.setColour(parts::to_juce(model_.has_trouble() ? look::warning : look::ink));
        g.fillRect(well.withWidth(well.getWidth() * static_cast<float>(model_.progress())));
    }
    if (model_.has_trouble()) {
        const auto box = trouble_.toFloat();
        parts::paint_shape(g, box, {.fill = look::well, .outline = look::warning}, 3.0F);
        const auto sign = box.withSize(38.0F, 38.0F).withSizeKeepingCentre(16.0F, 14.0F);
        juce::Path triangle;
        triangle.addTriangle(sign.getBottomLeft(), sign.getBottomRight(),
                             {sign.getCentreX(), sign.getY()});
        g.setColour(parts::to_juce(look::warning));
        g.fillPath(triangle);
    }
}

void TunerPage::resized()
{
    auto area = getLocalBounds().reduced(margin);
    auto buttons = area.removeFromBottom(button_height);
    bright_.setBounds(buttons.removeFromRight(130));
    for (juce::TextButton& button : others_) {
        button.setBounds(buttons.removeFromLeft(110));
        buttons.removeFromLeft(gap);
    }
    area.removeFromBottom(gap);
    area.removeFromTop(row_height + gap); // the steps
    auto row = area.removeFromTop(row_height);
    progress_.setBounds(row.withWidth(row.getWidth() / 2));
    note_.setBounds(row.withTrimmedLeft(row.getWidth() / 2));
    voices_caption_.setBounds(row.removeFromLeft(48));
    input_.setBounds(row.removeFromRight(120));
    input_caption_.setBounds(row.removeFromRight(64));
    // Up to 16 of them.
    const int each = voices_.isEmpty() ? 0 : std::min(34, row.getWidth() / voices_.size());
    for (juce::TextButton* const button : voices_) {
        button->setBounds(row.removeFromLeft(each).withTrimmedRight(each > 24 ? 4 : 1));
    }
    area.removeFromTop(gap + 10);
    large_.setBounds(area.removeFromTop(104));
    below_.setBounds(area.removeFromTop(26));
    area.removeFromTop(gap);
    if (needle_->isVisible()) {
        needle_->setBounds(area.removeFromTop(52).reduced(12, 0));
        area.removeFromTop(gap);
        auto notes = area.removeFromBottom(row_height);
        from_caption_.setBounds(notes.removeFromLeft(42));
        from_.setBounds(notes.removeFromLeft(56));
        to_caption_.setBounds(notes.removeFromLeft(28));
        to_.setBounds(notes.removeFromLeft(56));
        notes.removeFromLeft(gap);
        step_.setBounds(notes.removeFromLeft(170));
        area.removeFromBottom(gap);
    }
    if (name_.isVisible()) {
        auto named = area.removeFromBottom(row_height);
        name_caption_.setBounds(named.removeFromLeft(48));
        name_.setBounds(named);
        area.removeFromBottom(gap);
    }
    if (curve_->isVisible()) {
        curve_caption_.setBounds(area.removeFromTop(22).reduced(8, 0));
        curve_->setBounds(area.removeFromTop(150).reduced(12, 0));
        area.removeFromTop(gap);
    }
    if (model_.has_trouble()) {
        trouble_ = area.removeFromTop(92);
        auto inside = trouble_.withTrimmedLeft(34).reduced(4, 5);
        headline_.setBounds(inside.removeFromTop(row_height));
        advice_.setBounds(inside);
        area.removeFromTop(gap);
    } else if (headline_.isVisible()) {
        auto now = area.removeFromTop(row_height);
        heard_.setBounds(now.removeFromRight(now.getWidth() / 2));
        headline_.setBounds(now);
    }
    text_.setBounds(area);
}

} // namespace evenflow::app
