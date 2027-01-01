// SPDX-License-Identifier: AGPL-3.0-or-later

#include "left_panel.hpp"

#include "keyboard_focus.hpp"
#include "modulation_view.hpp"
#include "one_off.hpp"
#include "painted_parts.hpp"
#include "parts.hpp"
#include "source_tags.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <initializer_list>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int refreshes_per_second = 10;
constexpr int header_height = 38;
constexpr int head_height = 30;
constexpr int row_pitch = 28;
constexpr int group_gap = 8;
constexpr int fold_size = 26;
constexpr int cv_title_height = 28;
constexpr int cv_pitch = 26;
constexpr int cv_pitch_in_perform = 40; // with the voltage and its bar (UI-102)
constexpr int scroll_bar_width = 6;
constexpr int jack_width = 26;
constexpr float tag_width = 30.0F;
constexpr float picture_width = 46.0F;
constexpr std::size_t picture_points = 46; // 4.6 seconds

juce::String volts_text(double volts)
{
    // Not "-0.00".
    const double shown = std::abs(volts) < 0.005 ? 0.0 : volts;
    return juce::String(shown, 2) + " V";
}

} // namespace

// ---- A Source ---------------------------------------------------------------------------

// Its tag, name, picture and how much it moves; folded, only the tag.
class LeftPanel::SourceRow final : public juce::Button {
public:
    SourceRow() : juce::Button({}) { keep_focus_away(*this); }

    std::function<void()> on_menu;

    void show(const ModulationModel::SourceItem& item, bool selected, bool open, bool jack)
    {
        if (item.output) {
            outputs_.push_back(*item.output);
            if (outputs_.size() > picture_points) {
                outputs_.pop_front();
            }
        }
        const juce::String name = utf8(item.name);
        const auto count = static_cast<int>(item.mappings);
        setTitle(name);
        const juce::String moves = count == 1 ? juce::String("1 mapping")
                                              : juce::String(count) + " mappings";
        setDescription(utf8(item.tag) + ", " + moves + (item.on ? "" : ", off"));
        // Folded, the name is only here.
        setTooltip(utf8(item.tag) + " " + name + ": " + moves + (item.on ? "" : ", off")
                   + ". Click for its settings, right-click to map it");
        setToggleState(selected, juce::dontSendNotification);
        open_ = open;
        jack_ = jack;
        item_ = item;
        repaint();
    }

private:
    void paintButton(juce::Graphics& g, bool over, bool) override
    {
        const auto whole = getLocalBounds().toFloat();
        auto area = whole.reduced(2.0F);
        const auto kind = item_.on ? item_.kind : look::Source::note;
        if (open_) {
            g.setColour(parts::to_juce(look::panel));
            g.fillRoundedRectangle(area, 3.0F);
        }
        if (jack_) {
            area.removeFromRight(static_cast<float>(jack_width)); // the PatchView paints it
        }
        TagChip::paint(g, open_ ? area.removeFromLeft(tag_width) : area, kind, utf8(item_.tag));
        if (open_) {
            if (item_.colour) {
                g.setColour(parts::to_juce(*item_.colour));
                g.fillRect(area.withWidth(3.0F).translated(2.0F, 0.0F));
            }
            area.removeFromLeft(9.0F);
            area.removeFromRight(6.0F);
            g.setColour(parts::to_juce(look::muted));
            g.setFont(parts::font());
            const auto count = area.removeFromRight(22.0F);
            if (item_.mappings != 0) {
                g.drawText(juce::String(static_cast<int>(item_.mappings)), count,
                           juce::Justification::centredRight, false);
            }
            if (item_.output) {
                paint_picture(g, area.removeFromRight(picture_width).reduced(0.0F, 4.0F), kind);
                area.removeFromRight(6.0F);
            }
            g.setColour(parts::to_juce(item_.on ? look::ink : look::muted));
            g.setFont(parts::font(look::usual_text, getToggleState() ? parts::Weight::semi_bold
                                                                    : parts::Weight::regular));
            g.drawText(utf8(item_.name), area, juce::Justification::centredLeft, true);
        }
        if (getToggleState() || over) {
            g.setColour(parts::to_juce(getToggleState() ? look::ink : look::edge));
            g.drawRoundedRectangle(whole.reduced(1.0F), 3.0F, getToggleState() ? 2.0F : 1.0F);
        }
    }

