// SPDX-License-Identifier: AGPL-3.0-or-later

#include "scene_view.hpp"

#include "keyboard_focus.hpp"
#include "parts.hpp"
#include "track_text.hpp"

#include <evenflow/app/look.hpp>

#include <algorithm>
#include <utility>

namespace evenflow::app {

namespace {
constexpr int refreshes_per_second = 30;
constexpr int settings_width = 640;
constexpr int gap = 6;
constexpr int padding = 12;
constexpr int heading_height = 26;
constexpr int row_height = 32;
constexpr int effect_height = 27;
constexpr int least_effect_width = 250;

using Does = GridModel::SceneEffect::Does;

void paint_heading(juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area)
{
    g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
    g.setColour(parts::to_juce(look::ink));
    g.drawText(text, area, juce::Justification::centredLeft, true);
}
} // namespace

// ---- What launching it does ----------------------------------------------------

void SceneView::Effects::show(std::vector<Row> rows)
{
    if (rows != rows_) {
        rows_ = std::move(rows);
        repaint();
    }
}

std::vector<juce::Rectangle<int>> SceneView::Effects::places() const
{
    const auto area = getLocalBounds().reduced(padding, 6).withTrimmedTop(heading_height);
    const int each = std::max(1, area.getHeight() / effect_height);
    const int most = std::max(1, area.getWidth() / least_effect_width);
    const int count = static_cast<int>(rows_.size());
    const int columns = std::clamp((count + each - 1) / each, 1, most);
    std::vector<juce::Rectangle<int>> places;
    for (int row = 0; row < std::min(count, each * columns); ++row) {
        const int width = area.getWidth() / std::max(columns, 2);
        places.emplace_back(area.getX() + row / each * width,
                            area.getY() + row % each * effect_height, width - gap, effect_height);
    }
    return places;
}

void SceneView::Effects::paint(juce::Graphics& g)
{
    parts::paint_shape(g, getLocalBounds().toFloat(), {.fill = look::panel}, 4.0F);
    const auto shown = places();
    paint_heading(g, "Launching it does this",
                  getLocalBounds().reduced(padding, 6).removeFromTop(heading_height));
    if (shown.size() < rows_.size()) {
        g.setFont(parts::font(look::smallest_text));
        g.setColour(parts::to_juce(look::muted));
        g.drawText(juce::String(rows_.size() - shown.size()) + " more tracks",
                   getLocalBounds().reduced(padding, 6).removeFromTop(heading_height),
                   juce::Justification::centredRight, true);
    }
    for (std::size_t n = 0; n < shown.size(); ++n) {
        const Row& row = rows_[n];
        auto area = shown[n];
        const auto bar = area.removeFromLeft(5).reduced(0, 4);
        if (row.colour) {
            g.setColour(parts::to_juce(*row.colour));
            g.fillRect(bar);
        }
        area.removeFromLeft(gap);
        const int third = area.getWidth() / 3;
        g.setFont(parts::font(look::usual_text, parts::Weight::semi_bold));
        g.setColour(parts::to_juce(look::ink));
        g.drawText(row.track, area.removeFromLeft(third).withTrimmedRight(4),
                   juce::Justification::centredLeft, true);
        // A shape for each, so that none is told by its colour alone.
        const auto sign = area.removeFromLeft(14).toFloat().withSizeKeepingCentre(9.0F, 9.0F);
        const bool quiet = row.does == Does::stays_silent || row.does == Does::plays_on;
        g.setColour(parts::to_juce(quiet ? look::muted : look::ink));
        if (row.does == Does::starts) {
            juce::Path triangle;
            triangle.addTriangle(sign.getTopLeft(), sign.getBottomLeft(),
                                 {sign.getRight(), sign.getCentreY()});
            g.fillPath(triangle);
        } else if (row.does == Does::stops) {
            g.fillRect(sign.reduced(1.0F));
        } else if (row.does == Does::plays_on) {
            g.fillRect(sign.withSizeKeepingCentre(9.0F, 2.0F));
        }
        g.setFont(parts::font());
        g.drawText(row.what, area.removeFromLeft(third).withTrimmedLeft(4),
                   juce::Justification::centredLeft, true);
        g.setColour(parts::to_juce(look::muted));
        g.drawText(row.now, area.withTrimmedLeft(4), juce::Justification::centredLeft, true);
    }
}

std::vector<PaintedPart> SceneView::Effects::painted_parts() const
{
    std::vector<PaintedPart> told;
    const auto shown = places();
    for (std::size_t n = 0; n < shown.size(); ++n) {
        const Row& row = rows_[n];
        told.push_back({.role = "text",
                        .name = row.track,
                        .value = (row.does == Does::starts ? "starts " : "") + row.what
                                 + (row.now.isEmpty() ? juce::String() : ", " + row.now),
                        .bounds = shown[n]});
    }
    return told;
}

// ---- The tab -------------------------------------------------------------------

SceneView::SceneView(GridModel& grid)
    : grid_(grid),
      tempo_({.min = engine::Tempo::min_hundredths_of_bpm / 100.0,
              .max = engine::Tempo::max_hundredths_of_bpm / 100.0,
              .default_value = engine::Tempo{}.bpm(),
              .unit = "BPM",
              .decimals = 2}),
      numerator_({.min = engine::TimeSignature::min_numerator,
                  .max = engine::TimeSignature::max_numerator,
                  .default_value = static_cast<double>(engine::TimeSignature{}.numerator),
                  .unit = "",
                  .decimals = 0})
{
    setName("Scene");
    setTitle("Scene");
    name_.setTitle("Scene name");
    name_.setTooltip("Click to give the Scene a name; without one it has its number");
    name_.setEditable(true, true, false);
    name_.setColour(juce::Label::backgroundColourId, parts::to_juce(look::well));
    // What is typed is for the Scene it was begun on.
    name_.onEditorShow = [this] { typed_for_ = shown_; };
    name_.onTextChange = [this] {
        if (const auto at = grid_.scene_position(typed_for_)) {
            grid_.rename_scene(*at, name_.getText().trim().toStdString());
            show_state();
        }
    };
    addAndMakeVisible(name_row_);
    colour_.setTitle("Scene colour");
    colour_.setTooltip("The colour of the Scene in the Grid");
    colour_.onClick = [this] { show_colours(); };
    keep_focus_away(colour_);
    addAndMakeVisible(colour_row_);
    launch_.setTitle("Launch the Scene");
    launch_.setTooltip("Launches the Scene, as its launch control in the Grid does");
    launch_.onClick = [this] {
        if (const auto at = scene()) {
            grid_.launch_scene(*at);
        }
    };
    keep_focus_away(launch_);
    addAndMakeVisible(launch_);
    capture_.setTooltip("Makes a new Scene below this one from what plays now");
    capture_.onClick = [this] {
        if (const auto added = grid_.capture_playing_clips()) {
            grid_.select_scene(*added);
            show_state();
        }
    };
    keep_focus_away(capture_);
    addAndMakeVisible(capture_);
    next_action_.set_narrow(true);
    effects_.setTitle("Launching it does this");
    addAndMakeVisible(effects_);

    sets_tempo_.setButtonText("Sets the tempo");
    sets_tempo_.setTitle("Sets the tempo");
    sets_tempo_.setTooltip("Launching the Scene sets the Project's tempo as its clips start");
    sets_tempo_.onClick = [this] {
        if (const auto at = scene()) {
            const auto tempo = sets_tempo_.getToggleState()
                                   ? std::optional(grid_.project_tempo())
                                   : std::nullopt;
            grid_.set_scene_tempo(*at, tempo);
        }
        show_state();
    };
    addAndMakeVisible(sets_tempo_);
    tempo_.setSliderStyle(juce::Slider::LinearBar);
    tempo_.setRange(engine::Tempo::min_hundredths_of_bpm / 100.0,
                    engine::Tempo::max_hundredths_of_bpm / 100.0, 0.01);
    tempo_.setTitle("Scene tempo");
    tempo_.onValueChange = [this] {
        if (const auto at = scene()) {
            grid_.set_scene_tempo(*at, engine::Tempo::from_bpm(tempo_.getValue()),
                                  tempo_.gesture());
        }
    };
    addAndMakeVisible(tempo_);
    // GRID-47.
    ignored_.setText("Ignored: the MIDI clock sets it", juce::dontSendNotification);
    ignored_.setFont(parts::font(look::smallest_text));
    ignored_.setBorderSize({});
    ignored_.setColour(juce::Label::textColourId, parts::to_juce(look::warning));
    ignored_.setTitle("Scene tempo ignored");
    addChildComponent(ignored_);

    sets_signature_.setButtonText("Sets the time signature");
    sets_signature_.setTitle("Sets the time signature");
    sets_signature_.setTooltip(
        "Launching the Scene sets the Project's time signature as its clips start");
    sets_signature_.onClick = [this] {
        if (const auto at = scene()) {
            const auto signature = sets_signature_.getToggleState()
                                       ? std::optional(grid_.project_time_signature())
                                       : std::nullopt;
            grid_.set_scene_time_signature(*at, signature);
        }
        show_state();
    };
    addAndMakeVisible(sets_signature_);
    numerator_.setSliderStyle(juce::Slider::LinearBar);
    numerator_.setRange(engine::TimeSignature::min_numerator, engine::TimeSignature::max_numerator,
                        1.0);
    numerator_.setTitle("Scene beats in a bar");
    numerator_.onValueChange = [this] { change_time_signature(numerator_.gesture()); };
    addAndMakeVisible(numerator_);
    over_.setText("/", juce::dontSendNotification);
    over_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(over_);
    for (const int denominator : {1, 2, 4, 8, 16}) {
        denominator_.addItem(juce::String(denominator), denominator);
    }
    denominator_.setTitle("Scene beat length");
    denominator_.on_choice = [this] { change_time_signature({}); };
    addAndMakeVisible(denominator_);

    addAndMakeVisible(next_action_);

    show_state();
    startTimerHz(refreshes_per_second);
}

SceneView::~SceneView()
{
    stopTimer();
}

std::optional<std::size_t> SceneView::scene() const
{
    return grid_.scene_position(shown_);
}

void SceneView::change_time_signature(Gesture gesture)
{
    const engine::TimeSignature signature{
        .numerator = static_cast<std::int32_t>(numerator_.getValue()),
        .denominator = denominator_.getSelectedId()};
    if (const auto at = scene(); at && signature.valid()) {
        grid_.set_scene_time_signature(*at, signature, gesture);
    }
}

void SceneView::timerCallback()
{
    show_state();
}

void SceneView::show_state()
{
    if (const GridModel::Selection selection = grid_.selection();
        selection.kind == GridModel::Selection::Kind::scene) {
        shown_ = grid_.scene_ids().at(selection.scene);
    }
    const std::optional<std::size_t> at = scene();
    const juce::String number = at ? "Scene " + juce::String(*at + 1) : juce::String();
    const juce::String name = at ? utf8(grid_.scene_name(*at)) : juce::String();
    const auto colour = at ? grid_.scene_colour(*at) : std::nullopt;
    head_.show(!at             ? juce::String("No Scene is selected")
               : name.isEmpty() ? number
                                : name,
               name.isEmpty() ? juce::String() : number, colour);
    if (!name_.isBeingEdited()) {
        name_.setText(name, juce::dontSendNotification);
    }
    name_.setEnabled(at.has_value());
    const auto named = std::ranges::find_if(colour_choices(), [&colour](const NamedColour& choice) {
        return colour && choice.colour == *colour;
    });
    colour_.setButtonText(!colour                          ? juce::String("Default")
                          : named != colour_choices().end() ? juce::String(named->name)
                                                            : juce::String("Its own"));
    colour_.setEnabled(at.has_value());
    launch_.setEnabled(at.has_value());
    capture_.setEnabled(grid_.any_clip_plays());
    std::vector<Effects::Row> rows;
    if (at && isShowing()) {
        for (const GridModel::SceneEffect& effect : grid_.scene_effects(*at)) {
            const juce::String now = utf8(effect.now);
            rows.push_back(
                {.track = utf8(grid_.track_name(effect.track)),
                 .colour = grid_.track_colour(effect.track),
                 .does = effect.does,
                 .what = effect.does == Does::starts     ? utf8(effect.clip)
                         : effect.does == Does::stops    ? juce::String("stops")
                         : effect.does == Does::plays_on ? juce::String("plays on")
                                                         : juce::String("stays silent"),
                 .now = now.isEmpty() ? juce::String() : "now " + now});
        }
    }
    effects_.show(std::move(rows));
    const auto tempo = at ? grid_.scene_tempo(*at) : std::nullopt;
    const auto signature = at ? grid_.scene_time_signature(*at) : std::nullopt;
    sets_tempo_.setEnabled(at.has_value());
    sets_tempo_.setToggleState(tempo.has_value(), juce::dontSendNotification);
    tempo_.setEnabled(tempo.has_value());
    tempo_.follow(tempo.value_or(grid_.project_tempo()).bpm());
    ignored_.setVisible(tempo.has_value() && grid_.ignores_scene_tempos());
    sets_signature_.setEnabled(at.has_value());
    sets_signature_.setToggleState(signature.has_value(), juce::dontSendNotification);
    numerator_.setEnabled(signature.has_value());
    denominator_.setEnabled(signature.has_value());
    const engine::TimeSignature shown = signature.value_or(grid_.project_time_signature());
    numerator_.follow(shown.numerator);
    denominator_.follow(shown.denominator);
    next_action_.setEnabled(at.has_value());
    next_action_.show(at ? grid_.scene_next_action(*at) : engine::Scene::default_next_action,
                      shown, 4, grid_.next_choices(),
                      [this, id = shown_](const engine::NextAction& action, Gesture gesture) {
                          if (const auto scene = grid_.scene_position(id)) {
                              grid_.set_scene_next_action(*scene, action, gesture);
                          }
                      });
}

void SceneView::show_colours()
{
    const auto at = scene();
    if (!at) {
        return;
    }
    const auto current = grid_.scene_colour(*at);
    const juce::Component::SafePointer<SceneView> self(this);
    const auto choose = [self, id = shown_](std::optional<engine::Colour> colour) {
        return [self, id, colour] {
            if (self == nullptr) {
                return;
            }
            if (const auto position = self->grid_.scene_position(id)) {
                self->grid_.set_scene_colour(*position, colour);
                self->show_state();
            }
        };
    };
    juce::PopupMenu menu;
    menu.addItem("Default", true, !current.has_value(), choose(std::nullopt));
    for (const NamedColour& named : colour_choices()) {
        juce::PopupMenu::Item item(juce::String(named.name));
        item.setColour(parts::to_juce(named.colour))
            .setTicked(current && *current == named.colour)
            .setAction(choose(named.colour));
        menu.addItem(item);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&colour_));
}

