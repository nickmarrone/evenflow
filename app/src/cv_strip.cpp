// SPDX-License-Identifier: AGPL-3.0-or-later

#include "cv_strip.hpp"

#include "cv_editors.hpp"
#include "keyboard_focus.hpp"
#include "parts.hpp"
#include "source_displays.hpp"
#include "source_tags.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>
#include <evenflow/engine/noise.hpp>
#include <evenflow/engine/quantizer.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <utility>

namespace evenflow::app {

namespace {

using Card = CvPatchModel::Card;

constexpr float corner = 4.0F;
constexpr int button_size = 26;
constexpr int picture_width = 150;
constexpr std::array<const char*, 12> note_names{"C",  "C#", "D",  "D#", "E",  "F",
                                                 "F#", "G",  "G#", "A",  "A#", "B"};

int text_width(const juce::String& text, parts::Weight weight)
{
    return juce::roundToInt(parts::width_of(text, parts::font(look::usual_text, weight)));
}

// The notes of a Quantizer as keys (TOOL-12): those that are chosen lit, and the one that
// sounds in yellow. A press chooses one or leaves it out.
class Keys final : public CvStrip::Picture {
public:
    using Tell = std::function<void(std::size_t note, bool on)>;
    Keys(ModulationModel& model, const Card& card, Tell tell) : model_(model), tell_(std::move(tell))
    {
        for (std::size_t key = 0; key < keys_.size(); ++key) {
            keys_[key] = std::make_unique<Key>(card.name + " " + note_names[key], is_black(key));
            keys_[key]->onClick = [this, key] {
                tell_(note_of(key), !keys_[key]->getToggleState());
            };
        }
        for (const bool black : {false, true}) { // the black ones over the white
            for (std::size_t key = 0; key < keys_.size(); ++key) {
                if (is_black(key) == black) {
                    addAndMakeVisible(*keys_[key]);
                }
            }
        }
    }
    void show(const Card& card) override
    {
        id_ = card.id;
        const engine::Modulator* const module = model_.modulator(id_);
        const auto* const quantizer =
            module != nullptr ? std::get_if<engine::Quantizer>(&module->kind) : nullptr;
        if (quantizer == nullptr) {
            return;
        }
        root_ = static_cast<std::size_t>(quantizer->root);
        for (std::size_t key = 0; key < keys_.size(); ++key) {
            keys_[key]->setToggleState(quantizer->chosen[note_of(key)],
                                       juce::dontSendNotification);
            keys_[key]->setEnabled(!quantizer->equal_steps && !quantizer->by_tuning);
            keys_[key]->light_as(card.on ? look::source_colour(card.kind) : look::muted);
        }
    }
    void show_voltages() override
    {
        const auto volts = model_.volts(engine::ModuleOutput{id_, engine::Quantizer::pitch});
        for (std::size_t key = 0; key < keys_.size(); ++key) {
            const auto now = volts ? (static_cast<int>(std::lround(*volts * 12.0)) % 12 + 12) % 12 : -1;
            keys_[key]->show_sounding(now == static_cast<int>(key));
        }
    }
    void resized() override
    {
        const auto area = getLocalBounds().reduced(4);
        const float wide = static_cast<float>(area.getWidth()) / 7.0F;
        int whites = 0;
        for (std::size_t key = 0; key < keys_.size(); ++key) {
            const float x = static_cast<float>(area.getX()) + wide * static_cast<float>(whites);
            if (is_black(key)) {
                keys_[key]->setBounds(juce::roundToInt(x - wide * 0.32F), area.getY(),
                                      juce::roundToInt(wide * 0.64F), area.getHeight() * 11 / 20);
            } else {
                keys_[key]->setBounds(juce::roundToInt(x), area.getY(), juce::roundToInt(wide) - 2,
                                      area.getHeight());
                ++whites;
            }
        }
    }
    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::well));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 2.0F);
    }