    // Its output over the last seconds, newest at the right.
    void paint_picture(juce::Graphics& g, juce::Rectangle<float> area, look::Source kind) const
    {
        juce::Path path;
        float x = area.getRight() - static_cast<float>(outputs_.size());
        for (std::size_t n = 0; n < outputs_.size(); ++n, x += 1.0F) {
            const float y =
                area.getCentreY() - static_cast<float>(outputs_[n]) * area.getHeight() / 2.0F;
            if (n == 0) {
                path.startNewSubPath(x, y);
            } else {
                path.lineTo(x, y);
            }
        }
        g.setColour(parts::to_juce(look::source_colour(kind)));
        g.strokePath(path, juce::PathStrokeType(1.4F));
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu()) {
            if (on_menu) {
                on_menu();
            }
            return;
        }
        juce::Button::mouseDown(event);
    }
    void mouseUp(const juce::MouseEvent& event) override
    {
        if (!event.mods.isPopupMenu()) {
            juce::Button::mouseUp(event);
        }
    }

    ModulationModel::SourceItem item_;
    std::deque<double> outputs_;
    bool open_ = true;
    bool jack_ = false;
};

// ---- A group's head ---------------------------------------------------------------------

// Its name, which folds it, whose it is, and what adds to it.
class LeftPanel::GroupHead final : public juce::Component {
public:
    GroupHead(Kind kind, bool adds) : fold(kind)
    {
        fold.setTitle(name_of(kind));
        fold.setTooltip("Folds or opens this group");
        add.setTitle(kind == Kind::project ? "Add to the Project" : "Add to this track");
        add.setTooltip(kind == Kind::project
                           ? "Adds a CV module to the Project, for every track"
                           : "Adds a CV module to this track, which goes with it");
        keep_focus_away(fold);
        keep_focus_away(add);
        addAndMakeVisible(fold);
        addChildComponent(add);
        add.setVisible(adds);
    }

    static const char* name_of(Kind kind)
    {
        return kind == Kind::track   ? "This track"
               : kind == Kind::notes ? "Notes and voices"
                                     : "Project";
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(2, 2);
        if (add.isVisible()) {
            add.setBounds(area.removeFromRight(56));
            area.removeFromRight(4);
        }
        fold.setBounds(area);
    }

    class Fold final : public juce::Button {
    public:
        explicit Fold(Kind kind) : juce::Button({}), kind_(kind) {}
        juce::String of;

    private:
        void paintButton(juce::Graphics& g, bool over, bool) override
        {
            auto area = getLocalBounds().toFloat();
            const auto sign = area.removeFromLeft(14.0F).getCentre();
            juce::Path arrow;
            if (getToggleState()) { // folded
                arrow.addTriangle(-3.0F, -5.0F, -3.0F, 5.0F, 4.0F, 0.0F);
            } else {
                arrow.addTriangle(-5.0F, -3.0F, 5.0F, -3.0F, 0.0F, 4.0F);
            }
            g.setColour(parts::to_juce(over ? look::live : look::ink));
            g.fillPath(arrow, juce::AffineTransform::translation(sign));
            area.removeFromLeft(4.0F);
            const auto font = parts::font(look::usual_text, parts::Weight::semi_bold);
            const juce::String name = name_of(kind_);
            g.setColour(parts::to_juce(look::ink));
            g.setFont(font);
            g.drawText(name, area, juce::Justification::centredLeft, true);
            area.removeFromLeft(parts::width_of(name, font) + 8.0F);
            g.setColour(parts::to_juce(look::muted));
            g.setFont(parts::font());
            g.drawText(of, area, juce::Justification::centredLeft, true);
        }

        Kind kind_;
    };

    Fold fold;
    juce::TextButton add{"+ Add"};
};

