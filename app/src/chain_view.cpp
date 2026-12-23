// SPDX-License-Identifier: AGPL-3.0-or-later

#include "chain_view.hpp"
#include "parts.hpp"
#include <evenflow/app/look.hpp>

#include "preset_menu.hpp"

#include "choice_box.hpp"
#include "control_cell.hpp"
#include "device_card.hpp"
#include "fold_button.hpp"
#include "keyboard_focus.hpp"
#include "meter_bar.hpp"
#include "painted_parts.hpp"
#include "tap_points.hpp"
#include "track_text.hpp"
#include "modulated_control.hpp"
#include "value_slider.hpp"

#include <evenflow/app/chain_layout.hpp>
#include <evenflow/app/grid_layout.hpp>
#include <evenflow/app/grid_model.hpp>
#include <evenflow/app/meter_model.hpp>
#include <evenflow/app/mixer_model.hpp>
#include <evenflow/engine/compressor_curve.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <exception>
#include <initializer_list>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 5;
constexpr const char* select_hint = "Select a track, or Main, to see its chain.";
constexpr int row_height = 24;
constexpr int gap = 6;
constexpr int heading_height = 22;
constexpr int power_width = 48;
constexpr int move_width = 28;
constexpr int presets_width = 64;
constexpr int stack_width = 420;
constexpr int path_width = 620;
constexpr int layer_width = 420;
constexpr int zones_width = 520;

// The plugin is loaded, so it can show its parameters and its editor.
bool runs(const InstrumentStatus& status)
{
    using State = InstrumentStatus::State;
    return status.state == State::ready || status.state == State::scanning;
}

bool needs_attention(const InstrumentStatus& status)
{
    using State = InstrumentStatus::State;
    return status.state == State::not_found || status.state == State::no_host
           || status.state == State::not_loaded || status.state == State::crashed
           || status.state == State::no_audio;
}

// The button that opens a plugin's parameters reloads one that crashed, which
// has none to show (PLG-12).
void show_parameters_or_reload(juce::TextButton& button, const InstrumentStatus& status)
{
    const bool crashed = status.state == InstrumentStatus::State::crashed;
    button.setButtonText(crashed ? "Reload" : "Parameters...");
    button.setTooltip(crashed ? "Loads the plugin again, with its state from the last save or "
                                "autosave"
                              : "Lists the plugin's parameters, to search and change them");
    button.setEnabled(crashed || runs(status));
}

// What a screen reader calls a device: its kind, and which of them it is.
juce::String numbered(const juce::String& kind, std::size_t index)
{
    return kind + " " + juce::String(index + 1);
}

// The card of the device that one view of a track has more than the one before.
juce::String added_card(const ChainModel::View& before, const ChainModel::View& after)
{
    if (after.pitch_gate && !before.pitch_gate) {
        return "Instrument";
    }
    if (after.instrument_stack && !before.instrument_stack) {
        return "Instrument";
    }
    if (after.effects.size() > before.effects.size()) {
        return numbered("Effect", after.effects.size() - 1);
    }
    if (after.cv_devices.size() > before.cv_devices.size()) {
        return numbered("CV level", after.cv_devices.size() - 1);
    }
    if (after.clock_devices.size() > before.clock_devices.size()) {
        return numbered("Clock", after.clock_devices.size() - 1);
    }
    return {};
}

// What the cards are built for: the track and its devices, not their values.
std::string structure_of(const ChainModel::View& view)
{
    if (!view.shown) {
        return {};
    }
    std::string key = std::to_string(view.target.project) + ":"
                      + std::to_string(static_cast<std::uint64_t>(view.target.track))
                      + (view.takes_instrument ? "m" : "a");
    if (view.pitch_gate) {
        key += " p" + std::to_string(static_cast<std::uint64_t>(view.pitch_gate->id)) + "x"
               + std::to_string(view.pitch_gate->voices.size());
    }
    if (view.instrument_stack) {
        key += " t" + std::to_string(static_cast<std::uint64_t>(view.instrument_stack->id));
    }
    if (view.instrument) {
        key += " i" + std::to_string(static_cast<std::uint64_t>(view.instrument_device))
               + (view.instrument_sidechain.shown ? "s" : "");
    }
    // Inside a Stack: the Layer shown, and its Stack's Layers (UI-32).
    key += " l" + std::to_string(static_cast<std::uint64_t>(view.target.layer));
    if (view.stack) {
        for (const auto& layer : view.stack->layers) {
            key += " /" + std::to_string(static_cast<std::uint64_t>(layer.id));
        }
    }
    for (const auto& effect : view.effects) {
        key += " e" + std::to_string(static_cast<std::uint64_t>(effect.id))
               + (effect.sidechain.shown ? "s" : "") + (effect.stack ? "t" : "");
    }
    for (const auto& device : view.cv_devices) {
        key += " c" + std::to_string(static_cast<std::uint64_t>(device.id)) + "/"
               + std::to_string(device.output.span_volts);
    }
    for (const auto& device : view.clock_devices) {
        key += " k" + std::to_string(static_cast<std::uint64_t>(device.id));
    }
    return key;
}

// A button that shows which CV output a device sends to, orange when the audio
// device has no such output now, and a menu of the others under it when clicked.
class CvOutputButton final : public juce::TextButton {
public:
    // `title` says what is sent there; the button says where: `none` for nowhere.
    explicit CvOutputButton(const juce::String& title = "Output", juce::String none = "No output")
        : none_(std::move(none))
    {
        setTitle(title);
    }

    void update(const ChainModel::CvOutputView& output, const std::vector<CvOutputChoice>& choices)
    {
        current_ = output.name;
        names_.clear();
        for (const CvOutputChoice& choice : choices) {
            names_.push_back(choice.name);
        }
        const juce::String name = !output.name     ? none_
                                  : !output.found ? juce::String(*output.name) + " (missing)"
                                                  : juce::String(*output.name);
        setButtonText(name);
        setColour(textColourOffId, output.found ? getLookAndFeel().findColour(textColourOffId)
                                                : parts::to_juce(look::warning));
    }

    [[nodiscard]] const std::vector<std::string>& names() const { return names_; }
    [[nodiscard]] const std::optional<std::string>& current() const { return current_; }

private:
    juce::String none_;
    std::vector<std::string> names_;
    std::optional<std::string> current_;
};

} // namespace

// ---- The cards ---------------------------------------------------------------

// One device in the row: a rounded panel with a line of text above its controls.
class ChainView::Card : public juce::Component, public PaintsParts {
public:
    Card(ChainView& owner, const ChainModel::Target& target) : owner_(owner), target_(target) {}

    // The Device it is the card of, which a click on the card selects; none for others.
    [[nodiscard]] virtual engine::DeviceId device() const { return {}; }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isLeftButtonDown() && device() != engine::DeviceId{}) {
            // The keys for Copy and Duplicate go to what was clicked last.
            if (auto* const view = findParentComponentOfClass<ChainView>()) {
                view->grabKeyboardFocus();
            }
            model().select_device(device(), event.mods.isShiftDown());
            done({});
        }
    }
    virtual void show_selected(const std::vector<engine::DeviceId>& devices)
    {
        const bool selected = device() != engine::DeviceId{}
                              && std::ranges::find(devices, device()) != devices.end();
        if (selected != selected_) {
            selected_ = selected;
            repaint();
        }
    }

    void paint_caption(juce::Graphics& g) const
    {
        g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        g.setColour(parts::to_juce(warning_ ? look::warning : look::ink));
        g.drawText(caption_, caption_area(), juce::Justification::centredLeft, true);
    }

    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::panel));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 4.0f);
        g.setColour(selected_ ? parts::to_juce(look::ink) : parts::to_juce(look::line));
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(selected_ ? 1.0f : 0.5f), 4.0f,
                               selected_ ? 2.0f : 1.0f);
        g.setFont(parts::font(look::smallest_text));
        g.setColour(warning_ ? parts::to_juce(look::warning) : parts::to_juce(look::muted));
        g.drawText(caption_, caption_area(), juce::Justification::centredLeft, true);
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        if (caption_.isNotEmpty()) {
            parts.push_back({.role = "text",
                             .name = "Caption",
                             .value = caption_,
                             .bounds = caption_area(),
                             .colour = warning_ ? parts::to_juce(look::warning) : parts::to_juce(look::muted)});
        }
        if (selected_) {
            parts.push_back({.role = "marker",
                             .name = "Selected",
                             .value = {},
                             .bounds = getLocalBounds(),
                             .colour = parts::to_juce(look::ink)});
        }
        return parts;
    }

    [[nodiscard]] virtual int width() const { return 0; }
    [[nodiscard]] virtual int height() const { return ChainView::card_height; }
    // What it has to show, and where that goes: the row of cards works it out (UI-81). A
    // card of the old kind has a size of its own.
    [[nodiscard]] virtual CardContent content() const { return {.least = width()}; }
    [[nodiscard]] virtual bool is_device_card() const { return false; }
    // For the strip of the whole chain.
    [[nodiscard]] virtual juce::String short_name() const { return getTitle(); }
    [[nodiscard]] virtual bool is_on() const { return true; }
    virtual void place_on(const CardPlan& /*plan*/) {}
    // Brings the card's text and controls up to date with the model.
    virtual void update(const ChainModel::View& view) = 0;

protected:
    [[nodiscard]] juce::Rectangle<int> first_row() const
    {
        return getLocalBounds().reduced(6, 3).removeFromTop(row_height);
    }
    [[nodiscard]] juce::Rectangle<int> second_row() const
    {
        return getLocalBounds().reduced(6, 3).removeFromBottom(row_height);
    }
    [[nodiscard]] virtual juce::Rectangle<int> caption_area() const { return first_row(); }

    // The button of the device's presets (DEV-3), in the first row, `before` its end.
    void add_presets_button(juce::TextButton& button)
    {
        add_button(button, "Loads a preset, and saves the settings as one or as the default");
        button.onClick = [this, &button] {
            show_presets(button, owner_, owner_.presets_, owner_.presets_.of(device()),
                         [owner = &owner_](const std::string& message) { owner->done(message); });
        };
    }
    void place_presets_button(juce::TextButton& button, int before) const
    {
        button.setBounds(first_row().withTrimmedRight(before).removeFromRight(presets_width));
    }

    [[nodiscard]] const juce::String& caption() const { return caption_; }
    [[nodiscard]] bool caption_warns() const { return warning_; }
    void set_caption(const juce::String& caption, bool warning)
    {
        if (caption != caption_ || warning != warning_) {
            caption_ = caption;
            warning_ = warning;
            repaint();
        }
    }

    // `title` is what a screen reader calls a button whose text is its value.
    void add_button(juce::TextButton& button, const juce::String& tooltip,
                    const juce::String& title = {})
    {
        if (title.isNotEmpty()) {
            button.setTitle(title);
        }
        button.setTooltip(tooltip);
        keep_focus_away(button);
        addAndMakeVisible(button);
    }

    // Adds the button of a CV output, which `what` says the use of; `chosen` sends
    // the device there, or to none.
    void add_output_button(CvOutputButton& button, const juce::String& what,
                           std::function<std::string(const std::optional<std::string>&)> chosen)
    {
        add_button(button, "The CV output " + what + "; mark outputs as CV in the audio settings");
        button.onClick = [this, &button, chosen = std::move(chosen)] {
            show_names(button, button.names(), button.current(), "None: send nothing", chosen);
        };
    }

    // What the card can do through the view that holds it.
    [[nodiscard]] ChainModel& model() const { return owner_.model_; }
    [[nodiscard]] ModulationModel& modulation() const { return owner_.modulation_; }
    void done(std::string message) { owner_.done(std::move(message)); }
    void show_instruments(juce::Component& under) { owner_.show_instruments(under); }
    void show_parameters(engine::DeviceId device, const std::string& title)
    {
        owner_.show_parameters(device, title);
    }
    [[nodiscard]] ParameterSource parameter_source() const { return owner_.modulation_.parameter_source(); }
    void show_editor(engine::DeviceId device) { done(owner_.editors_.open(device)); }
    [[nodiscard]] bool is_selected() const { return selected_; }
    [[nodiscard]] bool is_folded(const std::string& what) const { return owner_.folded_.contains(what); }
    void fold(const std::string& what, bool folded)
    {
        if (folded) {
            owner_.folded_.insert(what);
        } else {
            owner_.folded_.erase(what);
        }
        done({});
    }
    // The first time this part is shown: a rebuilt card stays as the user has left it.
    void start_folded(const std::string& what, bool folded)
    {
        if (owner_.met_.insert(what).second && folded) {
            owner_.folded_.insert(what);
        }
    }
    void drag_device(engine::DeviceId device, juce::Point<int> at, bool dropped)
    {
        owner_.drag_device(target_, device, at, dropped);
    }
    void show_names(juce::Component& under, const std::vector<std::string>& names,
                    const std::optional<std::string>& current, const juce::String& none,
                    PickName chosen, const TrackItems& tracks = {})
    {
        owner_.show_names(under, names, current, none, std::move(chosen), tracks);
    }

    ChainView& owner_;
    // The track the card was made for: an edit from it is for that track, found by
    // id when it is made, whatever is selected by then.
    ChainModel::Target target_;

private:
    juce::String caption_;
    bool warning_ = false;
    bool selected_ = false;
};

namespace {

using Card = ChainView::Card;

// The MIDI channels as a menu lists them.
std::vector<std::string> channel_names()
{
    std::vector<std::string> names;
    for (int channel = 1; channel <= 16; ++channel) {
        names.push_back(std::to_string(channel));
    }
    return names;
}

juce::Rectangle<int> rectangle(const FrameArea& area)
{
    return {area.x, area.y, area.width, area.height};
}

// What a Device is known by while the app runs: which cards are open is not saved (UI-81).
std::string key_of(engine::DeviceId device)
{
    return std::to_string(static_cast<std::uint64_t>(device));
}

// A row of a card: a name at the left, and a control that fills what is left of it.
class NamedRow final : public juce::Component {
public:
    NamedRow(const juce::String& name, juce::Component& control, int width = 0)
        : name_(name), control_(control), width_(width)
    {
        setInterceptsMouseClicks(false, true);
        addAndMakeVisible(control_);
    }

    // Takes the control, for one that was made part of the card after this.
    void adopt() { addAndMakeVisible(control_); }

    // Room at the right end for something else.
    void keep(int room)
    {
        if (room != room_) {
            room_ = room;
            resized();
        }
    }

    void paint(juce::Graphics& g) override
    {
        g.setFont(parts::font());
        g.setColour(parts::to_juce(look::muted));
        g.drawText(name_, name_area_, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedRight(room_);
        const int name = juce::roundToInt(parts::width_of(name_, parts::font())) + 6;
        const int most = std::max(0, area.getWidth() - (width_ > 0 ? width_ : 64));
        name_area_ = area.removeFromLeft(std::min(name, most));
        const auto control = width_ > 0 ? area.removeFromRight(width_) : area;
        control_.setBounds(control.withSizeKeepingCentre(control.getWidth(), 26));
    }

private:
    juce::String name_;
    juce::Rectangle<int> name_area_;
    juce::Component& control_;
    int width_;
    int room_ = 0;
};

// One setting of an effect of Evenflow's own (FX-8), in a cell: a slider with its value over
// it, a switch or a list, made from the effect's table.
class SettingCell final : public juce::Component, public juce::SettableTooltipClient {
public:
    using Setting = ChainModel::EffectSettingView;

    // `shown_name` is what it says; its own name is the setting's.
    SettingCell(const Setting& setting, const juce::String& shown_name)
    {
        setInterceptsMouseClicks(false, true);
        const juce::String name(setting.name);
        switch (setting.type) {
        case Setting::Type::flag:
            toggle_ = std::make_unique<juce::ToggleButton>();
            toggle_->onClick = [this] { tell(toggle_->getToggleState() ? 1.0 : 0.0, {}); };
            row_ = std::make_unique<NamedRow>(shown_name, *toggle_, 34);
            break;
        case Setting::Type::list:
            list_ = std::make_unique<ChoiceBox>();
            for (std::size_t n = 0; n < setting.choices.size(); ++n) {
                list_->addItem(juce::String(setting.choices[n]), static_cast<int>(n) + 1);
            }
            list_->on_choice = [this] { tell(list_->getSelectedId() - 1, {}); };
            row_ = std::make_unique<NamedRow>(shown_name, *list_);
            break;
        case Setting::Type::number:
        case Setting::Type::decibels:
            number_ = std::make_unique<ControlCell>(shown_name, setting.control);
            number_->slider().setTooltip(name + "; double-click for the default");
            number_->on_change = [this] { tell(number_->slider().getValue(), number_->slider().gesture()); };
            addAndMakeVisible(*number_);
            break;
        }
        if (row_) {
            addAndMakeVisible(*row_);
        }
        control().setTitle(name);
        keep_focus_away(control());
        modulated_.now.setTitle(name + " now");
        addChildComponent(modulated_.now);
        // Over the control while a Source is picked to map (MOD-10).
        modulated_.map.setTitle("Map " + name);
        modulated_.map.setTooltip("Modulates this setting with the Source picked");
        modulated_.map.onClick = [this] {
            if (on_map) {
                on_map();
            }
        };
        addChildComponent(modulated_.map);
    }

    std::function<void(double, Gesture)> on_set;
    std::function<void()> on_map;

    void show(const Setting& setting, bool mapping)
    {
        const bool mappable = mapping && setting.modulatable;
        const NowText text = [&](double value) { return text_of(setting, value); };
        bool moved = false;
        if (number_) {
            number_->follow(setting.value);
            moved = modulated_.show(number_->slider(), setting.modulation, text, mappable);
            number_->setEnabled(number_->slider().isEnabled());
        } else {
            if (toggle_) {
                toggle_->setToggleState(setting.value >= 0.5, juce::dontSendNotification);
            } else {
                list_->follow(static_cast<int>(setting.value) + 1);
            }
            moved = modulated_.show(control(), setting.modulation, text, mappable);
        }
        if (moved) {
            resized();
        }
    }

    void resized() override
    {
        const auto area = getLocalBounds();
        const bool moves = modulated_.now.isVisible();
        if (number_) {
            number_->keep(moves ? now_width : 0);
            number_->setBounds(area);
            modulated_.now.setBounds(area.withTrimmedTop(18).removeFromRight(now_width));
            modulated_.map.setBounds(area.withTrimmedTop(16));
        } else {
            row_->keep(moves ? now_width : 0);
            row_->setBounds(area);
            modulated_.now.setBounds(area.withTrimmedLeft(area.getWidth() - now_width));
            modulated_.map.setBounds(area.withTrimmedLeft(area.getWidth() / 2).reduced(0, 4));
        }
    }

private:
    static constexpr int now_width = 54;

    [[nodiscard]] juce::Component& control() const
    {
        return number_   ? static_cast<juce::Component&>(number_->slider())
               : toggle_ ? static_cast<juce::Component&>(*toggle_)
                         : static_cast<juce::Component&>(*list_);
    }

    void tell(double value, Gesture gesture)
    {
        if (on_set) {
            on_set(value, gesture);
        }
    }

    // What the setting's value is now, in words.
    [[nodiscard]] juce::String text_of(const Setting& setting, double value) const
    {
        if (number_) {
            return number_->slider().getTextFromValue(value);
        }
        if (toggle_) {
            return value >= 0.5 ? "On" : "Off";
        }
        const auto choice = static_cast<std::size_t>(std::max(value, 0.0));
        return choice < setting.choices.size() ? juce::String(setting.choices[choice])
                                               : juce::String();
    }

    std::unique_ptr<ControlCell> number_;
    std::unique_ptr<juce::ToggleButton> toggle_;
    std::unique_ptr<ChoiceBox> list_;
    std::unique_ptr<NamedRow> row_;
    ModulatedControl modulated_;
};

// The settings of an effect of Evenflow's own that are in one part of its card. It covers
// that part, and lets the mouse through beside them.
class SettingCells final : public Card {
public:
    using Setting = ChainModel::EffectSettingView;

    SettingCells(ChainView& owner, const ChainModel::Target& target, engine::DeviceId effect)
        : Card(owner, target), effect_(effect)
    {
        setInterceptsMouseClicks(false, true);
    }

    // For settings that are not those of an effect of Evenflow's own: what to do in place of
    // setting and mapping those. Each returns a message for the user, or an empty string.
    std::function<std::string(std::size_t setting, double value, Gesture gesture)> change;
    std::function<std::string(std::size_t setting)> on_map;

    // The next show() makes every cell anew.
    void forget() { which_.clear(); }