private:
    class Key final : public juce::Button {
    public:
        Key(const juce::String& title, bool black) : juce::Button(title), black_(black)
        {
            setTitle(title);
            setToggleable(true);
            keep_focus_away(*this);
        }
        void show_sounding(bool sounding)
        {
            if (sounding != sounding_) {
                sounding_ = sounding;
                repaint();
            }
        }
        void light_as(look::Colour lit)
        {
            if (lit != lit_) {
                lit_ = lit;
                repaint();
            }
        }
        void paintButton(juce::Graphics& g, bool over, bool) override
        {
            const auto area = getLocalBounds().toFloat();
            g.setColour(parts::to_juce(look::well));
            g.fillRect(area);
            const auto key = area.reduced(1.0F);
            g.setColour(parts::to_juce(sounding_          ? look::live
                                       : getToggleState() ? lit_
                                       : black_           ? look::well
                                                          : look::field));
            g.fillRoundedRectangle(key, 2.0F);
            g.setColour(parts::to_juce(over ? look::ink : look::edge));
            g.drawRoundedRectangle(key.reduced(0.5F), 2.0F, 1.0F);
            g.setColour(parts::to_juce(getToggleState() || sounding_ ? look::ink_on_light
                                                                     : look::muted));
            g.setFont(parts::font(look::smallest_text, parts::Weight::semi_bold));
            g.drawText(black_ ? "#" : getTitle().getLastCharacters(1),
                       area.withTop(area.getBottom() - 18.0F), juce::Justification::centred, false);
        }

    private:
        bool black_ = false;
        bool sounding_ = false;
        look::Colour lit_ = look::muted;
    };
    static bool is_black(std::size_t key)
    {
        return key == 1 || key == 3 || key == 6 || key == 8 || key == 10;
    }
    [[nodiscard]] std::size_t note_of(std::size_t key) const { return (key + 12 - root_) % 12; }

    ModulationModel& model_;
    Tell tell_;
    engine::ModulatorId id_{};
    std::size_t root_ = 0;
    std::array<std::unique_ptr<Key>, 12> keys_;
};

// How strong each frequency is in a color of Noise (TOOL-60), the low ones at the left.
class Spectrum final : public CvStrip::Picture {
public:
    Spectrum() { setInterceptsMouseClicks(false, false); }
    void show(const Card& card) override
    {
        const CvPatchModel::Setting* const color = card.setting(engine::Noise::of_colour);
        const auto now = static_cast<engine::NoiseColour>(
            color != nullptr ? juce::roundToInt(color->shown.modulation.shown(color->shown.value))
                             : 0);
        if (now != color_) {
            color_ = now;
            repaint();
        }
    }
    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        g.setColour(parts::to_juce(look::well));
        g.fillRoundedRectangle(area, 2.0F);
        // From side to side it falls or rises by so much of the height.
        const float falls = color_ == engine::NoiseColour::pink    ? 0.35F
                            : color_ == engine::NoiseColour::brown ? 0.7F
                            : color_ == engine::NoiseColour::blue  ? -0.35F
                                                                   : 0.0F;
        std::minstd_rand dice(7);
        std::uniform_real_distribution<float> ripple(-0.05F, 0.05F);
        const auto inside = area.reduced(4.0F).withTrimmedBottom(14.0F);
        juce::Path line;
        constexpr int points = 70;
        for (int n = 0; n <= points; ++n) {
            const float along = static_cast<float>(n) / static_cast<float>(points);
            const float down = 0.5F + falls * (along - 0.5F) + ripple(dice);
            const auto at = inside.getRelativePoint(along, down);
            n == 0 ? line.startNewSubPath(at) : line.lineTo(at);
        }
        g.setColour(parts::to_juce(look::source_colour(look::Source::random)));
        g.strokePath(line, juce::PathStrokeType(1.6F));
        g.setColour(parts::to_juce(look::muted));
        g.setFont(parts::font(look::smallest_text));
        const auto below = area.reduced(5.0F, 2.0F);
        g.drawText("low", below, juce::Justification::bottomLeft, false);
        g.drawText("high", below, juce::Justification::bottomRight, false);
    }

private:
    std::optional<engine::NoiseColour> color_;
};

// What comes out of it, over the last seconds.
class Trace final : public CvStrip::Picture {
public:
    explicit Trace(ModulationModel& model) : trace_(model)
    {
        setInterceptsMouseClicks(false, false);
        addAndMakeVisible(trace_);
    }
    void show(const Card& card) override
    {
        trace_.follow(card.id,
                      parts::to_juce(card.on ? look::source_colour(card.kind) : look::muted));
    }
    void resized() override { trace_.setBounds(getLocalBounds()); }

private:
    OutputTrace trace_;
};

