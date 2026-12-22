// SPDX-License-Identifier: AGPL-3.0-or-later

#include "clip_view.hpp"

#include "keyboard_focus.hpp"

#include <evenflow/app/grid_model.hpp>
#include <evenflow/engine/path_text.hpp>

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
// How near a click must be to an Anchor line to take hold of it, in pixels.
constexpr int anchor_grab = 5;

const juce::Colour wave_colour = juce::Colours::lightsteelblue;

juce::String mode_name(engine::StretchMode mode)
{
    return mode == engine::StretchMode::high_quality ? "High quality" : "Repitch";
}

} // namespace

// ---- The waveform ------------------------------------------------------------

void ClipView::Waveform::show(const ClipModel::View& view)
{
    if (view.offline_reason != offline_) {
        offline_ = view.offline_reason;
        repaint();
    }
    const auto width = static_cast<std::size_t>(std::max(0, getWidth()));
    const bool other = view.overview != overview_ || trace_.width() != width;
    overview_ = view.overview;
    if (other) {
        trace_.reset(overview_ ? overview_->channel_count() : 0,
                     overview_ ? overview_->peak_count() : 0, width);
        repaint();
    }
    if (!(view.markers == markers_) || view.loop != loop_ || view.anchors != anchors_) {
        markers_ = view.markers;
        loop_ = view.loop;
        anchors_ = view.anchors;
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
    if (!offline_.empty()) {
        // Nothing of the file is known (AUD-50): say what is wrong, in the
        // place where the waveform would be.
        g.setColour(juce::Colours::indianred);
        g.drawFittedText(juce::String(
                             offline_ + "\nThis clip plays silence until its file is linked."),
                         getLocalBounds().reduced(12, 4).withTrimmedBottom(row_height + 8),
                         juce::Justification::centred, 3);
        return;
    }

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
    // Where the audio is pinned to the music (AUD-22).
    for (const auto& anchor : anchors_) {
        const int x = x_of(anchor.position);
        g.setColour(juce::Colours::orange);
        g.fillRect(std::min(x, getWidth() - 1), 0, 1, getHeight());
        juce::Path handle;
        handle.addTriangle(static_cast<float>(x) - 5.0f, 0.0f, static_cast<float>(x) + 5.0f, 0.0f,
                           static_cast<float>(x), 8.0f);
        g.fillPath(handle);
    }
}

std::vector<PaintedPart> ClipView::Waveform::painted_parts() const
{
    if (!offline_.empty()) {
        return {{.role = "text",
                 .name = "Offline",
                 .value = juce::String(offline_),
                 .bounds = getLocalBounds().withTrimmedBottom(row_height + 8)}};
    }
    const auto line = [this](int x) {
        return juce::Rectangle<int>(std::clamp(x, 0, std::max(0, getWidth() - 1)), 0, 1,
                                    getHeight());
    };
    const auto percent = [](double position) { return juce::String(100.0 * position, 1) + " %"; };
    std::vector<PaintedPart> parts;
    parts.push_back({.role = "wave",
                     .name = "Peaks",
                     .value = juce::String(trace_.drawn()) + " of " + juce::String(trace_.width()),
                     .bounds = getLocalBounds()});
    parts.push_back({.role = "marker",
                     .name = "Start",
                     .value = percent(markers_.start),
                     .bounds = line(x_of(markers_.start))});
    parts.push_back({.role = "marker",
                     .name = "End",
                     .value = percent(markers_.end),
                     .bounds = line(x_of(markers_.end) - 1)});
    if (loop_) {
        const int from = x_of(markers_.loop_start);
        parts.push_back({.role = "marker",
                         .name = "Loop",
                         .value = percent(markers_.loop_start) + " to " + percent(markers_.loop_end),
                         .bounds = {from, 0, std::max(1, x_of(markers_.loop_end) - from), 4}});
    }
    for (std::size_t n = 0; n < anchors_.size(); ++n) {
        parts.push_back({.role = "anchor",
                         .name = "Anchor " + juce::String(n + 1),
                         .value = percent(anchors_[n].position),
                         .bounds = line(x_of(anchors_[n].position))});
    }
    return parts;
}

double ClipView::Waveform::position_of(int x) const
{
    return getWidth() > 0 ? std::clamp(static_cast<double>(x) / getWidth(), 0.0, 1.0) : 0.0;
}

std::optional<std::size_t> ClipView::Waveform::anchor_at(int x) const
{
    std::optional<std::size_t> found;
    int nearest = anchor_grab + 1;
    for (std::size_t n = 0; n < anchors_.size(); ++n) {
        const int distance = std::abs(x_of(anchors_[n].position) - x);
        if (distance < nearest) {
            nearest = distance;
            found = n;
        }
    }
    return found;
}

void ClipView::Waveform::mouseDown(const juce::MouseEvent& event)
{
    drag_.reset();
    const auto at = anchor_at(event.x);
    if (event.mods.isPopupMenu()) {
        owner_.show_anchor_menu(position_of(event.x), at);
        return;
    }
    const ClipModel::Target target = owner_.view_.target;
    if (event.mods.isCommandDown() && !event.mods.isShiftDown()) {
        owner_.done(owner_.model_.play_from(target, position_of(event.x)));
        return;
    }
    if (!at || !event.mods.isLeftButtonDown()) {
        return;
    }
    Drag drag{.index = *at,
              .move = event.mods.isShiftDown(),
              .gesture = Gesture::start(),
              .target = target,
              .tick = anchors_[*at].tick,
              .frames = owner_.view_.frames};
    // How many ticks the width of the waveform is, around the Anchor, for a
    // drag that moves it.
    const double here = anchors_[*at].position;
    const double a = std::max(0.0, here - 0.05);
    const double b = std::min(1.0, here + 0.05);
    const auto tick_a = owner_.model_.tick_at(target, a);
    const auto tick_b = owner_.model_.tick_at(target, b);
    if (tick_a && tick_b && b > a) {
        drag.ticks_per_width = static_cast<double>(*tick_b - *tick_a) / (b - a);
    }
    drag_ = drag;
}

void ClipView::Waveform::mouseDrag(const juce::MouseEvent& event)
{
    if (!drag_ || getWidth() <= 0 || event.mods.isPopupMenu()) {
        return;
    }
    std::string message;
    if (drag_->move) {
        const double shift = static_cast<double>(event.getDistanceFromDragStartX()) / getWidth();
        auto tick = drag_->tick + static_cast<engine::Tick>(std::llround(shift * drag_->ticks_per_width));
        if (!event.mods.isCtrlDown()) {
            const engine::Tick beat = engine::ticks_per_quarter_note;
            tick = (tick + beat / 2) / beat * beat;
        }
        message = owner_.model_.move_anchor(drag_->target, drag_->index, tick, drag_->gesture);
    } else {
        const double position = position_of(event.x);
        message = owner_.model_.slide_anchor(
            drag_->target, drag_->index,
            static_cast<std::size_t>(std::llround(position * static_cast<double>(drag_->frames))),
            drag_->gesture);
    }
    if (message != owner_.message_) {
        owner_.done(std::move(message));
    }
}

void ClipView::Waveform::mouseUp(const juce::MouseEvent&)
{
    drag_.reset();
}

void ClipView::Waveform::mouseDoubleClick(const juce::MouseEvent& event)
{
    if (anchor_at(event.x) || !event.mods.isLeftButtonDown()) {
        return;
    }
    const ClipModel::Target target = owner_.view_.target;
    if (const auto tick = owner_.model_.tick_at(target, position_of(event.x))) {
        owner_.done(owner_.model_.add_anchor(target, *tick));
    }
}

// ---- The view ----------------------------------------------------------------

ClipView::ClipView(ClipModel& model, NoteEditorModel& notes)
    : model_(model),
      gain_(ClipModel::gain_control()),
      transpose_(ClipModel::transpose_control()),
      detune_(ClipModel::detune_control()),
      waveform_(*this),
      editor_(notes)
{
    const auto position = [this](ClipModel::Field field) {
        return [this, field](const ClipModel::Target& target, const std::string& text) {
            return model_.set_position(target, field, text);
        };
    };
    add_field(name_, "Name", "Name", "The clip's name; the file keeps its own",
              [this](const ClipModel::Target& target, const std::string& text) {
                  return model_.set_name(target, text);
              });
    add_field(start_, "Start", "Start", "Where the clip starts playing",
              position(ClipModel::Field::start));
    add_field(end_, "End", "End", "Where the clip stops playing", position(ClipModel::Field::end));
    add_field(loop_start_, "from", "Loop start", "Where the loop starts",
              position(ClipModel::Field::loop_start));
    add_field(loop_length_, "for", "Loop length", "How long the loop is",
              position(ClipModel::Field::loop_length));

    add_field(tempo_, "Tempo", "Source tempo",
              "The tempo the clip's Anchors imply, in BPM; type one to re-stretch",
              [this](const ClipModel::Target& target, const std::string& text) {
                  return model_.set_source_tempo(target, text);
              });
    add_button(halve_, "Halve the source tempo, for one read an octave too fast");
    halve_.onClick = [this] { done(model_.halve_source_tempo(view_.target)); };
    add_button(double_, "Double the source tempo, for one read an octave too slow");
    double_.onClick = [this] { done(model_.double_source_tempo(view_.target)); };
    add_button(fit_, "Replace the Anchors with one at the start and one a number of bars later");
    fit_.onClick = [this] { show_fits(); };

    halve_.setTitle("Halve the tempo");
    double_.setTitle("Double the tempo");
    signature_.setTitle("Time signature");
    launch_mode_.setTitle("Launch mode");
    quantization_.setTitle("Launch quantization");
    mode_.setTitle("Stretch mode");
    gain_.setTitle("Gain");
    transpose_.setTitle("Transpose");
    detune_.setTitle("Detune");
    waveform_.setTitle("Waveform");
    waveform_.setTooltip("Ctrl-click to play from there");
    editor_.setTitle("Notes");
    add_button(colour_, "The clip's colour");
    colour_.setTitle("Colour");
    colour_.onClick = [this] { show_colours(); };
    add_button(signature_, "The clip's time signature, for display");
    signature_.onClick = [this] { show_signatures(); };
    add_button(launch_mode_, "What pressing and releasing the clip's launch control does");
    launch_mode_.onClick = [this] { show_launch_modes(); };
    add_button(legato_, "Starts as far in as the clip it replaces is");
    legato_.onClick = [this] { done(model_.set_legato(view_.target, legato_.getToggleState())); };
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

    transpose_caption_.setText("Transpose", juce::dontSendNotification);
    transpose_caption_.setJustificationType(juce::Justification::centredRight);
    addChildComponent(transpose_caption_);
    transpose_.setSliderStyle(juce::Slider::LinearHorizontal);
    transpose_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, row_height);
    transpose_.setMouseClickGrabsKeyboardFocus(false);
    transpose_.setRange(transpose_.getMinimum(), transpose_.getMaximum(), 1.0);
    transpose_.setTooltip("Moves the pitch in semitones, keeping the timing; needs High quality");
    transpose_.onDragStart = [this] { transpose_target_ = view_.target; };
    transpose_.onValueChange = [this] {
        const bool dragged = transpose_.isMouseButtonDown();
        const std::string message =
            model_.set_transpose(dragged ? transpose_target_ : view_.target,
                                 static_cast<int>(std::lround(transpose_.getValue())),
                                 dragged ? transpose_.gesture() : Gesture{});
        if (message != message_) {
            done(message);
        }
    };
    addChildComponent(transpose_);

    detune_caption_.setText("Detune", juce::dontSendNotification);
    detune_caption_.setJustificationType(juce::Justification::centredRight);
    addChildComponent(detune_caption_);
    detune_.setSliderStyle(juce::Slider::LinearHorizontal);
    detune_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 56, row_height);
    detune_.setMouseClickGrabsKeyboardFocus(false);
    detune_.setTooltip("Moves the pitch in cents, keeping the timing; needs High quality");
    detune_.onDragStart = [this] { detune_target_ = view_.target; };
    detune_.onValueChange = [this] {
        const bool dragged = detune_.isMouseButtonDown();
        const std::string message =
            model_.set_detune_cents(dragged ? detune_target_ : view_.target, detune_.getValue(),
                                    dragged ? detune_.gesture() : Gesture{});
        if (message != message_) {
            done(message);
        }
    };
    addChildComponent(detune_);

    add_button(formants_, "Keeps the timbre of a voice where it was when the pitch moves");
    formants_.onClick = [this] {
        done(model_.set_preserve_formants(view_.target, formants_.getToggleState()));
    };
    addChildComponent(waveform_);
    add_button(link_file_, "Choose the file for this clip's missing file; every clip that names it follows");
    link_file_.onClick = [this] {
        if (on_link_file && view_.offline) {
            on_link_file(engine::path_from_utf8(view_.file));
        }
    };
    add_button(search_folder_, "Search a folder and its subfolders for every missing file");
    search_folder_.onClick = [this] {
        if (on_search_folder) {
            on_search_folder();
        }
    };
    editor_.on_message = [this](std::string message) {
        if (message != message_) {
            done(std::move(message));
        }
    };
    addChildComponent(next_action_);
    addChildComponent(editor_);

    refresh();
    startTimerHz(refreshes_per_second);
}

