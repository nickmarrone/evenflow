// SPDX-License-Identifier: AGPL-3.0-or-later

#include "clip_view.hpp"

#include <evenflow/app/grid_model.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 20;
constexpr int margin = 8;
constexpr int row_height = 26;
constexpr int row_gap = 4;
constexpr int item_gap = 8;
constexpr int message_height = 18;
// The properties' columns; the waveform has the rest.
constexpr int properties_width = 660;

const juce::Colour wave_colour = juce::Colours::lightsteelblue;

juce::String text_of(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
}

juce::String mode_name(engine::StretchMode mode)
{
    return mode == engine::StretchMode::high_quality ? "High quality" : "Repitch";
}

} // namespace

// ---- The waveform ------------------------------------------------------------

void ClipView::Waveform::show(const ClipModel::View& view)
{
    const auto width = static_cast<std::size_t>(std::max(0, getWidth()));
    const bool other = view.overview != overview_ || trace_.width() != width;
    overview_ = view.overview;
    if (other) {
        trace_.reset(overview_ ? overview_->channel_count() : 0,
                     overview_ ? overview_->peak_count() : 0, width);
        repaint();
    }
    if (!(view.markers == markers_) || view.loop != loop_) {
        markers_ = view.markers;
        loop_ = view.loop;
        repaint();
    }
    if (overview_) {
        if (const auto changed = trace_.update(*overview_)) {
            repaint(static_cast<int>(changed->first), 0,
                    static_cast<int>(changed->last - changed->first), getHeight());
        }
    }
}

int ClipView::Waveform::x_of(double position) const
{
    return juce::roundToInt(std::clamp(position, 0.0, 1.0) * getWidth());
}

void ClipView::Waveform::paint(juce::Graphics& g)
{
    const auto clip = g.getClipBounds();
    g.fillAll(juce::Colours::black.withAlpha(0.35f));

    const float middle = static_cast<float>(getHeight()) / 2.0f;
    const float scale = middle - 2.0f;
    const auto& columns = trace_.columns();
    const auto last = std::min(trace_.drawn(), static_cast<std::size_t>(std::max(0, clip.getRight())));
    g.setColour(wave_colour);
    for (auto x = static_cast<std::size_t>(std::max(0, clip.getX())); x < last; ++x) {
        const float top = middle - std::clamp(columns[x].max, -1.0f, 1.0f) * scale;
        const float bottom = middle - std::clamp(columns[x].min, -1.0f, 1.0f) * scale;
        // At least a pixel high, so silence is a line.
        g.fillRect(static_cast<float>(x), top, 1.0f, std::max(1.0f, bottom - top));
    }

    // What does not play is dimmed.
    const int start = x_of(markers_.start);
    const int end = x_of(markers_.end);
    g.setColour(juce::Colours::black.withAlpha(0.6f));
    g.fillRect(0, 0, start, getHeight());
    g.fillRect(end, 0, getWidth() - end, getHeight());
    g.setColour(juce::Colours::white);
    g.fillRect(std::min(start, getWidth() - 1), 0, 1, getHeight());
    g.fillRect(std::max(0, end - 1), 0, 1, getHeight());
    if (loop_) {
        const int from = x_of(markers_.loop_start);
        const int to = x_of(markers_.loop_end);
        g.setColour(juce::Colours::gold);
        g.fillRect(from, 0, std::max(1, to - from), 4);
    }
}

// ---- The view ----------------------------------------------------------------