// The shape of an LFO or an Envelope, with where it is now.
template <class Drawn>
class Shape final : public CvStrip::Picture {
public:
    explicit Shape(ModulationModel& model) : model_(model) { addAndMakeVisible(drawn_); }
    void show(const Card& card) override
    {
        id_ = card.id;
        on_ = card.on;
        show_voltages();
    }
    void show_voltages() override
    {
        const engine::Modulator* const module = model_.modulator(id_);
        if (module == nullptr) {
            return;
        }
        const std::optional<double> now = model_.modulator_output(id_);
        if constexpr (std::is_same_v<Drawn, EnvelopeShape>) {
            drawn_.show(std::get<engine::Envelope>(module->kind), now, on_);
        } else {
            drawn_.show(*module, now, on_);
        }
    }
    void resized() override { drawn_.setBounds(getLocalBounds()); }

private:
    ModulationModel& model_;
    engine::ModulatorId id_{};
    bool on_ = true;
    Drawn drawn_;
};

// The steps of a sequencer, to draw across.
class Steps final : public CvStrip::Picture {
public:
    Steps(ModulationModel& model, const ModulationModel::Target& target, const Card& card,
          std::function<void(const std::string&)> done)
        : model_(model)
    {
        steps_.setTitle(card.name + " steps");
        steps_.on_draw = [this, target, id = card.id, done](int step, double value,
                                                            Gesture gesture) {
            done(model_.set_step(target, id, step, value, gesture));
        };
        steps_.on_pick = [this](int step) { picked_ = step; };
        addAndMakeVisible(steps_);
    }
    void show(const Card& card) override
    {
        const engine::Modulator* const module = model_.modulator(card.id);
        if (module != nullptr && module->step_sequencer() != nullptr) {
            picked_ = std::clamp(picked_, 0, module->step_sequencer()->count - 1);
            steps_.show(*module->step_sequencer(), picked_);
        }
    }
    void resized() override { steps_.setBounds(getLocalBounds()); }

private:
    ModulationModel& model_;
    StepDisplay steps_;
    int picked_ = 0;
};

// As the settings of the strips have it: the root of a Quantizer by its name.
CvPatchModel::Setting shown_as(const engine::Modulator* module, CvPatchModel::Setting setting)
{
    if (module != nullptr && std::holds_alternative<engine::Quantizer>(module->kind)
        && setting.index == engine::Quantizer::from) {
        setting.shown.type = engine::EffectSetting::Type::list;
        setting.shown.choices.assign(note_names.begin(), note_names.end());
    }
    return setting;
}

template <class Parts>
bool same_names(const Parts& a, const Parts& b)
{
    return std::ranges::equal(a, b, {}, [](const auto& part) { return part.name; },
                              [](const auto& part) { return part.name; });
}

} // namespace

CvStrip::CvStrip(ModulationModel& modulation, CvPatchModel& patch, ModulationModel::Target target,
                 const CvPatchModel::Card& card, bool folded)
    : modulation_(modulation), patch_(patch), target_(target), card_(card), folded_(folded),
      power_(utf8(card.name)), fold_(utf8(card.name))
{
    const juce::String name = utf8(card.name);
    setTitle(name);
    fold_.show(name, folded);
    keep_focus_away(fold_);
    fold_.onClick = [this] {
        if (on_fold) {
            on_fold();
        }
    };
    addAndMakeVisible(fold_);
    const bool mixer = !card.channels.empty();
    for (const CvPatchModel::Input& input : card.inputs) {
        if (!input.setting || folded) {
            inputs_.push_back(&add_jack(input, input.name));
        }
    }
    for (const CvPatchModel::Output& output : card.outputs) {
        // One with the name of an input is told from it, for who hears the names.
        const bool twice =
            std::ranges::find(card.inputs, output.name, &CvPatchModel::Input::name)
            != card.inputs.end();
        outputs_.push_back(&add_jack(
            output, output.name.empty() ? (mixer ? std::string("Mix") : std::string("Out"))
                    : twice             ? output.name + " out"
                                        : output.name));
    }
    now_.resize(card.outputs.size());
    if (folded) {
        return;
    }
    keep_focus_away(power_);
    power_.onClick = [this] {
        done(modulation_.set_modulator_on(target_, card_.id, !card_.on));
    };
    addAndMakeVisible(power_);
    menu_.setTitle(name + " menu");
    menu_.setTooltip("What else can be done with this module");
    keep_focus_away(menu_);
    menu_.onClick = [this] {
        if (on_menu) {
            on_menu(menu_);
        }
    };
    addAndMakeVisible(menu_);
    fixed_jacks_ = jacks_.size();
    make_settings();
    make_choices();
    const engine::Modulator* const module = modulation_.modulator(card.id);
    if (module == nullptr) {
        return;
    }
    const auto is = [module]<class... Kinds>(std::type_identity<Kinds>...) {
        return (std::holds_alternative<Kinds>(module->kind) || ...);
    };
    if (is(std::type_identity<engine::Quantizer>{})) {
        picture_ = std::make_unique<Keys>(modulation_, card, [this](std::size_t note, bool on) {
            done(modulation_.set_setting(card_.id, engine::Quantizer::notes + note,
                                         on ? 1.0 : 0.0));
        });
    } else if (is(std::type_identity<engine::Noise>{})) {
        picture_ = std::make_unique<Spectrum>();
    } else if (is(std::type_identity<engine::StepSequencer>{})) {
        picture_ = std::make_unique<Steps>(modulation_, target, card,
                                           [this](const std::string& said) { done(said); });
    } else if (is(std::type_identity<engine::Lfo>{})) {
        picture_ = std::make_unique<Shape<LfoShape>>(modulation_);
    } else if (is(std::type_identity<engine::Envelope>{})) {
        picture_ = std::make_unique<Shape<EnvelopeShape>>(modulation_);
    } else if (is(std::type_identity<engine::RandomModulator>{},
                  std::type_identity<engine::Follower>{}, std::type_identity<engine::Hold>{},
                  std::type_identity<engine::Slew>{}, std::type_identity<engine::Compare>{})) {
        picture_ = std::make_unique<Trace>(modulation_);
    } else {
        picture_ = make_cv_editor({.modulation = modulation_,
                                   .patch = patch_,
                                   .module = card.id,
                                   .name = card.name,
                                   .done = [this](const std::string& said) { done(said); },
                                   .on_pick = [this] {
                                       if (on_pick) {
                                           on_pick();
                                       }
                                   }});
    }
    if (picture_) {
        addAndMakeVisible(*picture_);
        show_head();
    }
}

