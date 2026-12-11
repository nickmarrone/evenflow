// SPDX-License-Identifier: AGPL-3.0-or-later

#include "audio_settings_page.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace evenflow::app {

namespace {

constexpr int row_height = 26;
constexpr int gap = 6;
constexpr int editor_width = 600;
constexpr int max_channel_count = 16;

} // namespace

// The channel names and pairs of both directions, edited in place in the
// page's draft settings.
class AudioSettingsPage::ChannelEditor final : public juce::Component {
public:
    using Say = std::function<void(const juce::String&)>;

    ChannelEditor(AudioSettings& draft, Say say) : draft_(draft), say_(std::move(say)) { rebuild(); }

    void rebuild()
    {
        removeAllChildren();
        owned_.clear();
        int y = 0;
        y = section("Inputs", draft_.inputs, "In", 0, y);
        y += gap * 2;
        y = section("Outputs", draft_.outputs, "Out", 1, y);
        setSize(editor_width, y + gap);
    }

private:
    template <class T, class... Args>
    T& make(int x, int y, int w, Args&&... args)
    {
        auto* item = new T(std::forward<Args>(args)...);
        owned_.add(item);
        addAndMakeVisible(item);
        item->setBounds(x, y, w, row_height);
        return *item;
    }

    int section(const juce::String& title, ChannelLayout& layout, const juce::String& prefix,
                int min_count, int y)
    {
        auto& header = make<juce::Label>(0, y, 120, juce::String(), title);
        header.setFont(juce::FontOptions(16.0f, juce::Font::bold));
        auto& count = make<juce::ComboBox>(130, y, 70);
        for (int n = min_count; n <= max_channel_count; ++n) {
            count.addItem(juce::String(n) + (n == 1 ? " channel" : " channels"), n + 1);
        }
        count.setSelectedId(static_cast<int>(layout.count()) + 1, juce::dontSendNotification);
        count.setBounds(130, y, 120, row_height);
        count.onChange = [this, &layout, &count, prefix] {
            layout.set_count(static_cast<std::size_t>(count.getSelectedId() - 1),
                             prefix.toStdString());
            say_({});
            juce::MessageManager::callAsync([safe = juce::Component::SafePointer<ChannelEditor>(this)] {
                if (safe != nullptr) {
                    safe->rebuild();
                }
            });
        };
        y += row_height + gap;

        for (std::size_t i = 0; i < layout.count(); ++i) {
            auto& name = make<juce::TextEditor>(0, y, 200);
            name.setText(layout.names()[i], false);
            name.setTooltip("The channel's name; tracks choose from names");
            const auto commit = [this, &layout, &name, i] {
                if (layout.names()[i] == name.getText().toStdString()) {
                    return;
                }
                if (layout.rename_channel(i, name.getText().toStdString())) {
                    say_({});
                } else {
                    say_("Channel names must not be empty and must differ from every other name");
                }
                name.setText(layout.names()[i], false);
            };
            name.onReturnKey = commit;
            name.onFocusLost = commit;

            if (i % 2 == 0 && i + 1 < layout.count()) {
                pair_row(layout, i, y);
            }
            y += row_height + gap;
        }
        return y;
    }

