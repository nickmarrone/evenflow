// SPDX-License-Identifier: AGPL-3.0-or-later

#include "scope_panel.hpp"

#include "keyboard_focus.hpp"
#include "painted_parts.hpp"
#include "part_keys.hpp"
#include "parts.hpp"
#include "source_tags.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace evenflow::app {

namespace {

constexpr int polls_per_second = 30;
constexpr int head_height = 38;
constexpr int rows_width = 142;
constexpr int margin = 10;
constexpr double most_volts = 10.0;

// Each trace has its own dashes, as two can have one colour, or a user see none.
bool is_drawn(std::size_t trace, int x)
{
    switch (trace) {
    case 1: return x % 5 < 3;
    case 2: return x % 14 < 10;
    case 3: return x % 18 < 9 || (x % 18 >= 12 && x % 18 < 15);
    default: return true;
    }
}

juce::String time_text(double seconds)
{
    return seconds < 1.0 ? juce::String(seconds * 1000.0, seconds < 0.01 ? 2 : 1) + " ms"
                         : juce::String(seconds, 3) + " s";
}

} // namespace

// ---- The picture ------------------------------------------------------------------------

class ScopePanel::Picture final : public juce::Component,
                                  public juce::SettableTooltipClient,
                                  public PaintsParts {
public:
    explicit Picture(ScopePanel& panel) : panel_(panel)
    {
        setTitle("Scope picture");
        setTooltip("With Hold, the pointer reads the time and the voltage, and a drag what is "
                   "between two places. The mark at the left is where a sweep starts");
        setWantsKeyboardFocus(true);
        setMouseClickGrabsKeyboardFocus(false);
    }
    void fit(bool on)
    {
        fits_ = on;
        repaint();
    }
    // What the pointer reads (TOOL-64).
    [[nodiscard]] juce::String reading() const
    {
        const ScopeModel& model = panel_.watch_.picture();
        if (!model.holds()) {
            return {};
        }
        if (!at_) {
            return "Point at the picture to read it";
        }
        juce::String text = from_ ? time_text(std::abs(model.seconds_at(*at_)
                                                       - model.seconds_at(*from_)))
                                        + " between"
                                  : time_text(model.seconds_at(*at_));
        for (std::size_t trace = 0; trace < engine::scope_traces; ++trace) {
            const auto now = model.volts_at(trace, *at_);
            const auto before = from_ ? model.volts_at(trace, *from_) : std::optional(0.0);
            if (panel_.labels_[trace] && now && before) {
                text << "   " << utf8(panel_.labels_[trace]->tag) << " "
                     << utf8(from_ ? juce::String(*now - *before, 2).toStdString() + " V"
                                   : panel_.value_of(trace, *now));
            }
        }
        return text;
    }
    void forget_places()
    {
        at_.reset();
        from_.reset();
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = plot();
        g.setColour(parts::to_juce(look::well));
        g.fillRect(area);
        g.setFont(parts::font(look::smallest_text));
        for (int volts = -10; volts <= 10; volts += 5) {
            const float y = y_of(volts, {});
            g.setColour(parts::to_juce(volts == 0 ? look::edge : look::line));
            g.fillRect(area.getX(), y, area.getWidth(), 1.0F);
            if (!fits_) {
                g.setColour(parts::to_juce(look::muted));
                g.drawText((volts > 0 ? "+" : "") + juce::String(volts),
                           juce::Rectangle<float>(0.0F, y - 7.0F, area.getX() - 5.0F, 14.0F),
                           juce::Justification::centredRight, false);
            }
        }
        paint_time(g, area);

        const ScopeModel& model = panel_.watch_.picture();
        const auto wide = static_cast<std::size_t>(std::max(1.0F, area.getWidth()));
        for (std::size_t trace = 0; trace < engine::scope_traces; ++trace) {
            if (!panel_.labels_[trace]) {
                continue;
            }
            const auto extent = fits_ ? model.extent(trace) : std::nullopt;
            g.setColour(parts::to_juce(look::source_colour(panel_.labels_[trace]->kind)));
            const auto columns = model.columns(trace, wide);
            for (std::size_t x = 0; x < columns.size(); ++x) {
                if (!columns[x]) {
                    continue;
                }
                const float top = y_of(static_cast<double>(columns[x]->high), extent);
                const float bottom = y_of(static_cast<double>(columns[x]->low), extent);
                if (bottom - top < 3.0F && !is_drawn(trace, static_cast<int>(x))) {
                    continue;
                }
                g.fillRect(area.getX() + static_cast<float>(x), top - 0.9F, 1.0F,
                           bottom - top + 1.8F);
            }
        }
        if (const auto front = model.front()) {
            g.setColour(parts::to_juce(look::muted));
            g.fillRect(area.getX() + static_cast<float>(*front) * area.getWidth(), area.getY(),
                       1.0F, area.getHeight());
        }
        if (const auto& trigger = model.trigger()) {
            const float y = y_of(trigger->volts, fits_ ? model.extent(trigger->trace) : std::nullopt);
            juce::Path mark;
            mark.addTriangle(area.getX(), y - 5.0F, area.getX(), y + 5.0F, area.getX() + 7.0F, y);
            g.setColour(parts::to_juce(look::ink));
            g.fillPath(mark);
        }
        if (model.holds()) {
            g.setColour(parts::to_juce(look::live));
            for (const auto& place : {from_, at_}) {
                if (place) {
                    g.fillRect(area.getX() + static_cast<float>(*place) * area.getWidth(),
                               area.getY(), 1.0F, area.getHeight());
                }
            }
        }
    }
    [[nodiscard]] std::vector<PaintedPart> painted_parts() const override
    {
        const ScopeModel& model = panel_.watch_.picture();
        std::vector<PaintedPart> all;
        if (const auto& trigger = model.trigger()) {
            const float y = y_of(trigger->volts, fits_ ? model.extent(trigger->trace) : std::nullopt);
            all.push_back({.role = "start",
                           .name = "Start voltage",
                           .value = juce::String(trigger->volts, 1) + " V",
                           .bounds = juce::Rectangle<int>(10, 12).withCentre(
                               {juce::roundToInt(plot().getX()) + 4, juce::roundToInt(y)})});
        }
        return all;
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        if (panel_.watch_.picture().holds()) {
            from_.reset();
            at_ = across(event.position.x);
            told();
        }
    }
    void mouseDown(const juce::MouseEvent& event) override
    {
        moves_start_ = std::ranges::any_of(painted_parts(), [&event](const PaintedPart& part) {
            return part.bounds.expanded(3).contains(event.getPosition());
        });
        if (!moves_start_ && panel_.watch_.picture().holds()) {
            from_ = across(event.position.x);
            at_ = from_;
            told();
        }
    }
    void mouseDrag(const juce::MouseEvent& event) override
    {
        const ScopeModel& model = panel_.watch_.picture();
        if (moves_start_) {
            if (auto trigger = model.trigger()) {
                trigger->volts = volts_at(event.position.y,
                                          fits_ ? model.extent(trigger->trace) : std::nullopt);
                panel_.watch_.set_trigger(trigger);
                repaint();
            }
        } else if (model.holds()) {
            at_ = across(event.position.x);
            told();
        }
    }
    void mouseUp(const juce::MouseEvent&) override
    {
        if (from_ == at_) {
            from_.reset();
        }
    }
    // The arrows move the place that is read, and with Shift from where it is.
    bool keyPressed(const juce::KeyPress& key) override
    {
        const auto way = arrow_of(key);
        if (!way || way->x == 0 || !panel_.watch_.picture().holds()) {
            return false;
        }
        const double now = at_.value_or(0.5);
        if (!key.getModifiers().isShiftDown()) {
            from_.reset();
        } else if (!from_) {
            from_ = now;
        }
        at_ = std::clamp(now + 0.01 * way->x, 0.0, 1.0);
        told();
        return true;
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return handler_for_parts(*this, [this] { return reading(); });
    }

private:
    [[nodiscard]] juce::Rectangle<float> plot() const
    {
        return getLocalBounds().toFloat().withTrimmedLeft(30.0F).withTrimmedBottom(18.0F).withTrimmedTop(
            4.0F);
    }
    using Extent = std::optional<ScopeModel::Column>;
    // The volts at the bottom and at the top.
    [[nodiscard]] static std::pair<double, double> ends_of(const Extent& extent)
    {
        if (!extent) {
            return {-most_volts, most_volts};
        }
        const auto low = static_cast<double>(extent->low);
        const auto high = static_cast<double>(extent->high);
        const double room = std::max(0.05, 0.1 * (high - low));
        return {low - room, high + room};
    }
    [[nodiscard]] float y_of(double volts, const Extent& extent) const
    {
        const auto area = plot();
        const auto [low, high] = ends_of(extent);
        const double down = std::clamp((high - volts) / (high - low), 0.0, 1.0);
        return area.getY() + static_cast<float>(down) * area.getHeight();
    }
    [[nodiscard]] double volts_at(float y, const Extent& extent) const
    {
        const auto area = plot();
        const auto [low, high] = ends_of(extent);
        const double down =
            std::clamp(static_cast<double>((y - area.getY()) / area.getHeight()), 0.0, 1.0);
        return std::round((high - down * (high - low)) * 10.0) / 10.0;
    }
    [[nodiscard]] double across(float x) const
    {
        const auto area = plot();
        return std::clamp(static_cast<double>((x - area.getX()) / area.getWidth()), 0.0, 1.0);
    }
    void paint_time(juce::Graphics& g, juce::Rectangle<float> area) const
    {
        const ScopeModel& model = panel_.watch_.picture();
        const auto* const beats = std::get_if<engine::ScopeTicks>(&model.span());
        constexpr int parts = 4;
        for (int n = 0; n <= parts; ++n) {
            const float x = area.getX() + area.getWidth() * static_cast<float>(n) / parts;
            g.setColour(parts::to_juce(look::line));
            g.fillRect(x, area.getY(), 1.0F, area.getHeight());
            const double part = static_cast<double>(n) / parts;
            const juce::String text =
                beats != nullptr
                    ? juce::String(part * static_cast<double>(beats->ticks)
                                       / static_cast<double>(engine::ticks_per_quarter_note),
                                   2)
                              .trimCharactersAtEnd("0")
                              .trimCharactersAtEnd(".")
                          + (n == parts ? " beats" : "")
                    : time_text(std::get<engine::ScopeSeconds>(model.span()).seconds * part);
            const auto under = juce::Rectangle<float>(80.0F, 16.0F)
                                   .withCentre({x, area.getBottom() + 10.0F})
                                   .constrainedWithin(getLocalBounds().toFloat());
            g.setColour(parts::to_juce(look::muted));
            g.setFont(parts::font(look::smallest_text));
            g.drawText(n == 0 ? juce::String("0") : text, under,
                       n == 0       ? juce::Justification::centredLeft
                       : n == parts ? juce::Justification::centredRight
                                    : juce::Justification::centred,
                       false);
        }
    }
    void told()
    {
        repaint();
        panel_.refresh();
        if (auto* const handler = getAccessibilityHandler()) {
            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
        }
    }

    ScopePanel& panel_;
    bool fits_ = false;
    bool moves_start_ = false;
    std::optional<double> at_; // that is read, from 0 to 1 across
    std::optional<double> from_;
};