CvStrip::~CvStrip() = default;

CvJack& CvStrip::add_jack(CvJack::What what, const juce::String& name)
{
    jacks_.push_back(std::make_unique<CvJack>(std::move(what), getTitle() + " " + name));
    addAndMakeVisible(*jacks_.back());
    return *jacks_.back();
}

bool CvStrip::of_channel(std::size_t setting) const
{
    return std::ranges::any_of(card_.channels, [setting](const CvPatchModel::Channel& channel) {
        return channel.level == setting || channel.way == setting;
    });
}

void CvStrip::make_settings()
{
    const engine::Modulator* const module = modulation_.modulator(card_.id);
    for (const CvPatchModel::Setting& setting : card_.settings) {
        Cell& made = cells_.emplace_back();
        made.index = setting.index;
        CvPatchModel::Setting shown = shown_as(module, setting);
        const std::string name = shown.shown.name;
        shown.shown.name = card_.name + " " + name;
        const auto channel = std::ranges::find(card_.channels, setting.index,
                                               &CvPatchModel::Channel::way);
        const bool is_way = channel != card_.channels.end();
        const bool flag = setting.shown.type == engine::EffectSetting::Type::flag;
        // On a channel's row there is room for the sign alone.
        made.cell = std::make_unique<SettingCell>(
            shown.shown, !of_channel(setting.index) ? utf8(name)
                         : is_way                   ? (flag ? utf8("\u00b1") : juce::String())
                                                    : juce::String("Level"));
        made.cell->on_set = [this, index = setting.index](double value, Gesture gesture) {
            done(modulation_.set_setting(card_.id, index, value, gesture));
        };
        made.cell->on_map = [this, index = setting.index] {
            done(modulation_.click(engine::ModulationDestination{
                engine::ModulatorSettingDestination{.modulator = card_.id, .setting = index}}));
        };
        addAndMakeVisible(*made.cell);
        if (setting.shown.modulatable && !is_way) {
            const auto patched =
                std::ranges::find_if(card_.inputs, [&](const CvPatchModel::Input& input) {
                    return input.setting == setting.index;
                });
            made.jack = &add_jack(
                patched != card_.inputs.end()
                    ? *patched
                    : CvPatchModel::Input{
                          .to = engine::ModulationDestination{engine::ModulatorSettingDestination{
                              .modulator = card_.id, .setting = setting.index}},
                          .name = name,
                          .setting = setting.index},
                utf8(name));
        }
    }
}