// ---- The CV outputs ---------------------------------------------------------------------

// Each with its number, name and voltage; folded, its number and a bar.
class LeftPanel::CvList final : public juce::Component, public PaintsParts {
public:
    CvList() { setTitle("Hardware CV outs"); }

    struct Output {
        juce::String name;
        double span = 0.0;
        std::optional<double> volts;
        bool clipping = false;
        friend bool operator==(const Output&, const Output&) = default;
    };

    // Whether there are more or fewer of them now.
    bool show(std::vector<Output> outputs, bool open, bool large)
    {
        const bool other = outputs.size() != outputs_.size() || large != large_;
        if (other || open != open_ || outputs != outputs_) {
            outputs_ = std::move(outputs);
            open_ = open;
            large_ = large;
            repaint();
        }
        return other;
    }
    [[nodiscard]] int wanted_height() const
    {
        return static_cast<int>(outputs_.size()) * pitch();
    }

    void paint(juce::Graphics& g) override
    {
        for (std::size_t n = 0; n < outputs_.size(); ++n) {
            const Output& output = outputs_[n];
            auto row = bounds_of(n).toFloat().withTrimmedBottom(2.0F);
            const juce::String number(static_cast<int>(n) + 1);
            g.setColour(parts::to_juce(look::panel));
            g.fillRoundedRectangle(row, 2.0F);
            if (large_) {
                paint_large(g, row, number, output);
                continue;
            }
            if (open_) {
                g.setColour(parts::to_juce(look::field));
                const auto place = row.removeFromLeft(20.0F);
                g.fillRoundedRectangle(place, 2.0F);
                g.setColour(parts::to_juce(look::ink));
                g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
                g.drawText(number, place, juce::Justification::centred, false);
                auto volts = row.removeFromRight(72.0F).reduced(2.0F, 1.0F);
                if (output.clipping) {
                    g.setColour(parts::to_juce(look::warning));
                    g.fillRoundedRectangle(volts, 2.0F);
                    parts::paint_warning(
                        g, volts.withWidth(18.0F).withSizeKeepingCentre(10.0F, 10.0F),
                        look::ink_on_light);
                }
                g.setColour(parts::to_juce(output.clipping ? look::ink_on_light : look::ink));
                g.drawText(text_of(output), volts.withTrimmedRight(4.0F),
                           juce::Justification::centredRight, false);
                g.setColour(parts::to_juce(look::ink));
                g.setFont(parts::font());
                g.drawText(output.name, row.withTrimmedLeft(8.0F), juce::Justification::centredLeft,
                           true);
                continue;
            }
            paint_bar(g, row.removeFromBottom(7.0F).reduced(2.0F, 1.0F), output);
            g.setColour(parts::to_juce(look::ink));
            g.setFont(parts::font(look::smallest_text, parts::Weight::semi_bold));
            if (output.clipping) {
                parts::paint_warning(g, row.removeFromRight(12.0F).withSizeKeepingCentre(9.0F, 9.0F),
                                     look::warning);
            }
            g.drawText(number, row, juce::Justification::centred, false);
        }
    }

    std::vector<PaintedPart> painted_parts() const override
    {
        std::vector<PaintedPart> parts;
        for (std::size_t n = 0; n < outputs_.size(); ++n) {
            parts.push_back({.role = "text",
                             .name = "CV " + juce::String(static_cast<int>(n) + 1) + " "
                                     + outputs_[n].name,
                             .value = text_of(outputs_[n])
                                      + (outputs_[n].clipping ? ", clipping" : ""),
                             .bounds = bounds_of(n)});
            if (large_) {
                parts.push_back({.role = "text",
                                 .name = "CV " + juce::String(static_cast<int>(n) + 1) + " place",
                                 .value = juce::String(juce::roundToInt(100.0 * place_of(outputs_[n])))
                                          + "% of the span",
                                 .bounds = bounds_of(n).removeFromBottom(11)});
            }
        }
        return parts;
    }

private:
    static juce::String text_of(const Output& output)
    {
        return output.volts ? volts_text(*output.volts) : juce::String("off");
    }
    [[nodiscard]] juce::Rectangle<int> bounds_of(std::size_t n) const
    {
        return {0, static_cast<int>(n) * pitch(), getWidth(), pitch()};
    }