// ---- A trace ----------------------------------------------------------------------------

class ScopePanel::Row final : public juce::Button {
public:
    Row(ScopePanel& panel, std::size_t trace)
        : juce::Button("Trace " + juce::String(trace + 1)), trace_(trace)
    {
        setTitle("Trace " + juce::String(trace + 1));
        setTooltip("What this trace shows; click for more");
        keep_focus_away(*this);
        onClick = [&panel, trace] { panel.show_row_menu(trace); };
    }
    void show(const std::optional<Label>& label, const juce::String& value, bool follows, bool offered)
    {
        const juce::String words =
            (label ? utf8(label->tag + " " + label->name) + ": " + value : juce::String());
        if (words != getButtonText() || follows != follows_ || offered != offered_) {
            label_ = label;
            value_ = value;
            follows_ = follows;
            offered_ = offered;
            setButtonText(words);
            repaint();
        }
    }
    void paintButton(juce::Graphics& g, bool over, bool) override
    {
        const auto area = getLocalBounds().toFloat();
        g.setColour(parts::to_juce(label_ || offered_ ? look::field : look::ground));
        g.fillRoundedRectangle(area, 3.0F);
        if (over || offered_ || !label_) {
            g.setColour(parts::to_juce(offered_ || over ? look::ink : look::edge));
            g.drawRoundedRectangle(area.reduced(0.75F), 3.0F, offered_ ? 2.0F : 1.0F);
        }
        g.setFont(parts::font());
        if (!label_) {
            g.setColour(parts::to_juce(look::muted));
            g.drawText(follows_ ? "What is selected" : "Drag a jack here", getLocalBounds(),
                       juce::Justification::centred, true);
            return;
        }
        auto inside = getLocalBounds().reduced(6, 4);
        auto top = inside.removeFromTop(inside.getHeight() / 2);
        TagChip::paint(g, top.removeFromLeft(28).withSizeKeepingCentre(28, 19).toFloat(), label_->kind,
                       utf8(label_->tag));
        top.removeFromLeft(6);
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        g.drawText(utf8(label_->name), top, juce::Justification::centredLeft, true);
        const auto line = inside.removeFromLeft(28);
        g.setColour(parts::to_juce(look::source_colour(label_->kind)));
        for (int x = 0; x < line.getWidth(); ++x) {
            if (is_drawn(trace_, x)) {
                g.fillRect(line.getX() + x, line.getCentreY() - 1, 1, 2);
            }
        }
        inside.removeFromLeft(6);
        g.setColour(parts::to_juce(look::ink));
        g.setFont(parts::font());
        g.drawText(value_ + (follows_ ? "  (selected)" : ""), inside,
                   juce::Justification::centredLeft, true);
    }

private:
    std::size_t trace_;
    std::optional<Label> label_;
    juce::String value_;
    bool follows_ = false;
    bool offered_ = false;
};