ClipView::~ClipView()
{
    stopTimer();
}

void ClipView::add_field(
    TextField& field, const juce::String& caption, const juce::String& title,
    const juce::String& tooltip,
    std::function<std::string(const ClipModel::Target&, const std::string&)> set)
{
    field.caption.setText(caption, juce::dontSendNotification);
    field.caption.setJustificationType(juce::Justification::centredRight);
    field.caption.setInterceptsMouseClicks(false, false);
    field.text.setTitle(title);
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
    keep_focus_away(button);
    addChildComponent(button);
}

void ClipView::show_text(TextField& field, const std::string& text)
{
    if (!field.text.isBeingEdited()) {
        field.text.setText(juce::String(text), juce::dontSendNotification);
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
    view_ = std::move(view);

    const bool shown = view_.shown;
    const bool audio = shown && !view_.midi;
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &name_.caption, &name_.text, &start_.caption, &start_.text, &end_.caption,
             &end_.text, &loop_, &loop_start_.caption, &loop_start_.text, &loop_length_.caption,
             &loop_length_.text, &colour_, &signature_, &launch_mode_,
             &quantization_, &legato_, &next_action_, &active_}) {
        component->setVisible(shown);
    }
    for (juce::Component* component : std::initializer_list<juce::Component*>{
             &stretch_, &mode_, &declick_, &gain_caption_, &gain_, &transpose_caption_, &transpose_, &detune_caption_,
             &detune_, &formants_, &waveform_, &tempo_.caption,
             &tempo_.text, &halve_, &double_, &fit_}) {
        component->setVisible(audio);
    }
    editor_.setVisible(shown && view_.midi);
    const bool offline = audio && view_.offline;
    link_file_.setVisible(offline);
    search_folder_.setVisible(offline);
    if (layout) {
        resized();
        repaint();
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
    show_colour();
    signature_.setButtonText(view_.time_signature
                                 ? juce::String(time_signature_name(*view_.time_signature))
                                 : juce::String("Project's"));
    launch_mode_.setButtonText(juce::String(launch_mode_name(view_.launch_mode)));
    legato_.setToggleState(view_.legato, juce::dontSendNotification);
    next_action_.show(view_.next_action, view_.signature, 1, model_.next_choices(),
                      [this, target = view_.target](const engine::NextAction& action,
                                                    Gesture gesture) {
                          done(model_.set_next_action(target, action, gesture));
                      });
    quantization_.setButtonText(
        "Launch: "
        + (view_.launch_quantization
                   ? juce::String(launch_quantization_name(*view_.launch_quantization))
                                     : juce::String("Global")));
    if (audio) {
        stretch_.setToggleState(view_.stretch, juce::dontSendNotification);
        mode_.setButtonText(mode_name(view_.stretch_mode));
        mode_.setEnabled(view_.stretch);
        declick_.setToggleState(view_.declick, juce::dontSendNotification);
        gain_.follow(ClipModel::control_from_gain(view_.gain_db));
        // Pitch moves only in High quality, with Stretch on (AUD-30).
        for (juce::Component* component : std::initializer_list<juce::Component*>{
                 &transpose_, &detune_, &formants_}) {
            component->setEnabled(view_.can_transpose);
        }
        transpose_.follow(view_.transpose);
        detune_.follow(view_.detune_cents);
        formants_.setToggleState(view_.preserve_formants, juce::dontSendNotification);
        waveform_.show(view_);
        show_text(tempo_, view_.source_tempo);
        for (juce::Component* component : std::initializer_list<juce::Component*>{
                 &tempo_.text, &halve_, &double_, &fit_}) {
            component->setEnabled(!view_.anchors.empty());
        }
    }
}