    [[nodiscard]] int pitch() const { return large_ ? cv_pitch_in_perform : cv_pitch; }

    // Where the voltage is within the span set for it, from -1 to 1.
    static double place_of(const Output& output)
    {
        return output.span > 0.0 ? std::clamp(output.volts.value_or(0.0) / output.span, -1.0, 1.0)
                                 : 0.0;
    }

    // That place as a bar, with 0 V marked.
    static void paint_bar(juce::Graphics& g, juce::Rectangle<float> bar, const Output& output)
    {
        g.setColour(parts::to_juce(look::well));
        g.fillRect(bar);
        const float end = bar.getCentreX()
                          + static_cast<float>(place_of(output)) * bar.getWidth() / 2.0F;
        g.setColour(parts::to_juce(output.clipping ? look::warning : look::meter));
        g.fillRect(juce::Rectangle<float>::leftTopRightBottom(
            std::min(bar.getCentreX(), end), bar.getY(), std::max(bar.getCentreX(), end),
            bar.getBottom()));
        g.setColour(parts::to_juce(look::ink));
        g.fillRect(bar.getCentreX() - 0.5F, bar.getY() - 1.0F, 1.0F, bar.getHeight() + 2.0F);
    }
    void paint_large(juce::Graphics& g, juce::Rectangle<float> row, const juce::String& number,
                     const Output& output) const
    {
        paint_bar(g, row.removeFromBottom(11.0F).reduced(5.0F, 3.0F), output);
        row.reduce(5.0F, 1.0F);
        g.setFont(parts::font(14.0F));
        g.setColour(parts::to_juce(look::muted));
        g.drawText(number, row.removeFromLeft(13.0F), juce::Justification::centredLeft, false);
        const auto figure = parts::font(17.0F, parts::Weight::bold);
        // The unit where there is room for it.
        auto volts = text_of(output);
        if (!open_ && output.volts) {
            volts = volts.upToFirstOccurrenceOf(" ", false, false);
        }
        auto place = row.removeFromRight(std::min(row.getWidth(),
                                                  parts::width_of(volts, figure)
                                                      + (output.clipping ? 18.0F : 4.0F)));
        if (output.clipping) {
            g.setColour(parts::to_juce(look::warning));
            g.fillRoundedRectangle(place, 2.0F);
            parts::paint_warning(g, place.withWidth(13.0F).withSizeKeepingCentre(9.0F, 9.0F),
                                 look::ink_on_light);
        }
        g.setColour(parts::to_juce(output.clipping ? look::ink_on_light : look::ink));
        g.setFont(figure);
        g.drawText(volts, place.withTrimmedRight(2.0F), juce::Justification::centredRight, false);
        if (open_) {
            g.setColour(parts::to_juce(look::ink));
            g.setFont(parts::font(15.0F));
            g.drawText(output.name, row.withTrimmedLeft(6.0F), juce::Justification::centredLeft,
                       true);
        }
    }

    std::vector<Output> outputs_;
    bool open_ = false;
    bool large_ = false;
};

// ---- The browser's --------------------------------------------------------------------------

// Opens the browser from the folded panel.
class LeftPanel::Glass final : public juce::Button {
public:
    Glass() : juce::Button({})
    {
        setTitle("Open the browser");
        setTooltip("Sounds, Devices, plugins, presets and grooves (Ctrl+Alt+B)");
        keep_focus_away(*this);
    }

private:
    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        parts::paint_shape(g, getLocalBounds().toFloat(), look::button(false));
        const auto centre = getLocalBounds().toFloat().getCentre();
        juce::Path glass;
        glass.addEllipse(juce::Rectangle<float>(9.0F, 9.0F).withCentre(centre.translated(-1.5F, -1.5F)));
        glass.startNewSubPath(centre.translated(2.0F, 2.0F));
        glass.lineTo(centre.translated(6.0F, 6.0F));
        g.setColour(parts::to_juce(over || down ? look::live : look::ink));
        g.strokePath(glass, juce::PathStrokeType(1.8F));
    }
};