// ---- The panel --------------------------------------------------------------------------

ScopePanel::ScopePanel(ProjectSession& session, engine::Engine& engine,
                       ModulationModel& modulation,
                       std::function<std::vector<std::string>()> outputs)
    : session_(session), modulation_(modulation), patch_(session, modulation),
      outputs_(std::move(outputs)), watch_(session.editor(), engine),
      picture_(std::make_unique<Picture>(*this))
{
    setTitle("Scope");
    span_.setTitle("Scope time");
    span_.setTooltip("How much time goes across");
    span_.on_choice = [this] {
        const auto all = spans();
        const int chosen = span_.getSelectedId() - 1;
        if (chosen >= 0 && chosen < static_cast<int>(all.size())) {
            watch_.set_span(all[static_cast<std::size_t>(chosen)].second);
        }
    };
    volts_.setTitle("Scope volts");
    volts_.setTooltip("What goes from the bottom to the top");
    volts_.addItemList({utf8("\u00b110 V"), "Fitted"}, 1);
    volts_.setSelectedId(1, juce::dontSendNotification);
    volts_.on_choice = [this] { picture_->fit(volts_.getSelectedId() == 2); };
    starts_.setTitle("Scope starts");
    starts_.setTooltip("What a sweep starts with: when that signal rises through the voltage of "
                       "the mark at the left, so that a shape that repeats stands still");
    starts_.on_choice = [this] {
        const int chosen = starts_.getSelectedId() - 2;
        if (chosen < 0) {
            watch_.set_trigger(std::nullopt);
            return;
        }
        const auto trace = static_cast<std::size_t>(chosen);
        const auto& before = watch_.settings().trigger;
        watch_.set_trigger(engine::ScopeTrigger{.trace = trace,
                                                .volts = before ? before->volts : 1.0});
    };
    hold_.setTitle("Hold the Scope");
    hold_.setTooltip("Stops the picture, to read it");
    hold_.onClick = [this] {
        const bool on = !watch_.picture().holds();
        watch_.picture().hold(on);
        picture_->forget_places();
        refresh();
        picture_->repaint();
    };
    close_.setButtonText(utf8("\u2715"));
    close_.setTitle("Close the Scope");
    close_.onClick = [this] { open(false); };
    reading_.setTitle("Scope reading");
    reading_.setFont(parts::font());
    reading_.setInterceptsMouseClicks(false, false);
    for (std::size_t trace = 0; trace < rows_.size(); ++trace) {
        rows_[trace] = std::make_unique<Row>(*this, trace);
        addAndMakeVisible(*rows_[trace]);
    }
    for (juce::Component* const part :
         std::initializer_list<juce::Component*>{&span_, &volts_, &starts_, &hold_, &close_}) {
        keep_focus_away(*part);
        addAndMakeVisible(*part);
    }
    addAndMakeVisible(reading_);
    addAndMakeVisible(*picture_);
    setSize(width, height);
}