    void pair_row(ChannelLayout& layout, std::size_t left, int y)
    {
        const auto existing = std::ranges::find_if(layout.pairs(), [left](const StereoPair& pair) {
            return pair.left == left && pair.right == left + 1;
        });
        const bool paired = existing != layout.pairs().end();
        auto& toggle = make<juce::ToggleButton>(
            220, y, 190, "Stereo pair " + juce::String(left + 1) + "+" + juce::String(left + 2));
        toggle.setToggleState(paired, juce::dontSendNotification);
        toggle.onClick = [this, &layout, &toggle, left] {
            if (toggle.getToggleState()) {
                std::string name;
                for (int n = 1; name.empty() || !layout.make_pair(left, left + 1, name); ++n) {
                    name = "Stereo " + std::to_string(n);
                }
            } else {
                const auto at = std::ranges::find_if(
                    layout.pairs(), [left](const StereoPair& pair) { return pair.left == left; });
                if (at != layout.pairs().end()) {
                    layout.remove_pair(static_cast<std::size_t>(at - layout.pairs().begin()));
                }
            }
            say_({});
            juce::MessageManager::callAsync([safe = juce::Component::SafePointer<ChannelEditor>(this)] {
                if (safe != nullptr) {
                    safe->rebuild();
                }
            });
        };
        if (!paired) {
            return;
        }
        const auto index = static_cast<std::size_t>(existing - layout.pairs().begin());
        auto& name = make<juce::TextEditor>(420, y, 180);
        name.setText(existing->name, false);
        name.setTooltip("The stereo channel's name");
        const auto commit = [this, &layout, &name, index] {
            if (index >= layout.pairs().size()
                || layout.pairs()[index].name == name.getText().toStdString()) {
                return;
            }
            if (layout.rename_pair(index, name.getText().toStdString())) {
                say_({});
            } else {
                say_("Channel names must not be empty and must differ from every other name");
            }
            name.setText(layout.pairs()[index].name, false);
        };
        name.onReturnKey = commit;
        name.onFocusLost = commit;
    }

    AudioSettings& draft_;
    Say say_;
    juce::OwnedArray<juce::Component> owned_;
};

AudioSettingsPage::AudioSettingsPage(std::vector<DeviceInfo> devices, const AudioSettings& current,
                                     ApplyHandler on_apply)
    : devices_(std::move(devices)), draft_(current), on_apply_(std::move(on_apply))
{
    for (auto* caption : {&device_caption_, &rate_caption_, &buffer_caption_}) {
        addAndMakeVisible(*caption);
    }
    addAndMakeVisible(device_);
    addAndMakeVisible(rate_);
    addAndMakeVisible(buffer_);
    jack_note_.setText("Under JACK the server sets the sample rate and buffer size; "
                       "they apply to the ALSA fallback.",
                       juce::dontSendNotification);
    jack_note_.setFont(juce::FontOptions(13.0f));
    addAndMakeVisible(jack_note_);
    addAndMakeVisible(midi_caption_);
    midi_.setTooltip("The MIDI output ports, separated by commas; a MIDI Track sends to one by name "
                     "(under JACK only)");
    midi_.onTextChange = [this] {
        draft_.midi_outputs.clear();
        const auto names = juce::StringArray::fromTokens(midi_.getText(), ",", "");
        for (const auto& name : names) {
            if (name.trim().isNotEmpty()) {
                draft_.midi_outputs.push_back(name.trim().toStdString());
            }
        }
    };
    addAndMakeVisible(midi_);
    show_midi_outputs();

    editor_ = std::make_unique<ChannelEditor>(
        draft_, [this](const juce::String& text) { set_note(text); });
    channels_view_.setViewedComponent(editor_.get(), false);
    channels_view_.setScrollBarsShown(true, false);
    addAndMakeVisible(channels_view_);

    apply_.setTooltip("Stops playback, then reopens the audio with these settings");
    apply_.onClick = [this] {
        if (const auto problem = draft_.problem()) {
            set_note(juce::String("Cannot apply: ") + *problem);
            return;
        }
        set_note({});
        on_apply_(draft_);
    };
    reset_.onClick = [this] { reset_to_defaults(); };
    addAndMakeVisible(apply_);
    addAndMakeVisible(reset_);
    note_.setFont(juce::FontOptions(14.0f));
    addAndMakeVisible(note_);

    device_.onChange = [this] {
        const int id = device_.getSelectedId();
        draft_.device = id <= 1 ? std::string() : devices_[static_cast<std::size_t>(id - 2)].name;
        fill_rates_and_buffers();
    };
    rate_.onChange = [this] {
        draft_.sample_rate = std::round(rate_.getText().getDoubleValue() * 1000.0);
    };
    buffer_.onChange = [this] {
        draft_.buffer_frames = static_cast<std::uint32_t>(buffer_.getText().getIntValue());
    };
    show_devices();
    setSize(640, 560);
}

AudioSettingsPage::~AudioSettingsPage()
{
    channels_view_.setViewedComponent(nullptr, false);
}

void AudioSettingsPage::set_note(const juce::String& note)
{
    note_.setText(note, juce::dontSendNotification);
}