// The right edge of the open browser, which makes it wider and narrower.
class LeftPanel::Edge final : public juce::Component {
public:
    Edge()
    {
        setTitle("Width of the browser");
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
    }
    std::function<void(int x)> on_dragged; // to there in the panel

private:
    void paint(juce::Graphics& g) override
    {
        g.setColour(parts::to_juce(look::edge));
        g.fillRoundedRectangle(getLocalBounds().toFloat().withSizeKeepingCentre(2.0F, 28.0F), 1.0F);
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (on_dragged) {
            on_dragged(getX() + event.x);
        }
    }
};

// ---- The panel --------------------------------------------------------------------------

LeftPanel::LeftPanel(ModulationModel& model, const engine::Engine& engine,
                     std::function<std::vector<engine::CvOutput>()> cv_outputs)
    : model_(model), engine_(engine), cv_outputs_(std::move(cv_outputs)),
      glass_(std::make_unique<Glass>()), edge_(std::make_unique<Edge>()),
      cv_(std::make_unique<CvList>())
{
    for (juce::Button* const tab : std::initializer_list<juce::Button*>{&cv_tab_, &browser_tab_}) {
        tab->onClick = [this, browser = tab == &browser_tab_] {
            if (on_browser) {
                on_browser(browser);
            }
        };
        addChildComponent(tab);
    }
    glass_->onClick = browser_tab_.onClick;
    edge_->on_dragged = [this](int x) {
        if (on_width_dragged) {
            on_width_dragged(x);
        }
    };
    addChildComponent(*glass_);
    addChildComponent(*edge_);
    fold_.setMouseClickGrabsKeyboardFocus(false);
    fold_.onClick = [this] {
        if (on_fold) {
            on_fold();
        }
    };
    addAndMakeVisible(fold_);
    viewport_.setViewedComponent(&list_, false);
    cv_viewport_.setViewedComponent(cv_.get(), false);
    for (juce::Viewport* const viewport : {&viewport_, &cv_viewport_}) {
        viewport->setScrollBarThickness(scroll_bar_width);
        addAndMakeVisible(viewport);
    }
    show_open(false);
    startTimerHz(refreshes_per_second);
    set_refresh_ms(*this, 1000 / refreshes_per_second);
}

LeftPanel::~LeftPanel()
{
    stopTimer();
}

void LeftPanel::show_open(bool open)
{
    open_ = open;
    fold_.show("left panel", !open);
    for (juce::Viewport* const viewport : {&viewport_, &cv_viewport_}) {
        // Folded, there is no room for a bar; the wheel still scrolls it.
        viewport->setScrollBarsShown(open, false, true, false);
    }
    sync();
    resized();
    repaint();
}

void LeftPanel::add_browser(juce::Component& browser)
{
    browser_ = &browser;
    addChildComponent(browser);
    edge_->toFront(false);
    resized();
}

void LeftPanel::show_browser(bool shown)
{
    browser_shown_ = shown && browser_ != nullptr;
    cv_tab_.setToggleState(!browser_shown_, juce::dontSendNotification);
    browser_tab_.setToggleState(browser_shown_, juce::dontSendNotification);
    resized();
    repaint();
}

void LeftPanel::show_large(bool large)
{
    if (std::exchange(large_, large) != large) {
        sync();
        resized();
    }
}

void LeftPanel::show_jacks(bool jacks)
{
    jacks_ = jacks;
    sync();
}