    // `which` of `settings` it shows, said without `prefix`.
    void show(const std::vector<Setting>& settings, const std::vector<std::size_t>& which,
              const juce::String& prefix = {})
    {
        if (which != which_ || which.size() != cells_.size()) {
            which_ = which;
            cells_.clear();
            for (const std::size_t setting : which) {
                const juce::String name(settings.at(setting).name);
                auto cell = std::make_unique<SettingCell>(
                    settings[setting], name.startsWith(prefix) ? name.substring(prefix.length()) : name);
                cell->on_set = [this, setting](double value, Gesture gesture) {
                    set(setting, value, gesture);
                };
                cell->on_map = [this, setting] {
                    done(on_map ? on_map(setting)
                                : modulation().click_effect_setting(effect_, setting));
                };
                addAndMakeVisible(*cell);
                cells_.push_back(std::move(cell));
            }
            put_cells(); // others may stand where these stood
        }
        for (std::size_t n = 0; n < cells_.size(); ++n) {
            cells_[n]->show(settings.at(which_[n]), modulation().mapping());
        }
    }

    // Where they go, from its own corner; it uses those from `first` on.
    void place_cells(const std::vector<FrameArea>& places, std::size_t first)
    {
        places_ = places;
        first_ = first;
        put_cells();
    }

    [[nodiscard]] std::size_t count() const { return cells_.size(); }
    void update(const ChainModel::View&) override {}
    void paint(juce::Graphics&) override {}

private:
    void put_cells()
    {
        for (std::size_t n = 0; n < cells_.size() && first_ + n < places_.size(); ++n) {
            cells_[n]->setBounds(rectangle(places_[first_ + n]));
        }
    }

    void set(std::size_t setting, double value, Gesture gesture)
    {
        const std::string message =
            change ? change(setting, value, gesture)
                   : model().set_effect_setting(target_, effect_, setting, value, gesture);
        if (message != said_) {
            said_ = message;
            done(message);
        }
    }

    engine::DeviceId effect_;
    std::vector<std::size_t> which_;
    std::vector<std::unique_ptr<SettingCell>> cells_;
    std::vector<FrameArea> places_;
    std::size_t first_ = 0;
    std::string said_;
};

// What a Device listens to besides the sound it plays (SIDE-1..5): a part that folds out at
// the right of its card, with the settings of an effect of Evenflow's own that are about it.
class SidechainPart final : public Card {
public:
    SidechainPart(ChainView& owner, const ChainModel::Target& target, engine::DeviceId device)
        : Card(owner, target), device_(device), key_(key_of(device) + " sidechain"),
          settings_(owner, target, device)
    {
        add_button(source_, "The track this device listens to", "Source");
        source_.onClick = [this] {
            const auto choose = [chain = &model(), target = target_,
                                 device = device_](std::optional<engine::TrackId> source) {
                return chain->set_sidechain_source(target, device, source);
            };
            show_names(source_, {}, std::nullopt, "None: only what it plays",
                       [choose](const std::optional<std::string>&) { return choose({}); },
                       {.tracks = model().sidechain_tracks(),
                        .current = current_,
                        .chosen = choose});
        };
        add_button(listen_, "Plays what this device listens to in place of its output");
        listen_.onClick = [this] {
            done(model().listen_to_sidechain(target_, device_, !listen_.getToggleState()));
        };
        tap_.setTitle("Tap point");
        tap_.setTooltip("Where the audio is taken from that track");
        tap_.offer(tap_names(), 1);
        tap_.on_choice = [this] {
            done(model().set_sidechain_tap(target_, device_, tap_of(tap_.getSelectedId())));
        };
        keep_focus_away(tap_);
        source_row_.adopt();
        gain_.slider().setTooltip("How loud this device hears that track; double-click for 0 dB");
        gain_.on_change = [this] {
            done(model().set_sidechain_gain(target_, device_, gain_.slider().getValue(),
                                            gain_.slider().gesture()));
        };
        keep_focus_away(gain_.slider());
        fold_.onClick = [this] { fold(key_, !folded_); };
        fold_.setMouseClickGrabsKeyboardFocus(false);
        fold_.setWantsKeyboardFocus(false);
        for (juce::Component* const part :
             std::initializer_list<juce::Component*>{&settings_, &source_row_, &tap_row_, &gain_, &fold_}) {
            addAndMakeVisible(part);
        }
    }

    static constexpr std::size_t own_rows = 4; // Source, Tap point, Gain, Listen

    std::vector<PaintedPart> painted_parts() const override
    {
        return {{.role = "text", .name = "Heading", .value = caption(), .bounds = caption_area()}};
    }

    [[nodiscard]] CardFold fold_content() const
    {
        return {.folded = folded_, .settings = own_rows + settings_.count()};
    }

    void update(const ChainModel::View& view) override
    {
        const auto found = std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        const bool effect = found != view.effects.end();
        const ChainModel::SidechainView& sidechain =
            effect ? found->sidechain : view.instrument_sidechain;
        // One that listens to nothing starts folded.
        if (!std::exchange(met_, true)) {
            start_folded(key_, !sidechain.source.has_value());
        }
        folded_ = is_folded(key_);
        fold_.show("Sidechain", folded_);
        set_caption(sidechain.late ? "Sidechain: 1 block late" : "Sidechain", sidechain.late);
        current_ = sidechain.source;
        source_.setButtonText(current_ ? utf8(sidechain.track) : juce::String("No source"));
        tap_.follow(tap_item(sidechain.tap));
        gain_.follow(sidechain.gain);
        listen_.setToggleState(sidechain.listening, juce::dontSendNotification);
        listen_.setEnabled(current_.has_value());
        tap_.setEnabled(current_.has_value());
        gain_.setEnabled(current_.has_value());
        gain_.slider().setEnabled(current_.has_value());
        if (effect && found->built_in) {
            settings_.show(found->settings, sidechain_settings(*found), "Sidechain ");
        }
    }

    static std::vector<std::size_t> sidechain_settings(const ChainModel::EffectView& effect)
    {
        std::vector<std::size_t> which;
        for (std::size_t n = 0; n < effect.settings.size(); ++n) {
            if (effect.settings[n].name.starts_with("Sidechain ")) {
                which.push_back(n);
            }
        }
        return which;
    }

    // `plan` is from the corner of the card it is on.
    void place_fold(const FoldPlan& plan)
    {
        setBounds(rectangle(plan.area));
        fold_.setBounds(getWidth() - 30, 3, 26, 26);
        std::vector<FrameArea> places = plan.settings;
        for (FrameArea& place : places) {
            place.x -= plan.area.x;
            place.y -= plan.area.y;
        }
        const bool open = !places.empty();
        for (juce::Component* const part :
             std::initializer_list<juce::Component*>{&settings_, &source_row_, &tap_row_, &gain_, &listen_}) {
            part->setVisible(open);
        }
        if (open) {
            source_row_.setBounds(rectangle(places[0]));
            tap_row_.setBounds(rectangle(places[1]));
            gain_.setBounds(rectangle(places[2]));
            listen_.setBounds(rectangle(places[3]).reduced(0, 4));
            settings_.setBounds(getLocalBounds());
            settings_.place_cells(places, own_rows);
        }
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        parts::paint_shape(g, getLocalBounds().toFloat(), {.fill = look::bar}, 4.0F);
        const auto font = parts::font(look::usual_text, parts::Weight::semi_bold);
        g.setFont(font);
        g.setColour(parts::to_juce(caption_warns() ? look::warning : look::ink));
        if (!folded_) {
            g.drawText(caption(), caption_area(), juce::Justification::centredLeft, true);
            return;
        }
        const juce::Graphics::ScopedSaveState state(g);
        g.addTransform(juce::AffineTransform::rotation(-juce::MathConstants<float>::halfPi)
                           .translated(0.0F, static_cast<float>(getHeight())));
        g.drawText(caption(), juce::Rectangle<int>(8, 0, getHeight() - 44, getWidth()),
                   juce::Justification::centredLeft, true);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return folded_ ? getLocalBounds().withTrimmedTop(32)
                       : getLocalBounds().removeFromTop(32).withTrimmedLeft(12).withTrimmedRight(34);
    }

private:
    engine::DeviceId device_;
    std::string key_;
    std::optional<engine::TrackId> current_;
    juce::TextButton source_{"No source"};
    juce::TextButton listen_{"Listen"};
    ChoiceBox tap_;
    NamedRow source_row_{"Source", source_};
    NamedRow tap_row_{"Tap point", tap_};
    ControlCell gain_{"Gain", ChainModel::sidechain_gain_control()};
    FoldButton fold_{"Sidechain"};
    SettingCells settings_;
    bool folded_ = false;
    bool met_ = false;
};

// What a MIDI Track plays live, and when it is heard (TRK-10, TRK-11).
class MidiInCard final : public Card {
public:
    MidiInCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(port_, "The MIDI input port this track plays from, or another MIDI Track whose "
                          "notes it takes; name ports in the audio settings",
                   "Port");
        port_.onClick = [this] {
            show_names(port_, ports_, current_.port, "All ports",
                       [chain = &model(), target = target_](const std::optional<std::string>& port) {
                           return chain->set_midi_input_port(target, port);
                       },
                       {.tracks = model().midi_input_tracks(target_),
                        .current = current_.track,
                        .chosen = [chain = &model(), target = target_](engine::TrackId from) {
                            return chain->set_midi_input_track(target, from);
                        }});
        };
        add_button(channel_, "The MIDI channel this track plays, 1 to 16, or all of them",
                   "Channel");
        channel_.onClick = [this] {
            show_names(channel_, channel_names(),
                       current_.channel ? std::optional(std::to_string(*current_.channel))
                                        : std::nullopt,
                       "All channels",
                       [chain = &model(), target = target_](const std::optional<std::string>& channel) {
                           return chain->set_midi_input_channel(
                               target, channel ? std::optional(juce::String(*channel).getIntValue())
                                               : std::nullopt);
                       });
        };
        add_button(monitor_, "When what comes in is heard. Auto: while the track is selected. "
                             "On: always. Off: never",
                   "Monitor");
        monitor_.onClick = [this] {
            std::vector<std::string> names;
            for (const auto& [monitor, name] : monitors) {
                names.emplace_back(name);
            }
            show_names(monitor_, names, name_of(current_.monitor), {},
                       [chain = &model(), target = target_](const std::optional<std::string>& chosen) {
                           for (const auto& [monitor, name] : monitors) {
                               if (chosen == name) {
                                   return chain->set_midi_monitor(target, monitor);
                               }
                           }
                           return std::string{};
                       });
        };
    }

    void paint(juce::Graphics& g) override { paint_caption(g); }

    void update(const ChainModel::View& view) override
    {
        const bool missing = !view.midi_input.port_found;
        current_ = view.midi_input.source;
        ports_ = view.midi_input_ports;
        set_caption("Notes in", missing);
        port_.setButtonText(current_.track   ? utf8(view.midi_input.track)
                            : !current_.port ? juce::String("All ports")
                            : missing        ? juce::String(*current_.port) + " (missing)"
                                             : juce::String(*current_.port));
        channel_.setEnabled(!current_.track);
        channel_.setButtonText(current_.channel ? "Ch " + juce::String(int{*current_.channel})
                                                : juce::String("All ch"));
        monitor_.setButtonText(name_of(current_.monitor));
    }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedTop(heading_height);
        port_.setBounds(area.removeFromTop(26));
        area.removeFromTop(4);
        auto row = area.removeFromTop(26);
        monitor_.setBounds(row.removeFromRight(46));
        row.removeFromRight(4);
        channel_.setBounds(row);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return getLocalBounds().withHeight(heading_height);
    }

private:
    static constexpr std::array<std::pair<engine::MidiMonitor, const char*>, 3> monitors{
        {{engine::MidiMonitor::automatic, "Auto"},
         {engine::MidiMonitor::on, "On"},
         {engine::MidiMonitor::off, "Off"}}};
    static const char* name_of(engine::MidiMonitor wanted)
    {
        for (const auto& [monitor, name] : monitors) {
            if (monitor == wanted) {
                return name;
            }
        }
        return "";
    }

    juce::TextButton port_{"All ports"};
    juce::TextButton channel_{"All ch"};
    juce::TextButton monitor_{"Auto"};
    std::vector<std::string> ports_;
    engine::MidiInputSource current_;
};

// Where a MIDI Track with no Instrument sends its notes (TRK-12).
class MidiOutCard final : public Card {
public:
    MidiOutCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(port_, "The MIDI output port this track's notes are sent to, or another MIDI Track "
                          "whose Instrument they play", "Port");
        port_.onClick = [this] {
            show_names(port_, ports_, port_name(), "None: send nowhere",
                       [chain = &model(), target = target_](const std::optional<std::string>& port) {
                           return chain->set_midi_port(target, port);
                       },
                       {.tracks = model().midi_output_tracks(target_),
                        .current = current_ ? current_->track : std::nullopt,
                        .chosen = [chain = &model(), target = target_](engine::TrackId to) {
                            return chain->set_midi_output_track(target, to);
                        }});
        };
        add_button(channel_, "The MIDI channel, 1 to 16", "Channel");
        channel_.onClick = [this] {
            show_names(channel_, channel_names(), std::to_string(channel()), {},
                       [chain = &model(), target = target_](const std::optional<std::string>& channel) {
                           return channel ? chain->set_midi_channel(
                                                target, juce::String(*channel).getIntValue())
                                          : std::string{};
                       });
        };
    }

    static constexpr int wanted_height = 100;

    void paint(juce::Graphics& g) override
    {
        paint_caption(g);
        if (!in_use_) {
            g.setFont(parts::font(look::smallest_text));
            g.setColour(parts::to_juce(look::muted));
            g.drawText("The Instrument plays", getLocalBounds().withTrimmedTop(80).withHeight(18),
                       juce::Justification::centredLeft, true);
        }
    }

    void update(const ChainModel::View& view) override
    {
        const auto& output = view.midi_output;
        ports_ = view.midi_output_ports;
        current_ = output.target;
        const bool missing = output.target && !output.port_found;
        if (in_use_ != output.in_use) {
            in_use_ = output.in_use;
            repaint();
        }
        set_caption("Notes out", missing);
        port_.setButtonText(!current_         ? juce::String("No port")
                            : current_->track ? utf8(output.track)
                            : missing         ? juce::String(current_->port) + " (missing)"
                                              : juce::String(current_->port));
        channel_.setButtonText("Ch " + juce::String(channel()));
        port_.setEnabled(output.in_use);
        channel_.setEnabled(output.in_use && output.target.has_value());
    }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedTop(heading_height);
        port_.setBounds(area.removeFromTop(26));
        area.removeFromTop(4);
        channel_.setBounds(area.removeFromTop(26));
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return getLocalBounds().withHeight(heading_height);
    }

private:
    [[nodiscard]] std::optional<std::string> port_name() const
    {
        return current_ && !current_->track ? std::optional(current_->port) : std::nullopt;
    }
    [[nodiscard]] int channel() const
    {
        return current_ ? current_->channel : engine::MidiOutputTarget::min_channel;
    }

    juce::TextButton port_{"No port"};
    juce::TextButton channel_{"Ch 1"};
    std::vector<std::string> ports_;
    std::optional<engine::MidiOutputTarget> current_;
    bool in_use_ = true;
};

// What notes a MIDI Track takes, and where it sends them (UI-83): the first card of its chain.
class NotesCard final : public Card {
public:
    NotesCard(ChainView& owner, const ChainModel::Target& target)
        : Card(owner, target), in_(owner, target), out_(owner, target)
    {
        in_.setTitle("MIDI in");
        out_.setTitle("MIDI out");
        addChildComponent(in_);
        addChildComponent(out_);
    }

    CardContent content() const override { return {.least = 128}; }
    bool is_device_card() const override { return true; }
    void place_on(const CardPlan&) override
    {
        auto area = getLocalBounds().reduced(8, 6);
        if (in_.isVisible()) {
            in_.setBounds(area.removeFromTop(heading_height + 56));
            area.removeFromTop(8);
        }
        out_.setBounds(area.removeFromTop(MidiOutCard::wanted_height));
    }
    void update(const ChainModel::View& view) override
    {
        in_.setVisible(view.midi_input.shown);
        out_.setVisible(view.midi_output.shown);
        in_.update(view);
        out_.update(view);
    }
    void paint(juce::Graphics& g) override
    {
        parts::paint_shape(g, getLocalBounds().toFloat(), {.fill = look::panel}, 4.0F);
    }

private:
    MidiInCard in_;
    MidiOutCard out_;
};


// The compressor's graph (CMP-7): its gain curve and threshold, the current
// input, a meter of the current reduction, and the last seconds of reduction.
class CompressorGraphCard final : public Card {
public:
    CompressorGraphCard(ChainView& owner, const ChainModel::Target& target,
                        engine::DeviceId device)
        : Card(owner, target), device_(device)
    {
    }

    void update(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        if (found == view.effects.end()) {
            return;
        }
        const auto setting = [&](std::size_t index) {
            return index < found->settings.size() ? found->settings[index].value : 0.0;
        };
        threshold_ = setting(engine::CompressorSetting::threshold);
        ratio_ = setting(engine::CompressorSetting::ratio);
        limit_ = setting(engine::CompressorSetting::limit) >= 0.5;
        knee_ = setting(engine::CompressorSetting::knee);
        if (found->compressor) {
            readings_ = *found->compressor;
        }
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        auto area = getLocalBounds();
        auto plot = area.removeFromLeft(getWidth() / 2);
        area.removeFromLeft(6);
        auto meter = area.removeFromLeft(16);
        area.removeFromLeft(6);
        auto history = area;
        g.setColour(parts::to_juce(look::well));
        g.fillRect(plot);
        g.fillRect(meter);
        g.fillRect(history);

        // The static curve over -60..0 dB in and out.
        const double effective_ratio =
            limit_ ? std::numeric_limits<double>::infinity() : ratio_;
        const auto x_of = [&plot](double db) {
            return static_cast<float>(plot.getX()
                                      + std::clamp((db + 60.0) / 60.0, 0.0, 1.0)
                                            * plot.getWidth());
        };
        const auto y_of = [&plot](double db) {
            return static_cast<float>(plot.getY()
                                      + (1.0 - std::clamp((db + 60.0) / 60.0, 0.0, 1.0))
                                            * plot.getHeight());
        };
        g.setColour(parts::to_juce(look::line));
        for (const double db : {-40.0, -20.0}) {
            g.drawVerticalLine(static_cast<int>(x_of(db)), static_cast<float>(plot.getY()),
                               static_cast<float>(plot.getBottom()));
            g.drawHorizontalLine(static_cast<int>(y_of(db)), static_cast<float>(plot.getX()),
                                 static_cast<float>(plot.getRight()));
        }
        juce::Path curve;
        for (int step = 0; step <= 60; ++step) {
            const double input = -60.0 + static_cast<double>(step);
            const double output =
                input + engine::compressor_gain_reduction_db(input, threshold_,
                                                             effective_ratio, knee_);
            const float x = x_of(input);
            const float y = y_of(output);
            if (step == 0) {
                curve.startNewSubPath(x, y);
            } else {
                curve.lineTo(x, y);
            }
        }
        g.setColour(parts::to_juce(look::muted));
        g.strokePath(curve, juce::PathStrokeType(1.5f));
        g.setColour(parts::to_juce(look::ink));
        g.drawVerticalLine(static_cast<int>(x_of(threshold_)), static_cast<float>(plot.getY()),
                           static_cast<float>(plot.getBottom()));

        // The current input level, on the curve.
        if (std::isfinite(readings_.input_db)) {
            const double input = std::clamp(readings_.input_db, -60.0, 0.0);
            const double output =
                input + engine::compressor_gain_reduction_db(input, threshold_,
                                                             effective_ratio, knee_);
            g.setColour(parts::to_juce(look::warning));
            g.fillEllipse(x_of(input) - 3.0f, y_of(output) - 3.0f, 6.0f, 6.0f);
            g.drawVerticalLine(static_cast<int>(x_of(input)), static_cast<float>(plot.getY()),
                               static_cast<float>(plot.getBottom()));
        }

        // How much the sound is turned down now.
        const double shown_reduction = std::max(0.0, readings_.reduction_db);
        const double meter_part = std::clamp(shown_reduction / 24.0, 0.0, 1.0);
        if (meter_part > 0.0) {
            const int height =
                static_cast<int>(std::lround(meter_part * meter.getHeight()));
            g.setColour(parts::to_juce(look::warning));
            g.fillRect(meter.getX(), meter.getBottom() - height, meter.getWidth(), height);
        }
        g.setColour(parts::to_juce(look::line));
        g.drawRect(meter);

        // The last seconds of reduction, oldest on the left.
        if (!readings_.history.empty()) {
            juce::Path trace;
            const int count = static_cast<int>(readings_.history.size());
            for (int n = 0; n < count; ++n) {
                const double db = std::max(0.0, readings_.history[static_cast<std::size_t>(n)]);
                const float x = static_cast<float>(history.getX())
                                + static_cast<float>(history.getWidth())
                                      * static_cast<float>(n)
                                      / static_cast<float>(std::max(1, count - 1));
                const float y = static_cast<float>(history.getY())
                                + (1.0f - static_cast<float>(std::clamp(db / 24.0, 0.0, 1.0)))
                                      * static_cast<float>(history.getHeight());
                if (n == 0) {
                    trace.startNewSubPath(x, y);
                } else {
                    trace.lineTo(x, y);
                }
            }
            g.setColour(parts::to_juce(look::warning));
            g.strokePath(trace, juce::PathStrokeType(1.2f));
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        auto area = getLocalBounds();
        auto plot = area.removeFromLeft(getWidth() / 2);
        area.removeFromLeft(6);
        auto meter = area.removeFromLeft(16);
        area.removeFromLeft(6);
        auto history = area;
        const juce::String input =
            std::isfinite(readings_.input_db)
                ? juce::String(readings_.input_db, 1) + " dB"
                : juce::String("-inf dB");
        const double shown = readings_.reduction_db < 0.05 ? 0.0 : readings_.reduction_db;
        const juce::String reduction =
            shown <= 0.0 ? juce::String("0.0 dB") : juce::String(-shown, 1) + " dB";
        return {{.role = "text",
                 .name = "Input",
                 .value = input,
                 .bounds = plot},
                {.role = "meter",
                 .name = "Reduction",
                 .value = reduction,
                 .bounds = meter},
                {.role = "text",
                 .name = "History",
                 .value = juce::String(static_cast<int>(readings_.history.size())) + " readings",
                 .bounds = history}};
    }

private:
    engine::DeviceId device_;
    double threshold_ = -20.0;
    double ratio_ = 4.0;
    bool limit_ = false;
    double knee_ = 6.0;
    ChainModel::CompressorReadingsView readings_;
};

// The picture of the EQ, the filter, the delay or the reverb (FX-8).
class EffectPictureCard final : public Card {
public:
    EffectPictureCard(ChainView& owner, const ChainModel::Target& target, engine::DeviceId device)
        : Card(owner, target), device_(device)
    {
    }