void ClipView::show_colour()
{
    juce::String name = "Colour";
    juce::Colour back = getLookAndFeel().findColour(juce::TextButton::buttonColourId);
    juce::Colour text = getLookAndFeel().findColour(juce::TextButton::textColourOffId);
    if (view_.colour) {
        const auto named = std::ranges::find(colour_choices(), *view_.colour, &NamedColour::colour);
        name = named != colour_choices().end() ? juce::String(named->name) : name;
        back = juce::Colour(view_.colour->red, view_.colour->green, view_.colour->blue);
        text = back.contrasting();
    }
    colour_.setButtonText(name);
    colour_.setColour(juce::TextButton::buttonColourId, back);
    colour_.setColour(juce::TextButton::textColourOffId, text);
}

void ClipView::resized()
{
    auto area = getLocalBounds().reduced(margin, margin / 2);
    const bool midi = view_.shown && view_.midi;
    // The message goes at the bottom, and a MIDI clip's editor takes what is
    // under its rows of properties, across the whole width: two of them, where the second has
    // room for the Next Action.
    constexpr int region_width = 676;
    const bool two_rows = area.getWidth() >= region_width + NextActionEditor::preferred_width;
    auto editor_area = area.withTrimmedBottom(message_height);
    editor_area.removeFromTop((two_rows ? 2 : 3) * (row_height + row_gap));
    editor_.setBounds(midi ? editor_area : juce::Rectangle<int>());
    auto left = midi ? area : area.removeFromLeft(std::min(properties_width, area.getWidth()));
    area.removeFromLeft(item_gap);
    waveform_.setBounds(area);
    // Over the foot of the waveform, where an offline clip needs them.
    auto buttons = area.removeFromBottom(row_height + 4).reduced(4, 2);
    link_file_.setBounds(buttons.removeFromLeft(110));
    buttons.removeFromLeft(item_gap);
    search_folder_.setBounds(buttons.removeFromLeft(150));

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
    // What launching the clip does is together (UI-36): after the rest of a MIDI clip's
    // first row, which has the whole width, and in the last row of an audio clip's.
    const auto place_launching = [&](juce::Rectangle<int>& in) {
        place(in, launch_mode_, 76);
        place(in, quantization_, 130);
        place(in, legato_, 76);
    };
    place_field(row, name_, 48, 190);
    place(row, colour_, 70);
    place(row, signature_, 80);
    place(row, active_, 80);
    if (midi) {
        place_launching(row);
    }

    row = next_row();
    place_field(row, start_, 48, 100);
    place_field(row, end_, 36, 100);
    place(row, loop_, 70);
    place_field(row, loop_start_, 40, 100);
    place_field(row, loop_length_, 32, 110);

    if (midi) {
        next_action_.setBounds(two_rows ? row : next_row());
        return;
    }
    row = next_row();
    row.removeFromLeft(4);
    place(row, stretch_, 84);
    place(row, mode_, 110);
    place(row, declick_, 84);
    gain_caption_.setBounds(row.removeFromLeft(44));
    gain_.setBounds(row);

    row = next_row();
    transpose_caption_.setBounds(row.removeFromLeft(70));
    place(row, transpose_, 200);
    detune_caption_.setBounds(row.removeFromLeft(50));
    place(row, detune_, 160);
    place(row, formants_, 110);

    row = next_row();
    place_field(row, tempo_, 52, 80);
    place(row, halve_, 36);
    place(row, double_, 36);
    place(row, fit_, 100);
    place_launching(row);
    next_action_.setBounds(next_row());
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
        g.drawFittedText(juce::String(message_),
                         getLocalBounds().reduced(margin * 2, 2).removeFromBottom(message_height),
                         juce::Justification::centredLeft, 1);
    }
}