ClipView::ClipView(ClipModel& model, NoteEditorModel& notes)
    : model_(model), gain_(ClipModel::gain_control()), editor_(notes)
{
    const auto position = [this](ClipModel::Field field) {
        return [this, field](const ClipModel::Target& target, const std::string& text) {
            return model_.set_position(target, field, text);
        };
    };
    add_field(name_, "Name", "The clip's name; the file keeps its own",
              [this](const ClipModel::Target& target, const std::string& text) {
                  return model_.set_name(target, text);
              });
    add_field(start_, "Start", "Where the clip starts playing", position(ClipModel::Field::start));
    add_field(end_, "End", "Where the clip stops playing", position(ClipModel::Field::end));
    add_field(loop_start_, "from", "Where the loop starts", position(ClipModel::Field::loop_start));
    add_field(loop_length_, "for", "How long the loop is", position(ClipModel::Field::loop_length));

    add_button(colour_, "The clip's colour");
    colour_.onClick = [this] { show_colours(); };
    add_button(signature_, "The clip's time signature, for display");
    signature_.onClick = [this] { show_signatures(); };
    add_button(quantization_, "When a launch of this clip takes effect");
    quantization_.onClick = [this] { show_quantizations(); };
    add_button(mode_, "How the clip is stretched to the tempo");
    mode_.onClick = [this] { show_modes(); };

    add_button(active_, "An inactive clip does not play when launched");
    active_.onClick = [this] { done(model_.set_active(view_.target, active_.getToggleState())); };
    add_button(loop_, "Plays the loop over and over; needs Stretch");
    loop_.onClick = [this] { done(model_.set_loop(view_.target, loop_.getToggleState())); };
    add_button(stretch_, "Follows the tempo; off, the file plays at its own speed");
    stretch_.onClick = [this] { done(model_.set_stretch(view_.target, stretch_.getToggleState())); };
    add_button(declick_, "Short fades where the clip is cut");
    declick_.onClick = [this] { done(model_.set_declick(view_.target, declick_.getToggleState())); };

    gain_caption_.setText("Gain", juce::dontSendNotification);
    gain_caption_.setJustificationType(juce::Justification::centredRight);
    addChildComponent(gain_caption_);
    gain_.setSliderStyle(juce::Slider::LinearHorizontal);
    gain_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 70, row_height);
    gain_.setMouseClickGrabsKeyboardFocus(false);
    gain_.setTooltip("The clip's gain");
    gain_.onDragStart = [this] { gain_target_ = view_.target; };
    gain_.onValueChange = [this] {
        const bool dragged = gain_.isMouseButtonDown();
        const std::string message =
            model_.set_gain_db(dragged ? gain_target_ : view_.target,
                               ClipModel::gain_from_control(gain_.getValue()),
                               dragged ? gain_.gesture() : Gesture{});
        if (message != message_) {
            done(message);
        }
    };
    addChildComponent(gain_);
    addChildComponent(waveform_);
    editor_.on_message = [this](std::string message) {
        if (message != message_) {
            done(std::move(message));
        }
    };
    addChildComponent(editor_);

    refresh();
    startTimerHz(refreshes_per_second);
}

ClipView::~ClipView()
{
    stopTimer();
}

void ClipView::add_field(
    TextField& field, const juce::String& caption, const juce::String& tooltip,
    std::function<std::string(const ClipModel::Target&, const std::string&)> set)
{
    field.caption.setText(caption, juce::dontSendNotification);
    field.caption.setJustificationType(juce::Justification::centredRight);
    field.caption.setInterceptsMouseClicks(false, false);
    field.text.setTooltip(tooltip);
    // Click to type; Return or a click elsewhere keeps what was typed, Escape
    // does not.
    field.text.setEditable(true, true, false);
    field.text.setColour(juce::Label::backgroundColourId, juce::Colours::black.withAlpha(0.25f));
    field.text.onEditorShow = [this, &field] { field.target = view_.target; };
    field.text.onTextChange = [this, &field, set = std::move(set)] {
        done(set(field.target, field.text.getText().trim().toStdString()));
    };
    addChildComponent(field.caption);
    addChildComponent(field.text);
}

void ClipView::add_button(juce::Button& button, const juce::String& tooltip)
{
    button.setTooltip(tooltip);
    // Space plays and stops from wherever the user last clicked.
    button.setWantsKeyboardFocus(false);
    button.setMouseClickGrabsKeyboardFocus(false);
    addChildComponent(button);
}

void ClipView::show_text(TextField& field, const std::string& text)
{
    if (!field.text.isBeingEdited()) {
        field.text.setText(text_of(text), juce::dontSendNotification);
    }
}

void ClipView::done(std::string message)
{
    message_ = std::move(message);
    refresh();
    repaint();
}