    void update(const ChainModel::View&) override
    {
        const EffectPicture& now = model().picture_of(target_, device_);
        if (now.words != picture_.words || now.curve != picture_.curve
            || now.fainter_curve != picture_.fainter_curve || now.bars != picture_.bars
            || now.marks != picture_.marks) {
            picture_ = now;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        g.setColour(parts::to_juce(look::well));
        g.fillRect(area);
        g.setColour(parts::to_juce(look::line));
        for (const float part : {0.25F, 0.5F, 0.75F}) {
            g.drawHorizontalLine(juce::roundToInt(area.getHeight() * part), 0.0F, area.getWidth());
        }
        g.setColour(parts::to_juce(look::edge));
        for (const double mark : picture_.marks) {
            g.drawVerticalLine(juce::roundToInt(mark * (getWidth() - 1)), 0.0F,
                               area.getHeight());
        }
        for (const EffectPicture::Bar& bar : picture_.bars) {
            const auto height = static_cast<float>(bar.height) * area.getHeight();
            const auto x = static_cast<float>(bar.at) * (area.getWidth() - bar_width);
            g.setColour(parts::to_juce(bar.faint ? look::muted : look::ink));
            g.fillRect(x, area.getHeight() - height, bar_width, height);
        }
        stroke(g, picture_.fainter_curve, look::muted, 1.0F);
        stroke(g, picture_.curve, look::ink, 1.8F);
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        return {{.role = "text",
                 .name = "Shown",
                 .value = juce::String(picture_.words),
                 .bounds = getLocalBounds()}};
    }

private:
    static constexpr float bar_width = 4.0F;

    void stroke(juce::Graphics& g, const std::vector<double>& heights, look::Colour colour,
                float width) const
    {
        if (heights.size() < 2) {
            return;
        }
        juce::Path path;
        const float across = static_cast<float>(getWidth()) / static_cast<float>(heights.size() - 1);
        for (std::size_t n = 0; n < heights.size(); ++n) {
            const juce::Point<float> at{static_cast<float>(n) * across,
                                        1.0F
                                            + static_cast<float>(1.0 - heights[n])
                                                  * (static_cast<float>(getHeight()) - 2.0F)};
            if (n == 0) {
                path.startNewSubPath(at);
            } else {
                path.lineTo(at);
            }
        }
        g.setColour(parts::to_juce(colour));
        g.strokePath(path, juce::PathStrokeType(width));
    }

    engine::DeviceId device_;
    EffectPicture picture_;
};

// A plugin's further outputs, folded out at the right of its card (UI-83, PLG-62): which track
// takes each, and a track for those that none does (PLG-61).
class OutputsPart final : public Card {
public:
    OutputsPart(ChainView& owner, const ChainModel::Target& target, engine::DeviceId device)
        : Card(owner, target), device_(device), key_(key_of(device) + " outputs")
    {
        add_button(add_, "Adds an Audio Track for each output that no track takes");
        add_.onClick = [this] { done(model().add_output_tracks(target_, device_)); };
        fold_.onClick = [this] { fold(key_, true); };
        fold_.setMouseClickGrabsKeyboardFocus(false);
        fold_.setWantsKeyboardFocus(false);
        fold_.show("Outputs", false);
        addAndMakeVisible(fold_);
        start_folded(key_, true);
    }

    [[nodiscard]] bool is_open() const { return !is_folded(key_) && !outputs_.each.empty(); }
    void toggle() { fold(key_, !is_folded(key_)); }

    [[nodiscard]] CardFold fold_content() const
    {
        return {.folded = false, .settings = outputs_.each.size() + 2};
    }

    void show(const ChainModel::OutputsView& outputs)
    {
        add_.setEnabled(outputs.untaken > 0 && target_.track != engine::main_track);
        set_caption("Outputs", false);
        if (outputs.each != outputs_.each) {
            outputs_ = outputs;
            repaint();
        }
    }
    void update(const ChainModel::View&) override {}

    // `plan` is from the corner of the card it is on.
    void place_fold(const FoldPlan& plan)
    {
        setBounds(rectangle(plan.area));
        fold_.setBounds(getWidth() - 30, 3, 26, 26);
        places_.clear();
        for (const FrameArea& place : plan.settings) {
            places_.push_back(rectangle(place) - getPosition());
        }
        if (!places_.empty()) {
            add_.setBounds(places_.back().reduced(0, 4));
        }
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        parts::paint_shape(g, getLocalBounds().toFloat(), {.fill = look::bar}, 4.0F);
        paint_caption(g);
        for (const PaintedPart& part : painted_parts()) {
            auto row = part.bounds;
            const bool counts = part.name == "Outputs not heard";
            const bool warns = part.value == not_heard;
            if (!counts) {
                g.setFont(parts::font(look::usual_text));
                g.setColour(parts::to_juce(look::muted));
                g.drawText(part.name, row.removeFromLeft(row.getWidth() / 2),
                           juce::Justification::centredLeft, true);
            }
            if (warns) {
                parts::paint_warning(
                    g, row.removeFromRight(12).toFloat().withSizeKeepingCentre(10.0F, 10.0F),
                    look::warning);
            }
            g.setFont(parts::font(look::usual_text, warns ? parts::Weight::semi_bold
                                                          : parts::Weight::regular));
            g.setColour(parts::to_juce(counts ? look::muted : look::ink));
            g.drawText(part.value, row, juce::Justification::centredLeft, true);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> told;
        if (places_.size() < outputs_.each.size() + 2) {
            return told;
        }
        told.push_back({.role = "text",
                        .name = "Outputs not heard",
                        .value = outputs_.untaken == 0
                                     ? juce::String("Each has a track")
                                     : juce::String(outputs_.untaken) + " of "
                                           + juce::String(outputs_.count) + " not heard",
                        .bounds = places_.front()});
        for (std::size_t n = 0; n < outputs_.each.size(); ++n) {
            const ChainModel::OutputsView::Output& output = outputs_.each[n];
            told.push_back({.role = "text",
                            .name = utf8(output.name),
                            .value = output.track.empty() ? juce::String(not_heard)
                                                          : utf8(output.track),
                            .bounds = places_[n + 1]});
        }
        return told;
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return getLocalBounds().removeFromTop(32).withTrimmedLeft(12).withTrimmedRight(34);
    }

private:
    static constexpr const char* not_heard = "not heard";

    engine::DeviceId device_;
    std::string key_;
    ChainModel::OutputsView outputs_;
    std::vector<juce::Rectangle<int>> places_;
    juce::TextButton add_{"Add tracks for outputs"};
    FoldButton fold_{"Outputs"};
};

// The parametric EQ's picture (PEQ-7): each band's curve and their sum over the
// spectrum of what goes in or comes out. A band's handle is dragged: frequency
// across, gain up; the wheel over it, or a drag with Ctrl held, sets its Q. Listen
// plays just what the chosen band works on while it is held (PEQ-8).
class ParametricEqGraphCard final : public Card {
public:
    ParametricEqGraphCard(ChainView& owner, const ChainModel::Target& target,
                          engine::DeviceId device)
        : Card(owner, target), device_(device)
    {
        add_button(listen_, "Plays just what the chosen band works on, while held", "Listen");
        listen_.onStateChange = [this] { follow_listen(); };
        add_button(spectrum_, "Shows the spectrum of the sound before or after the EQ",
                   "Spectrum");
        spectrum_.onClick = [this] {
            done(model().show_spectrum_of(target_, device_,
                                          picture_.spectrum_of == engine::EffectSignal::output
                                              ? engine::EffectSignal::input
                                              : engine::EffectSignal::output));
        };
    }

    ~ParametricEqGraphCard() override
    {
        if (listening_) {
            (void)model().listen_to_band(target_, device_, std::nullopt);
        }
    }

    ParametricEqGraphCard(const ParametricEqGraphCard&) = delete;
    ParametricEqGraphCard& operator=(const ParametricEqGraphCard&) = delete;

    // The band chosen here, whose settings the card shows, and one chosen there.
    std::function<void(std::size_t)> on_choose_band;
    void choose_band(std::size_t band)
    {
        selected_ = band;
        repaint();
    }

    void update(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        if (found == view.effects.end() || !found->parametric_eq) {
            return;
        }
        settings_ = found->settings;
        picture_ = *found->parametric_eq;
        spectrum_.setButtonText(picture_.spectrum_of == engine::EffectSignal::output ? "After"
                                                                                    : "Before");
        listen_.setButtonText("Listen " + juce::String(selected_ + 1));
        repaint();
    }

    void resized() override
    {
        auto buttons = buttons_area();
        listen_.setBounds(buttons.removeFromLeft(76));
        buttons.removeFromLeft(gap);
        spectrum_.setBounds(buttons.removeFromLeft(76));
    }

    void paint(juce::Graphics& g) override
    {
        const auto plot = plot_area();
        g.setColour(parts::to_juce(look::well));
        g.fillRect(plot);

        // Grid: decades across, 6 dB steps up.
        g.setColour(parts::to_juce(look::line));
        for (const double hz : {100.0, 1000.0, 10000.0}) {
            g.drawVerticalLine(static_cast<int>(x_of(hz)), static_cast<float>(plot.getY()),
                               static_cast<float>(plot.getBottom()));
        }
        for (const double db : {-12.0, -6.0, 6.0, 12.0}) {
            g.drawHorizontalLine(static_cast<int>(y_of(db)), static_cast<float>(plot.getX()),
                                 static_cast<float>(plot.getRight()));
        }
        g.setColour(parts::to_juce(look::line));
        g.drawHorizontalLine(static_cast<int>(y_of(0.0)), static_cast<float>(plot.getX()),
                             static_cast<float>(plot.getRight()));

        // The spectrum, filled from the bottom.
        if (picture_.spectrum.size() == picture_.frequencies.size()
            && !picture_.frequencies.empty()) {
            juce::Path area;
            area.startNewSubPath(static_cast<float>(plot.getX()),
                                 static_cast<float>(plot.getBottom()));
            for (std::size_t n = 0; n < picture_.frequencies.size(); ++n) {
                area.lineTo(x_of(picture_.frequencies[n]), spectrum_y_of(picture_.spectrum[n]));
            }
            area.lineTo(static_cast<float>(plot.getRight()), static_cast<float>(plot.getBottom()));
            area.closeSubPath();
            g.setColour(parts::to_juce(look::muted).withAlpha(0.35f));
            g.fillPath(area);
        }

        // Each band that is on, then their sum.
        for (std::size_t band = 0; band < picture_.bands.size(); ++band) {
            if (!band_on(band)) {
                continue;
            }
            g.setColour(colour_of(band).withAlpha(band == selected_ ? 0.9f : 0.5f));
            g.strokePath(curve(picture_.bands[band]), juce::PathStrokeType(1.0f));
        }
        g.setColour(parts::to_juce(look::ink));
        g.strokePath(curve(picture_.sum), juce::PathStrokeType(1.6f));

        // The handles, numbered; a band that is off is hollow.
        g.setFont(parts::font(look::smallest_text));
        for (std::size_t band = 0; band < engine::ParametricEqSetting::band_count; ++band) {
            const auto box = handle_bounds(band).toFloat();
            const juce::Colour colour = colour_of(band);
            if (band_on(band)) {
                g.setColour(colour);
                g.fillEllipse(box);
                g.setColour(parts::to_juce(look::ink_on_light));
            } else {
                g.setColour(colour);
                g.drawEllipse(box.reduced(0.5f), 1.0f);
            }
            g.drawText(juce::String(band + 1), box, juce::Justification::centred, false);
            if (band == selected_) {
                g.setColour(parts::to_juce(look::ink));
                g.drawEllipse(box.expanded(2.0f), 1.0f);
            }
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        for (std::size_t band = 0; band < engine::ParametricEqSetting::band_count; ++band) {
            parts.push_back({.role = "marker",
                             .name = "Band " + juce::String(band + 1),
                             .value = band_text(band),
                             .bounds = handle_bounds(band),
                             .colour = colour_of(band),
                             .selected = band == selected_,
                             .on = listening_ && band == listened_});
        }
        parts.push_back({.role = "text",
                         .name = "Spectrum level",
                         .value = loudest_text(),
                         .bounds = plot_area()});
        return parts;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragged_ = nearest_band(event.getPosition(), 10);
        wheel_gesture_ = {};
        if (!dragged_) {
            return;
        }
        selected_ = *dragged_;
        tell_band();
        gesture_ = Gesture::start();
        pressed_q_ = setting(*dragged_, engine::ParametricEqSetting::q);
        const juce::Point<float> place{
            x_of(setting(*dragged_, engine::ParametricEqSetting::frequency)),
            y_of(setting(*dragged_, engine::ParametricEqSetting::gain))};
        drag_.start(event, place);
        pressed_y_ = place.y;
        listen_.setButtonText("Listen " + juce::String(selected_ + 1));
        repaint();
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!dragged_) {
            return;
        }
        using Setting = engine::ParametricEqSetting;
        const std::size_t band = *dragged_;
        const juce::Point<float> place = drag_.move(event);
        double frequency = hz_of(place.x);
        double gain = db_of(place.y);
        double q = setting(band, Setting::q);
        if (event.mods.isCommandDown()) {
            // Ctrl held: up narrows the band, down widens it; where it is stays.
            frequency = setting(band, Setting::frequency);
            gain = setting(band, Setting::gain);
            q = pressed_q_ * std::pow(2.0, static_cast<double>(pressed_y_ - place.y) / 24.0);
        }
        done(model().set_band(target_, device_, band, frequency, gain, q, gesture_));
    }

    void mouseUp(const juce::MouseEvent&) override { dragged_.reset(); }

    void mouseWheelMove(const juce::MouseEvent& event,
                        const juce::MouseWheelDetails& wheel) override
    {
        const auto band = nearest_band(event.getPosition(), 14);
        if (!band || event.mods.isShiftDown() || wheel.deltaY == 0.0f) {
            Component::mouseWheelMove(event, wheel);
            return;
        }
        using Setting = engine::ParametricEqSetting;
        if (*band != selected_ || !wheel_gesture_) {
            wheel_gesture_ = Gesture::start();
        }
        selected_ = *band;
        tell_band();
        const double q = setting(*band, Setting::q)
                         * std::pow(2.0, static_cast<double>(wheel.deltaY) * 2.5);
        done(model().set_band(target_, device_, *band, setting(*band, Setting::frequency),
                              setting(*band, Setting::gain), q, wheel_gesture_));
    }

    void mouseExit(const juce::MouseEvent&) override { wheel_gesture_ = {}; }

private:
    static constexpr double top_db = 18.0;
    static constexpr double spectrum_bottom_db = -90.0;
    static constexpr int buttons_width = 72;

    [[nodiscard]] juce::Rectangle<int> buttons_area() const
    {
        return getLocalBounds().removeFromBottom(26);
    }
    [[nodiscard]] juce::Rectangle<int> plot_area() const
    {
        return getLocalBounds().withTrimmedBottom(26 + gap);
    }

    [[nodiscard]] float x_of(double hz) const
    {
        const auto plot = plot_area();
        const double part = std::clamp(std::log(hz / 20.0) / std::log(1000.0), 0.0, 1.0);
        return static_cast<float>(plot.getX() + part * plot.getWidth());
    }
    [[nodiscard]] double hz_of(float x) const
    {
        const auto plot = plot_area();
        const double part =
            std::clamp(static_cast<double>(x - static_cast<float>(plot.getX()))
                           / std::max(1, plot.getWidth()),
                       0.0, 1.0);
        return 20.0 * std::pow(1000.0, part);
    }
    [[nodiscard]] float y_of(double db) const
    {
        const auto plot = plot_area();
        const double part = std::clamp((db + top_db) / (2.0 * top_db), 0.0, 1.0);
        return static_cast<float>(plot.getY() + (1.0 - part) * plot.getHeight());
    }
    [[nodiscard]] double db_of(float y) const
    {
        const auto plot = plot_area();
        const double part =
            1.0 - static_cast<double>(y - static_cast<float>(plot.getY()))
                      / std::max(1, plot.getHeight());
        return std::clamp(part, 0.0, 1.0) * 2.0 * top_db - top_db;
    }
    [[nodiscard]] float spectrum_y_of(double db) const
    {
        const auto plot = plot_area();
        const double part = std::clamp((db - spectrum_bottom_db) / -spectrum_bottom_db, 0.0, 1.0);
        return static_cast<float>(plot.getY() + (1.0 - part) * plot.getHeight());
    }

    [[nodiscard]] juce::Path curve(const std::vector<double>& levels) const
    {
        juce::Path path;
        for (std::size_t n = 0; n < levels.size() && n < picture_.frequencies.size(); ++n) {
            const float x = x_of(picture_.frequencies[n]);
            const float y = y_of(levels[n]);
            if (n == 0) {
                path.startNewSubPath(x, y);
            } else {
                path.lineTo(x, y);
            }
        }
        return path;
    }

    [[nodiscard]] double setting(std::size_t band, engine::ParametricEqSetting::Field field) const
    {
        const std::size_t index = engine::ParametricEqSetting::band(band, field);
        return index < settings_.size() ? settings_[index].value : 0.0;
    }
    [[nodiscard]] bool band_on(std::size_t band) const
    {
        return setting(band, engine::ParametricEqSetting::on) >= 0.5;
    }
    [[nodiscard]] bool has_gain(std::size_t band) const
    {
        const auto type =
            static_cast<std::size_t>(std::lround(setting(band, engine::ParametricEqSetting::type)));
        return type == engine::ParametricEqTypes::bell
               || type == engine::ParametricEqTypes::low_shelf
               || type == engine::ParametricEqTypes::high_shelf;
    }

    // A handle sits at the band's frequency and gain; one without gain on 0 dB.
    [[nodiscard]] juce::Rectangle<int> handle_bounds(std::size_t band) const
    {
        using Setting = engine::ParametricEqSetting;
        const float x = x_of(setting(band, Setting::frequency));
        const float y = y_of(has_gain(band) ? setting(band, Setting::gain) : 0.0);
        constexpr int size = 12;
        return {static_cast<int>(std::lround(x)) - size / 2,
                static_cast<int>(std::lround(y)) - size / 2, size, size};
    }

    [[nodiscard]] std::optional<std::size_t> nearest_band(juce::Point<int> at, int reach) const
    {
        std::optional<std::size_t> nearest;
        int best = reach * reach;
        // The last drawn is on top, so it is found first.
        for (std::size_t band = engine::ParametricEqSetting::band_count; band-- > 0;) {
            const juce::Point<int> centre = handle_bounds(band).getCentre();
            const int distance = centre.getDistanceSquaredFrom(at);
            if (distance <= best && (!nearest || distance < best)) {
                best = distance;
                nearest = band;
            }
        }
        return nearest;
    }