std::vector<PaintedPart> ClipView::painted_parts() const
{
    if (!view_.shown) {
        return {{.role = "text",
                 .name = "Hint",
                 .value = "Select a clip to see its properties.",
                 .bounds = getLocalBounds()}};
    }
    if (message_.empty()) {
        return {};
    }
    return {{.role = "text",
             .name = "Message",
             .value = juce::String(message_),
             .bounds = getLocalBounds().reduced(margin * 2, 2).removeFromBottom(message_height)}};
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
        juce::PopupMenu::Item item(juce::String(named.name));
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
        menu.addItem(juce::String(time_signature_name(signature)), true,
                     view_.time_signature == signature, choose(signature));
    }
    show_menu(menu, signature_);
}

void ClipView::show_launch_modes()
{
    juce::Component::SafePointer<ClipView> self(this);
    juce::PopupMenu menu;
    for (const engine::LaunchMode mode : launch_mode_choices) {
        menu.addItem(juce::String(launch_mode_name(mode)), true, view_.launch_mode == mode,
                     [self, mode, target = view_.target] {
                         if (self != nullptr) {
                             self->done(self->model_.set_launch_mode(target, mode));
                         }
                     });
    }
    show_menu(menu, launch_mode_);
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
        menu.addItem(juce::String(launch_quantization_name(choice)), true,
                     view_.launch_quantization == choice, choose(choice));
    }
    show_menu(menu, quantization_);
}

