// SPDX-License-Identifier: AGPL-3.0-or-later

#include "mixer_view.hpp"

#include <evenflow/app/grid_layout.hpp>

#include <algorithm>
#include <cmath>

namespace evenflow::app {

namespace layout = grid_layout;

namespace {

constexpr int refreshes_per_second = 30;
constexpr int row_height = 26;
constexpr int row_gap = 3;
constexpr int name_height = 20;
constexpr int text_box_width = 64;
constexpr int meter_height = 22;

} // namespace

class MixerView::Frames final : public juce::Component {
public:
    explicit Frames(MixerView& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override
    {
        const auto clip = g.getClipBounds();
        const auto& model = owner_.model_;
        for (std::size_t track = 0; track < owner_.strips_.size(); ++track) {
            const auto frame = juce::Rectangle<int>(layout::column_x(track), 2, layout::column_width,
                                                    getHeight() - 4);
            if (!frame.intersects(clip)) {
                continue;
            }
            g.setColour(juce::Colours::grey.withAlpha(0.4f));
            g.drawRoundedRectangle(frame.toFloat(), 3.0f, 1.0f);
            if (const auto colour = model.strip(track).colour) {
                g.setColour(juce::Colour(colour->red, colour->green, colour->blue));
                g.fillRect(frame.getX() + 3, frame.getY() + 1, frame.getWidth() - 6, 3);
            }
        }
    }

private:
    MixerView& owner_;
};

MixerView::Strip::Strip()
    : volume(MixerModel::volume_control()), pan(MixerModel::pan_control())
{
    volume.setSliderStyle(juce::Slider::LinearHorizontal);
    volume.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    volume.setTooltip("Volume (double-click to reset to 0 dB)");
    pan.setSliderStyle(juce::Slider::LinearHorizontal);
    pan.setTextBoxStyle(juce::Slider::TextBoxRight, false, text_box_width, row_height);
    pan.setTooltip("Pan: negative is left, positive is right (double-click to centre)");
    mute.setColour(juce::TextButton::buttonOnColourId, juce::Colours::darkorange);
    mute.setTooltip("Silences this track");
    solo.setColour(juce::TextButton::buttonOnColourId, juce::Colours::goldenrod);
    solo.setTooltip("Plays only this track; Shift-click adds to the tracks soloed");
    // Space plays and stops the Transport even after a click on these.
    mute.setMouseClickGrabsKeyboardFocus(false);
    solo.setMouseClickGrabsKeyboardFocus(false);
    name.setJustificationType(juce::Justification::centred);
    modulated.setJustificationType(juce::Justification::centredRight);
    modulated.setColour(juce::Label::textColourId, juce::Colours::cyan);
    modulated.setTooltip("The volume now, as its modulation moves it");
    map.setColour(juce::TextButton::buttonColourId, juce::Colours::darkcyan);
    map.setTooltip("Modulates this volume with the LFO picked");
    map.setMouseClickGrabsKeyboardFocus(false);
}

MixerView::MixerView(MixerModel& model, ModulationModel& modulation, SharedScroll& scroll)
    : model_(model), modulation_(modulation), shared_(scroll)
{
    content_ = std::make_unique<Frames>(*this);
    clip_.addAndMakeVisible(*content_);
    addAndMakeVisible(clip_);

    main_ = std::make_unique<Strip>();
    main_->name.setText("Main", juce::dontSendNotification);
    main_->volume.setTooltip("Main volume (double-click to reset to 0 dB)");
    main_->volume.onValueChange = [this] {
        model_.set_main_volume_db(MixerModel::volume_from_control(main_->volume.getValue()),
                                  main_->volume.gesture());
    };
    main_->meter.on_clear_clip = [this] { model_.reset_main_clip(); };
    addAndMakeVisible(main_->name);
    addAndMakeVisible(main_->meter);
    addAndMakeVisible(main_->volume);

    shared_.add(*this);
    sync_strips();
    show_state();
    startTimerHz(refreshes_per_second);
}

MixerView::~MixerView()
{
    stopTimer();
    shared_.remove(*this);
}

int MixerView::view_width() const
{
    return std::max(0, getWidth() - layout::side_width);
}

void MixerView::make_strip(Strip& s, engine::TrackId track)
{
    // The strip is for a track, not a position: each control looks the
    // track up when used, and does nothing if it has gone.
    const auto position = [this, track] { return model_.track_position(track); };
    s.volume.onValueChange = [this, position, &s] {
        if (const auto at = position()) {
            model_.set_volume_db(*at, MixerModel::volume_from_control(s.volume.getValue()),
                                 s.volume.gesture());
        }
    };
    s.pan.onValueChange = [this, position, &s] {
        if (const auto at = position()) {
            model_.set_pan(*at, MixerModel::pan_from_control(s.pan.getValue()), s.pan.gesture());
        }
    };
    s.mute.onClick = [this, position] {
        if (const auto at = position()) {
            model_.set_mute(*at, !model_.strip(*at).mute);
        }
    };
    s.solo.onClick = [this, position] {
        if (const auto at = position()) {
            model_.toggle_solo(*at, juce::ModifierKeys::currentModifiers.isShiftDown());
            show_state(); // the others' Solo buttons follow at once
        }
    };
    s.meter.on_clear_clip = [this, position] {
        if (const auto at = position()) {
            model_.reset_clip(*at);
        }
    };
    s.map.onClick = [this, track] {
        const std::string message = modulation_.click_track_volume(track);
        if (!message.empty()) {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, "Modulation",
                                                   juce::String::fromUTF8(message.c_str()));
        }
    };
    content_->addAndMakeVisible(s.name);
    content_->addAndMakeVisible(s.meter);
    content_->addAndMakeVisible(s.volume);
    content_->addAndMakeVisible(s.pan);
    content_->addAndMakeVisible(s.mute);
    content_->addAndMakeVisible(s.solo);
    content_->addChildComponent(s.modulated);
    content_->addChildComponent(s.map);
}

void MixerView::sync_strips()
{
    const auto tracks = model_.track_ids();
    if (tracks == ids_ && strips_.size() == tracks.size()) {
        return;
    }
    // Each strip stays with its track; new tracks get one, gone ones lose it.
    std::vector<std::unique_ptr<Strip>> strips;
    for (const engine::TrackId track : tracks) {
        const auto old = std::ranges::find(ids_, track);
        if (old != ids_.end()) {
            strips.push_back(std::move(strips_[static_cast<std::size_t>(old - ids_.begin())]));
            continue;
        }
        auto strip = std::make_unique<Strip>();
        make_strip(*strip, track);
        strips.push_back(std::move(strip));
    }
    strips_ = std::move(strips); // the dropped ones go, and leave the view with them
    ids_ = tracks;
    resized();
    show_state();
    content_->repaint();
}

void MixerView::paint(juce::Graphics& g)
{
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId).darker(0.2f));
    g.setColour(juce::Colours::grey.withAlpha(0.4f));
    g.drawRoundedRectangle(
        juce::Rectangle<float>(static_cast<float>(view_width() + layout::margin), 2.0f,
                               static_cast<float>(layout::column_width),
                               static_cast<float>(getHeight() - 4)),
        3.0f, 1.0f);
}