ScopePanel::~ScopePanel() = default;

void ScopePanel::open(bool on)
{
    if (on == watch_.is_open()) {
        return;
    }
    watch_.open(on);
    if (on) {
        if (!placed_ && getParentComponent() != nullptr) {
            setTopLeftPosition((getParentWidth() - getWidth()) / 2, 96);
            placed_ = true;
        }
        keep_in_sight();
        refresh();
        startTimerHz(polls_per_second);
    } else {
        stopTimer();
        watch_.picture().hold(false);
    }
    setVisible(on);
    if (on_open) {
        on_open(on);
    }
}

void ScopePanel::show(const engine::ScopeSignal& signal)
{
    open(true);
    const std::size_t trace = watch_.show(signal);
    as_note_[trace] = label_of(signal).pitch;
    refresh();
}

void ScopePanel::offer(bool on)
{
    if (on != offered_) {
        offered_ = on;
        refresh();
    }
}

void ScopePanel::keep_in_sight()
{
    if (const juce::Component* const over = getParentComponent()) {
        if (!over->getLocalBounds().isEmpty()) {
            setBounds(juce::Rectangle<int>(width, height)
                          .withPosition(getPosition())
                          .constrainedWithin(over->getLocalBounds()));
        }
    }
}

ScopePanel::Label ScopePanel::label_of(const engine::ScopeSignal& signal) const
{
    const engine::Project& project = session_.project();
    const auto of_source = [&](const engine::ModulationSource& source) {
        Label label{.tag = modulation_.tag_of(source),
                    .name = modulation_.name_of(source),
                    .kind = modulation_.kind_of(source),
                    .gate = patch_.signal_of(source) == CvPatchModel::Signal::gate};
        if (const auto* const output = std::get_if<engine::ModuleOutput>(&source)) {
            const engine::Modulator* const module = project.find_modulator(output->module);
            label.pitch =
                module != nullptr && CvPatchModel::is_pitch(module->kind, output->output);
        }
        return label;
    };
    if (const auto* const source = std::get_if<engine::ModulationSource>(&signal)) {
        return of_source(*source);
    }
    if (const auto* const id = std::get_if<engine::AmountId>(&signal)) {
        const auto amount =
            std::ranges::find(project.amounts(), *id, &engine::ModulationAmount::id);
        if (amount == project.amounts().end()) {
            return {.tag = "?", .name = "Removed cable"};
        }
        Label label = of_source(amount->source);
        label.name = "to " + modulation_.destination_name(amount->destination);
        return label;
    }
    return {.tag = "CV", .name = std::get<std::string>(signal)};
}