void CvStrip::make_choices()
{
    for (std::size_t n = 0; n < card_.choices.size(); ++n) {
        ChoiceRow& made = choices_.emplace_back();
        made.box = std::make_unique<ChoiceBox>();
        made.box->setTitle(utf8(card_.name + " " + card_.choices[n].name));
        keep_focus_away(*made.box);
        made.box->on_choice = [this, n] {
            const int chosen = choices_[n].box->getSelectedId() - 1;
            if (chosen >= 0 && n < card_.choices.size()) {
                done(card_.choices[n].choose(static_cast<std::size_t>(chosen)));
            }
        };
        made.row = std::make_unique<NamedRow>(utf8(card_.choices[n].name), *made.box);
        addAndMakeVisible(*made.row);
    }
}

// The buttons of the picture, which stay the same ones; only what is lit changes.
void CvStrip::show_names()
{
    const engine::Modulator* const module = modulation_.modulator(card_.id);
    const auto* const keyframes =
        module != nullptr && !folded_ ? std::get_if<engine::Keyframes>(&module->kind) : nullptr;
    const std::size_t count = keyframes != nullptr ? keyframes->channels.size() : 0;
    laid_out_ = laid_out_ && names_.size() == count;
    names_.resize(count);
    for (std::size_t n = 0; n < count; ++n) {
        auto& name = names_[n];
        if (!name) {
            name = std::make_unique<NameField>(
                getTitle() + " channel " + juce::String(n + 1) + " name",
                [this, n](const std::string& text) {
                    done(modulation_.change_module(card_.id, "Rename Channel",
                                                   [n, &text](engine::ModulatorKind& kind) {
                                                       std::get<engine::Keyframes>(kind)
                                                           .channels.at(n)
                                                           .name = text;
                                                       return std::string();
                                                   }));
                });
            addAndMakeVisible(*name);
        }
        name->show(keyframes->channels[n].name, juce::String(n + 1));
    }
}

void CvStrip::show_head()
{
    const std::vector<Picture::Button> buttons = picture_->buttons();
    for (std::size_t n = 0; n < buttons.size(); ++n) {
        if (n == head_.size()) {
            auto& made = *head_.emplace_back(std::make_unique<juce::TextButton>(buttons[n].name));
            made.setTitle(getTitle() + " "
                          + (buttons[n].title != nullptr ? buttons[n].title : buttons[n].name));
            made.setTooltip(buttons[n].tip);
            keep_focus_away(made);
            addAndMakeVisible(made);
            made.onClick = [this, n] {
                picture_->buttons().at(n).press();
                show_head();
            };
        }
        if (buttons[n].on) {
            head_[n]->setToggleState(*buttons[n].on, juce::dontSendNotification);
        }
    }
}

void CvStrip::done(const std::string& message) const
{
    if (on_message) {
        on_message(message);
    }
}

bool CvStrip::fits(const CvPatchModel::Card& card, bool folded) const
{
    const auto patched = [](const CvPatchModel::Card& of) {
        return std::ranges::count_if(of.inputs, [](const auto& input) {
            return input.setting.has_value();
        });
    };
    return card.id == card_.id && card.name == card_.name && card.title == card_.title
           && folded == folded_
           && same_names(card.outputs, card_.outputs) && same_names(card.choices, card_.choices)
           && (!folded || patched(card) == patched(card_))
           && std::ssize(card.inputs) - patched(card)
                  == std::ssize(card_.inputs) - patched(card_);
}

void CvStrip::show(const CvPatchModel::Card& card, bool selected)
{
    const bool changes = card.on != card_.on || card.tag != card_.tag || selected != selected_
                         || !std::ranges::equal(card.channels, card_.channels, {},
                                                &CvPatchModel::Channel::in_mix,
                                                &CvPatchModel::Channel::in_mix);
    const bool same_settings =
        std::ranges::equal(card.settings, card_.settings, {},
                           [](const auto& setting) { return setting.index; },
                           [](const auto& setting) { return setting.index; });
    card_ = card;
    selected_ = selected;
    if (!same_settings && !folded_) {
        // Only these are made anew, so that what the mouse holds on the picture stays.
        cells_.clear();
        jacks_.resize(fixed_jacks_);
        make_settings();
        laid_out_ = false;
        for (std::size_t n = fixed_jacks_; n < jacks_.size() && on_new_jack; ++n) {
            on_new_jack(*jacks_[n]);
        }
    }
    power_.setToggleState(card.on, juce::dontSendNotification);
    // Those that a folded strip or its sides show, in the order they were made in.
    std::size_t side = 0;
    for (const CvPatchModel::Input& input : card.inputs) {
        if ((!input.setting || folded_) && side < inputs_.size()) {
            inputs_[side++]->put(input);
        }
    }
    for (std::size_t n = 0; n < outputs_.size() && n < card.outputs.size(); ++n) {
        outputs_[n]->put(card.outputs[n]);
    }
    const bool waits = modulation_.waiting().has_value();
    const engine::Modulator* const module = modulation_.modulator(card.id);
    for (std::size_t n = 0; n < cells_.size() && n < card.settings.size(); ++n) {
        cells_[n].cell->show(shown_as(module, card.settings[n]).shown, waits);
    }
    show_names();
    for (std::size_t n = 0; n < choices_.size() && n < card.choices.size(); ++n) {
        juce::StringArray names;
        for (const std::string& choice : card.choices[n].choices) {
            names.add(utf8(choice));
        }
        const std::size_t value = card.choices[n].value;
        choices_[n].box->offer(names, value < card.choices[n].choices.size()
                                          ? static_cast<int>(value) + 1
                                          : 0);
    }
    if (picture_) {
        picture_->show(card);
        show_head();
    }
    if (goes_to_shown_) {
        goes_to_.show(modulation_.mappings_from(card.id));
    }
    if (changes) {
        repaint();
    }
}