std::vector<LeftPanel::SourceJack> LeftPanel::jacks() const
{
    std::vector<SourceJack> all;
    const auto area = viewport_.getBounds();
    for (std::size_t g = 0; g < groups_.size() && g < rows_.size(); ++g) {
        for (std::size_t n = 0; n < groups_[g].items.size() && n < rows_[g].size(); ++n) {
            const auto& item = groups_[g].items[n];
            const auto& row = *rows_[g][n];
            const juce::Component& shown =
                row.isVisible() ? static_cast<const juce::Component&>(row) : *heads_[g];
            const auto at = getLocalPoint(
                &shown, juce::Point<int>(shown.getWidth() - jack_width / 2, shown.getHeight() / 2));
            all.push_back({.source = item.source,
                           .name = item.name,
                           .tag = item.tag,
                           .kind = item.kind,
                           .at = {at.x, std::clamp(at.y, area.getY(), area.getBottom())},
                           .in_sight = row.isVisible() && viewport_.isVisible() && area.contains(at)});
        }
    }
    return all;
}

void LeftPanel::scroll(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    viewport_.mouseWheelMove(event.getEventRelativeTo(&viewport_), wheel);
}

void LeftPanel::timerCallback()
{
    sync();
}

void LeftPanel::sync()
{
    const ModulationModel::View view = model_.view();
    groups_ = model_.source_groups(view);
    std::string structure;
    for (const auto& group : groups_) {
        structure += "|" + std::to_string(static_cast<int>(group.kind)) + group.of;
        for (const auto& item : group.items) {
            structure += "," + item.tag;
        }
    }
    if (structure != structure_) {
        structure_ = std::move(structure);
        rebuild();
    }
    for (std::size_t g = 0; g < groups_.size(); ++g) {
        for (std::size_t n = 0; n < groups_[g].items.size(); ++n) {
            const auto& item = groups_[g].items[n];
            rows_[g][n]->show(item, view.selected == item.source, open_, jacks_);
        }
    }
    std::vector<CvList::Output> outputs;
    for (const engine::CvOutput& output : cv_outputs_()) {
        outputs.push_back({.name = utf8(output.name),
                           .span = output.span_volts,
                           .volts = engine_.cv_volts(output.channel),
                           .clipping = engine_.cv_clipping(output.channel)});
    }
    if (cv_->show(std::move(outputs), open_, large_)) {
        resized();
        repaint();
    }
}

void LeftPanel::rebuild()
{
    heads_.clear();
    rows_.clear();
    for (const auto& group : groups_) {
        const Kind kind = group.kind;
        GroupHead& head =
            *heads_.emplace_back(std::make_unique<GroupHead>(kind, group.target.has_value()));
        head.fold.of = kind == Kind::project ? juce::String() : utf8(group.of);
        head.fold.setToggleState(folded(kind), juce::dontSendNotification);
        head.fold.onClick = [this, kind, &fold = head.fold] {
            bool& now = folded_[static_cast<std::size_t>(kind)];
            now = !now;
            fold.setToggleState(now, juce::dontSendNotification);
            layout_sources();
        };
        head.add.onClick = [this, kind, &add = head.add] { show_add_menu(kind, add); };
        list_.addChildComponent(head);
        auto& rows = rows_.emplace_back();
        for (const auto& item : group.items) {
            SourceRow& row = *rows.emplace_back(std::make_unique<SourceRow>());
            row.onClick = [this, source = item.source] {
                model_.select(source);
                if (on_select) {
                    on_select(source);
                }
            };
            row.on_menu = [this, item, &row] { show_source_menu(item, row); };
            list_.addChildComponent(row);
        }
    }
    layout_sources();
}

void LeftPanel::show_source_menu(const ModulationModel::SourceItem& source, juce::Component& at)
{
    const juce::Component::SafePointer<LeftPanel> self(this);
    juce::PopupMenu menu;
    menu.addSectionHeader(utf8(source.tag) + "  " + utf8(source.name));
    menu.addItem("Map", [self, which = source.source] {
        if (self != nullptr) {
            self->model_.select(which);
            self->model_.start_mapping(which);
        }
    });
    const auto* const id = std::get_if<engine::ModuleOutput>(&source.source);
    if (id != nullptr && source.target) {
        menu.addItem("Remove", [self, target = *source.target, which = id->module] {
            if (self != nullptr) {
                const std::string said = self->model_.remove_modulator(target, which);
                if (self != nullptr && self->on_message) {
                    self->on_message(said);
                }
            }
        });
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&at));
}