void ClipView::timerCallback()
{
    model_.poll();
    refresh();
}

void ClipView::refresh()
{
    ClipModel::View view = model_.view();
    const bool other = view.shown != view_.shown || view.target != view_.target;
    if (other) {
        message_.clear(); // what was said was about another clip
    }
    const bool layout = other || view.midi != view_.midi;
    const int height = wanted_height();
    view_ = std::move(view);

    const bool shown = view_.shown;
    const bool audio = shown && !view_.midi;
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &name_.caption, &name_.text, &start_.caption, &start_.text, &end_.caption,
             &end_.text, &loop_, &loop_start_.caption, &loop_start_.text, &loop_length_.caption,
             &loop_length_.text, &colour_, &signature_, &quantization_, &active_}) {
        component->setVisible(shown);
    }
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &stretch_, &mode_, &declick_, &gain_caption_, &gain_, &waveform_}) {
        component->setVisible(audio);
    }
    editor_.setVisible(shown && view_.midi);
    if (layout) {
        resized();
        repaint();
    }
    if (wanted_height() != height && on_wanted_height_changed) {
        on_wanted_height_changed();
    }
    if (!shown) {
        return;
    }
    if (view_.midi) {
        editor_.refresh();
    }

    show_text(name_, view_.name);
    show_text(start_, view_.start);
    show_text(end_, view_.end);
    show_text(loop_start_, view_.loop_start);
    show_text(loop_length_, view_.loop_length);
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &loop_, &loop_start_.text, &loop_length_.text}) {
        component->setEnabled(view_.can_loop);
    }
    active_.setToggleState(view_.active, juce::dontSendNotification);
    loop_.setToggleState(view_.loop, juce::dontSendNotification);
    const auto look = getLookAndFeel().findColour(juce::TextButton::buttonColourId);
    colour_.setColour(juce::TextButton::buttonColourId,
                      view_.colour ? juce::Colour(view_.colour->red, view_.colour->green,
                                                  view_.colour->blue)
                                   : look);
    signature_.setButtonText(view_.time_signature
                                 ? text_of(time_signature_name(*view_.time_signature))
                                 : juce::String("Project's"));
    quantization_.setButtonText(
        "Launch: "
        + (view_.launch_quantization ? text_of(launch_quantization_name(*view_.launch_quantization))
                                     : juce::String("Global")));
    if (audio) {
        stretch_.setToggleState(view_.stretch, juce::dontSendNotification);
        mode_.setButtonText(mode_name(view_.stretch_mode));
        mode_.setEnabled(view_.stretch);
        declick_.setToggleState(view_.declick, juce::dontSendNotification);
        if (!gain_.isMouseButtonDown()) {
            gain_.setValue(ClipModel::control_from_gain(view_.gain_db), juce::dontSendNotification);
        }
        waveform_.show(view_);
    }
}

void ClipView::resized()
{
    auto area = getLocalBounds().reduced(margin, margin / 2);
    const bool midi = view_.shown && view_.midi;
    // The message goes at the bottom, and a MIDI clip's editor takes what is
    // under its two rows of properties, across the whole width.
    auto editor_area = area.withTrimmedBottom(message_height);
    editor_area.removeFromTop(2 * (row_height + row_gap));
    editor_.setBounds(midi ? editor_area : juce::Rectangle<int>());
    auto left = area.removeFromLeft(std::min(properties_width, area.getWidth()));
    area.removeFromLeft(item_gap);
    waveform_.setBounds(area);

    const auto next_row = [&left] {
        const auto row = left.removeFromTop(row_height);
        left.removeFromTop(row_gap);
        return row;
    };
    const auto place = [](juce::Rectangle<int>& row, juce::Component& component, int width) {
        component.setBounds(row.removeFromLeft(width));
        row.removeFromLeft(item_gap);
    };
    const auto place_field = [&place](juce::Rectangle<int>& row, TextField& field, int caption,
                                      int width) {
        field.caption.setBounds(row.removeFromLeft(caption));
        place(row, field.text, width);
    };

    auto row = next_row();
    place_field(row, name_, 48, 190);
    place(row, colour_, 70);
    place(row, quantization_, 140);
    place(row, signature_, 80);
    place(row, active_, 80);

    row = next_row();
    place_field(row, start_, 48, 100);
    place_field(row, end_, 36, 100);
    place(row, loop_, 70);
    place_field(row, loop_start_, 40, 100);
    place_field(row, loop_length_, 32, 110);

    row = next_row();
    row.removeFromLeft(4);
    place(row, stretch_, 84);
    place(row, mode_, 110);
    place(row, declick_, 84);
    gain_caption_.setBounds(row.removeFromLeft(44));
    gain_.setBounds(row);
}