    [[nodiscard]] juce::String shown(std::size_t band, engine::ParametricEqSetting::Field field) const
    {
        const std::size_t index = engine::ParametricEqSetting::band(band, field);
        if (index >= settings_.size()) {
            return {};
        }
        return juce::String(
            ControlModel(settings_[index].control).display(settings_[index].value));
    }

    [[nodiscard]] juce::String band_text(std::size_t band) const
    {
        using Setting = engine::ParametricEqSetting;
        juce::String text = shown(band, Setting::frequency);
        if (has_gain(band)) {
            text << ", " << shown(band, Setting::gain);
        }
        text << ", Q " << shown(band, Setting::q);
        if (!band_on(band)) {
            text << " (off)";
        }
        return text;
    }

    // Where the spectrum is loudest, as a test reads it.
    [[nodiscard]] juce::String loudest_text() const
    {
        if (picture_.spectrum.empty()) {
            return "Silent";
        }
        const auto loudest = std::ranges::max_element(picture_.spectrum);
        if (*loudest <= spectrum_bottom_db) {
            return "Silent";
        }
        const auto at = static_cast<std::size_t>(loudest - picture_.spectrum.begin());
        const double hz = picture_.frequencies.at(at);
        return juce::String(std::lround(*loudest)) + " dB at "
               + (hz >= 1000.0 ? juce::String(hz / 1000.0, 1) + " kHz"
                               : juce::String(std::lround(hz)) + " Hz");
    }

    [[nodiscard]] static juce::Colour colour_of(std::size_t band)
    {
        static const std::array<juce::Colour, engine::ParametricEqSetting::band_count> colours{
            parts::to_juce(look::rgb(0xe06c75)), parts::to_juce(look::rgb(0xe5a050)), parts::to_juce(look::rgb(0xe5c07b)),
            parts::to_juce(look::rgb(0x98c379)), parts::to_juce(look::rgb(0x56b6c2)), parts::to_juce(look::rgb(0x61afef)),
            parts::to_juce(look::rgb(0xa98ae0)), parts::to_juce(look::rgb(0xd479c4))};
        return colours.at(band % colours.size());
    }

    void tell_band()
    {
        if (on_choose_band) {
            on_choose_band(selected_);
        }
    }

    // Held, Listen plays the chosen band; let go, all of the sound again.
    void follow_listen()
    {
        const bool down = listen_.isDown();
        if (down == listening_) {
            return;
        }
        listening_ = down;
        listened_ = selected_;
        done(model().listen_to_band(target_, device_,
                                    down ? std::optional<std::size_t>(selected_) : std::nullopt));
    }

    engine::DeviceId device_;
    std::vector<ChainModel::EffectSettingView> settings_;
    ChainModel::ParametricEqPictureView picture_;
    juce::TextButton listen_{"Listen"};
    juce::TextButton spectrum_{"After"};
    std::size_t selected_ = 0;
    std::optional<std::size_t> dragged_;
    Gesture gesture_;
    Gesture wheel_gesture_;
    double pressed_q_ = 0.71;
    float pressed_y_ = 0.0f;
    FineDrag drag_;
    bool listening_ = false;
    std::size_t listened_ = 0;
};

// The numbers that choose which band of the parametric EQ the settings are of. A line under
// a number says that its band is on.
class BandButtons final : public juce::Component {
public:
    BandButtons()
    {
        setInterceptsMouseClicks(false, true);
        for (std::size_t band = 0; band < bands_.size(); ++band) {
            juce::TextButton& button = bands_[band];
            button.setButtonText(juce::String(band + 1));
            button.setTitle("Band " + juce::String(band + 1));
            button.setTooltip("Shows the settings of this band");
            keep_focus_away(button);
            button.onClick = [this, band] {
                if (on_choose) {
                    on_choose(band);
                }
            };
            addAndMakeVisible(button);
        }
    }

    std::function<void(std::size_t)> on_choose;

    void show(std::size_t chosen, const std::array<bool, engine::ParametricEqSetting::band_count>& on)
    {
        for (std::size_t band = 0; band < bands_.size(); ++band) {
            bands_[band].setToggleState(band == chosen, juce::dontSendNotification);
        }
        if (on != on_) {
            on_ = on;
            repaint();
        }
    }

    void resized() override
    {
        const int each = getWidth() / 4;
        for (std::size_t band = 0; band < bands_.size(); ++band) {
            const int n = static_cast<int>(band);
            bands_[band].setBounds(juce::Rectangle<int>(n % 4 * each, n / 4 * (getHeight() / 2), each,
                                                        getHeight() / 2)
                                       .reduced(2, 4));
        }
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        for (std::size_t band = 0; band < bands_.size(); ++band) {
            if (on_[band]) {
                g.setColour(parts::to_juce(bands_[band].getToggleState() ? look::ink_on_light : look::live));
                g.fillRect(bands_[band].getBounds().reduced(8, 3).removeFromBottom(2));
            }
        }
    }

private:
    std::array<juce::TextButton, engine::ParametricEqSetting::band_count> bands_;
    std::array<bool, engine::ParametricEqSetting::band_count> on_{};
};

// The card of an Instrument or an effect, a plugin or one of Evenflow's own (UI-81..UI-83).
class DeviceBox final : public Card {
public:
    // Its place in the chain is not the Instrument's to choose.
    DeviceBox(ChainView& owner, const ChainModel::Target& target, engine::DeviceId device,
              const ChainModel::EffectView* effect, bool has_sidechain)
        : Card(owner, target), device_(device), instrument_(effect == nullptr),
          own_(effect != nullptr && effect->built_in),
          kind_(effect != nullptr ? effect->kind : engine::EffectKind::utility),
          settings_(owner, target, device),
          panel_(parameter_source()),
          further_(owner, target, device)
    {
        face_.setInterceptsMouseClicks(false, true);
        face_.on_fold = [this] { fold(key_of(device_), !folded_); };
        if (!own_) {
            settings_.change = [this](std::size_t setting, double value, Gesture gesture) {
                return setting < chosen_.size() ? panel_.set_value(chosen_[setting], value, gesture)
                                                : std::string{};
            };
            settings_.on_map = [this](std::size_t setting) {
                return setting < chosen_.size() ? panel_.map(chosen_[setting]) : std::string{};
            };
            addChildComponent(further_);
        }
        face_.on_switch = [this] { done(model().set_device_enabled(target_, device_, !enabled_)); };
        addAndMakeVisible(face_);
        addAndMakeVisible(settings_);

        add_button(replace_, "Picks another Instrument", "Choose");
        replace_.onClick = [this] { show_instruments(replace_); };
        for (const bool b : {false, true}) {
            juce::TextButton& state = b ? state_b_ : state_a_;
            add_button(state, juce::String("Goes to the device's state ") + (b ? "B" : "A"),
                       juce::String("State ") + (b ? "B" : "A"));
            state.onClick = [this, b] {
                if (in_b_ != b) {
                    done(model().switch_state(target_, device_));
                }
            };
        }
        state_a_.setConnectedEdges(juce::Button::ConnectedOnRight);
        state_b_.setConnectedEdges(juce::Button::ConnectedOnLeft);
        add_presets_button(presets_);
        add_button(menu_, "Copies, moves and removes the device", "Device menu");
        menu_.onClick = [this] { show_menu(); };

        add_button(editor_, "Opens the plugin's own window");
        editor_.onClick = [this] { show_editor(device_); };
        add_button(parameters_, {});
        parameters_.onClick = [this] {
            if (crashed_) {
                done(model().reload_plugin(target_, device_));
            } else {
                show_parameters(device_, name_);
            }
        };
        add_button(outputs_, "Shows which tracks take the plugin's further outputs");
        outputs_.onClick = [this] { further_.toggle(); };

        if (has_sidechain) {
            sidechain_ = std::make_unique<SidechainPart>(owner, target, device);
            addAndMakeVisible(*sidechain_);
        }
        if (own_ && kind_ == engine::EffectKind::parametric_eq) {
            auto graph = std::make_unique<ParametricEqGraphCard>(owner, target, device);
            graph->on_choose_band = [this](std::size_t band) { choose_band(band); };
            equaliser_ = graph.get();
            picture_ = std::move(graph);
            bands_ = std::make_unique<BandButtons>();
            bands_->on_choose = [this](std::size_t band) { choose_band(band); };
            addAndMakeVisible(*bands_);
        } else if (own_ && kind_ == engine::EffectKind::compressor) {
            picture_ = std::make_unique<CompressorGraphCard>(owner, target, device);
        } else if (own_ && has_effect_picture(kind_)) {
            picture_ = std::make_unique<EffectPictureCard>(owner, target, device);
        }
        if (picture_) {
            addAndMakeVisible(*picture_);
        }
    }

    // What its parts are called, after what the card is.
    void name_parts(const juce::String& title)
    {
        setTitle(title);
        face_.setTitle(title + " head");
        settings_.setTitle(title + " settings");
        if (sidechain_) {
            sidechain_->setTitle(title + " sidechain");
        }
        if (!own_) {
            further_.setTitle(title + " outputs");
        }
        if (picture_) {
            picture_->setTitle(kind_ == engine::EffectKind::compressor      ? "Compressor graph"
                               : kind_ == engine::EffectKind::parametric_eq ? "Parametric EQ graph"
                                                                            : "Picture");
        }
    }

    engine::DeviceId device() const override { return device_; }
    bool is_device_card() const override { return true; }
    juce::String short_name() const override { return juce::String(name_); }
    bool is_on() const override { return enabled_; }

    CardContent content() const override
    {
        CardContent content;
        content.folded = folded_;
        content.settings = settings_.count() + (bands_ ? band_rows : 0);
        content.buttons = own_ ? 0 : trouble_.isNotEmpty() ? 180 : 104;
        content.least = 34 + name_width() + head_width() + 40;
        if (picture_) {
            content.picture = bands_ ? 380 : kind_ == engine::EffectKind::compressor ? 290 : 280;
            content.picture_always = bands_ != nullptr;
        }
        if (sidechain_) {
            content.folds.push_back(sidechain_->fold_content());
        }
        if (further_.is_open()) {
            content.folds.push_back(further_.fold_content());
        }
        return content;
    }

    void place_on(const CardPlan& plan) override
    {
        plan_ = plan;
        face_.setBounds(getLocalBounds());
        const bool open = !folded_;
        settings_.setVisible(open);
        settings_.setBounds(getLocalBounds());
        settings_.place_cells(plan.settings, bands_ ? band_rows : 0);
        if (bands_) {
            bands_->setVisible(open);
            if (open) {
                bands_->setBounds(rectangle(plan.settings[0]).getUnion(rectangle(plan.settings[1])));
            }
        }
        if (picture_) {
            picture_->setVisible(open && plan.picture.width > 0);
            picture_->setBounds(rectangle(plan.picture));
        }
        if (sidechain_) {
            sidechain_->setVisible(open);
            if (open) {
                sidechain_->place_fold(plan.folds.front());
            }
        }
        const bool outputs = open && further_.is_open() && plan.folds.size() > (sidechain_ ? 1U : 0U);
        further_.setVisible(outputs);
        if (outputs) {
            further_.place_fold(plan.folds.back());
        }
        // The head, from its right end.
        auto head = getLocalBounds().removeFromTop(card_head_height).withTrimmedRight(36).reduced(0, 3);
        const auto put = [&](juce::Component& part, int width, bool shown, int before) {
            part.setVisible(open && shown);
            if (open && shown) {
                part.setBounds(head.removeFromRight(width));
                head.removeFromRight(before);
            }
        };
        put(menu_, menu_width, true, 4);
        put(presets_, presets_width, true, gap);
        put(state_b_, state_width, true, 0);
        put(state_a_, state_width, true, gap);
        put(replace_, replace_width, instrument_, gap);
        face_.keep_head(open ? head_width() : 0);

        auto column = rectangle(plan.buttons);
        trouble_area_ = trouble_.isNotEmpty() ? column.removeFromTop(66) : juce::Rectangle<int>();
        const auto stack = [&](juce::TextButton& button, bool shown) {
            button.setVisible(open && !own_ && shown);
            if (button.isVisible()) {
                button.setBounds(column.removeFromTop(26).withWidth(104));
                column.removeFromTop(4);
            }
        };
        stack(editor_, !crashed_);
        stack(parameters_, true);
        stack(outputs_, has_outputs_);
        repaint();
    }

    void update(const ChainModel::View& view) override
    {
        folded_ = is_folded(key_of(device_));
        const InstrumentStatus* status = nullptr;
        const ChainModel::OutputsView* outputs = nullptr;
        if (instrument_) {
            enabled_ = view.instrument_enabled;
            in_b_ = view.instrument_in_b;
            status = view.instrument ? &*view.instrument : nullptr;
            outputs = &view.instrument_outputs;
            position_ = 0;
            count_ = 1;
        } else {
            const auto found = std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
            if (found == view.effects.end()) {
                return;
            }
            enabled_ = found->enabled;
            in_b_ = found->in_b;
            status = &found->status;
            outputs = &found->outputs;
            position_ = static_cast<std::size_t>(found - view.effects.begin());
            count_ = view.effects.size();
            if (own_) {
                show_settings(*found);
            }
        }
        using State = InstrumentStatus::State;
        crashed_ = status != nullptr && status->state == State::crashed;
        // Which of its buttons are there: they are placed anew, as a plugin comes to run.
        const bool changed = std::exchange(has_outputs_, outputs->count > 0) != has_outputs_;
        const juce::String text = status != nullptr ? juce::String(status->text) : juce::String();
        // The status says after the name, in brackets, why it cannot play.
        name_ = text.upToFirstOccurrenceOf(" (", false, false).toStdString();
        trouble_ = status != nullptr && needs_attention(*status)
                       ? text.fromFirstOccurrenceOf(" (", false, false).upToLastOccurrenceOf(")", false, false)
                       : juce::String();
        state_ = status == nullptr                     ? look::CardState::on
                 : crashed_                            ? look::CardState::crashed
                 : status->state == State::loading     ? look::CardState::loading
                 : needs_attention(*status)            ? look::CardState::missing
                 : !enabled_                           ? look::CardState::off
                                                       : look::CardState::on;
        face_.show_name(juce::String(name_));
        face_.show_state(state_);
        face_.show_enabled(enabled_);
        face_.show_folded(folded_);
        if (folded_ && state_ == look::CardState::on) {
            const double now = juce::Time::getMillisecondCounterHiRes();
            level_.update(model().device_level(device_), (now - last_reading_) / 1000.0);
            last_reading_ = now;
            face_.show_level(level_.view());
        }
        set_caption(juce::String(name_), false);
        state_a_.setToggleState(!in_b_, juce::dontSendNotification);
        state_b_.setToggleState(in_b_, juce::dontSendNotification);
        if (status != nullptr) {
            show_parameters_or_reload(parameters_, *status);
            editor_.setEnabled(runs(*status));
            if (!own_) {
                further_.show(*outputs);
                show_chosen(runs(*status));
            }
        }
        if (sidechain_) {
            sidechain_->update(view);
        }
        if (picture_ && picture_->isVisible()) {
            picture_->update(view);
        }
        if (changed && plan_) {
            place_on(CardPlan(*plan_));
        }
    }

    void show_selected(const std::vector<engine::DeviceId>& devices) override
    {
        Card::show_selected(devices);
        face_.show_selected(is_selected());
    }

    void paint(juce::Graphics&) override {} // the face does

    void paintOverChildren(juce::Graphics& g) override
    {
        if (!folded_ && trouble_.isNotEmpty()) {
            g.setFont(parts::font());
            g.setColour(parts::to_juce(look::ink));
            g.drawFittedText(trouble_text(), trouble_area_, juce::Justification::topLeft, 3, 1.0F);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> told = Card::painted_parts();
        const juce::String words = look::card(state_).words;
        if (words.isNotEmpty()) {
            told.push_back({.role = "text", .name = "State", .value = words, .bounds = caption_area()});
        }
        if (folded_ && state_ == look::CardState::on) {
            const double peak = std::max(level_.view().left.peak_db, level_.view().right.peak_db);
            told.push_back({.role = "meter",
                            .name = "Level",
                            .value = std::isfinite(peak) ? juce::String(peak, 1) + " dB"
                                                         : juce::String("silent"),
                            .bounds = getLocalBounds().withTrimmedTop(62)});
        }
        if (!folded_ && trouble_.isNotEmpty()) {
            told.push_back({.role = "text", .name = "Why", .value = trouble_text(), .bounds = trouble_area_});
        }
        return told;
    }

    // Its head, or all of it while it is folded, is dragged to another place.
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!instrument_ && event.mods.isLeftButtonDown() && event.getDistanceFromDragStart() > 6
            && (folded_ || event.getMouseDownY() < card_head_height)) {
            dragged_ = true;
            drag_device(device_, event.getScreenPosition(), false);
        }
    }
    void mouseUp(const juce::MouseEvent& event) override
    {
        if (std::exchange(dragged_, false)) {
            drag_device(device_, event.getScreenPosition(), true);
        }
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return folded_ ? getLocalBounds().withTrimmedTop(62)
                       : juce::Rectangle<int>(32, 0, name_width(), card_head_height);
    }

private:
    static constexpr std::size_t band_rows = 2;
    static constexpr int menu_width = 28;
    static constexpr int state_width = 26;
    static constexpr int replace_width = 76;

    [[nodiscard]] int name_width() const
    {
        // Always with room for the state in words, so that the card keeps its width when that
        // comes and goes.
        return juce::roundToInt(parts::width_of(juce::String(name_), parts::font(15.0F, parts::Weight::semi_bold)))
               + 70;
    }
    [[nodiscard]] int head_width() const
    {
        return menu_width + 4 + presets_width + 2 * gap + 2 * state_width
               + (instrument_ ? replace_width + gap : 0);
    }
    [[nodiscard]] juce::String trouble_text() const
    {
        return trouble_.substring(0, 1).toUpperCase() + trouble_.substring(1);
    }

    // The parameters chosen for a plugin's panel (PLG-70), and those that are modulated
    // besides (PLG-71): none until some are chosen.
    void show_chosen(bool runs)
    {
        const ParameterSource source = parameter_source();
        const std::vector<std::uint32_t> picked =
            runs && source.panel ? source.panel(device_) : std::vector<std::uint32_t>{};
        if (picked != picked_) {
            picked_ = picked;
            panel_.open(device_, name_);
            panel_.set_show_all(false);
        }
        std::vector<std::uint32_t> ids;
        std::vector<ChainModel::EffectSettingView> settings;
        std::vector<std::size_t> which;
        if (!picked_.empty()) {
            for (const ParameterPanelModel::Row& row : panel_.view().rows) {
                ids.push_back(row.id);
                which.push_back(settings.size());
                ChainModel::EffectSettingView setting;
                setting.name = row.name;
                setting.control = row.control;
                setting.value = row.value;
                setting.modulation = row.modulation;
                settings.push_back(std::move(setting));
            }
        }
        if (ids != chosen_) {
            chosen_ = ids;
            settings_.forget();
        }
        settings_.show(settings, which);
    }

    void show_settings(const ChainModel::EffectView& effect)
    {
        std::vector<std::size_t> which;
        std::array<bool, engine::ParametricEqSetting::band_count> on{};
        const std::string band = std::to_string(band_ + 1) + " ";
        const auto value_of = [&](std::string_view name) {
            const auto found = std::ranges::find(effect.settings, name, &ChainModel::EffectSettingView::name);
            return found != effect.settings.end() ? found->value : 0.0;
        };
        const bool synced = kind_ == engine::EffectKind::delay && value_of("Sync") >= 0.5;
        for (std::size_t n = 0; n < effect.settings.size(); ++n) {
            const std::string& name = effect.settings[n].name;
            if (sidechain_ && name.starts_with("Sidechain ")) {
                continue; // in the part that folds out
            }
            if (kind_ == engine::EffectKind::parametric_eq) {
                if (name.ends_with(" On")) {
                    const auto number = static_cast<std::size_t>(name.front() - '1');
                    if (number < on.size()) {
                        on[number] = effect.settings[n].value >= 0.5;
                    }
                }
                if (name != "Output" && !name.starts_with(band)) {
                    continue;
                }
            }
            // The times of a delay stand where the notes are while it does not follow the
            // tempo.
            if (kind_ == engine::EffectKind::delay
                && (synced ? name == "Left Time" || name == "Right Time"
                           : name == "Left Note" || name == "Right Note")) {
                continue;
            }
            which.push_back(n);
        }
        settings_.show(effect.settings, which);
        if (bands_) {
            bands_->show(band_, on);
        }
    }

    void choose_band(std::size_t band)
    {
        if (band != band_) {
            band_ = band;
            equaliser_->choose_band(band);
            done({}); // shows its settings
        }
    }