void CvStrip::show_goes_to(bool on)
{
    if (folded_ || on == goes_to_shown_) {
        return;
    }
    goes_to_shown_ = on;
    goes_to_.show(modulation_.mappings_from(card_.id));
    goes_to_view_.setViewedComponent(&goes_to_, false);
    goes_to_view_.setScrollBarsShown(true, false);
    goes_to_view_.setScrollBarThickness(10);
    goes_to_view_.setVisible(on);
    addChildComponent(goes_to_view_);
}

void CvStrip::show_voltages()
{
    if (folded_) {
        return;
    }
    if (picture_) {
        picture_->show_voltages();
    }
    for (std::size_t n = 0; n < now_.size() && n < card_.outputs.size(); ++n) {
        const std::string now = patch_.now(card_.outputs[n]);
        const juce::String text =
            utf8(now.empty() && card_.outputs[n].signal != CvPatchModel::Signal::gate
                     ? card_.outputs[n].range
                     : now);
        if (text != now_[n]) {
            now_[n] = text;
            repaint();
        }
    }
}

ModuleContent CvStrip::content() const
{
    const std::size_t channels = card_.channels.size();
    const auto patched = static_cast<std::size_t>(std::ranges::count_if(
        card_.inputs, [](const auto& input) { return input.setting.has_value(); }));
    ModuleContent content{
        .folded = folded_,
        .inputs = card_.inputs.size() - patched - channels,
        .outputs = card_.outputs.size() - channels,
        .settings = static_cast<std::size_t>(std::ranges::count_if(
                        cells_, [this](const Cell& cell) { return !of_channel(cell.index); }))
                    + choices_.size(),
        .channels = channels,
        .patched_settings = patched,
        .least = 156
                 + juce::roundToInt(parts::width_of(
                     utf8(card_.title), parts::font(15.0F, parts::Weight::semi_bold))),
        .picture = picture_ ? std::max(picture_width, picture_->least_width()) : 0,
        .drawn_on = !head_.empty(),
        .output_rows = picture_ ? picture_->output_rows() : 0,
        .goes_to = goes_to_shown_ ? MappingList::width + 14 : 0,
    };
    for (const auto& button : head_) {
        content.least += text_width(button->getButtonText(), parts::Weight::semi_bold) + 22;
    }
    for (const CvPatchModel::Input& input : card_.inputs) {
        if (!input.setting) {
            content.input_names =
                std::max(content.input_names, text_width(utf8(input.name), parts::Weight::regular));
        }
    }
    const int voltage = text_width(utf8("\u221210.00 V"), parts::Weight::regular); // the widest
    for (const CvPatchModel::Output& output : card_.outputs) {
        content.output_names = std::max(
            {content.output_names, text_width(utf8(output.name), parts::Weight::semi_bold),
             output.signal == CvPatchModel::Signal::gate
                 ? 18
                 : std::max(voltage, text_width(utf8(output.range), parts::Weight::regular))});
    }
    return content;
}