void ClipView::show_fits()
{
    juce::Component::SafePointer<ClipView> self(this);
    juce::PopupMenu menu;
    for (const int bars : {1, 2, 4, 8, 16}) {
        menu.addItem(juce::String(bars) + (bars == 1 ? " bar" : " bars"), true, false,
                     [self, bars, target = view_.target] {
                         if (self != nullptr) {
                             self->done(self->model_.fit_to_bars(target, bars));
                         }
                     });
    }
    show_menu(menu, fit_);
}

void ClipView::show_anchor_menu(double position, std::optional<std::size_t> at)
{
    juce::Component::SafePointer<ClipView> self(this);
    const auto target = view_.target;
    // Where the pointer is, in the clip (AUD-24).
    const std::optional<engine::Tick> tick = model_.tick_at(target, position);
    if (!tick) {
        return;
    }
    juce::PopupMenu menu;
    menu.addItem("Add Anchor here", !at.has_value(), false, [self, target, tick = *tick] {
        if (self != nullptr) {
            self->done(self->model_.add_anchor(target, tick));
        }
    });
    menu.addItem("Delete Anchor", at.has_value() && view_.anchors.size() > 1, false,
                 [self, target, index = at.value_or(0)] {
                     if (self != nullptr) {
                         self->done(self->model_.delete_anchor(target, index));
                     }
                 });
    menu.addSeparator();
    menu.addItem("Set downbeat here", true, false, [self, target, tick = *tick] {
        if (self != nullptr) {
            self->done(self->model_.set_downbeat(target, tick));
        }
    });
    juce::PopupMenu fits;
    for (const int bars : {1, 2, 4, 8, 16}) {
        fits.addItem(juce::String(bars) + (bars == 1 ? " bar" : " bars"), true, false,
                     [self, bars, target] {
                         if (self != nullptr) {
                             self->done(self->model_.fit_to_bars(target, bars));
                         }
                     });
    }
    menu.addSubMenu("Fit to", fits);
    show_menu(menu, waveform_);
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