std::string ScopePanel::value_of(std::size_t trace, double volts) const
{
    if (as_note_[trace]) {
        return note_of_volts(volts);
    }
    if (labels_[trace] && labels_[trace]->gate) {
        return volts > 1.0 ? "on" : "off";
    }
    return juce::String(volts, 2).toStdString() + " V";
}

std::vector<std::pair<juce::String, engine::ScopeSpan>> ScopePanel::spans() const
{
    std::vector<std::pair<juce::String, engine::ScopeSpan>> all;
    for (const double seconds :
         {0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 30.0}) {
        all.emplace_back(seconds < 1.0 ? juce::String(juce::roundToInt(seconds * 1000.0)) + " ms"
                                       : juce::String(juce::roundToInt(seconds)) + " s",
                         engine::ScopeSeconds{seconds});
    }
    for (const int beats : {1, 2}) {
        all.emplace_back(juce::String(beats) + (beats == 1 ? " beat" : " beats"),
                         engine::ScopeTicks{beats * engine::ticks_per_quarter_note});
    }
    const engine::Tick bar = session_.project().time_signature().ticks_per_bar();
    for (const int bars : {1, 2, 4, 8}) {
        if (bars * bar <= engine::ScopeTicks::most) {
            all.emplace_back(juce::String(bars) + (bars == 1 ? " bar" : " bars"),
                             engine::ScopeTicks{bars * bar});
        }
    }
    return all;
}