void MixerView::layout(Strip& strip, int column)
{
    auto area = juce::Rectangle<int>(layout::column_x(static_cast<std::size_t>(column)), 2,
                                     layout::column_width, getHeight() - 4)
                    .reduced(4, 2);
    auto name = area.removeFromTop(name_height);
    strip.modulated.setBounds(name.removeFromRight(text_box_width));
    strip.name.setBounds(name);
    strip.meter.setBounds(area.removeFromTop(meter_height));
    area.removeFromTop(row_gap);
    strip.volume.setBounds(area.removeFromTop(row_height));
    strip.map.setBounds(strip.volume.getBounds());
    area.removeFromTop(row_gap);
    strip.pan.setBounds(area.removeFromTop(row_height));
    area.removeFromTop(row_gap);
    auto buttons = area.removeFromTop(row_height);
    strip.mute.setBounds(buttons.removeFromLeft(buttons.getWidth() / 2 - 2));
    buttons.removeFromLeft(4);
    strip.solo.setBounds(buttons);
}

void MixerView::resized()
{
    clip_.setBounds(0, 0, view_width(), getHeight());
    content_->setSize(layout::content_width(strips_.size()), getHeight());
    for (std::size_t track = 0; track < strips_.size(); ++track) {
        layout(*strips_[track], static_cast<int>(track));
    }
    // Main's strip, as if in the column after the last, but at the right.
    const int main_x = view_width() + layout::margin;
    main_->name.setBounds(main_x + 4, 4, layout::column_width - 8, name_height);
    main_->meter.setBounds(main_x + 4, 4 + name_height, layout::column_width - 8, meter_height);
    main_->volume.setBounds(main_x + 4, 4 + name_height + meter_height + row_gap,
                            layout::column_width - 8, row_height);
    shared_.set_x(layout::clamp_scroll(shared_.x(), layout::content_width(strips_.size()),
                                        view_width()));
    apply_scroll();
}