void LeftPanel::show_add_menu(Kind group, juce::Component& at)
{
    const auto found =
        std::ranges::find(groups_, group, &ModulationModel::SourceGroup::kind);
    if (found == groups_.end() || !found->target) {
        return;
    }
    juce::PopupMenu menu;
    add_modulator_items(menu, *this, model_, *found->target, [this](const std::string& said) {
        if (on_message) {
            on_message(said);
        }
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&at));
}

void LeftPanel::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    g.setColour(parts::to_juce(look::line));
    g.fillRect(getLocalBounds().removeFromRight(1));
    g.setFont(parts::font(open_ ? 14.0F : look::smallest_text, parts::Weight::semi_bold));
    if (cv_viewport_.isVisible()) {
        const auto title = juce::Rectangle<int>(0, cv_viewport_.getY() - cv_title_height,
                                                getWidth() - 1, cv_title_height);
        g.setColour(parts::to_juce(look::line));
        g.fillRect(title.withHeight(1).reduced(8, 0));
        g.setColour(parts::to_juce(open_ ? look::ink : look::muted));
        g.drawText(open_ ? "Hardware CV outs" : "CV", open_ ? title.withTrimmedLeft(10) : title,
                   open_ ? juce::Justification::centredLeft : juce::Justification::centred);
    }
}

void LeftPanel::resized()
{
    auto area = getLocalBounds().withTrimmedRight(1);
    auto header = area.removeFromTop(header_height).reduced(6, 6);
    fold_.setBounds(header.removeFromRight(fold_size).withHeight(fold_size));
    for (juce::Button* const tab : std::initializer_list<juce::Button*>{&cv_tab_, &browser_tab_}) {
        tab->setVisible(open_ && browser_ != nullptr);
        tab->setBounds(header.removeFromLeft(tab == &cv_tab_ ? 44 : 78));
        header.removeFromLeft(3);
    }
    const bool browses = open_ && browser_shown_;
    glass_->setVisible(!open_ && browser_ != nullptr);
    if (glass_->isVisible()) {
        glass_->setBounds(area.removeFromTop(fold_size + 6)
                              .withSizeKeepingCentre(fold_size, fold_size));
    }
    edge_->setVisible(browses);
    edge_->setBounds(getLocalBounds().removeFromRight(6));
    viewport_.setVisible(!browses);
    if (browser_ != nullptr) {
        browser_->setVisible(browses);
        browser_->setBounds(area);
    }
    if (browses) {
        cv_viewport_.setVisible(false);
        return;
    }
    area = open_ ? area.withTrimmedLeft(8).withTrimmedRight(4) : area.reduced(4, 0);
    // The CV outputs have the room they want, up to half of it.
    const int wanted = cv_->wanted_height();
    cv_viewport_.setVisible(wanted != 0);
    if (wanted != 0) {
        area.removeFromBottom(4);
        cv_viewport_.setBounds(area.removeFromBottom(std::min(wanted, area.getHeight() / 2)));
        area.removeFromBottom(cv_title_height);
        cv_->setSize(std::max(0, cv_viewport_.getWidth() - (open_ ? scroll_bar_width : 0)), wanted);
    }
    viewport_.setBounds(area);
    layout_sources();
}

void LeftPanel::layout_sources()
{
    const int width = std::max(0, viewport_.getWidth() - (open_ ? scroll_bar_width : 0));
    int y = 0;
    for (std::size_t g = 0; g < heads_.size(); ++g) {
        heads_[g]->setVisible(open_);
        if (open_) {
            heads_[g]->setBounds(0, y, width, head_height);
            y += head_height;
        }
        // The strip shows the tags of all of them.
        const bool shown = !open_ || !folded(groups_[g].kind);
        for (const auto& row : rows_[g]) {
            row->setVisible(shown);
            if (shown) {
                row->setBounds(0, y, width, row_pitch);
                y += row_pitch;
            }
        }
        y += open_ || !rows_[g].empty() ? group_gap : 0;
    }
    list_.setSize(width, y);
}

} // namespace evenflow::app