void ScopePanel::timerCallback()
{
    if (ticks_++ % 6 == 0 && watch_.settings().follows) {
        const auto selected = modulation_.view().selected;
        watch_.select(selected ? std::optional<engine::ScopeSignal>(*selected) : std::nullopt);
    }
    watch_.tick();
    refresh();
    picture_->repaint();
}

void ScopePanel::refresh()
{
    const engine::ScopeSettings& settings = watch_.settings();
    const ScopeModel& model = watch_.picture();
    std::optional<std::size_t> free;
    for (std::size_t trace = 0; trace < engine::scope_traces; ++trace) {
        if (!settings.signals[trace] && !free) {
            free = trace;
        }
    }
    juce::StringArray starts{"Runs freely"};
    std::vector<int> barred;
    for (std::size_t trace = 0; trace < engine::scope_traces; ++trace) {
        const auto& signal = settings.signals[trace];
        labels_[trace] = signal && watch_.shows(trace) ? std::optional(label_of(*signal))
                                                       : std::nullopt;
        const auto now = model.volts_at(trace, model.front().value_or(1.0));
        rows_[trace]->show(labels_[trace], now ? utf8(value_of(trace, *now)) : juce::String("..."),
                           settings.follows == trace,
                           offered_ && trace == free.value_or(engine::scope_traces - 1));
        if (!labels_[trace]) {
            barred.push_back(static_cast<int>(trace) + 2);
        }
    }
    for (std::size_t trace = 0; trace < engine::scope_traces; ++trace) {
        const juce::String number = "trace " + juce::String(trace + 1);
        const auto& label = labels_[trace];
        const auto has_its_tag = [&label](const auto& other) {
            return other && other->tag == label->tag;
        };
        starts.add("Starts: "
                   + (!label ? number
                      : std::ranges::count_if(labels_, has_its_tag) > 1
                          ? utf8(label->tag) + ", " + number
                          : utf8(label->tag)));
    }
    (void)starts_.offer(starts, settings.trigger ? static_cast<int>(settings.trigger->trace) + 2 : 1,
                        barred);
    const auto all = spans();
    juce::StringArray names;
    int chosen = 0;
    for (std::size_t n = 0; n < all.size(); ++n) {
        names.add(all[n].first);
        if (all[n].second == settings.span) {
            chosen = static_cast<int>(n) + 1;
        }
    }
    (void)span_.offer(names, chosen);
    hold_.setToggleState(model.holds(), juce::dontSendNotification);
    reading_.setText(picture_->reading(), juce::dontSendNotification);
}