void MixerView::apply_scroll()
{
    const int clamped = layout::clamp_scroll(shared_.x(), layout::content_width(strips_.size()),
                                             view_width());
    if (clamped != shared_.x()) {
        shared_.set_x(clamped); // comes back here
        return;
    }
    content_->setTopLeftPosition(-shared_.x(), 0);
}

void MixerView::scroll_moved()
{
    // A track just added may be what is scrolled to: without its strip, the
    // strips would be too narrow and would hold the scroll short of it.
    sync_strips();
    apply_scroll();
}

void MixerView::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    // On the blank parts of the strips: sideways, as the Grid does.
    constexpr float pixels_per_wheel_unit = 120.0f;
    const float delta = wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY;
    shared_.set_x(layout::clamp_scroll(
        shared_.x() + static_cast<int>(std::lround(-delta * pixels_per_wheel_unit)),
        layout::content_width(strips_.size()), view_width()));
}

void MixerView::timerCallback()
{
    sync_strips();
    // The meters move by the time that has really passed, whatever the timer's
    // rate turns out to be.
    const double now = juce::Time::getMillisecondCounterHiRes();
    model_.poll_meters(last_poll_ms_ > 0.0 ? (now - last_poll_ms_) / 1000.0
                                           : 1.0 / refreshes_per_second);
    last_poll_ms_ = now;
    show_state();
}

void MixerView::show_state()
{
    for (std::size_t track = 0; track < strips_.size(); ++track) {
        const auto view = model_.strip(track);
        Strip& strip = *strips_[track];
        strip.name.setText(juce::String::fromUTF8(view.name.c_str()), juce::dontSendNotification);
        strip.volume.setValue(MixerModel::control_from_volume(view.volume_db),
                              juce::dontSendNotification);
        strip.pan.setValue(MixerModel::control_from_pan(view.pan), juce::dontSendNotification);
        strip.mute.setToggleState(view.mute, juce::dontSendNotification);
        strip.solo.setToggleState(view.solo, juce::dontSendNotification);
        // MOD-6: the mark, and the value moving.
        strip.modulated.setVisible(view.modulated);
        if (view.modulated) {
            strip.modulated.setText(
                view.modulated_volume_db
                    ? strip.volume.getTextFromValue(
                          MixerModel::control_from_volume(*view.modulated_volume_db))
                    : juce::String("~"),
                juce::dontSendNotification);
        }
        strip.volume.setColour(juce::Slider::trackColourId,
                               view.modulated ? juce::Colours::darkcyan
                                              : getLookAndFeel().findColour(juce::Slider::trackColourId));
        strip.map.setVisible(modulation_.mapping());
    }
    main_->volume.setValue(MixerModel::control_from_volume(model_.main_volume_db()),
                           juce::dontSendNotification);
    for (std::size_t track = 0; track < strips_.size(); ++track) {
        strips_[track]->meter.show(model_.track_meter(track));
    }
    main_->meter.show(model_.main_meter());
}

} // namespace evenflow::app