    void show_menu()
    {
        juce::PopupMenu menu;
        const juce::Component::SafePointer<DeviceBox> self(this);
        const auto add = [&](const juce::String& text, bool enabled, auto action) {
            menu.addItem(text, enabled, false, [self, action] {
                if (self != nullptr) {
                    self->done(action(*self));
                }
            });
        };
        add("Copy to the other state", true, [](DeviceBox& box) {
            return box.model().copy_to_other_state(box.target_, box.device_);
        });
        if (!instrument_) {
            add("Move left", position_ > 0, [](DeviceBox& box) {
                return box.model().move_effect(box.target_, box.device_, box.position_ - 1);
            });
            add("Move right", position_ + 1 < count_, [](DeviceBox& box) {
                return box.model().move_effect(box.target_, box.device_, box.position_ + 1);
            });
            add("Duplicate", true, [](DeviceBox& box) {
                box.model().select_device(box.device_, false);
                return box.model().duplicate_selected(box.target_);
            });
        }
        add("Remove", true, [](DeviceBox& box) {
            return box.instrument_ ? box.model().remove_instrument(box.target_)
                                   : box.model().remove_effect(box.target_, box.device_);
        });
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(menu_));
    }

    engine::DeviceId device_;
    bool instrument_;
    bool own_;
    engine::EffectKind kind_;
    DeviceCard face_{"Device"};
    MeterModel level_; // of what it puts out, while it is folded
    double last_reading_ = 0.0;
    SettingCells settings_;
    std::unique_ptr<SidechainPart> sidechain_;
    ParameterPanelModel panel_; // a plugin's
    std::vector<std::uint32_t> picked_; // chosen for its panel
    std::vector<std::uint32_t> chosen_; // shown on the card
    OutputsPart further_;
    std::unique_ptr<Card> picture_;
    ParametricEqGraphCard* equaliser_ = nullptr; // the picture, when it is that
    std::unique_ptr<BandButtons> bands_;
    juce::TextButton replace_{"Replace..."};
    juce::TextButton state_a_{"A"};
    juce::TextButton state_b_{"B"};
    juce::TextButton presets_{"Presets"};
    juce::TextButton menu_{"..."};
    juce::TextButton editor_{"Editor"};
    juce::TextButton parameters_{"Parameters..."};
    juce::TextButton outputs_{"Outputs..."};
    std::string name_;
    juce::String trouble_; // why it does not play
    juce::Rectangle<int> trouble_area_;
    look::CardState state_ = look::CardState::on;
    std::size_t band_ = 0;
    std::size_t position_ = 0;
    std::size_t count_ = 1;
    bool enabled_ = true;
    bool in_b_ = false;
    bool crashed_ = false;
    bool has_outputs_ = false;
    std::optional<CardPlan> plan_; // where its parts were put last
    bool folded_ = false;
    bool dragged_ = false;
};

// A Device that sends CV: a card with a head, and rows for what it has. It has no states,
// and nothing switches it off.
class CvBox : public Card {
public:
    CvBox(ChainView& owner, const ChainModel::Target& target, engine::DeviceId device,
          const juce::String& name)
        : Card(owner, target), device_(device), face_(name), name_(name)
    {
        face_.setInterceptsMouseClicks(false, true);
        face_.show_switch(false);
        face_.on_fold = [this] { fold(key_of(device_), !folded_); };
        addAndMakeVisible(face_);
        add_button(menu_, "Removes the device", "Device menu");
        menu_.onClick = [this] { show_menu(); };
        set_caption(name, false);
    }

    engine::DeviceId device() const override { return device_; }
    bool is_device_card() const override { return true; }
    juce::String short_name() const override { return name_; }

    CardContent content() const override
    {
        return {.folded = folded_, .settings = rows_.size(),
                .least = 34 + name_width() + 80 + extra_head()};
    }

    void place_on(const CardPlan& plan) override
    {
        face_.setBounds(getLocalBounds());
        menu_.setVisible(!folded_);
        auto head = getLocalBounds().removeFromTop(card_head_height).withTrimmedRight(36).reduced(0, 3);
        menu_.setBounds(head.removeFromRight(28));
        head.removeFromRight(gap);
        face_.keep_head(folded_ ? 0 : 40 + extra_head());
        place_in_head(head, !folded_);
        for (std::size_t n = 0; n < rows_.size(); ++n) {
            rows_[n]->setVisible(!folded_);
            if (!folded_ && n < plan.settings.size()) {
                rows_[n]->setBounds(rectangle(plan.settings[n]));
            }
        }
    }

    void update(const ChainModel::View& view) override
    {
        folded_ = is_folded(key_of(device_));
        face_.show_folded(folded_);
        follow(view);
    }

    void show_selected(const std::vector<engine::DeviceId>& devices) override
    {
        Card::show_selected(devices);
        face_.show_selected(is_selected());
    }
    void paint(juce::Graphics&) override {} // the face does

protected:
    virtual void follow(const ChainModel::View& view) = 0;
    [[nodiscard]] virtual std::string remove() = 0;
    // What else stands in the head, and how wide it is.
    [[nodiscard]] virtual int extra_head() const { return 0; }
    virtual void place_in_head(juce::Rectangle<int> /*area*/, bool /*open*/) {}

    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return folded_ ? getLocalBounds().withTrimmedTop(62)
                       : juce::Rectangle<int>(12, 0, name_width(), card_head_height);
    }

    void add_row(juce::Component& row)
    {
        rows_.push_back(&row);
        addAndMakeVisible(row);
    }
    void add_named(const juce::String& name, juce::Component& control)
    {
        named_.push_back(std::make_unique<NamedRow>(name, control));
        add_row(*named_.back());
    }

    // A warning that an output cannot give what is asked of it (CV-4).
    void warn(bool clipping)
    {
        set_caption(name_, clipping);
        face_.show_warning(clipping ? "Clipping" : "");
    }

private:
    [[nodiscard]] int name_width() const
    {
        return juce::roundToInt(parts::width_of(name_, parts::font(15.0F, parts::Weight::semi_bold))) + 86;
    }
    void show_menu()
    {
        juce::PopupMenu menu;
        const juce::Component::SafePointer<CvBox> self(this);
        menu.addItem("Remove", [self] {
            if (self != nullptr) {
                self->done(self->remove());
            }
        });
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(menu_));
    }

    engine::DeviceId device_;
    DeviceCard face_;
    juce::String name_;
    juce::TextButton menu_{"..."};
    std::vector<std::unique_ptr<NamedRow>> named_;
    std::vector<juce::Component*> rows_;
    bool folded_ = false;
};

// A number on such a card, in the same cell as an effect's setting.
class NumberCell final : public juce::Component {
public:
    NumberCell(const juce::String& name, ControlSpec spec, const juce::String& tip = {})
        : name_(name), tip_(tip)
    {
        setInterceptsMouseClicks(false, true);
        make(std::move(spec));
    }

    std::function<void(double, Gesture)> on_set;
    std::function<void()> on_map;

    void show(double value, const ControlModulation& modulation = {}, bool mapping = false)
    {
        setting_.value = value;
        setting_.modulation = modulation;
        cell_->show(setting_, mapping);
    }
    // It can be in another unit now.
    void follow_spec(const ControlSpec& spec)
    {
        if (spec.unit != setting_.control.unit) {
            make(spec);
            resized();
        }
    }
    void resized() override { cell_->setBounds(getLocalBounds()); }

private:
    void make(ControlSpec spec)
    {
        setting_.name = name_.toStdString();
        setting_.control = std::move(spec);
        cell_ = std::make_unique<SettingCell>(setting_, name_);
        cell_->setTooltip(tip_);
        cell_->on_set = [this](double value, Gesture gesture) {
            if (on_set) {
                on_set(value, gesture);
            }
        };
        cell_->on_map = [this] {
            if (on_map) {
                on_map();
            }
        };
        addAndMakeVisible(*cell_);
    }

    juce::String name_;
    juce::String tip_;
    ChainModel::EffectSettingView setting_;
    std::unique_ptr<SettingCell> cell_;
};

// Where one voice of the pitch and gate device sends its pitch, gate and velocity (CV-10): a
// CV output each, or nowhere; and what modulation adds to the pitch (CV-17). Its rows are
// among those of the card, which it covers.
class VoiceRows final : public Card {
public:
    VoiceRows(ChainView& owner, const ChainModel::Target& target, std::size_t voice)
        : Card(owner, target), voice_(voice), rows_{NamedRow{row_name("pitch"), pitch_},
                                                    NamedRow{row_name("gate"), gate_},
                                                    NamedRow{row_name("velocity"), velocity_}}
    {
        setTitle("Voice " + juce::String(voice + 1));
        setInterceptsMouseClicks(false, true);
        set_up(pitch_, &engine::PitchGateVoiceOutputs::pitch,
               "the pitch (1 V per octave) is sent to");
        set_up(gate_, &engine::PitchGateVoiceOutputs::gate,
               "the gate is sent to: high while a note is held");
        set_up(velocity_, &engine::PitchGateVoiceOutputs::velocity,
               "the velocity is sent to; none sends no velocity");
        for (NamedRow& row : rows_) {
            row.adopt();
            addAndMakeVisible(row);
        }
        added_.setJustificationType(juce::Justification::centredRight);
        added_.setFont(parts::font(look::smallest_text));
        added_.setBorderSize({0, 0, 0, 0});
        added_.setColour(juce::Label::textColourId, parts::to_juce(look::ink));
        added_.setTitle("Added to the pitch");
        added_.setTooltip("What modulation adds to the pitch, in semitones");
        addChildComponent(added_);
        // Over the pitch's button while a Source is picked to map (MOD-10).
        add_button(map_, "Modulates this voice's pitch with the Source picked");
        map_.setColour(juce::TextButton::buttonColourId, parts::to_juce(look::source_colour(look::Source::note)));
        map_.setTitle("Map pitch");
        map_.onClick = [this] { done(modulation().click_voice_pitch(device_, voice_)); };
        map_.setVisible(false);
    }

    static constexpr std::size_t count = 3;

    void place_rows(const std::vector<FrameArea>& places, std::size_t first)
    {
        for (std::size_t n = 0; n < count && first + n < places.size(); ++n) {
            rows_[n].setBounds(rectangle(places[first + n]));
        }
        const auto pitch = rows_[0].getBounds();
        added_.setBounds(pitch.withTrimmedLeft(pitch.getWidth() - added_width));
        map_.setBounds(pitch.reduced(0, 4));
    }

    void update(const ChainModel::View& view) override
    {
        if (!view.pitch_gate || voice_ >= view.pitch_gate->voices.size()) {
            return;
        }
        device_ = view.pitch_gate->id;
        const ChainModel::PitchGateVoiceView& voice = view.pitch_gate->voices[voice_];
        pitch_.update(voice.pitch, view.cv_outputs);
        gate_.update(voice.gate, view.cv_outputs);
        velocity_.update(voice.velocity, view.cv_outputs);
        // MOD-6: the value moving; there is no control to mark.
        const ControlModulation& pitch = voice.pitch_modulation;
        added_.setVisible(pitch.any());
        rows_[0].keep(pitch.any() ? added_width : 0);
        if (pitch.any()) {
            added_.setText(pitch.now ? juce::String(*pitch.now >= 0.0 ? "+" : "")
                                           + juce::String(*pitch.now, 2) + " st"
                                     : juce::String("~"),
                           juce::dontSendNotification);
        }
        map_.setVisible(modulation().mapping());
        // VOX-5: said before it is mapped.
        const std::string voices =
            modulation().mapped_voices(engine::VoicePitchDestination{device_, voice_});
        map_.setButtonText("Map pitch" + juce::String(voices.empty() ? "" : ": " + voices));
    }
    void paint(juce::Graphics&) override {}

private:
    static constexpr int added_width = 54;

    [[nodiscard]] juce::String row_name(const char* what) const
    {
        return "V" + juce::String(voice_ + 1) + " " + what;
    }
    void set_up(CvOutputButton& button, ChainModel::PitchGateOutput which,
                const juce::String& what)
    {
        add_output_button(button, what,
                          [chain = &model(), target = target_, voice = voice_,
                           which](const std::optional<std::string>& output) {
                              return chain->set_pitch_gate_output(target, voice, which, output);
                          });
    }

    std::size_t voice_;
    CvOutputButton pitch_{"Pitch output", "None"};
    CvOutputButton gate_{"Gate output", "None"};
    CvOutputButton velocity_{"Velocity output", "None"};
    std::array<NamedRow, count> rows_;
    engine::DeviceId device_{};
    juce::Label added_;
    juce::TextButton map_{"Map pitch"};
};

// The pitch and gate device (CV-10..CV-17), which takes the Instrument's place.
class PitchGateBox final : public CvBox {
public:
    PitchGateBox(ChainView& owner, const ChainModel::Target& target,
                 const ChainModel::PitchGateView& device)
        : CvBox(owner, target, device.id, "Pitch and gate")
    {
        add_button(replace_, "Picks another Instrument", "Choose");
        replace_.onClick = [this] { show_instruments(replace_); };
        add_button(count_, "How many notes the device plays at once, each on outputs of its own; "
                           "one voice plays the last note held",
                   "Voices");
        count_.onClick = [this] {
            std::vector<std::string> counts;
            for (std::size_t count = 1; count <= engine::PitchGateDevice::max_voices; ++count) {
                counts.push_back(std::to_string(count));
            }
            show_names(count_, counts, std::to_string(voices_.size()), {},
                       [chain = &model(), target = target_](const std::optional<std::string>& count) {
                           return count ? chain->set_pitch_gate_voices(
                                              target, static_cast<std::size_t>(
                                                          juce::String(*count).getIntValue()))
                                        : std::string{};
                       });
        };
        add_button(allocation_, "Which free voice plays a new note. Rotate: the next in turn. "
                                "Reuse: the one that last played the same pitch. Lowest: the "
                                "lowest numbered",
                   "Voice allocation");
        allocation_.onClick = [this] {
            std::vector<std::string> names;
            for (const auto& [allocation, name] : allocations) {
                names.emplace_back(name);
            }
            show_names(allocation_, names, name_of(current_allocation_), {},
                       [chain = &model(), target = target_](const std::optional<std::string>& chosen) {
                           for (const auto& [allocation, name] : allocations) {
                               if (chosen == name) {
                                   return chain->set_voice_allocation(target, allocation);
                               }
                           }
                           return std::string{};
                       });
        };
        add_named("Voices", count_);
        add_named("Next voice", allocation_);
        for (const auto& [setting, name, tip] : settings) {
            auto cell = std::make_unique<NumberCell>(name, ChainModel::pitch_gate_control(setting), tip);
            cell->on_set = [this, which = setting](double value, Gesture gesture) {
                const std::string message =
                    model().set_pitch_gate_setting(target_, which, value, gesture);
                if (message != said_) {
                    said_ = message;
                    done(message);
                }
            };
            add_row(*cell);
            cells_.push_back(std::move(cell));
        }
        for (std::size_t voice = 0; voice < device.voices.size(); ++voice) {
            voices_.push_back(std::make_unique<VoiceRows>(owner, target, voice));
            addAndMakeVisible(*voices_.back());
        }
    }

    CardContent content() const override
    {
        CardContent content = CvBox::content();
        content.settings += voices_.size() * VoiceRows::count;
        return content;
    }

    void place_on(const CardPlan& plan) override
    {
        CvBox::place_on(plan);
        std::size_t first = 2 + cells_.size();
        for (auto& voice : voices_) {
            voice->setVisible(!plan.settings.empty());
            voice->setBounds(getLocalBounds());
            voice->place_rows(plan.settings, first);
            first += VoiceRows::count;
        }
    }

protected:
    void follow(const ChainModel::View& view) override
    {
        if (!view.pitch_gate) {
            return;
        }
        current_allocation_ = view.pitch_gate->allocation;
        count_.setButtonText(voices_.size() == 1 ? juce::String("1 voice")
                                                 : juce::String(voices_.size()) + " voices");
        allocation_.setButtonText(name_of(current_allocation_));
        // One voice plays every note.
        allocation_.setEnabled(voices_.size() > 1);
        for (std::size_t n = 0; n < cells_.size(); ++n) {
            cells_[n]->show(view.pitch_gate->value(settings[n].setting));
        }
        for (auto& voice : voices_) {
            voice->update(view);
        }
    }
    std::string remove() override { return model().remove_pitch_gate_device(target_); }
    int extra_head() const override { return 76 + gap; }
    void place_in_head(juce::Rectangle<int> area, bool open) override
    {
        replace_.setVisible(open);
        replace_.setBounds(area.removeFromRight(76));
    }

private:
    struct Entry {
        PitchGateSetting setting;
        const char* name;
        const char* tip;
    };
    static constexpr std::array<Entry, 7> settings{
        {{PitchGateSetting::reference_note, "Ref note", "The MIDI note that sends 0 V"},
         {PitchGateSetting::transpose, "Transpose",
          "Moves the pitch by semitones, up to 48 either way"},
         {PitchGateSetting::fine_tune, "Fine tune",
          "Moves the pitch by cents, up to 100 either way"},
         {PitchGateSetting::bend_range, "Bend range",
          "How far pitch bend moves the pitch, in semitones either way"},
         {PitchGateSetting::gate_volts, "Gate level",
          "The voltage of the gate while a note is held, 1 to 10 V"},
         {PitchGateSetting::velocity_max_volts, "Vel max",
          "The voltage velocity 127 sends; velocity 1 sends 0 V"},
         {PitchGateSetting::retrigger_ms, "Retrigger",
          "How long the gate drops when a note follows another; 0 turns it off"}}};
    static constexpr std::array<std::pair<engine::VoiceAllocation, const char*>, 3> allocations{
        {{engine::VoiceAllocation::rotate, "Rotate"},
         {engine::VoiceAllocation::reuse, "Reuse"},
         {engine::VoiceAllocation::lowest, "Lowest"}}};
    static const char* name_of(engine::VoiceAllocation wanted)
    {
        for (const auto& [allocation, name] : allocations) {
            if (allocation == wanted) {
                return name;
            }
        }
        return "";
    }

    juce::TextButton replace_{"Replace..."};
    juce::TextButton count_{"1 voice"};
    juce::TextButton allocation_{"Rotate"};
    engine::VoiceAllocation current_allocation_ = engine::VoiceAllocation::rotate;
    std::vector<std::unique_ptr<NumberCell>> cells_;
    std::vector<std::unique_ptr<VoiceRows>> voices_;
    std::string said_;
};

// A CV level device (CV-20): the CV output and the level in volts (UI-21).
class CvLevelBox final : public CvBox {
public:
    CvLevelBox(ChainView& owner, const ChainModel::Target& target,
               const ChainModel::CvDeviceView& device)
        : CvBox(owner, target, device.id, "CV level"),
          level_("Level", device.control, "The level in volts across the output's span; double-click for 0 V")
    {
        add_output_button(output_, "this device sends its level to",
                          [chain = &model(), target,
                           id = device.id](const std::optional<std::string>& output) {
                              return chain->set_cv_output(target, id, output);
                          });
        level_.on_set = [this](double value, Gesture gesture) {
            const std::string message = model().set_cv_level(target_, this->device(), value, gesture);
            if (message != said_) {
                said_ = message;
                done(message);
            }
        };
        level_.on_map = [this] { done(modulation().click_cv_level(this->device())); };
        add_named("Output", output_);
        add_row(level_);
    }

protected:
    void follow(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.cv_devices, device(), &ChainModel::CvDeviceView::id);
        if (found != view.cv_devices.end()) {
            warn(found->clipping);
            output_.update(found->output, view.cv_outputs);
            level_.show(found->level_volts, found->modulation, modulation().mapping());
        }
    }
    std::string remove() override { return model().remove_cv_level_device(target_, device()); }

private:
    CvOutputButton output_;
    NumberCell level_;
    std::string said_;
};