void SceneView::paint(juce::Graphics& g)
{
    g.fillAll(parts::to_juce(look::ground));
    parts::paint_shape(g, name_row_.getBounds()
                              .getUnion(next_action_.getBounds())
                              .withTop(4)
                              .withBottom(effects_.getBottom())
                              .expanded(padding, 0)
                              .toFloat(),
                       {.fill = look::panel}, 4.0F);
    const auto over = [](const juce::Component& column) {
        return column.getBounds().withY(10).withHeight(heading_height);
    };
    paint_heading(g, "Scene", over(name_row_));
    paint_heading(g, "As it starts", over(sets_tempo_));
    paint_heading(g, "What comes after it", over(next_action_));
}

void SceneView::resized()
{
    auto area = getLocalBounds().reduced(6, 4);
    auto settings = area.removeFromLeft(settings_width);
    area.removeFromLeft(gap);
    effects_.setBounds(area);
    settings = settings.reduced(padding, 6);

    auto column = settings.removeFromLeft(190).withTrimmedTop(heading_height);
    name_row_.setBounds(column.removeFromTop(row_height));
    colour_row_.setBounds(column.removeFromTop(row_height));
    column.removeFromTop(gap);
    launch_.setBounds(column.removeFromTop(row_height).reduced(0, 2));
    capture_.setBounds(column.removeFromTop(row_height).reduced(0, 2));

    settings.removeFromLeft(2 * padding);
    column = settings.removeFromLeft(180).withTrimmedTop(heading_height);
    sets_tempo_.setBounds(column.removeFromTop(row_height));
    tempo_.setBounds(column.removeFromTop(row_height).withWidth(110).reduced(0, 3));
    ignored_.setBounds(column.removeFromTop(18));
    sets_signature_.setBounds(column.removeFromTop(row_height));
    auto row = column.removeFromTop(row_height).reduced(0, 3);
    numerator_.setBounds(row.removeFromLeft(44));
    over_.setBounds(row.removeFromLeft(18));
    denominator_.setBounds(row.removeFromLeft(64));

    settings.removeFromLeft(2 * padding);
    next_action_.setBounds(settings.withTrimmedTop(heading_height)
                               .withHeight(row_height * NextActionEditor::narrow_rows));
}

} // namespace evenflow::app