void AudioSettingsPage::show_devices()
{
    device_.clear(juce::dontSendNotification);
    device_.addItem("System default", 1);
    int selected = 1;
    for (std::size_t i = 0; i < devices_.size(); ++i) {
        device_.addItem(devices_[i].name, static_cast<int>(i) + 2);
        if (devices_[i].name == draft_.device) {
            selected = static_cast<int>(i) + 2;
        }
    }
    device_.setSelectedId(selected, juce::dontSendNotification);
    fill_rates_and_buffers();
}

// The lists come from the chosen device; without one (the system default, or
// no device found) they are everything IO-3 allows.
void AudioSettingsPage::fill_rates_and_buffers()
{
    std::vector<double> rates;
    std::vector<std::uint32_t> sizes;
    const auto chosen = std::ranges::find(devices_, draft_.device, &DeviceInfo::name);
    if (chosen != devices_.end() && !chosen->sample_rates.empty()) {
        rates = chosen->sample_rates;
        sizes = chosen->buffer_sizes;
    }
    if (rates.empty()) {
        rates.assign(supported_sample_rates.begin(), supported_sample_rates.end());
    }
    if (sizes.empty()) {
        for (std::uint32_t size = 16; size <= max_buffer_frames; size *= 2) {
            sizes.push_back(size);
        }
    }
    // A saved choice the device no longer offers stays listed, so the page
    // shows what is in use, and Apply reports if it cannot be opened.
    if (std::ranges::find(rates, draft_.sample_rate) == rates.end()
        && is_supported_sample_rate(draft_.sample_rate)) {
        rates.push_back(draft_.sample_rate);
        std::ranges::sort(rates);
    }
    if (std::ranges::find(sizes, draft_.buffer_frames) == sizes.end()
        && is_supported_buffer_size(draft_.buffer_frames)) {
        sizes.push_back(draft_.buffer_frames);
        std::ranges::sort(sizes);
    }

    rate_.clear(juce::dontSendNotification);
    int id = 1;
    for (const double rate : rates) {
        rate_.addItem(juce::String(rate / 1000.0, 1) + " kHz", id);
        if (rate == draft_.sample_rate) {
            rate_.setSelectedId(id, juce::dontSendNotification);
        }
        ++id;
    }
    buffer_.clear(juce::dontSendNotification);
    id = 1;
    for (const auto size : sizes) {
        buffer_.addItem(juce::String(size) + " frames", id);
        if (size == draft_.buffer_frames) {
            buffer_.setSelectedId(id, juce::dontSendNotification);
        }
        ++id;
    }
}

void AudioSettingsPage::show_midi_outputs()
{
    juce::StringArray names;
    for (const auto& name : draft_.midi_outputs) {
        names.add(name);
    }
    midi_.setText(names.joinIntoString(", "), juce::dontSendNotification);
}

void AudioSettingsPage::reset_to_defaults()
{
    draft_ = AudioSettings{};
    editor_->rebuild();
    show_devices();
    show_midi_outputs();
    set_note({});
}

void AudioSettingsPage::resized()
{
    auto area = getLocalBounds().reduced(12);
    const auto row = [&area](juce::Label& caption, juce::ComboBox& box) {
        auto line = area.removeFromTop(row_height);
        caption.setBounds(line.removeFromLeft(110));
        box.setBounds(line.removeFromLeft(320));
        area.removeFromTop(gap);
    };
    row(device_caption_, device_);
    row(rate_caption_, rate_);
    row(buffer_caption_, buffer_);
    {
        auto line = area.removeFromTop(row_height);
        midi_caption_.setBounds(line.removeFromLeft(110));
        midi_.setBounds(line.removeFromLeft(320));
        area.removeFromTop(gap);
    }
    jack_note_.setBounds(area.removeFromTop(row_height));
    area.removeFromTop(gap);

    auto bottom = area.removeFromBottom(row_height);
    apply_.setBounds(bottom.removeFromLeft(100));
    bottom.removeFromLeft(gap);
    reset_.setBounds(bottom.removeFromLeft(150));
    bottom.removeFromLeft(gap);
    note_.setBounds(bottom);
    area.removeFromBottom(gap);

    channels_view_.setBounds(area);
}

} // namespace evenflow::app