// A clock output device (CV-30..CV-32): the CV output, the rate, the pulse width as a share
// of the period or a fixed time, and the optional reset and run outputs.
class ClockBox final : public CvBox {
public:
    ClockBox(ChainView& owner, const ChainModel::Target& target, const ChainModel::ClockView& device)
        : CvBox(owner, target, device.id, "Clock"),
          width_("Pulse width", device.width_control, "The pulse width; double-click for the default"),
          reset_width_("Reset width", ChainModel::clock_reset_width_control(),
                       "The width of the reset pulse; double-click for the default")
    {
        set_up(output_, &engine::ClockDevice::output, "this device sends its clock pulses to");
        set_up(reset_, &engine::ClockDevice::reset_output,
               "a pulse is sent to when the transport starts, and when the song position is moved "
               "while playing");
        set_up(run_, &engine::ClockDevice::run_output, "that is high while the transport runs");
        for (const std::uint8_t rate : engine::ClockDevice::rates) {
            rate_.addItem(juce::String(rate) + " PPQ", rate);
        }
        rate_.setTitle("Rate");
        rate_.setTooltip("Pulses per quarter note");
        keep_focus_away(rate_);
        rate_.on_choice = [this] {
            done(model().set_clock_rate(target_, this->device(), rate_.getSelectedId()));
        };
        mode_.setTitle("Pulse width unit");
        mode_.addItem("%", 1);
        mode_.addItem("ms", 2);
        mode_.setTooltip("Pulse width as a share of the pulse period, or as a fixed time");
        keep_focus_away(mode_);
        mode_.on_choice = [this] {
            done(model().set_clock_width_mode(target_, this->device(),
                                              mode_.getSelectedId() == 2
                                                  ? engine::ClockWidthMode::milliseconds
                                                  : engine::ClockWidthMode::percent));
        };
        const auto tell = [this](std::string message) {
            if (message != said_) {
                said_ = message;
                done(std::move(message));
            }
        };
        width_.on_set = [this, tell](double value, Gesture gesture) {
            tell(model().set_clock_width(target_, this->device(), value, gesture));
        };
        reset_width_.on_set = [this, tell](double value, Gesture gesture) {
            tell(model().set_clock_reset_width(target_, this->device(), value, gesture));
        };
        add_named("Output", output_);
        add_named("Rate", rate_);
        add_row(width_);
        add_named("Width in", mode_);
        add_named("Reset", reset_);
        add_row(reset_width_);
        add_named("Run", run_);
    }

protected:
    void follow(const ChainModel::View& view) override
    {
        const auto found =
            std::ranges::find(view.clock_devices, device(), &ChainModel::ClockView::id);
        if (found == view.clock_devices.end()) {
            return;
        }
        warn(found->clipping || found->reset_or_run_clipping);
        output_.update(found->output, view.cv_outputs);
        reset_.update(found->reset, view.cv_outputs);
        run_.update(found->run, view.cv_outputs);
        rate_.follow(found->pulses_per_quarter);
        const bool percent = found->width_mode == engine::ClockWidthMode::percent;
        mode_.follow(percent ? 1 : 2);
        width_.follow_spec(found->width_control);
        width_.show(percent ? found->width_percent : found->width_ms);
        reset_width_.show(found->reset_width_ms);
    }
    std::string remove() override { return model().remove_clock_device(target_, device()); }

private:
    void set_up(CvOutputButton& button, ChainModel::ClockOutput which, const juce::String& what)
    {
        add_output_button(button, what,
                          [chain = &model(), target = target_, id = device(),
                           which](const std::optional<std::string>& output) {
                              return chain->set_clock_output(target, id, which, output);
                          });
    }

    CvOutputButton output_;
    CvOutputButton reset_{"Reset output", "None"};
    CvOutputButton run_{"Run output", "None"};
    ChoiceBox rate_;
    ChoiceBox mode_;
    NumberCell width_;
    NumberCell reset_width_;
    std::string said_;
};

} // namespace

// A Stack in the chain shown (STK-1, UI-32): switched, moved and removed as an effect
// is, opened to show its Layers, and unstacked (STK-2). An Instrument Stack is replaced
// where an Effect Stack is moved.
class StackCard final : public Card {
public:
    StackCard(ChainView& owner, const ChainModel::Target& target,
              const ChainModel::EffectView& stack, bool instrument)
        : Card(owner, target), device_(stack.id), layers_(stack.layers), instrument_(instrument)
    {
        add_button(power_,
                   instrument ? "Switches the Stack off: it then plays nothing"
                              : "Switches the Stack off: it then passes the audio through",
                   "Power");
        power_.onClick = [this] { done(model().set_device_enabled(target_, device_, !enabled_)); };
        add_presets_button(presets_);
        add_button(earlier_, "Moves the Stack earlier in the chain", "Move earlier");
        earlier_.onClick = [this] { done(model().move_effect(target_, device_, position_ - 1)); };
        add_button(later_, "Moves the Stack later in the chain", "Move later");
        later_.onClick = [this] { done(model().move_effect(target_, device_, position_ + 1)); };
        add_button(open_, "Shows the Stack's Layers, and the chain of the first");
        open_.onClick = [this] {
            if (!layers_.empty()) {
                model().show_layer(layers_.front());
                done({});
            }
        };
        add_button(remove_, "Takes the Stack, with its Layers, out of the chain");
        remove_.onClick = [this] {
            done(instrument_ ? model().remove_instrument_stack(target_)
                             : model().remove_effect(target_, device_));
        };
        add_button(unstack_, "Puts what a Stack with one Layer holds back into the chain");
        unstack_.onClick = [this] { done(model().unstack(target_, device_)); };
        add_button(duplicate_, "Puts a copy of the Stack after it, with the mappings inside it");
        duplicate_.onClick = [this] { done(model().duplicate_stack(target_, device_)); };
        duplicate_.setVisible(!instrument);
        add_button(pick_, "Picks another Instrument in place of this Stack", "Choose");
        pick_.onClick = [this] { show_instruments(pick_); };
        pick_.setVisible(instrument);
        earlier_.setVisible(!instrument);
        later_.setVisible(!instrument);
    }

    int width() const override { return stack_width + (instrument_ ? 0 : 80 + gap); }
    engine::DeviceId device() const override { return device_; }

    void update(const ChainModel::View& view) override
    {
        const auto among = std::ranges::find(view.effects, device_, &ChainModel::EffectView::id);
        const ChainModel::EffectView* const found =
            among != view.effects.end() ? &*among
            : view.instrument_stack     ? &*view.instrument_stack
                                        : nullptr;
        if (found == nullptr || found->id != device_) {
            return;
        }
        enabled_ = found->enabled;
        layers_ = found->layers;
        position_ = static_cast<std::size_t>(among - view.effects.begin());
        power_.setButtonText(enabled_ ? "On" : "Off");
        const std::size_t count = layers_.size();
        set_caption("Stack: " + juce::String(found->status.text) + " ("
                        + juce::String(static_cast<int>(count))
                        + (count == 1 ? " Layer)" : " Layers)") + (enabled_ ? "" : " (off)"),
                    false);
        open_.setEnabled(count > 0);
        unstack_.setEnabled(count == 1);
        earlier_.setEnabled(position_ > 0);
        later_.setEnabled(position_ + 1 < view.effects.size());
    }

    void resized() override
    {
        place_presets_button(presets_, 0);
        auto row = second_row();
        power_.setBounds(row.removeFromLeft(power_width));
        row.removeFromLeft(gap);
        pick_.setBounds(row.withWidth(100));
        earlier_.setBounds(row.removeFromLeft(move_width));
        later_.setBounds(row.removeFromLeft(move_width));
        remove_.setBounds(row.removeFromRight(80));
        row.removeFromRight(gap);
        unstack_.setBounds(row.removeFromRight(80));
        row.removeFromRight(gap);
        if (!instrument_) {
            duplicate_.setBounds(row.removeFromRight(80));
        }
        row.removeFromRight(gap);
        open_.setBounds(row.removeFromRight(70));
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override
    {
        return first_row().withTrimmedRight(presets_width + gap);
    }

private:
    juce::TextButton presets_{"Presets"};
    engine::DeviceId device_;
    std::vector<engine::LayerId> layers_;
    bool instrument_;
    juce::TextButton pick_{"Replace..."};
    juce::TextButton unstack_{"Unstack"};
    juce::TextButton duplicate_{"Duplicate"};
    juce::TextButton power_{"On"};
    juce::TextButton earlier_{"<"};
    juce::TextButton later_{">"};
    juce::TextButton open_{"Open"};
    juce::TextButton remove_{"Remove"};
    bool enabled_ = true;
    std::size_t position_ = 0;
};

// Where the chain shown is, when it is a Layer's (UI-32): the track, then each Stack
// and Layer on the way in, a way back out, and a Layer to add beside this one. And the
// Stack's Layer Selector (STK-22).
class PathCard final : public Card {
public:
    PathCard(ChainView& owner, const ChainModel::Target& target) : Card(owner, target)
    {
        add_button(out_, "Shows the chain that holds this Stack");
        out_.onClick = [this] {
            model().show_layer(outer_);
            done({});
        };
        add_button(add_layer_, "Adds an empty Layer to this Stack, beside the others");
        add_layer_.onClick = [this] { done(model().add_layer(target_, stack_)); };
        add_button(add_macro_, "Adds a Macro to this Stack; they are listed with the Modulators");
        add_macro_.onClick = [this] { done(modulation().add_macro(stack_)); };
        add_button(spread_, "Spread selector zones: gives each Layer an equal part of the range, in order");
        spread_.onClick = [this] { done(model().spread_selector_zones(target_, stack_)); };

        selector_.setTitle("Layer Selector");
        selector_.setSliderStyle(juce::Slider::LinearHorizontal);
        selector_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 40, row_height);
        selector_.setRange(0.0, engine::StackDevice::max_selector, 1.0);
        keep_focus_away(selector_);
        selector_.setTooltip("Plays the Layers whose selector zone this is in; double-click for 0");
        selector_.onValueChange = [this] {
            done(model().set_layer_selector(target_, stack_, selector_.getValue(),
                                            selector_.gesture()));
        };
        addAndMakeVisible(selector_);
        modulated_.now.setTitle("Layer Selector now");
        addChildComponent(modulated_.now);
        add_button(modulated_.map, "Modulates the Layer Selector with the Source picked",
                   "Map Layer Selector");
        modulated_.map.onClick = [this] { done(modulation().click_layer_selector(stack_)); };
        modulated_.map.setVisible(false);
    }

    int width() const override { return path_width; }

    void paint(juce::Graphics& g) override
    {
        Card::paint(g);
        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::muted));
        g.drawText("Selector", selector_label_, juce::Justification::centredRight, true);
    }

    void update(const ChainModel::View& view) override
    {
        if (view.path.size() < 2 || !view.stack) {
            return;
        }
        outer_ = view.path[view.path.size() - 2].layer;
        stack_ = view.stack->id;
        juce::String text = "In: ";
        for (std::size_t n = 0; n < view.path.size(); ++n) {
            text += (n == 0 ? "" : " > ") + utf8(view.path[n].name);
        }
        set_caption(text, false);
        selector_.follow(view.stack->selector);
        // MOD-6: the mark, and the value moving.
        if (modulated_.show(selector_, view.stack->selector_modulation,
                            [this](double value) { return selector_.getTextFromValue(value); },
                            modulation().mapping())) {
            resized(); // the label takes its room from the slider
        }
    }

    void resized() override
    {
        auto row = second_row();
        out_.setBounds(row.removeFromLeft(60));
        add_layer_.setBounds(row.removeFromRight(70));
        row.removeFromRight(gap);
        add_macro_.setBounds(row.removeFromRight(72));
        row.removeFromRight(gap);
        spread_.setBounds(row.removeFromRight(100));
        row.removeFromRight(gap);
        selector_label_ = row.removeFromLeft(62);
        row.removeFromLeft(gap);
        modulated_.map.setBounds(row);
        if (modulated_.now.isVisible()) {
            modulated_.now.setBounds(row.removeFromRight(40));
        }
        selector_.setBounds(row);
    }

private:
    juce::TextButton out_{"Out"};
    juce::TextButton add_layer_{"+ Layer"};
    juce::TextButton add_macro_{"+ Macro"};
    juce::TextButton spread_{"Spread zones"};
    ValueSlider selector_{ChainModel::selector_control()};
    ModulatedControl modulated_;
    juce::Rectangle<int> selector_label_;
    engine::LayerId outer_{};
    engine::DeviceId stack_{};
};

// One Layer of the Stack shown (STK-5, STK-10, STK-11): its name and colour, its
// strip and meter, and a button to show its chain.
class LayerCard final : public Card {
public:
    LayerCard(ChainView& owner, const ChainModel::Target& target, engine::LayerId layer)
        : Card(owner, target), layer_(layer), volume_(MixerModel::volume_control()),
          pan_(MixerModel::pan_control())
    {
        name_.setTitle("Layer name");
        name_.setTooltip("The Layer's name; Return keeps it");
        name_.onReturnKey = [this] {
            const std::string message =
                model().rename_layer(target_, layer_, name_.getText().toStdString());
            name_.unfocusAllComponents();
            done(message);
        };
        name_.onEscapeKey = [this] {
            name_.setText(utf8(shown_name_), juce::dontSendNotification);
            name_.unfocusAllComponents();
        };
        name_.onFocusLost = [this] {
            name_.setText(utf8(shown_name_), juce::dontSendNotification);
        };
        addAndMakeVisible(name_);
        add_button(show_, "Shows this Layer's chain", "Show");
        show_.onClick = [this] {
            model().show_layer(layer_);
            done({});
        };
        show_.setClickingTogglesState(false);
        add_button(more_, "Duplicates, moves, colours or removes this Layer", "Layer menu");
        more_.onClick = [this] { show_menu(); };
        add_button(mute_, "Silences this Layer", "Mute");
        mute_.onClick = [this] { done(model().set_layer_mute(target_, layer_, !mute_on_)); };
        add_button(solo_, "Hears this Layer, and the other soloed ones, alone in its Stack",
                   "Solo");
        solo_.onClick = [this] { done(model().set_layer_solo(target_, layer_, !solo_on_)); };

        volume_.setTitle("Layer volume");
        pan_.setTitle("Layer pan");
        for (ValueSlider* slider : {&volume_, &pan_}) {
            slider->setSliderStyle(juce::Slider::LinearHorizontal);
            slider->setTextBoxStyle(juce::Slider::TextBoxRight, false, 58, row_height);
            slider->setScrollWheelEnabled(false);
            keep_focus_away(*slider);
            addAndMakeVisible(*slider);
        }
        volume_.setTooltip("The Layer's volume (double-click for 0 dB)");
        pan_.setTooltip("Where the Layer sits between left and right (double-click to centre)");
        volume_.onValueChange = [this] {
            say(model().set_layer_volume(target_, layer_,
                                         MixerModel::volume_from_control(volume_.getValue()),
                                         volume_.gesture()));
        };
        pan_.onValueChange = [this] {
            say(model().set_layer_pan(target_, layer_,
                                      MixerModel::pan_from_control(pan_.getValue()),
                                      pan_.gesture()));
        };
        meter_.setTitle("Layer level");
        addAndMakeVisible(meter_);
        meter_.on_clear_clip = [this] {
            meter_model_.reset_clip();
            meter_.show(meter_model_.view());
        };

        // Over the controls while a Source is picked to map (MOD-10).
        for (ModulatedControl* control : {&volume_modulation_, &pan_modulation_}) {
            addChildComponent(control->now);
            add_button(control->map, "Modulates this with the Source picked");
            control->map.setVisible(false);
        }
        volume_modulation_.map.setTitle("Map Layer volume");
        pan_modulation_.map.setTitle("Map Layer pan");
        volume_modulation_.now.setTitle("Layer volume now");
        pan_modulation_.now.setTitle("Layer pan now");
        volume_modulation_.map.onClick = [this] {
            done(modulation().click_layer_setting(layer_, engine::LayerSetting::volume));
        };
        pan_modulation_.map.onClick = [this] {
            done(modulation().click_layer_setting(layer_, engine::LayerSetting::pan));
        };
        add_button(map_mute_, "Modulates this Layer's mute with the Source picked");
        map_mute_.onClick = [this] {
            done(modulation().click_layer_setting(layer_, engine::LayerSetting::mute));
        };
        map_mute_.setVisible(false);
        mute_now_.setTitle("Layer mute now");
        addChildComponent(mute_now_);
        last_reading_ = juce::Time::getMillisecondCounterHiRes();
    }

    int width() const override { return layer_width; }

    void update(const ChainModel::View& view) override
    {
        if (!view.stack) {
            return;
        }
        const auto& layers = view.stack->layers;
        const auto found = std::ranges::find(layers, layer_, &ChainModel::LayerView::id);
        if (found == layers.end()) {
            return;
        }
        position_ = static_cast<std::size_t>(found - layers.begin());
        count_ = layers.size();
        shown_name_ = found->name;
        if (!name_.hasKeyboardFocus(true)) {
            name_.setText(utf8(found->name), juce::dontSendNotification);
        }
        if (colour_ != found->colour) {
            colour_ = found->colour;
            repaint();
        }
        show_.setToggleState(found->shown, juce::dontSendNotification);
        show_.setButtonText(found->shown ? "Shown" : "Show");
        mute_on_ = found->mute;
        solo_on_ = found->solo;
        mute_.setToggleState(mute_on_, juce::dontSendNotification);
        solo_.setToggleState(solo_on_, juce::dontSendNotification);
        volume_.follow(MixerModel::control_from_volume(found->volume_db));
        pan_.follow(MixerModel::control_from_pan(found->pan));

        const bool mapping = modulation().mapping();
        bool moved = volume_modulation_.show(
            volume_, found->volume_modulation,
            [this](double db) { return volume_.getTextFromValue(MixerModel::control_from_volume(db)); },
            mapping);
        moved = pan_modulation_.show(
                    pan_, found->pan_modulation,
                    [this](double pan) { return pan_.getTextFromValue(MixerModel::control_from_pan(pan)); },
                    mapping)
                || moved;
        map_mute_.setVisible(mapping);
        moved = show_modulation(mute_, mute_now_, found->mute_modulation, [](double on) {
                    return juce::String(on >= 0.5 ? "muted" : "heard");
                }) || moved;
        if (moved) {
            resized();
        }

        const double now = juce::Time::getMillisecondCounterHiRes();
        meter_model_.update(model().layer_level(layer_), (now - last_reading_) / 1000.0);
        last_reading_ = now;
        meter_.show(meter_model_.view());
    }

    void paint(juce::Graphics& g) override
    {
        Card::paint(g);
        if (colour_) {
            g.setColour(juce::Colour(colour_->red, colour_->green, colour_->blue));
            g.fillRect(stripe());
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        if (!colour_) {
            return {};
        }
        return {{.role = "marker",
                 .name = "Colour",
                 .value = {},
                 .bounds = stripe(),
                 .colour = juce::Colour(colour_->red, colour_->green, colour_->blue)}};
    }

    void resized() override
    {
        auto top = first_row();
        solo_.setBounds(top.removeFromRight(row_height));
        mute_.setBounds(top.removeFromRight(row_height));
        map_mute_.setBounds(mute_.getBounds().getUnion(solo_.getBounds()));
        top.removeFromRight(gap);
        more_.setBounds(top.removeFromRight(row_height + 6));
        top.removeFromRight(gap);
        if (mute_now_.isVisible()) {
            mute_now_.setBounds(top.removeFromRight(50));
        }
        show_.setBounds(top.removeFromRight(56));
        top.removeFromRight(gap);
        name_.setBounds(top);

        auto bottom = second_row();
        meter_.setBounds(bottom.removeFromRight(70).reduced(0, 4));
        bottom.removeFromRight(gap);
        auto volume = bottom.removeFromLeft((bottom.getWidth() - gap) / 2);
        bottom.removeFromLeft(gap);
        place(volume_, volume_modulation_, volume);
        place(pan_, pan_modulation_, bottom);
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override { return {}; }

private:
    [[nodiscard]] juce::Rectangle<int> stripe() const
    {
        return getLocalBounds().removeFromLeft(4).reduced(0, 4);
    }

    static void place(ValueSlider& slider, ModulatedControl& modulated, juce::Rectangle<int> area)
    {
        modulated.map.setBounds(area);
        if (modulated.now.isVisible()) {
            modulated.now.setBounds(area.removeFromRight(50));
        }
        slider.setBounds(area);
    }

    void say(const std::string& message)
    {
        if (message != said_) {
            said_ = message;
            done(message);
        }
    }

    void show_menu()
    {
        juce::Component::SafePointer<LayerCard> self(this);
        const auto act = [self](auto&& edit) {
            return [self, edit = std::forward<decltype(edit)>(edit)] {
                if (self != nullptr) {
                    self->done(edit(*self));
                }
            };
        };
        juce::PopupMenu menu;
        menu.addItem("Duplicate", act([](LayerCard& card) {
                         return card.model().duplicate_layer(card.target_, card.layer_);
                     }));
        menu.addItem("Copy", act([](LayerCard& card) {
                         auto* const view = card.findParentComponentOfClass<ChainView>();
                         return view != nullptr && view->on_copy_layer
                                    ? view->on_copy_layer(card.layer_)
                                    : std::string();
                     }));
        menu.addItem("Move earlier", position_ > 0, false, act([](LayerCard& card) {
                         return card.model().move_layer(card.target_, card.layer_,
                                                        card.position_ - 1);
                     }));
        menu.addItem("Move later", position_ + 1 < count_, false, act([](LayerCard& card) {
                         return card.model().move_layer(card.target_, card.layer_,
                                                        card.position_ + 1);
                     }));
        juce::PopupMenu colours;
        colours.addItem("Default", true, !colour_.has_value(), act([](LayerCard& card) {
                            return card.model().set_layer_colour(card.target_, card.layer_,
                                                                 std::nullopt);
                        }));
        for (const NamedColour& named : colour_choices()) {
            juce::PopupMenu::Item item(juce::String(named.name));
            item.setColour(juce::Colour(named.colour.red, named.colour.green, named.colour.blue))
                .setTicked(colour_ == named.colour)
                .setAction(act([colour = named.colour](LayerCard& card) {
                    return card.model().set_layer_colour(card.target_, card.layer_, colour);
                }));
            colours.addItem(item);
        }
        menu.addSubMenu("Colour", colours);
        menu.addSeparator();
        menu.addItem("Remove", act([](LayerCard& card) {
                         return card.model().remove_layer(card.target_, card.layer_);
                     }));
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&more_));
    }