void ScopePanel::show_row_menu(std::size_t trace)
{
    const juce::Component::SafePointer<ScopePanel> self(this);
    const auto act = [self](auto&& what) {
        return [self, what] {
            if (self != nullptr) {
                what(*self);
                self->refresh();
            }
        };
    };
    juce::PopupMenu menu;
    const bool follows = watch_.settings().follows == trace;
    menu.addItem("Follow What Is Selected", true, follows,
                 act([trace, follows](ScopePanel& panel) {
                     panel.watch_.follow(follows ? std::nullopt : std::optional(trace));
                 }));
    juce::PopupMenu outputs;
    for (const std::string& name : outputs_()) {
        outputs.addItem(utf8(name), act([trace, name](ScopePanel& panel) {
                            panel.watch_.show(trace, name);
                            panel.as_note_[trace] = false;
                        }));
    }
    if (outputs.getNumItems() > 0) {
        menu.addSubMenu("Hardware CV Out", outputs);
    }
    if (labels_[trace]) {
        menu.addItem("Read as Notes", true, as_note_[trace], act([trace](ScopePanel& panel) {
                         panel.as_note_[trace] = !panel.as_note_[trace];
                     }));
        menu.addSeparator();
        menu.addItem("Remove Trace",
                     act([trace](ScopePanel& panel) { panel.watch_.clear(trace); }));
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(rows_[trace].get()));
}

void ScopePanel::paint(juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    parts::paint_shape(g, area, look::card(look::CardState::on).card, 4.0F);
    g.setColour(parts::to_juce(look::ink));
    g.drawRoundedRectangle(area.reduced(0.75F), 4.0F, 1.5F);
    g.setFont(parts::font(15.0F, parts::Weight::semi_bold));
    g.drawText("Scope", juce::Rectangle<int>(14, 0, 60, head_height),
               juce::Justification::centredLeft, false);
}

void ScopePanel::resized()
{
    auto area = getLocalBounds();
    auto head = area.removeFromTop(head_height).withTrimmedLeft(74).reduced(0, 6);
    span_.setBounds(head.removeFromLeft(82));
    head.removeFromLeft(6);
    volts_.setBounds(head.removeFromLeft(76));
    head.removeFromLeft(6);
    starts_.setBounds(head.removeFromLeft(112));
    head.removeFromRight(8);
    close_.setBounds(head.removeFromRight(26));
    head.removeFromRight(8);
    hold_.setBounds(head.removeFromRight(56));
    area = area.reduced(margin, 0).withTrimmedBottom(6);
    auto rows = area.removeFromRight(rows_width);
    area.removeFromRight(8);
    reading_.setBounds(area.removeFromBottom(20));
    picture_->setBounds(area);
    const int each = rows.getHeight() / static_cast<int>(rows_.size());
    for (const auto& row : rows_) {
        row->setBounds(rows.removeFromTop(each).withTrimmedBottom(6));
    }
}

void ScopePanel::mouseDown(const juce::MouseEvent& event)
{
    grabbed_ = event.getPosition();
}

void ScopePanel::mouseDrag(const juce::MouseEvent& event)
{
    setTopLeftPosition(event.getEventRelativeTo(getParentComponent()).getPosition() - grabbed_);
    keep_in_sight();
}

bool ScopePanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) {
        open(false);
        return true;
    }
    return false;
}

} // namespace evenflow::app