void CvStrip::lay_out(const ModulePlan& plan)
{
    laid_out_ = true;
    plan_ = plan;
    const auto put = [](CvJack& jack, const JackPoint& at) {
        jack.setBounds(juce::Rectangle<int>(CvJack::size, CvJack::size).withCentre({at.x, at.y}));
    };
    for (std::size_t n = 0; n < inputs_.size() && n < plan.inputs.size(); ++n) {
        put(*inputs_[n], plan.inputs[n]);
    }
    for (std::size_t n = 0; n < outputs_.size() && n < plan.outputs.size(); ++n) {
        put(*outputs_[n], plan.outputs[n]);
    }
    std::size_t place = 0;
    for (Cell& cell : cells_) {
        if (of_channel(cell.index)) {
            continue;
        }
        const FrameArea& area = plan.settings.at(place++);
        if (cell.jack != nullptr) {
            put(*cell.jack, {area.x + 10, area.y + area.height / 2});
        }
        cell.cell->setBounds(area.x + module_setting_jack, area.y, area.width - module_setting_jack,
                             area.height);
    }
    for (ChoiceRow& choice : choices_) {
        const FrameArea& area = plan.settings.at(place++);
        choice.row->setBounds(area.x + module_setting_jack, area.y, area.width - module_setting_jack,
                              area.height);
    }
    for (std::size_t n = 0; n < plan.channels.size() && n < card_.channels.size(); ++n) {
        const FrameArea& row = plan.channels[n];
        for (Cell& cell : cells_) {
            if (cell.index == card_.channels[n].level) {
                cell.cell->setBounds(row.x + 66 + plan.channel_names, row.y, 134, row.height);
                if (cell.jack != nullptr) {
                    put(*cell.jack, plan.levels[n]);
                }
            } else if (cell.index == card_.channels[n].way) {
                cell.cell->setBounds(row.x + 204 + plan.channel_names, row.y, 84, row.height);
            }
        }
    }
    for (std::size_t n = 0; n < names_.size() && n < plan.channels.size(); ++n) {
        const FrameArea& row = plan.channels[n];
        names_[n]->setBounds(row.x + 25, row.y, plan.channel_names + 8, row.height);
    }
    if (picture_) {
        picture_->setBounds(plan.picture.x, plan.picture.y, plan.picture.width,
                            plan.picture.height);
    }
    goes_to_view_.setBounds(plan.goes_to.x + 4, plan.goes_to.y + 20, plan.goes_to.width - 4,
                            std::max(0, plan.goes_to.height - 20));
    resized();
    repaint();
}

void CvStrip::resized()
{
    if (folded_) {
        fold_.setBounds(6, 3, getWidth() - 12, button_size);
        return;
    }
    power_.setBounds(4, 3, button_size, button_size);
    fold_.setBounds(getWidth() - button_size - 4, 3, button_size, button_size);
    menu_.setBounds(getWidth() - 2 * button_size - 8, 3, button_size, button_size);
    int right = menu_.getX() - 4;
    for (auto button = head_.rbegin(); button != head_.rend(); ++button) {
        const int wide = text_width((*button)->getButtonText(), parts::Weight::semi_bold) + 18;
        (*button)->setBounds(right - wide, 3, wide, button_size);
        right -= wide + 4;
    }
}