    engine::LayerId layer_;
    juce::TextEditor name_;
    juce::TextButton show_{"Show"};
    juce::TextButton more_{"..."};
    juce::TextButton mute_{"M"};
    juce::TextButton solo_{"S"};
    ValueSlider volume_;
    ValueSlider pan_;
    MeterBar meter_;
    MeterModel meter_model_;
    double last_reading_ = 0.0;
    ModulatedControl volume_modulation_;
    ModulatedControl pan_modulation_;
    juce::TextButton map_mute_{"Map mute"};
    juce::Label mute_now_;
    std::optional<engine::Colour> colour_;
    std::string shown_name_;
    std::string said_;
    std::size_t position_ = 0;
    std::size_t count_ = 0;
    bool mute_on_ = false;
    bool solo_on_ = false;
};

// The zones of notes that a Layer of an Instrument Stack plays (STK-20, STK-21, UI-33): one
// at a time, over a keyboard or a ruler of velocities. Its ends are dragged along the lower
// half and its fades along the upper, or typed under it.
class LayerZonesCard final : public Card {
public:
    LayerZonesCard(ChainView& owner, const ChainModel::Target& target, engine::LayerId layer)
        : Card(owner, target), layer_(layer)
    {
        add_button(kind_button_, "Shows the Layer's zone of keys, of velocities or of the "
                                 "Layer Selector", "Zone");
        kind_button_.onClick = [this] {
            show_kind(kind_ == ZoneKind::keys         ? ZoneKind::velocities
                      : kind_ == ZoneKind::velocities ? ZoneKind::selector
                                                      : ZoneKind::keys);
        };
        const std::array<const char*, 4> tooltips{
            "The lowest that the Layer plays (double-click for all)",
            "The highest that the Layer plays (double-click for all)",
            "How far above the lowest notes reach their own velocity, and sound its own level",
            "How far below the highest notes start to lose their velocity, and sound its level"};
        for (std::size_t n = 0; n < sliders_.size(); ++n) {
            ValueSlider& slider = sliders_[n];
            slider.setSliderStyle(juce::Slider::IncDecButtons);
            slider.setIncDecButtonsMode(juce::Slider::incDecButtonsDraggable_Vertical);
            slider.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 38, row_height);
            slider.setScrollWheelEnabled(false);
            slider.setTitle(names[n]);
            slider.setTooltip(tooltips[n]);
            keep_focus_away(slider);
            slider.onDragStart = [this] { pressed_zone_ = zone(); };
            slider.onValueChange = [this, n] {
                const Gesture gesture = sliders_[n].gesture();
                set(gesture == Gesture{} ? zone() : pressed_zone_, parts[n],
                    sliders_[n].getValue(), gesture);
            };
            addAndMakeVisible(slider);
        }
        show_kind(ZoneKind::keys);
    }

    int width() const override { return zones_width; }

    void update(const ChainModel::View& view) override
    {
        if (!view.stack) {
            return;
        }
        const auto& layers = view.stack->layers;
        const auto found = std::ranges::find(layers, layer_, &ChainModel::LayerView::id);
        if (found == layers.end()) {
            return;
        }
        // The Layers of an Effect Stack take no notes: they have the selector's zone alone.
        kind_button_.setEnabled(view.stack->has_note_zones);
        if (!view.stack->has_note_zones && kind_ != ZoneKind::selector) {
            show_kind(ZoneKind::selector);
        }
        const ControlModulation& moved = view.stack->selector_modulation;
        const double selector = moved.now.value_or(view.stack->selector);
        if (layer_view_.zones != found->zones || layer_view_.selector_zone != found->selector_zone
            || selector != selector_) {
            layer_view_ = *found;
            selector_ = selector;
            repaint();
        }
        follow();
    }

    void resized() override
    {
        auto top = first_row();
        kind_button_.setBounds(top.removeFromLeft(button_width));
        auto bottom = second_row();
        const int each = bottom.getWidth() / static_cast<int>(sliders_.size());
        for (ValueSlider& slider : sliders_) {
            slider.setBounds(bottom.removeFromLeft(each).withTrimmedLeft(label_width));
        }
    }

    void paint(juce::Graphics& g) override
    {
        Card::paint(g);
        paint_ruler(g);

        // The zone, as high as the part of the velocity that it passes on.
        const auto area = strip_area().toFloat();
        juce::Path shape;
        shape.startNewSubPath(x_of(ZonePart::low), area.getBottom());
        const float rise = x_of(ZonePart::fade_low);
        const float fall = x_of(ZonePart::fade_high);
        if (rise <= fall) {
            shape.lineTo(rise, area.getY());
            shape.lineTo(fall, area.getY());
        } else {
            // They cross, and what each leaves is taken together.
            constexpr int steps = 24;
            const float from = x_of(ZonePart::low);
            const float to = x_of(ZonePart::high);
            for (int step = 1; step < steps; ++step) {
                const float x = from + (to - from) * static_cast<float>(step) / steps;
                const float up = std::min(1.0f, (x - from) / std::max(1.0f, rise - from));
                const float down = std::min(1.0f, (to - x) / std::max(1.0f, to - fall));
                shape.lineTo(x, area.getBottom() - up * down * area.getHeight());
            }
        }
        shape.lineTo(x_of(ZonePart::high), area.getBottom());
        shape.closeSubPath();
        g.setColour(parts::to_juce(look::meter).withAlpha(0.45f));
        g.fillPath(shape);
        g.setColour(parts::to_juce(look::meter));
        g.strokePath(shape, juce::PathStrokeType(1.0f));
        for (const ZonePart part : parts) {
            g.setColour(dragged_ == part ? parts::to_juce(look::warning) : parts::to_juce(look::meter));
            g.fillRect(handle_bounds(part).withSizeKeepingCentre(3, strip_area().getHeight() / 2));
        }

        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::muted));
        for (std::size_t n = 0; n < sliders_.size(); ++n) {
            const auto beside = sliders_[n].getBounds();
            g.drawText(names[n], beside.withWidth(label_width - 4).withX(beside.getX() - label_width),
                       juce::Justification::centredRight, true);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> drawn;
        for (std::size_t n = 0; n < parts.size(); ++n) {
            drawn.push_back({.role = "marker",
                             .name = juce::String(names[n]) + " handle",
                             .value = sliders_[n].model().display(
                                 ChainModel::zone_value(zone(), parts[n])),
                             .bounds = handle_bounds(parts[n]),
                             .colour = parts::to_juce(look::meter),
                             .on = dragged_ == parts[n]});
        }
        return drawn;
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragged_ = handle_at(event.getPosition());
        if (dragged_) {
            gesture_ = Gesture::start();
            pressed_zone_ = zone();
            pressed_x_ = x_of(*dragged_);
            repaint();
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!dragged_) {
            return;
        }
        const float x = pressed_x_ + static_cast<float>(event.getDistanceFromDragStartX());
        const auto area = strip_area().toFloat();
        // The line between two values that is nearest: a value lies above the one it begins
        // at, and below the one it ends at.
        const double line = lowest() + std::round(static_cast<double>((x - area.getX()) / step()));
        double value = 0.0;
        switch (*dragged_) {
        case ZonePart::low:
            value = line;
            break;
        case ZonePart::high:
            value = line - 1.0;
            break;
        case ZonePart::fade_low:
            value = line - pressed_zone_.low;
            break;
        case ZonePart::fade_high:
            value = pressed_zone_.high + 1.0 - line;
            break;
        }
        set(pressed_zone_, *dragged_, value, gesture_);
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        dragged_.reset();
        repaint();
    }

protected:
    [[nodiscard]] juce::Rectangle<int> caption_area() const override { return {}; }

private:
    static constexpr std::array<ZonePart, 4> parts{ZonePart::low, ZonePart::high,
                                                   ZonePart::fade_low, ZonePart::fade_high};
    static constexpr std::array<const char*, 4> names{"Lowest", "Highest", "Fade in", "Fade out"};
    static constexpr int button_width = 72;
    static constexpr int label_width = 52;
    static constexpr int handle_width = 10;

    [[nodiscard]] const engine::NoteZone& zone() const
    {
        return ChainModel::zone_of(layer_view_, kind_);
    }

    void show_kind(ZoneKind kind)
    {
        kind_ = kind;
        kind_button_.setButtonText(kind == ZoneKind::keys         ? "Keys"
                                   : kind == ZoneKind::velocities ? "Velocity"
                                                                  : "Selector");
        for (std::size_t n = 0; n < sliders_.size(); ++n) {
            const ControlSpec control = ChainModel::zone_control(kind, parts[n]);
            sliders_[n].set_spec(control);
            sliders_[n].setRange(control.min, control.max, 1.0);
        }
        follow();
        repaint();
    }

    void follow()
    {
        for (std::size_t n = 0; n < sliders_.size(); ++n) {
            sliders_[n].follow(ChainModel::zone_value(zone(), parts[n]));
        }
    }

    // Moves a part of `from`, the zone when the drag began, so that fades cut on the way
    // come back.
    void set(const engine::NoteZone& from, ZonePart part, double value, Gesture gesture)
    {
        done(model().set_layer_zone(target_, layer_, kind_,
                                    ChainModel::with_zone_part(from, kind_, part, value),
                                    gesture));
    }

    [[nodiscard]] juce::Rectangle<int> strip_area() const
    {
        return first_row().withTrimmedLeft(button_width + gap + handle_width / 2)
            .withTrimmedRight(handle_width / 2);
    }
    [[nodiscard]] double lowest() const
    {
        return kind_ == ZoneKind::velocities ? engine::NoteZones::lowest_velocity : 0.0;
    }
    // How wide one value is.
    [[nodiscard]] float step() const
    {
        return static_cast<float>(strip_area().getWidth())
               / static_cast<float>(engine::MidiNote::max_pitch + 1 - lowest());
    }
    // Where `value` begins.
    [[nodiscard]] float x_of_value(double value) const
    {
        return static_cast<float>(strip_area().getX())
               + static_cast<float>(value - lowest()) * step();
    }
    [[nodiscard]] float x_of(ZonePart part) const
    {
        switch (part) {
        case ZonePart::low:
            return x_of_value(zone().low);
        case ZonePart::high:
            return x_of_value(zone().high + 1);
        case ZonePart::fade_low:
            return x_of_value(zone().low + zone().fade_low);
        case ZonePart::fade_high:
            return x_of_value(zone().high + 1 - zone().fade_high);
        }
        return 0.0f;
    }

    // The fades are taken by the upper half of the strip, the ends by the lower.
    [[nodiscard]] juce::Rectangle<int> handle_bounds(ZonePart part) const
    {
        auto half = strip_area();
        half = part == ZonePart::low || part == ZonePart::high
                   ? half.removeFromBottom(half.getHeight() / 2)
                   : half.removeFromTop(half.getHeight() / 2);
        return half.withWidth(handle_width)
            .withX(static_cast<int>(std::lround(x_of(part))) - handle_width / 2);
    }

    [[nodiscard]] std::optional<ZonePart> handle_at(juce::Point<int> at) const
    {
        const bool upper = at.y < strip_area().getCentreY();
        const ZonePart left = upper ? ZonePart::fade_low : ZonePart::low;
        const ZonePart right = upper ? ZonePart::fade_high : ZonePart::high;
        const float to_left = std::abs(static_cast<float>(at.x) - x_of(left));
        const float to_right = std::abs(static_cast<float>(at.x) - x_of(right));
        constexpr float reach = handle_width;
        if (!strip_area().expanded(handle_width / 2, 0).contains(at)
            || std::min(to_left, to_right) > reach) {
            return std::nullopt;
        }
        return to_left <= to_right ? left : right;
    }

    // A keyboard, or lines at every 16 velocities or values of the selector, and where that
    // is.
    void paint_ruler(juce::Graphics& g) const
    {
        const auto area = strip_area().toFloat();
        if (kind_ != ZoneKind::keys) {
            g.setColour(parts::to_juce(look::well));
            g.fillRect(area);
            g.setColour(parts::to_juce(look::line));
            for (int value = 16; value <= engine::MidiNote::max_pitch; value += 16) {
                g.fillRect(x_of_value(value), area.getY(), 1.0f, area.getHeight());
            }
            if (kind_ == ZoneKind::selector) {
                g.setColour(parts::to_juce(look::ink));
                g.fillRect(x_of_value(selector_), area.getY(), std::max(2.0f, step()),
                           area.getHeight());
            }
            return;
        }
        g.setColour(parts::to_juce(look::muted).withAlpha(0.8f));
        g.fillRect(area);
        for (int key = 0; key <= engine::MidiNote::max_pitch; ++key) {
            const int in_octave = key % 12;
            const float x = x_of_value(key);
            if (in_octave == 0) {
                g.setColour(parts::to_juce(look::muted));
                g.fillRect(x, area.getY(), 1.0f, area.getHeight());
            } else if (in_octave == 1 || in_octave == 3 || in_octave == 6 || in_octave == 8
                       || in_octave == 10) {
                g.setColour(parts::to_juce(look::well));
                g.fillRect(x, area.getY(), step(), area.getHeight() * 0.6f);
            }
        }
    }

    engine::LayerId layer_;
    ChainModel::LayerView layer_view_;
    double selector_ = 0.0;
    ZoneKind kind_ = ZoneKind::keys;
    juce::TextButton kind_button_{"Keys"};
    std::array<ValueSlider, 4> sliders_{ValueSlider{ControlSpec{}}, ValueSlider{ControlSpec{}},
                                        ValueSlider{ControlSpec{}}, ValueSlider{ControlSpec{}}};
    std::optional<ZonePart> dragged_;
    Gesture gesture_;
    engine::NoteZone pressed_zone_;
    float pressed_x_ = 0.0f;
};

// The cards side by side, as wide as they need, in a viewport.
class ChainView::Strip final : public juce::Component, public PaintsParts {
public:
    void rebuild(ChainView& owner, const ChainModel::View& view)
    {
        cards_.clear();
        removeAllChildren();
        if (view.shown) {
            if (!view.path.empty() && view.stack) {
                add<PathCard>("Path", owner, view.target);
                for (std::size_t n = 0; n < view.stack->layers.size(); ++n) {
                    add<LayerCard>(numbered("Layer", n), owner, view.target,
                                   view.stack->layers[n].id);
                    // The zones of the Layer shown only: its chain is to stay in sight.
                    if (view.stack->layers[n].shown) {
                        add<LayerZonesCard>(numbered("Layer", n) + " zones", owner, view.target,
                                            view.stack->layers[n].id);
                    }
                }
            }
            if (view.midi_input.shown || view.midi_output.shown) {
                add<NotesCard>("Notes", owner, view.target);
            }
            if (view.instrument_stack) {
                add<StackCard>("Instrument", owner, view.target, *view.instrument_stack, true);
            } else if (view.pitch_gate) {
                add<PitchGateBox>("Instrument", owner, view.target, *view.pitch_gate);
            } else if (view.instrument) {
                add_box("Instrument", std::make_unique<DeviceBox>(owner, view.target,
                                                                  view.instrument_device, nullptr,
                                                                  view.instrument_sidechain.shown));
            }
            for (std::size_t n = 0; n < view.effects.size(); ++n) {
                const auto title = numbered("Effect", n);
                if (view.effects[n].stack) {
                    add<StackCard>(title, owner, view.target, view.effects[n], false);
                    continue;
                }
                add_box(title, std::make_unique<DeviceBox>(owner, view.target, view.effects[n].id,
                                                           &view.effects[n],
                                                           view.effects[n].sidechain.shown));
            }
            for (std::size_t n = 0; n < view.cv_devices.size(); ++n) {
                add<CvLevelBox>(numbered("CV level", n), owner, view.target, view.cv_devices[n]);
            }
            for (std::size_t n = 0; n < view.clock_devices.size(); ++n) {
                const auto title = numbered("Clock", n);
                const ChainModel::ClockView& device = view.clock_devices[n];
                add<ClockBox>(title, owner, view.target, device);
            }
        }
        for (auto& card : cards_) {
            addAndMakeVisible(*card);
        }
        update(view);
        if (room_ > 0) {
            layout(room_, room_high_);
        }
        update(view);
    }

    void update(const ChainModel::View& view)
    {
        for (auto& card : cards_) {
            card->update(view);
            card->show_selected(view.selected);
        }
        if (room_ > 0 && contents() != contents_) {
            layout(room_, room_high_);
            // A picture that has just come into sight has nothing to show yet.
            for (auto& card : cards_) {
                card->update(view);
            }
        }
    }

    // Lays the cards out for a room of this size, and sizes the strip to hold them. At least
    // as large as the room there is, so that the wheel scrolls it from anywhere in the tab: a
    // viewport lets the mouse through where it has nothing.
    void layout(int room, int room_high)
    {
        room_ = room;
        room_high_ = room_high;
        contents_ = contents();
        const ChainPlan plan = chain_plan(contents_, room - 2 * edge, room_high - 2 * edge);
        int tallest = 0;
        for (std::size_t n = 0; n < cards_.size(); ++n) {
            Card& card = *cards_[n];
            auto area = rectangle(plan.cards[n]).translated(edge, edge);
            if (!card.is_device_card()) { // its own size
                area.setHeight(card.height());
            }
            tallest = std::max(tallest, area.getBottom());
            card.setBounds(area);
            card.place_on(plan.plans[n]);
        }
        empty_ = cards_.empty();
        setSize(std::max(room, plan.width + 2 * edge), std::max(room_high, tallest + edge));
        if (on_layout) {
            on_layout();
        }
    }
    std::function<void()> on_layout;

    // Where each card stands, and what it is called.
    struct Place {
        FrameArea area;
        juce::String title;
        juce::String name;
        bool on = true;
    };
    [[nodiscard]] std::vector<Place> places() const
    {
        std::vector<Place> all;
        for (const auto& card : cards_) {
            const auto area = card->getBounds();
            all.push_back({{area.getX(), area.getY(), area.getWidth(), area.getHeight()},
                           card->getTitle(), card->short_name(), card->is_on()});
        }
        return all;
    }

    // Where among the effects one dropped here goes, and the line that says so.
    [[nodiscard]] std::size_t drop_place(juce::Point<int> at, engine::DeviceId dragged)
    {
        std::size_t place = 0;
        drop_line_ = {};
        const Card* last = nullptr;
        for (const auto& card : cards_) {
            if (!card->getTitle().startsWith("Effect ") || card->device() == engine::DeviceId{}) {
                continue;
            }
            const auto area = card->getBounds();
            const bool before = at.y < area.getY() || (at.y < area.getBottom() && at.x < area.getCentreX());
            if (before) {
                drop_line_ = area.withX(area.getX() - card_gap / 2 - 1).withWidth(2);
                repaint();
                return place;
            }
            last = card.get();
            if (card->device() != dragged) {
                ++place;
            }
        }
        if (last != nullptr) {
            drop_line_ = last->getBounds().withX(last->getRight() + card_gap / 2 - 1).withWidth(2);
        }
        repaint();
        return place;
    }
    void end_drop()
    {
        drop_line_ = {};
        repaint();
    }
    void paintOverChildren(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::live));
        g.fillRect(drop_line_);
    }

    // Where a device's cards are: the one with this title, and those that say more
    // after it. Empty if there is none.
    [[nodiscard]] juce::Rectangle<int> bounds_of(const juce::String& title) const
    {
        juce::Rectangle<int> bounds;
        for (const auto& card : cards_) {
            if (title.isNotEmpty()
                && (card->getTitle() == title || card->getTitle().startsWith(title + " "))) {
                bounds = bounds.getUnion(card->getBounds());
            }
        }
        return bounds;
    }

    void paint(juce::Graphics& g) override
    {
        if (empty_) {
            g.setFont(parts::font(look::smallest_text));
            g.setColour(parts::to_juce(look::muted));
            g.drawText(hint_, getLocalBounds().withHeight(card_height).reduced(8, 0), juce::Justification::centredLeft,
                       true);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        if (!empty_ || hint_.isEmpty()) {
            return {};
        }
        return {{.role = "text", .name = "Hint", .value = hint_, .bounds = getLocalBounds()}};
    }

    void set_hint(const juce::String& hint)
    {
        if (hint != hint_) {
            hint_ = hint;
            repaint();
        }
    }

private:
    template <class Kind, class... Arguments>
    void add(const juce::String& title, Arguments&&... arguments)
    {
        add_card(title, std::make_unique<Kind>(std::forward<Arguments>(arguments)...));
    }

    void add_box(const juce::String& title, std::unique_ptr<DeviceBox> box)
    {
        box->name_parts(title);
        cards_.push_back(std::move(box));
    }

    [[nodiscard]] std::vector<CardContent> contents() const
    {
        std::vector<CardContent> all;
        for (const auto& card : cards_) {
            all.push_back(card->content());
        }
        return all;
    }

    void add_card(const juce::String& title, std::unique_ptr<Card> card)
    {
        card->setTitle(title);
        cards_.push_back(std::move(card));
    }

    static constexpr int edge = 1; // around the cards

    std::vector<std::unique_ptr<Card>> cards_;
    std::vector<CardContent> contents_; // that they are laid out for
    int room_ = 0;
    int room_high_ = 0;
    juce::Rectangle<int> drop_line_;
    juce::String hint_;
    bool empty_ = true;
};