void ClipView::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.1f));
    g.setFont(juce::FontOptions(14.0f));
    if (!view_.shown) {
        g.setColour(juce::Colours::grey);
        g.drawText("Select a clip to see its properties.", getLocalBounds().reduced(margin * 2, 0),
                   juce::Justification::centredLeft);
        return;
    }
    if (!message_.empty()) {
        g.setColour(juce::Colours::orange);
        g.drawFittedText(text_of(message_),
                         getLocalBounds().reduced(margin * 2, 2).removeFromBottom(message_height),
                         juce::Justification::centredLeft, 1);
    }
}

// ---- Menus ---------------------------------------------------------------------

void ClipView::show_menu(juce::PopupMenu& menu, juce::Component& under)
{
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

void ClipView::show_colours()
{
    juce::Component::SafePointer<ClipView> self(this);
    const auto choose = [self, target = view_.target](std::optional<engine::Colour> colour) {
        return [self, target, colour] {
            if (self != nullptr) {
                self->done(self->model_.set_colour(target, colour));
            }
        };
    };
    juce::PopupMenu menu;
    menu.addItem("Track's colour", true, !view_.colour.has_value(), choose(std::nullopt));
    for (const NamedColour& named : colour_choices()) {
        juce::PopupMenu::Item item(text_of(named.name));
        item.setColour(juce::Colour(named.colour.red, named.colour.green, named.colour.blue))
            .setTicked(view_.colour == named.colour)
            .setAction(choose(named.colour));
        menu.addItem(item);
    }
    show_menu(menu, colour_);
}

void ClipView::show_signatures()
{
    juce::Component::SafePointer<ClipView> self(this);
    const auto choose = [self, target = view_.target](std::optional<engine::TimeSignature> signature) {
        return [self, target, signature] {
            if (self != nullptr) {
                self->done(self->model_.set_time_signature(target, signature));
            }
        };
    };
    juce::PopupMenu menu;
    menu.addItem("Project's", true, !view_.time_signature.has_value(), choose(std::nullopt));
    for (const engine::TimeSignature& signature : time_signature_choices()) {
        menu.addItem(text_of(time_signature_name(signature)), true,
                     view_.time_signature == signature, choose(signature));
    }
    show_menu(menu, signature_);
}

void ClipView::show_quantizations()
{
    juce::Component::SafePointer<ClipView> self(this);
    const auto choose =
        [self, target = view_.target](std::optional<engine::LaunchQuantization> quantization) {
            return [self, target, quantization] {
                if (self != nullptr) {
                    self->done(self->model_.set_launch_quantization(target, quantization));
                }
            };
        };
    juce::PopupMenu menu;
    menu.addItem("Global", true, !view_.launch_quantization.has_value(), choose(std::nullopt));
    for (const engine::LaunchQuantization choice : launch_quantization_choices()) {
        menu.addItem(text_of(launch_quantization_name(choice)), true,
                     view_.launch_quantization == choice, choose(choice));
    }
    show_menu(menu, quantization_);
}

void ClipView::show_modes()
{
    juce::Component::SafePointer<ClipView> self(this);
    juce::PopupMenu menu;
    for (const auto mode : {engine::StretchMode::repitch, engine::StretchMode::high_quality}) {
        menu.addItem(mode_name(mode), true, view_.stretch_mode == mode,
                     [self, mode, target = view_.target] {
                         if (self != nullptr) {
                             self->done(self->model_.set_stretch_mode(target, mode));
                         }
                     });
    }
    show_menu(menu, mode_);
}

} // namespace evenflow::app