void CvStrip::paint(juce::Graphics& g)
{
    const auto style = look::card(card_.on ? look::CardState::on : look::CardState::off);
    const auto area = getLocalBounds().toFloat();
    parts::paint_shape(g, area, style.card, corner);
    const auto tag = [&](juce::Rectangle<float> at) {
        const juce::String text = utf8(card_.tag);
        if (card_.on) {
            TagChip::paint(g, at, card_.kind, text);
            return;
        }
        g.setColour(parts::to_juce(look::source_colour(card_.kind)));
        g.drawRoundedRectangle(at.reduced(0.75F), 3.0F, 1.5F);
        g.setFont(parts::font(look::usual_text, parts::Weight::bold));
        g.drawText(text, at, juce::Justification::centred, false);
    };
    if (folded_) {
        tag({(area.getWidth() - 32.0F) / 2.0F, 34.0F, 32.0F, 23.0F});
        g.setColour(parts::to_juce(style.name));
        parts::paint_upwards(g, utf8(card_.title),
                             juce::Rectangle<int>(plan_.name.x, plan_.name.y, plan_.name.width,
                                                  std::max(0, plan_.name.height - 10))
                                 .toFloat(),
                             parts::font(14.0F, parts::Weight::semi_bold),
                             juce::Justification::centredLeft);
        return;
    }
    g.setColour(parts::to_juce(look::line));
    g.fillRect(area.withTop(static_cast<float>(module_head_height - 1)).withHeight(1.0F));
    tag({32.0F, 4.0F, 30.0F, 23.0F});
    g.setColour(parts::to_juce(style.name));
    g.setFont(parts::font(15.0F, parts::Weight::semi_bold));
    g.drawText(utf8(card_.title), juce::Rectangle<int>(68, 0, (head_.empty() ? menu_.getX() : head_.front()->getX()) - 70,
                                    module_head_height - 2),
               juce::Justification::centredLeft, true);

    if (goes_to_shown_) {
        const FrameArea& list = plan_.goes_to;
        g.setColour(parts::to_juce(look::line));
        g.fillRect(list.x, list.y, 1, list.height);
        g.setFont(parts::font());
        g.setColour(parts::to_juce(look::muted));
        g.drawText(goes_to_.rows() > 0 ? "Goes to" : "Goes to no control and no module yet",
                   list.x + 10, list.y, list.width - 10, 18, juce::Justification::centredLeft,
                   true);
    }
    const auto beside = [&](const JackPoint& at, int dy) {
        return juce::Rectangle<int>(0, at.y - 8 + dy, at.x - 15, 16);
    };
    const std::size_t channels = card_.channels.size();
    std::size_t input = 0;
    g.setFont(parts::font());
    for (const CvPatchModel::Input& of : card_.inputs) {
        if (of.setting || input >= plan_.inputs.size()) {
            continue;
        }
        const JackPoint& at = plan_.inputs[input++];
        g.setColour(parts::to_juce(channels > 0 ? look::ink : look::muted));
        g.drawText(channels == 0 ? utf8(of.name)
                   : names_.empty() ? juce::String(input)
                                    : juce::String(),
                   juce::Rectangle<int>(at.x + 15, at.y - 8, getWidth(), 16),
                   juce::Justification::centredLeft, false);
    }
    for (std::size_t n = 0; n < card_.outputs.size() && n < plan_.outputs.size(); ++n) {
        const JackPoint& at = plan_.outputs[n];
        if (n > 0 && n <= channels) { // a channel's: an arrow down says that it is in the mix
            if (!head_.empty()) { // all of them are
                g.setColour(parts::to_juce(look::muted));
                g.setFont(parts::font(look::smallest_text));
                g.drawText(now_[n], beside(at, 0), juce::Justification::centredRight, false);
            } else if (card_.channels[n - 1].in_mix) {
                juce::Path arrow;
                const auto x = static_cast<float>(at.x - 24);
                const auto y = static_cast<float>(at.y);
                arrow.startNewSubPath(x, y - 6.0F);
                arrow.lineTo(x, y + 5.0F);
                arrow.startNewSubPath(x - 4.0F, y + 1.0F);
                arrow.lineTo(x, y + 5.0F);
                arrow.lineTo(x + 4.0F, y + 1.0F);
                g.setColour(parts::to_juce(look::muted));
                g.strokePath(arrow, juce::PathStrokeType(1.6F));
            }
            continue;
        }
        const std::string& name = card_.outputs[n].name;
        const juce::String& now = now_[n];
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        g.drawText(name.empty() ? juce::String(channels > 0 ? "Mix" : "Out") : utf8(name),
                   beside(at, now.isEmpty() ? 0 : -8), juce::Justification::centredRight, false);
        const bool lit = now == "on";
        g.setColour(parts::to_juce(lit ? look::live : look::muted));
        g.setFont(parts::font(look::smallest_text,
                              lit ? parts::Weight::bold : parts::Weight::regular));
        g.drawText(now, beside(at, 8), juce::Justification::centredRight, false);
    }
}

void CvStrip::paintOverChildren(juce::Graphics& g)
{
    if (selected_) {
        parts::paint_shape(g, getLocalBounds().toFloat(), look::selection, corner);
    }
}

void CvStrip::mouseDown(const juce::MouseEvent& event)
{
    dragged_ = false;
    if (event.mods.isPopupMenu()) {
        if (on_menu) {
            on_menu(*this);
        }
    } else if (on_select) {
        on_select();
    }
}

void CvStrip::mouseDrag(const juce::MouseEvent& event)
{
    const int head = folded_ ? 60 : module_head_height;
    if (event.mods.isPopupMenu() || event.getMouseDownY() > head
        || (!dragged_ && event.getDistanceFromDragStart() < 5)) {
        return;
    }
    dragged_ = true;
    if (on_drag) {
        on_drag(event);
    }
}

void CvStrip::mouseUp(const juce::MouseEvent& event)
{
    if (std::exchange(dragged_, false) && on_drop) {
        on_drop(event);
    }
}

std::unique_ptr<juce::AccessibilityHandler> CvStrip::createAccessibilityHandler()
{
    return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::group);
}

} // namespace evenflow::app