// What stands in the row of the tabs while the chain is shown (UI-82): the track's name at
// its left end; and the strip of the whole chain, with the buttons that add to it.
class ChainView::Head final : public juce::Component, public PaintsParts {
public:
    Head()
    {
        setInterceptsMouseClicks(false, true);
        setTitle("Chain");
    }

    void show(const juce::String& name, const juce::String& kind)
    {
        if (name != name_ || kind != kind_) {
            name_ = name;
            kind_ = kind;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto font = parts::font(17.0F, parts::Weight::semi_bold);
        g.setFont(font);
        g.setColour(parts::to_juce(look::ink));
        g.drawText(name_, name_area(), juce::Justification::centredLeft, true);
        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::muted));
        g.drawText(kind_, kind_area(), juce::Justification::centredLeft, true);
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        if (name_.isEmpty()) {
            return {};
        }
        return {{.role = "text", .name = "Track", .value = name_, .bounds = name_area()},
                {.role = "text", .name = "Kind of track", .value = kind_, .bounds = kind_area()}};
    }

private:
    [[nodiscard]] juce::Rectangle<int> name_area() const
    {
        const int width = juce::roundToInt(parts::width_of(name_, parts::font(17.0F, parts::Weight::semi_bold))) + 8;
        return getLocalBounds().withWidth(std::min(width, getWidth() * 2 / 3));
    }
    [[nodiscard]] juce::Rectangle<int> kind_area() const
    {
        return getLocalBounds().withTrimmedLeft(name_area().getRight());
    }

    juce::String name_;
    juce::String kind_;
};

class ChainView::Tools final : public juce::Component, public PaintsParts {
public:
    Tools(juce::TextButton& stack_these, juce::TextButton& add)
        : stack_these_(stack_these), add_(add)
    {
        // The row beside them is dragged.
        setInterceptsMouseClicks(false, true);
        setTitle("Chain");
        marks_.on_paint = [this](juce::Graphics& g) { paint_marks(g); };
        marks_.on_press = [this](int x) {
            if (const auto mark = mark_at(strip_, x); mark && on_go) {
                on_go(places_[*mark].title);
            }
        };
        marks_.setTitle("Whole chain");
        addAndMakeVisible(marks_);
        addAndMakeVisible(stack_these_);
        addAndMakeVisible(add_);
    }

    std::function<void(const juce::String&)> on_go;

    void show(std::vector<Strip::Place> places, int from, int to)
    {
        places_ = std::move(places);
        from_ = from;
        to_ = to;
        lay_out_marks();
    }
    // What an edit said, in place of the strip.
    void say(const juce::String& message)
    {
        if (message != message_) {
            message_ = message;
            marks_.setVisible(message.isEmpty());
            repaint();
        }
    }

    void resized() override
    {
        auto area = getLocalBounds();
        add_.setBounds(area.removeFromRight(84));
        area.removeFromRight(gap);
        stack_these_.setBounds(area.removeFromRight(94));
        area.removeFromRight(gap);
        marks_.setBounds(area);
        lay_out_marks();
    }

    void paint(juce::Graphics& g) override
    {
        if (message_.isNotEmpty()) {
            g.setFont(parts::font());
            g.setColour(parts::to_juce(look::warning));
            g.drawFittedText(message_, marks_.getBounds(), juce::Justification::centredLeft, 2, 1.0F);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> told;
        if (message_.isNotEmpty()) {
            told.push_back({.role = "text", .name = "Message", .value = message_, .bounds = marks_.getBounds()});
            return told;
        }
        for (std::size_t n = 0; n < strip_.marks.size(); ++n) {
            told.push_back({.role = "block",
                            .name = places_[n].name,
                            .value = n < seen_.size() && seen_[n] ? "in sight" : "",
                            .bounds = rectangle(strip_.marks[n]).translated(marks_.getX(), marks_.getY())});
        }
        return told;
    }

private:
    class Marks final : public juce::Component {
    public:
        std::function<void(juce::Graphics&)> on_paint;
        std::function<void(int)> on_press;
        void paint(juce::Graphics& g) override { on_paint(g); }
        void mouseDown(const juce::MouseEvent& event) override { on_press(event.x); }
        bool hitTest(int x, int) override { return x < used; }
        int used = 0;
    };

    void lay_out_marks()
    {
        std::vector<FrameArea> cards;
        for (const Strip::Place& place : places_) {
            cards.push_back(place.area);
        }
        strip_ = chain_strip(cards, from_, to_, marks_.getWidth(), marks_.getHeight());
        seen_.clear();
        for (const FrameArea& mark : strip_.marks) {
            seen_.push_back(mark.x >= strip_.frame.x && mark.right() <= strip_.frame.right());
        }
        marks_.used = strip_.marks.empty() ? 0 : strip_.marks.back().right();
        repaint();
    }

    void paint_marks(juce::Graphics& g) const
    {
        g.setFont(parts::font(look::smallest_text));
        for (std::size_t n = 0; n < strip_.marks.size(); ++n) {
            const auto area = rectangle(strip_.marks[n]).toFloat().reduced(2.0F, 4.0F);
            parts::paint_shape(g, area, {.outline = look::line, .dashed = !places_[n].on});
            g.setColour(parts::to_juce(places_[n].on ? look::ink : look::muted));
            g.drawText(places_[n].name, area.reduced(3.0F, 0.0F), juce::Justification::centred, true);
        }
        if (strip_.frame.width > 0) {
            parts::paint_shape(g, rectangle(strip_.frame).toFloat(),
                               {.outline = look::ink, .line_width = 1.5F}, 2.0F);
        }
    }

    juce::TextButton& stack_these_;
    juce::TextButton& add_;
    Marks marks_;
    std::vector<Strip::Place> places_;
    std::vector<bool> seen_;
    ChainStrip strip_;
    int from_ = 0;
    int to_ = 0;
    juce::String message_;
};

// The row of cards, which says when it is scrolled.
class ChainView::Scroll final : public juce::Viewport {
public:
    std::function<void()> on_scroll;
    Scroll() { setTitle("Cards"); }
    void visibleAreaChanged(const juce::Rectangle<int>&) override
    {
        if (on_scroll) {
            on_scroll();
        }
    }
};

// ---- The view ----------------------------------------------------------------

ChainView::ChainView(ChainModel& model, ModulationModel& modulation, PluginEditorsModel& editors, PresetsModel& presets,
                     const PluginCatalog& catalog, juce::KeyListener& keys)
    : model_(model),
      modulation_(modulation),
      editors_(editors),
      presets_(presets),
      catalog_(catalog),
      keys_(keys),
      parameters_(modulation.parameter_source()),
      viewport_(std::make_unique<Scroll>()),
      strip_(std::make_unique<Strip>()),
      head_(std::make_unique<Head>()),
      tools_(std::make_unique<Tools>(stack_these_, add_))
{
    setWantsKeyboardFocus(true);
    viewport_->setViewedComponent(strip_.get(), false);
    viewport_->setScrollBarsShown(false, true);
    viewport_->setScrollBarThickness(8);
    keep_focus_away(*viewport_);
    addAndMakeVisible(*viewport_);

    viewport_->on_scroll = [this] { show_whole_chain(); };
    strip_->on_layout = [this] { show_whole_chain(); };
    tools_->on_go = [this](const juce::String& title) { show_card(title); };
    // The chain shown lags the selection by up to a refresh: a track clicked just
    // before must still get what is added. These buttons outlive a rebuild.
    add_.setTooltip("Adds a device: an Instrument or an effect, a Stack, a CV level or a clock");
    add_.onClick = [this] {
        refresh();
        show_devices(add_);
    };
    stack_these_.setTooltip("Turns the devices selected into a Stack with one Layer: click a "
                            "device, then Shift-click another, to select them");
    stack_these_.onClick = [this] {
        refresh();
        if (view_.shown) {
            done(model_.stack_selected(view_.target));
        }
    };
    for (auto* button : {&add_, &stack_these_}) {
        keep_focus_away(*button);
    }
    refresh();
    startTimerHz(refreshes_per_second);
}

void ChainView::go_to(engine::DeviceId device)
{
    model_.go_to(device);
    refresh();
    const auto show = [this, device](const auto& devices, const char* title) {
        const auto at = std::ranges::find_if(
            devices, [device](const auto& each) { return each.id == device; });
        if (at != devices.end()) {
            show_card(numbered(title, static_cast<std::size_t>(at - devices.begin())));
        }
    };
    show(view_.effects, "Effect");
    show(view_.cv_devices, "CV level");
    show(view_.clock_devices, "Clock");
    if (view_.instrument_device == device || (view_.pitch_gate && view_.pitch_gate->id == device)
        || (view_.instrument_stack && view_.instrument_stack->id == device)) {
        viewport_->setViewPosition(0, 0); // it stands first
    }
}

void ChainView::duplicate_selected()
{
    refresh();
    if (view_.shown) {
        done(model_.duplicate_selected(view_.target));
    }
}

ChainView::~ChainView()
{
    stopTimer();
    cancelPendingUpdate();
}

void ChainView::timerCallback()
{
    refresh();
    if (parameter_window_ != nullptr && parameter_window_->isVisible()) {
        parameter_window_->page().follow();
    }
}

void ChainView::handleAsyncUpdate()
{
    refresh();
}

void ChainView::done(std::string message)
{
    message_ = std::move(message);
    repaint();
    // The cards follow once the click that made the edit is over: an edit can
    // remove the card the click was on.
    triggerAsyncUpdate();
}

void ChainView::refresh()
{
    ChainModel::View view = model_.view();
    juce::String added;
    if (view.shown != view_.shown || view.target != view_.target) {
        message_.clear(); // what was said was about another chain
    } else {
        added = added_card(view_, view);
    }
    view_ = std::move(view);
    add_.setEnabled(view_.shown);
    stack_these_.setVisible(!view_.selected.empty());
    head_->show(juce::String(view_.shown ? view_.track_name : std::string()),
                !view_.shown             ? select_hint
                : view_.is_midi          ? "MIDI Track"
                : view_.is_group         ? "Group"
                : view_.is_return        ? "Return"
                : view_.takes_cv_devices ? "Audio Track"
                                         : "All the tracks together");
    tools_->say(juce::String(message_));
    strip_->set_hint(!view_.shown            ? select_hint
                     : view_.takes_instrument && !view_.takes_effects
                         ? "No Instrument yet. + Device adds one."
                     : view_.takes_cv_devices ? "No devices yet. Add an audio effect, a CV level "
                                                "device or a clock."
                                              : "No effects yet. Those added here process all "
                                                "the tracks together.");
    const std::string structure = structure_of(view_);
    if (structure != structure_) {
        structure_ = structure;
        strip_->rebuild(*this, view_);
        show_card(added);
    } else {
        strip_->update(view_);
    }
    repaint();
}

void ChainView::show_card(const juce::String& title)
{
    const auto card = strip_->bounds_of(title);
    if (card.isEmpty()) {
        return;
    }
    viewport_->setViewPosition(grid_layout::scroll_to_reveal(viewport_->getViewPositionX(),
                                                            viewport_->getMaximumVisibleWidth(),
                                                            card.getX(), card.getRight()),
                              0);
}

void ChainView::show_whole_chain()
{
    tools_->show(strip_->places(), viewport_->getViewPositionX(),
                 viewport_->getViewPositionX() + viewport_->getMaximumVisibleWidth());
}

juce::Component& ChainView::head()
{
    return *head_;
}

juce::Component& ChainView::tools()
{
    return *tools_;
}

void ChainView::drag_device(const ChainModel::Target& target, engine::DeviceId device,
                            juce::Point<int> at, bool dropped)
{
    const std::size_t place = strip_->drop_place(strip_->getLocalPoint(nullptr, at), device);
    if (dropped) {
        strip_->end_drop();
        done(model_.move_effect(target, device, place));
    }
}

void ChainView::resized()
{
    viewport_->setBounds(getLocalBounds().withTrimmedLeft(6).withTrimmedRight(6).withTrimmedTop(4));
    // Always with room for the scroll bar, so that the cards keep their height when it comes.
    strip_->layout(viewport_->getWidth(), viewport_->getHeight() - viewport_->getScrollBarThickness());
}

void ChainView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::bar));
}

// ---- Menus -------------------------------------------------------------------

void ChainView::show_plugins(juce::Component& under, const ChainModel::Target& target,
                             const std::vector<PluginChoice>& plugins,
                             const std::vector<PluginGroup>& groups, const std::string& current_id,
                             Chosen chosen, const std::function<void(juce::PopupMenu&)>& first)
{
    juce::Component::SafePointer<ChainView> self(this);
    const auto item = [&](juce::PopupMenu& menu, const PluginChoice& choice) {
        const bool current = !current_id.empty() && choice.id == current_id;
        // A plugin may be installed in both formats, under one name.
        const bool clap = choice.format == engine::PluginFormat::clap;
        menu.addItem(juce::String::fromUTF8(choice.name.c_str()) + (clap ? " (CLAP)" : " (VST3)"),
                     true, current, [self, target, choice, chosen] {
                         if (self != nullptr) {
                             self->done(chosen(target, choice));
                         }
                     });
    };

    juce::PopupMenu menu;
    if (first) {
        first(menu);
    }
    if (!catalog_.scanned()) {
        menu.addItem("Looking for plugins...", false, false, [] {});
    } else if (plugins.empty()) {
        menu.addItem("No plugins of this kind found", false, false, [] {});
    } else if (plugins.size() <= flat_menu_limit) {
        for (const PluginChoice& choice : plugins) {
            item(menu, choice);
        }
    } else {
        for (const PluginGroup& group : groups) {
            juce::PopupMenu vendor;
            for (const PluginChoice& choice : group.plugins) {
                item(vendor, choice);
            }
            menu.addSubMenu(juce::String(group.vendor), vendor);
        }
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

void ChainView::show_instruments(juce::Component& under)
{
    if (!view_.shown || !view_.takes_instrument) {
        return;
    }
    // An Instrument Stack (STK-1) and the pitch and gate device (CV-10) are Instruments
    // too, so they are offered first, ahead of the plugins.
    juce::Component::SafePointer<ChainView> self(this);
    const auto device = [self, under = &under, target = view_.target,
                         chosen = view_.pitch_gate.has_value(),
                         stacked = view_.instrument_stack.has_value()](juce::PopupMenu& menu) {
        add_preset_menu(menu, *self, self->presets_, target, true,
                        [self](const std::string& message) { self->done(message); });
        menu.addItem("Instrument Stack", true, stacked, [self, target] {
            if (self != nullptr) {
                self->done(self->model_.add_instrument_stack(target));
            }
        });
        menu.addItem("Pitch and gate device (CV)", true, chosen, [self, target] {
            if (self != nullptr) {
                self->done(self->model_.choose_pitch_gate_device(target));
            }
        });
        if (self != nullptr && &*under == &self->add_) {
            self->add_cv_items(menu);
        }
        menu.addSeparator();
    };
    show_plugins(under, view_.target, catalog_.instruments(), catalog_.instrument_groups(),
                 view_.instrument ? view_.instrument_id : std::string{},
                 [model = &model_](const ChainModel::Target& target, const PluginChoice& choice) {
                     return model->choose_instrument(target, choice);
                 },
                 device);
}

void ChainView::show_parameters(engine::DeviceId device, const std::string& title)
{
    try {
        if (parameter_window_ == nullptr) {
            parameter_window_ =
                std::make_unique<ParameterWindow>("Parameters", *this, keys_, parameters_);
        }
        const std::string track = view_.shown ? view_.track_name + ": " : std::string{};
        parameters_.open(device, track + title);
        parameter_window_->setName(juce::String(track + title));
        parameter_window_->page().update();
        parameter_window_->bring_forward();
    } catch (const std::exception& problem) {
        juce::Logger::writeToLog(juce::String("Parameters: ") + problem.what());
    }
}

void ChainView::add_cv_items(juce::PopupMenu& menu)
{
    if (!view_.takes_cv_devices) {
        return;
    }
    juce::Component::SafePointer<ChainView> self(this);
    menu.addItem("CV level", [self, target = view_.target] {
        if (self != nullptr) {
            self->done(self->model_.add_cv_level_device(target));
        }
    });
    menu.addItem("Clock", [self, target = view_.target] {
        if (self != nullptr) {
            self->done(self->model_.add_clock_device(target));
        }
    });
}

void ChainView::show_devices(juce::Component& under)
{
    // Audio effects follow the Instrument: it is chosen first.
    if (view_.shown && view_.takes_instrument && !view_.takes_effects && !view_.pitch_gate) {
        show_instruments(under);
    } else {
        show_effects(under);
    }
}

void ChainView::show_effects(juce::Component& under)
{
    if (!view_.shown) {
        return;
    }
    if (!view_.takes_effects) { // after a pitch and gate device
        juce::PopupMenu menu;
        add_cv_items(menu);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
        return;
    }
    // The effects that come with Evenflow (FX-1), ahead of the plugins.
    juce::Component::SafePointer<ChainView> self(this);
    const auto own = [self, target = view_.target](juce::PopupMenu& menu) {
        add_preset_menu(menu, *self, self->presets_, target, false,
                        [self](const std::string& message) { self->done(message); });
        // A Stack of chains side by side (STK-1), first.
        menu.addItem("Effect Stack", [self, target] {
            if (self != nullptr) {
                self->done(self->model_.add_effect_stack(target));
            }
        });
        for (const engine::EffectType& type : engine::effect_types()) {
            menu.addItem(juce::String(std::string(type.name)), [self, target, kind = type.kind] {
                if (self != nullptr) {
                    self->done(self->model_.add_effect(target, kind));
                }
            });
        }
        if (self != nullptr) {
            self->add_cv_items(menu);
        }
        menu.addSeparator();
    };
    show_plugins(under, view_.target, catalog_.effects(), catalog_.effect_groups(), {},
                 [model = &model_](const ChainModel::Target& target, const PluginChoice& choice) {
                     return model->add_effect(target, choice);
                 },
                 own);
}

void ChainView::show_names(juce::Component& under, const std::vector<std::string>& names,
                           const std::optional<std::string>& current, const juce::String& none,
                           PickName chosen, const TrackItems& tracks)
{
    juce::Component::SafePointer<ChainView> self(this);
    const auto pick = [self, chosen](std::optional<std::string> name) {
        return [self, chosen, name = std::move(name)] {
            if (self != nullptr) {
                self->done(chosen(name));
            }
        };
    };
    juce::PopupMenu menu;
    if (none.isNotEmpty()) {
        menu.addItem(none, true, !current.has_value() && !tracks.current, pick(std::nullopt));
    }
    if (names.empty() && tracks.tracks.empty()) {
        menu.addItem("Nothing to choose from", false, false, [] {});
    }
    for (const std::string& name : names) {
        menu.addItem(juce::String(name), true, current == name, pick(name));
    }
    if (!tracks.tracks.empty()) {
        menu.addSectionHeader("Tracks");
    }
    for (const TrackChoice& track : tracks.tracks) {
        menu.addItem(with_loop(utf8(track.name), track.loop), track.loop.empty(),
                     tracks.current == track.id, [self, chosen = tracks.chosen, id = track.id] {
                         if (self != nullptr) {
                             self->done(chosen(id));
                         }
                     });
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&under));
}

} // namespace evenflow::app
