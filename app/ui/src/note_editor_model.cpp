// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/note_editor_model.hpp>

#include <evenflow/app/clip_region.hpp>
#include <evenflow/app/pitch_names.hpp>

#include <evenflow/engine/groove_file.hpp>
#include <evenflow/engine/heard_notes.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace evenflow::app {

namespace {

using engine::MidiClip;
using engine::MidiNote;
using engine::Tick;

constexpr Tick whole_note = 4 * engine::ticks_per_quarter_note;

// From where the first of these notes starts to where the last one ends.
std::pair<Tick, Tick> time_of(const MidiClip& clip, std::span<const std::size_t> chosen)
{
    Tick from = clip.length;
    Tick to = 0;
    for (const std::size_t index : chosen) {
        from = std::min(from, clip.notes[index].start);
        to = std::max(to, clip.notes[index].end());
    }
    return {from, to};
}
// The finest grid step, a sixty-fourth, and how wide it may be drawn at most.
constexpr int finest_division = 64;
constexpr double finest_step_pixels = 64.0;
// Lines closer than this are not drawn, and beats are labelled from this wide.
constexpr double min_line_spacing = 6.0;
constexpr double min_label_spacing = 48.0;
constexpr double zoom_per_notch = 1.25;
constexpr int scroll_per_notch = 48;
constexpr int rows_per_notch = 3;
// How far the pointer goes before a press becomes a drag.
constexpr int drag_threshold = 3;

int round_to_int(double value)
{
    return static_cast<int>(std::lround(value));
}

Tick floor_tick(double value)
{
    return static_cast<Tick>(std::floor(value));
}

NoteEditorModel::Result refused(std::string message)
{
    return {.message = message, .dirty = std::nullopt};
}

NoteEditorModel::Result changed(const NoteEditorModel::Rect& dirty)
{
    return {.message = {}, .dirty = dirty};
}

std::uint64_t mix(std::uint64_t hash, std::uint64_t value)
{
    return (hash ^ value) * 0x100000001b3ULL;
}

} // namespace

NoteEditorModel::NoteEditorModel(ProjectSession& session, engine::Engine& engine,
                                 GroovesModel& grooves)
    : session_(session), engine_(engine), grooves_(grooves)
{
    place_rows();
}

// ---- What is shown -------------------------------------------------------------

std::optional<NoteEditorModel::Place> NoteEditorModel::find(const Target& target) const
{
    if (target.project != session_.generation()) {
        return std::nullopt;
    }
    const auto place = session_.project().find_clip(target.clip);
    if (!place || place->midi == nullptr) {
        return std::nullopt;
    }
    return Place{.track = place->track, .clip = place->midi};
}

const MidiClip* NoteEditorModel::clip_now() const
{
    if (!view_.shown) {
        return nullptr;
    }
    const auto place = find(view_.target);
    return place ? place->clip : nullptr;
}

std::uint64_t NoteEditorModel::fingerprint(const MidiClip& clip) noexcept
{
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const MidiNote& note : clip.notes) {
        hash = mix(hash, note.pitch);
        hash = mix(hash, static_cast<std::uint64_t>(note.start));
        hash = mix(hash, static_cast<std::uint64_t>(note.length));
        hash = mix(hash, note.velocity);
        hash = mix(hash, note.off ? 1U : 0U);
        hash = mix(hash, note.chance);
        hash = mix(hash, note.velocity_spread);
        hash = mix(hash, note.repeats);
        hash = mix(hash, note.group);
    }
    return mix(hash, clip.notes.size());
}

bool NoteEditorModel::refresh()
{
    View view;
    std::uint64_t print = 0;
    const auto selected = session_.grid().selected_clip();
    const auto place = selected ? session_.project().find_clip(*selected) : std::nullopt;
    if (place && place->midi != nullptr) {
        const MidiClip& clip = *place->midi;
        view.shown = true;
        view.target = {.project = session_.generation(), .clip = clip.id};
        view.name = clip.name;
        view.length = clip.length;
        view.region_start = clip.start;
        view.region_end = clip.region_end();
        view.signature = clip.time_signature.value_or(session_.project().time_signature());
        view.note_count = clip.notes.size();
        view.colour = clip.colour ? clip.colour : session_.project().track(place->track).colour;
        view.scale = clip.scale;
        view.groove = clip.groove;
        print = fingerprint(clip);
        if (!view_.shown || view_.target != view.target) {
            view_ = view; // the area is for the new clip from here
            selection_.clear();
            gesture_ = {};
            place_rows();
            reset_for_new_clip(clip);
            fingerprint_ = print;
            return true;
        }
    }
    bool changed = !(view == view_) || print != fingerprint_;
    view_ = std::move(view);
    fingerprint_ = print;
    if (!view_.shown) {
        selection_.clear();
        gesture_ = {};
    } else if (!selection_.empty()) {
        // Notes that are gone from the clip are no longer selected.
        const MidiClip* clip = clip_now();
        const std::size_t before = selection_.size();
        std::erase_if(selection_, [clip](const Key& key) {
            return clip == nullptr
                   || !std::ranges::binary_search(
                       clip->notes, MidiNote{.pitch = key.pitch, .start = key.start},
                       engine::note_order);
        });
        changed = changed || selection_.size() != before;
    }
    if (changed && view_.shown) {
        place_rows();
        clamp_view();
    }
    return changed;
}

void NoteEditorModel::reset_for_new_clip(const MidiClip& clip)
{
    fitted_ = true;
    scroll_x_ = 0.0;
    ticks_per_pixel_ = fit_ticks_per_pixel();
    if (clip.notes.empty()) {
        centre_pitch_ = 60.0;
    } else {
        const auto [lowest, highest] = std::ranges::minmax(clip.notes, {}, &MidiNote::pitch);
        centre_pitch_ = (lowest.pitch + highest.pitch) / 2.0;
    }
    scroll_y_ = 0.0;
    centre_on_pitch();
    clamp_view();
}

void NoteEditorModel::centre_on_pitch()
{
    if (!centre_pitch_ || height_ <= 0) {
        return;
    }
    // The middle of the pitch's row in the middle of the area.
    scroll_y_ = row_of(round_to_int(*centre_pitch_)) * row_height + row_height / 2.0 - height_ / 2.0;
    centre_pitch_.reset();
}

// ---- Scroll and zoom -------------------------------------------------------------

double NoteEditorModel::fit_ticks_per_pixel() const
{
    return static_cast<double>(std::max<Tick>(view_.length, 1)) / std::max(width_, 1);
}

double NoteEditorModel::min_ticks_per_pixel() const
{
    return (static_cast<double>(whole_note) / finest_division) / finest_step_pixels;
}

double NoteEditorModel::max_scroll_x() const
{
    return std::max(0.0, static_cast<double>(view_.length) - width_ * ticks_per_pixel_);
}

double NoteEditorModel::max_scroll_y() const
{
    return std::max(0.0, static_cast<double>(std::ssize(rows_) * row_height - height_));
}

void NoteEditorModel::clamp_view()
{
    const double fit = std::max(fit_ticks_per_pixel(), min_ticks_per_pixel());
    if (fitted_) {
        ticks_per_pixel_ = fit;
    }
    ticks_per_pixel_ = std::clamp(ticks_per_pixel_, min_ticks_per_pixel(), fit);
    scroll_x_ = std::clamp(scroll_x_, 0.0, max_scroll_x());
    scroll_y_ = std::clamp(scroll_y_, 0.0, max_scroll_y());
}

void NoteEditorModel::set_size(int width, int height)
{
    width = std::max(width, 0);
    height = std::max(height, 0);
    if (width == width_ && height == height_) {
        return;
    }
    // What is in the middle stays there, so that a taller area shows more on both sides.
    if (height_ > 0 && height > 0) {
        scroll_y_ += (height_ - height) / 2.0;
    }
    width_ = width;
    height_ = height;
    centre_on_pitch();
    clamp_view();
}

bool NoteEditorModel::scroll_by(int dx, int dy)
{
    const double x = scroll_x_;
    const double y = scroll_y_;
    scroll_x_ += dx * ticks_per_pixel_;
    scroll_y_ += dy;
    clamp_view();
    return x != scroll_x_ || y != scroll_y_;
}

bool NoteEditorModel::zoom_by(double factor, int anchor_x)
{
    if (!(factor > 0.0)) {
        return false;
    }
    const double before = ticks_per_pixel_;
    const double x = scroll_x_;
    const double anchor_tick = scroll_x_ + anchor_x * ticks_per_pixel_;
    const double fit = std::max(fit_ticks_per_pixel(), min_ticks_per_pixel());
    ticks_per_pixel_ = std::clamp(ticks_per_pixel_ / factor, min_ticks_per_pixel(), fit);
    fitted_ = ticks_per_pixel_ >= fit;
    scroll_x_ = anchor_tick - anchor_x * ticks_per_pixel_;
    clamp_view();
    return before != ticks_per_pixel_ || x != scroll_x_;
}

bool NoteEditorModel::fit()
{
    const double before = ticks_per_pixel_;
    const double x = scroll_x_;
    fitted_ = true;
    scroll_x_ = 0.0;
    clamp_view();
    return before != ticks_per_pixel_ || x != scroll_x_;
}

bool NoteEditorModel::wheel(double delta, bool horizontal, bool zoom, int anchor_x)
{
    if (zoom) {
        return zoom_by(std::pow(zoom_per_notch, delta), anchor_x);
    }
    if (horizontal) {
        return scroll_by(round_to_int(-delta * scroll_per_notch), 0);
    }
    return scroll_by(0, round_to_int(-delta * rows_per_notch * row_height));
}

// ---- Where things are ------------------------------------------------------------

int NoteEditorModel::x_of(Tick tick) const
{
    return round_to_int((static_cast<double>(tick) - scroll_x_) / ticks_per_pixel_);
}

Tick NoteEditorModel::tick_at(int x) const
{
    return floor_tick(scroll_x_ + x * ticks_per_pixel_);
}

NoteEditorModel::Result NoteEditorModel::play_from(const Target& target, int x, bool free)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    Tick tick = std::max<Tick>(tick_at(x), 0);
    if (snaps(free)) {
        const Tick step = grid_step();
        tick = (tick + step / 2) / step * step;
    }
    session_.grid().play_clip_from(place->track, target.clip, static_cast<double>(tick));
    return {};
}

int NoteEditorModel::y_of(int pitch) const
{
    return row_of(pitch) * row_height - round_to_int(scroll_y_);
}

std::optional<int> NoteEditorModel::pitch_at(int y) const
{
    if (y < 0 || y >= height_) {
        return std::nullopt;
    }
    const int row = static_cast<int>(std::floor((y + std::round(scroll_y_)) / row_height));
    if (row < 0 || row >= std::ssize(rows_)) {
        return std::nullopt;
    }
    return rows_[static_cast<std::size_t>(row)];
}

Tick NoteEditorModel::step_for(double ticks_per_pixel)
{
    // The smallest note value that is wide enough; a whole note if none is.
    for (int division = finest_division; division > 1; division /= 2) {
        const Tick step = whole_note / division;
        if (static_cast<double>(step) / ticks_per_pixel >= min_step_width) {
            return step;
        }
    }
    return whole_note;
}

Tick NoteEditorModel::step_of(const Grid& grid) noexcept
{
    if (grid.division <= 0) {
        return 0;
    }
    const Tick straight = whole_note / grid.division;
    return grid.triplet ? straight * 2 / 3 : straight;
}

Tick NoteEditorModel::grid_step() const
{
    return grid_.division == 0 ? step_for(ticks_per_pixel_) : step_of(grid_);
}

std::vector<NoteEditorModel::Grid> NoteEditorModel::grid_choices()
{
    std::vector<Grid> choices{Grid{}};
    for (int division = 1; division <= finest_division; division *= 2) {
        choices.push_back({.division = division, .triplet = false});
        choices.push_back({.division = division, .triplet = true});
    }
    return choices;
}

std::string NoteEditorModel::grid_name(const Grid& grid)
{
    if (grid.division == 0) {
        return "Follow zoom";
    }
    return "1/" + std::to_string(grid.division) + (grid.triplet ? "T" : "");
}

bool NoteEditorModel::set_grid(const Grid& grid)
{
    const auto choices = grid_choices();
    if (std::find(choices.begin(), choices.end(), grid) == choices.end()) {
        return false;
    }
    grid_ = grid;
    return true;
}

std::vector<NoteEditorModel::GridLine> NoteEditorModel::grid_lines() const
{
    std::vector<GridLine> lines;
    if (!view_.shown || width_ <= 0) {
        return lines;
    }
    const Tick beat = view_.signature.ticks_per_beat();
    const Tick bar = view_.signature.ticks_per_bar();
    const bool beats = static_cast<double>(beat) / ticks_per_pixel_ >= min_line_spacing;
    const bool label_beats = static_cast<double>(beat) / ticks_per_pixel_ >= min_label_spacing;
    // The lines of the step, of the beats while they are not crowded, and of
    // the bars: a triplet step does not land on every beat, so both are laid.
    std::vector<Tick> units;
    const Tick step = grid_step();
    if (static_cast<double>(step) / ticks_per_pixel_ >= min_line_spacing) {
        units.push_back(step);
    }
    if (beats) {
        units.push_back(beat);
    }
    if (static_cast<double>(bar) / ticks_per_pixel_ >= min_line_spacing) {
        units.push_back(bar);
    }
    const Tick last = std::min(view_.length, tick_at(width_));
    std::vector<Tick> ticks;
    for (const Tick unit : units) {
        for (Tick tick = floor_tick(scroll_x_ / static_cast<double>(unit)) * unit; tick <= last;
             tick += unit) {
            ticks.push_back(tick);
        }
    }
    std::sort(ticks.begin(), ticks.end());
    ticks.erase(std::unique(ticks.begin(), ticks.end()), ticks.end());
    for (const Tick tick : ticks) {
        const int x = x_of(tick);
        if (x < 0 || x >= width_) {
            continue;
        }
        GridLine line{.x = x, .kind = GridLine::Kind::step, .label = {}};
        const engine::BarBeatTick position = engine::bar_beat_tick(tick, view_.signature);
        if (tick % bar == 0) {
            line.kind = GridLine::Kind::bar;
            line.label = std::to_string(position.bar);
        } else if (tick % beat == 0) {
            line.kind = GridLine::Kind::beat;
            if (label_beats) {
                line.label = std::to_string(position.bar) + "." + std::to_string(position.beat);
            }
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

bool NoteEditorModel::black_key(int pitch) noexcept
{
    switch (pitch % 12) {
    case 1:
    case 3:
    case 6:
    case 8:
    case 10:
        return true;
    default:
        return false;
    }
}

std::vector<NoteEditorModel::KeyRow> NoteEditorModel::key_rows() const
{
    std::vector<KeyRow> rows;
    if (!view_.shown) {
        return rows;
    }
    for (const int pitch : rows_) {
        const int y = y_of(pitch);
        if (y >= height_) {
            break; // the rest are lower still
        }
        if (y + row_height <= 0) {
            continue;
        }
        rows.push_back({.pitch = pitch,
                        .y = y,
                        .black = black_key(pitch),
                        // With rows left out, no octave shows where it starts.
                        .label = pitch % 12 == 0 || fold_ != Fold::none ? pitch_name(pitch)
                                                                        : std::string(),
                        .in_scale = view_.scale && view_.scale->has(pitch),
                        .root = view_.scale && pitch % 12 == view_.scale->root});
    }
    return rows;
}

NoteEditorModel::NoteBox NoteEditorModel::box_of(const MidiNote& note) const
{
    const int x = x_of(note.start);
    const bool selected = selection_.contains(key_of(note));
    int velocity = note.velocity;
    int chance = note.chance;
    if (selected && gesture_.started && gesture_.kind == Gesture::Kind::velocity
        && gesture_.chance) {
        chance = std::clamp<int>(chance + velocity_change(gesture_), 0, MidiNote::max_chance);
    } else if (selected && gesture_.started && gesture_.kind == Gesture::Kind::velocity) {
        velocity = std::clamp(velocity + velocity_change(gesture_),
                              static_cast<int>(MidiNote::min_velocity),
                              static_cast<int>(MidiNote::max_velocity));
    }
    return NoteBox{.rect = {.x = x,
                            .y = y_of(note.pitch),
                            .width = std::max(1, x_of(note.end()) - x),
                            .height = row_height},
                   .pitch = note.pitch,
                   .velocity = static_cast<std::uint8_t>(velocity),
                   .start = note.start,
                   .length = note.length,
                   .silent = note.end() <= view_.region_start || note.start >= view_.region_end,
                   .selected = selected,
                   .off = note.off,
                   .chance = static_cast<std::uint8_t>(chance),
                   .velocity_spread = note.velocity_spread,
                   .repeats = note.repeats,
                   .group = note.group,
                   .curves = note.curves,
                   .lifted = selected && gesture_.started
                             && gesture_.kind == Gesture::Kind::move && !gesture_.copy};
}

std::vector<NoteEditorModel::NoteBox> NoteEditorModel::visible_notes() const
{
    std::vector<NoteBox> boxes;
    const MidiClip* clip = clip_now();
    if (clip == nullptr) {
        return boxes;
    }
    // Notes are in start order: none after the right edge is in view.
    const Tick right_edge = tick_at(width_) + 1;
    for (const MidiNote& note : clip->notes) {
        if (note.start > right_edge) {
            break;
        }
        const NoteBox box = box_of(note);
        if (box.rect.x + box.rect.width < 0 || box.rect.y + row_height <= 0
            || box.rect.y >= height_) {
            continue;
        }
        boxes.push_back(box);
    }
    return boxes;
}

std::optional<std::size_t> NoteEditorModel::note_index_at(const MidiClip& clip, int x,
                                                          int y) const
{
    const auto pitch = pitch_at(y);
    if (!pitch) {
        return std::nullopt;
    }
    std::optional<std::size_t> found;
    const Tick right_edge = tick_at(x) + 1;
    for (std::size_t index = 0; index < clip.notes.size(); ++index) {
        const MidiNote& note = clip.notes[index];
        if (note.start > right_edge) {
            break;
        }
        if (note.pitch != *pitch) {
            continue;
        }
        const int left = x_of(note.start);
        const int width = std::max(min_note_width, x_of(note.end()) - left);
        if (x >= left && x < left + width) {
            found = index;
        }
    }
    return found;
}

int NoteEditorModel::velocity_bar_height(int velocity, int lane_height) noexcept
{
    return std::clamp(lane_height * velocity / MidiNote::max_velocity, 2,
                      std::max(2, lane_height));
}

void NoteEditorModel::audition(engine::TrackId track, const MidiNote& note) const noexcept
{
    if (preview_) {
        (void)engine_.preview_note(track, note.pitch, note.velocity);
    }
}

void NoteEditorModel::audition(engine::TrackId track,
                               const std::vector<engine::NotePlacement>& placements) const noexcept
{
    std::size_t played = 0;
    for (const auto& placement : placements) {
        if (played++ >= max_previewed) {
            break;
        }
        audition(track, placement.note);
    }
}

// ---- Edits -----------------------------------------------------------------------

NoteEditorModel::Result NoteEditorModel::double_click(const Target& target, int x, int y,
                                                      bool free)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    gesture_ = {}; // the presses of the click are not a gesture
    try {
        if (const auto index = note_index_at(*place->clip, x, y)) {
            return remove_note(*place, *index);
        }
        return add_note(*place, x, y, free);
    } catch (const std::exception&) {
        // What the Project refuses is refused here first; this is for what was
        // missed, so that it is a message and not the end of the app.
        return refused("That cannot be done to this clip.");
    }
}

NoteEditorModel::Result NoteEditorModel::remove_note(const Place& place, std::size_t index)
{
    const MidiNote note = place.clip->notes.at(index);
    selection_.erase(key_of(note));
    Rect dirty = box_of(note).rect;
    dirty.width = std::max(dirty.width, min_note_width);
    session_.editor().edit("Delete Note", [&] {
        session_.project().remove_midi_note(place.clip->id, index);
    });
    return changed(dirty);
}

NoteEditorModel::Result NoteEditorModel::add_note(const Place& place, int x, int y, bool free)
{
    const auto pitch = pitch_at(y);
    if (!pitch) {
        return {.message = {}, .dirty = std::nullopt};
    }
    return add_note(place, *pitch, std::max<Tick>(tick_at(x), 0), free);
}

NoteEditorModel::Result NoteEditorModel::add_note(const Place& place, int pitch, Tick clicked,
                                                  bool free)
{
    const MidiClip& clip = *place.clip;
    if (clicked >= clip.length) {
        return refused("That is past the end of the clip.");
    }
    const Tick step = grid_step();
    Tick start = snaps(free) ? clicked / step * step : clicked;
    // Nothing already there is touched: start after an earlier note of this
    // pitch that the step's start falls in, and end where the next one starts.
    for (const MidiNote& other : clip.notes) {
        if (other.pitch == pitch && other.start <= start && start < other.end()) {
            start = other.end();
        }
    }
    Tick length = std::min(step, clip.length - start);
    for (const MidiNote& other : clip.notes) {
        if (other.pitch == pitch && other.start > start) {
            length = std::min(length, other.start - start);
        }
    }
    if (length <= 0) {
        return refused("There is no room for a note there.");
    }
    const MidiNote note{.pitch = static_cast<std::uint8_t>(pitch),
                        .start = start,
                        .length = length,
                        .velocity = default_velocity};
    session_.editor().edit(
        "Add Note", [&] { session_.project().add_midi_note(place.clip->id, note); });
    audition(place.track, note);
    Rect dirty = box_of(note).rect;
    dirty.width = std::max(dirty.width, min_note_width);
    return changed(dirty);
}

// ---- Selection and gestures --------------------------------------------------------

std::optional<NoteEditorModel::Place> NoteEditorModel::usable(const Target& target) const
{
    if (!view_.shown || !(view_.target == target)) {
        return std::nullopt;
    }
    return find(target);
}

NoteEditorModel::Result NoteEditorModel::whole_area() const
{
    return changed({.x = 0, .y = 0, .width = width_, .height = height_});
}

NoteEditorModel::Hit NoteEditorModel::hit_at(int x, int y) const
{
    const MidiClip* clip = clip_now();
    if (clip == nullptr) {
        return Hit::none;
    }
    const auto index = note_index_at(*clip, x, y);
    if (!index) {
        return Hit::none;
    }
    const MidiNote& note = clip->notes[*index];
    const int left = x_of(note.start);
    const int width = std::max(min_note_width, x_of(note.end()) - left);
    const int zone = std::clamp(width / 3, 1, edge_width);
    if (x < left + zone) {
        return Hit::left_edge;
    }
    return x >= left + width - zone ? Hit::right_edge : Hit::body;
}

NoteEditorModel::Result NoteEditorModel::select_all(const Target& target)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    std::set<Key> all;
    for (const MidiNote& note : place->clip->notes) {
        all.insert(key_of(note));
    }
    if (all == selection_) {
        return {};
    }
    selection_ = std::move(all);
    return whole_area();
}

NoteEditorModel::Result NoteEditorModel::clear_selection(const Target& target)
{
    if (!usable(target)) {
        return refused("That clip is no longer in the Project.");
    }
    if (selection_.empty()) {
        return {};
    }
    selection_.clear();
    return whole_area();
}

void NoteEditorModel::reveal(const MidiNote& note)
{
    const auto into = [](double from, double size, double least, double most) {
        return least < from || most - least > size ? least : most > from + size ? most - size : from;
    };
    scroll_x_ = into(scroll_x_, width_ * ticks_per_pixel_, static_cast<double>(note.start),
                     static_cast<double>(note.end()));
    const double top = row_of(note.pitch) * row_height;
    scroll_y_ = into(scroll_y_, height_, top, top + row_height);
    clamp_view();
}

NoteEditorModel::Result NoteEditorModel::select_next(const Target& target, bool back)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    const auto place_of = [](const MidiNote& note) { return std::pair(note.start, note.pitch); };
    std::vector<MidiNote> notes = place->clip->notes;
    if (notes.empty()) {
        return {};
    }
    std::ranges::sort(notes, {}, place_of);
    const auto chosen = [this](const MidiNote& note) { return selection_.contains(key_of(note)); };
    std::size_t at = back ? notes.size() - 1 : 0;
    if (back) {
        const auto first = std::ranges::find_if(notes, chosen);
        if (first != notes.end()) {
            at = first == notes.begin() ? 0 : static_cast<std::size_t>(first - notes.begin()) - 1;
        }
    } else if (const auto last = std::find_if(notes.rbegin(), notes.rend(), chosen);
               last != notes.rend()) {
        at = std::min(static_cast<std::size_t>(notes.rend() - last), notes.size() - 1);
    }
    selection_ = {key_of(notes[at])};
    reveal(notes[at]);
    audition(place->track, notes[at]);
    return whole_area();
}

NoteEditorModel::Result NoteEditorModel::lengthen(const Target& target, int steps)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    try {
        return apply(*place,
                     clamped(*place->clip, Gesture::Kind::resize_right,
                             static_cast<Tick>(steps) * grid_step(), 0),
                     false);
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

NoteEditorModel::Result NoteEditorModel::add_next(const Target& target)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    try {
        int pitch = pitch_at(height_ / 2).value_or(60);
        Tick at = 0;
        for (const MidiNote& note : place->clip->notes) {
            if (selection_.contains(key_of(note)) && note.end() >= at) {
                at = note.end();
                pitch = note.pitch;
            }
        }
        std::set<Key> before;
        for (const MidiNote& note : place->clip->notes) {
            before.insert(key_of(note));
        }
        Result result = add_note(*place, pitch, at, true);
        if (const auto now = usable(target); now && result.message.empty()) {
            for (const MidiNote& note : now->clip->notes) {
                if (!before.contains(key_of(note))) {
                    selection_ = {key_of(note)};
                    reveal(note);
                    return whole_area();
                }
            }
        }
        return result;
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

NoteEditorModel::Result NoteEditorModel::press(const Target& target, int x, int y, bool extend)
{
    gesture_ = {};
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    const MidiClip& clip = *place->clip;
    Gesture gesture;
    gesture.target = target;
    gesture.press_x = gesture.x = x;
    gesture.press_y = gesture.y = y;
    gesture.press_tick = scroll_x_ + x * ticks_per_pixel_;
    gesture.extend = extend;
    bool selection_changed = false;
    if (const auto index = note_index_at(clip, x, y)) {
        const MidiNote& note = clip.notes[*index];
        const Key key = key_of(note);
        if (extend) {
            if (!selection_.erase(key)) {
                selection_.insert(key);
                audition(place->track, note);
            }
            return whole_area();
        }
        audition(place->track, note);
        switch (hit_at(x, y)) {
        case Hit::left_edge:
            gesture.kind = Gesture::Kind::resize_left;
            break;
        case Hit::right_edge:
            gesture.kind = Gesture::Kind::resize_right;
            break;
        default:
            gesture.kind = Gesture::Kind::move;
            break;
        }
        gesture.press_pitch = note.pitch;
        if (selection_.contains(key)) {
            gesture.collapse_to = key;
        } else {
            selection_ = {key};
            selection_changed = true;
        }
    } else {
        gesture.kind = Gesture::Kind::rubber;
        if (extend) {
            gesture.before = selection_;
        } else if (!selection_.empty()) {
            selection_.clear();
            selection_changed = true;
        }
    }
    gesture_ = std::move(gesture);
    return selection_changed ? whole_area() : Result{};
}

NoteEditorModel::Rect NoteEditorModel::rubber_rect() const
{
    const int left = std::clamp(std::min(gesture_.press_x, gesture_.x), 0, width_);
    const int right = std::clamp(std::max(gesture_.press_x, gesture_.x), 0, width_);
    const int top = std::clamp(std::min(gesture_.press_y, gesture_.y), 0, height_);
    const int bottom = std::clamp(std::max(gesture_.press_y, gesture_.y), 0, height_);
    return {.x = left, .y = top, .width = right - left, .height = bottom - top};
}

std::optional<NoteEditorModel::Rect> NoteEditorModel::selection_rect() const
{
    if (gesture_.kind != Gesture::Kind::rubber || !gesture_.started) {
        return std::nullopt;
    }
    return rubber_rect();
}

void NoteEditorModel::select_in_rectangle(const MidiClip& clip)
{
    const Rect area = rubber_rect();
    selection_ = gesture_.before;
    const Tick right_edge = tick_at(area.x + area.width) + 1;
    for (const MidiNote& note : clip.notes) {
        if (note.start > right_edge) {
            break;
        }
        const int left = x_of(note.start);
        const int width = std::max(min_note_width, x_of(note.end()) - left);
        const int top = y_of(note.pitch);
        // Touching counts, and a rectangle of no size still touches what is
        // under it.
        if (left <= area.x + area.width && left + width > area.x && top <= area.y + area.height
            && top + row_height > area.y) {
            selection_.insert(key_of(note));
        }
    }
}

bool NoteEditorModel::dragging() const noexcept
{
    return gesture_.kind != Gesture::Kind::none && gesture_.started;
}

NoteEditorModel::Change NoteEditorModel::clamped(const MidiClip& clip, Gesture::Kind kind,
                                                 Tick dt, int dp) const
{
    Tick lo = 0;
    Tick hi = 0;
    int lo_pitch = 0;
    int hi_pitch = 0;
    bool first = true;
    for (const MidiNote& note : clip.notes) {
        if (!selection_.contains(key_of(note))) {
            continue;
        }
        Tick note_lo = 0;
        Tick note_hi = 0;
        switch (kind) {
        case Gesture::Kind::resize_left:
            note_lo = -note.start;
            note_hi = note.length - 1;
            break;
        case Gesture::Kind::resize_right:
            note_lo = 1 - note.length;
            note_hi = clip.length - note.end();
            break;
        default:
            note_lo = -note.start;
            note_hi = clip.length - note.end();
            break;
        }
        const int note_lo_pitch = -note.pitch;
        const int note_hi_pitch = MidiNote::max_pitch - note.pitch;
        lo = first ? note_lo : std::max(lo, note_lo);
        hi = first ? note_hi : std::min(hi, note_hi);
        lo_pitch = first ? note_lo_pitch : std::max(lo_pitch, note_lo_pitch);
        hi_pitch = first ? note_hi_pitch : std::min(hi_pitch, note_hi_pitch);
        first = false;
    }
    // Notes already outside what is allowed (a clip that was shortened) stay.
    lo = std::min<Tick>(lo, 0);
    hi = std::max<Tick>(hi, 0);
    lo_pitch = std::min(lo_pitch, 0);
    hi_pitch = std::max(hi_pitch, 0);
    Change change;
    change.kind = kind;
    change.dt = std::clamp(dt, lo, hi);
    change.dp = kind == Gesture::Kind::move ? std::clamp(dp, lo_pitch, hi_pitch) : 0;
    return change;
}

NoteEditorModel::Change NoteEditorModel::change_of(const MidiClip& clip,
                                                   const Gesture& gesture) const
{
    const double now = scroll_x_ + gesture.x * ticks_per_pixel_;
    // On the grid, whole steps from where the pointer was pressed, so each note
    // keeps its offset; off it, the pointer's own distance.
    Tick dt = static_cast<Tick>(std::lround(now - gesture.press_tick));
    if (snaps(gesture.free)) {
        const Tick step = grid_step();
        dt = static_cast<Tick>(std::lround((now - gesture.press_tick) / static_cast<double>(step))) *
             step;
    }
    int dp = 0;
    if (gesture.kind == Gesture::Kind::move) {
        const auto pitch = pitch_at(std::clamp(gesture.y, 0, std::max(height_ - 1, 0)));
        dp = pitch ? *pitch - gesture.press_pitch : 0;
    }
    return clamped(clip, gesture.kind, dt, dp);
}

std::vector<engine::NotePlacement> NoteEditorModel::placements_for(const MidiClip& clip,
                                                                  const Change& change) const
{
    std::vector<engine::NotePlacement> placements;
    for (std::size_t index = 0; index < clip.notes.size(); ++index) {
        MidiNote note = clip.notes[index];
        if (!selection_.contains(key_of(note))) {
            continue;
        }
        switch (change.kind) {
        case Gesture::Kind::resize_left:
            note.cut_front(change.dt);
            break;
        case Gesture::Kind::resize_right:
            note.length += change.dt;
            break;
        default:
            note.start += change.dt;
            note.pitch = static_cast<std::uint8_t>(note.pitch + change.dp);
            break;
        }
        placements.push_back({.index = index, .note = note});
    }
    return placements;
}

std::vector<NoteEditorModel::NoteBox> NoteEditorModel::landing_notes() const
{
    std::vector<NoteBox> boxes;
    if (!dragging() || gesture_.kind == Gesture::Kind::rubber
        || gesture_.kind == Gesture::Kind::velocity) {
        return boxes;
    }
    const MidiClip* clip = clip_now();
    if (clip == nullptr) {
        return boxes;
    }
    for (const auto& placement : placements_for(*clip, change_of(*clip, gesture_))) {
        NoteBox box = box_of(placement.note);
        box.selected = true;
        box.lifted = false;
        boxes.push_back(box);
    }
    return boxes;
}

NoteEditorModel::Result NoteEditorModel::apply(const Place& place, const Change& change, bool copy)
{
    if (change.dt == 0 && change.dp == 0) {
        return {};
    }
    const auto placements = placements_for(*place.clip, change);
    if (placements.empty()) {
        return {};
    }
    session_.editor().edit(
        copy ? "Copy Notes" : change.kind == Gesture::Kind::move ? "Move Notes" : "Resize Notes",
        [&] {
            session_.project().place_midi_notes(place.clip->id, placements, copy);
        });
    audition(place.track, placements);
    selection_.clear();
    for (const auto& placement : placements) {
        selection_.insert(key_of(placement.note));
    }
    return whole_area();
}

NoteEditorModel::Result NoteEditorModel::drag(int x, int y, bool copy, bool free)
{
    if (gesture_.kind == Gesture::Kind::none) {
        return {};
    }
    const MidiClip* clip = clip_now();
    if (clip == nullptr || !(view_.target == gesture_.target)) {
        gesture_ = {};
        return {};
    }
    gesture_.x = x;
    gesture_.y = y;
    gesture_.copy = copy;
    gesture_.free = free;
    if (!gesture_.started) {
        const int threshold = gesture_.kind == Gesture::Kind::velocity ? 1 : drag_threshold;
        if (std::abs(x - gesture_.press_x) < threshold
            && std::abs(y - gesture_.press_y) < threshold) {
            return {};
        }
        gesture_.started = true;
    }
    if (gesture_.kind == Gesture::Kind::rubber) {
        select_in_rectangle(*clip);
    }
    return whole_area();
}

NoteEditorModel::Result NoteEditorModel::release(int x, int y, bool copy, bool free)
{
    if (gesture_.kind == Gesture::Kind::none) {
        return {};
    }
    if (!usable(gesture_.target)) {
        gesture_ = {};
        return refused("That clip is no longer in the Project.");
    }
    (void)drag(x, y, copy, free);
    const Gesture gesture = gesture_;
    gesture_ = {};
    if (gesture.kind == Gesture::Kind::none) {
        return {}; // the clip went while it was dragged
    }
    const auto place = usable(gesture.target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    try {
        if (!gesture.started) {
            // A click on a selected note picks that note out.
            if (gesture.collapse_to && selection_.size() > 1) {
                selection_ = {*gesture.collapse_to};
                return whole_area();
            }
            return {};
        }
        if (gesture.kind == Gesture::Kind::rubber) {
            return whole_area(); // takes the rectangle off
        }
        if (gesture.kind == Gesture::Kind::velocity) {
            return finish_velocity(*place, velocity_change(gesture), gesture.chance);
        }
        const bool copying = copy && gesture.kind == Gesture::Kind::move;
        const Result result = apply(*place, change_of(*place->clip, gesture), copying);
        // Nothing changed, but the faint originals and the preview go.
        return result.dirty ? result : whole_area();
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

bool NoteEditorModel::cancel()
{
    const bool was = gesture_.kind != Gesture::Kind::none;
    gesture_ = {};
    return was;
}

// ---- Velocity ------------------------------------------------------------------

int NoteEditorModel::velocity_change(const Gesture& gesture) const
{
    return round_to_int(static_cast<double>(gesture.press_y - gesture.y)
                        * gesture.velocity_per_pixel);
}

NoteEditorModel::Result NoteEditorModel::begin_velocity(const Target& target, const Key& key,
                                                        int y, double velocity_per_pixel)
{
    Gesture gesture;
    gesture.kind = Gesture::Kind::velocity;
    gesture.target = target;
    gesture.press_y = gesture.y = y;
    gesture.velocity_per_pixel = velocity_per_pixel;
    bool selection_changed = false;
    if (!selection_.contains(key)) {
        selection_ = {key};
        selection_changed = true;
    }
    gesture_ = std::move(gesture);
    return selection_changed ? whole_area() : Result{};
}

NoteEditorModel::Result NoteEditorModel::press_lane(const Target& target, int x, int y,
                                                    int lane_height)
{
    gesture_ = {};
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    if (lane_height <= 2) {
        return {};
    }
    // The bar of a note is drawn a few pixels wide at its start; the handle is
    // its top. Of the bars under x, the one whose top is nearest the pointer.
    constexpr int slack = 2;
    constexpr int handle_reach = 6;
    const int bar_room = lane_height - 2;
    std::optional<Key> found;
    int nearest = 0;
    for (const MidiNote& note : place->clip->notes) {
        const NoteBox box = box_of(note);
        const int width = std::max(2, std::min(box.rect.width, 6));
        if (x < box.rect.x - slack || x >= box.rect.x + width + slack) {
            continue;
        }
        const int top = height_ + lane_height - lane_bar_height(box, bar_room);
        if (y < top - handle_reach || y >= height_ + lane_height) {
            continue;
        }
        const int distance = std::abs(y - top);
        if (!found || distance <= nearest) {
            found = key_of(note);
            nearest = distance;
        }
    }
    if (!found) {
        return {};
    }
    const bool chance = lane_ == Lane::chance;
    const Result begun = begin_velocity(
        target, *found, y,
        static_cast<double>(chance ? MidiNote::max_chance : MidiNote::max_velocity) / bar_room);
    gesture_.chance = chance;
    return begun;
}

int NoteEditorModel::lane_bar_height(const NoteBox& note, int lane_height) const noexcept
{
    return lane_ == Lane::velocity
               ? velocity_bar_height(note.velocity, lane_height)
               : velocity_bar_height(note.chance * MidiNote::max_velocity / MidiNote::max_chance,
                                     lane_height);
}

std::vector<NoteEditorModel::Rect> NoteEditorModel::notes_behind() const
{
    std::vector<Rect> behind;
    const engine::Project& project = session_.project();
    const auto place = behind_ && view_.shown ? project.find_clip(view_.target.clip) : std::nullopt;
    if (!place || place->midi == nullptr) {
        return behind;
    }
    const MidiClip& mine = *place->midi;
    const Tick once =
        (mine.loop && mine.loop_end() > mine.loop_begin() ? mine.loop_end() : mine.region_end())
        - mine.start;
    // `from`: where in this one the other clip begins.
    const auto add = [&](const engine::TimelineClip& other, Tick from, Tick lasts) {
        for (const MidiNote& note :
             engine::heard_notes(other, project.tempo_map(), std::min(lasts, once - from))) {
            const Tick start = mine.start + from + note.start;
            const Rect rect{.x = x_of(start),
                            .y = y_of(note.pitch),
                            .width = std::max(1, x_of(start + note.length) - x_of(start)),
                            .height = row_height};
            if (start + note.length > mine.start && rect.x < width_ && rect.x + rect.width > 0
                && rect.y < height_ && rect.y + rect.height > 0
                && std::ranges::binary_search(rows_, note.pitch, std::greater{})) {
                behind.push_back(rect);
            }
        }
    };
    for (const engine::Track& track : project.tracks()) {
        if (track.kind != engine::TrackKind::midi || track.id == place->track) {
            continue;
        }
        if (place->timeline != nullptr) {
            const Tick begins = place->timeline->position;
            for (const engine::TimelineClip& other : track.timeline) {
                if (other.position < begins + once
                    && other.position + other.length > begins) {
                    add(other, other.position - begins, other.length);
                }
            }
        } else if (place->scene < track.slots.size()) {
            const auto& clip = track.slots[place->scene].clip;
            if (clip.midi() != nullptr) {
                add(project.as_on_timeline(clip->id), 0, once);
            }
        }
    }
    return behind;
}

NoteEditorModel::Result NoteEditorModel::press_note_velocity(const Target& target, int x, int y)
{
    gesture_ = {};
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    const auto index = note_index_at(*place->clip, x, y);
    if (!index) {
        return {};
    }
    return begin_velocity(target, key_of(place->clip->notes[*index]), y, 1.0);
}

NoteEditorModel::Result NoteEditorModel::finish_velocity(const Place& place, int delta,
                                                          bool chance)
{
    std::vector<engine::NotePlacement> placements;
    for (std::size_t index = 0; index < place.clip->notes.size(); ++index) {
        MidiNote note = place.clip->notes[index];
        if (!selection_.contains(key_of(note))) {
            continue;
        }
        if (chance) {
            const auto before = note.chance;
            note.chance = static_cast<std::uint8_t>(
                std::clamp<int>(note.chance + delta, 0, MidiNote::max_chance));
            if (note.chance != before) {
                placements.push_back({.index = index, .note = note});
            }
            continue;
        }
        const int velocity = std::clamp(note.velocity + delta,
                                        static_cast<int>(MidiNote::min_velocity),
                                        static_cast<int>(MidiNote::max_velocity));
        if (velocity == note.velocity) {
            continue;
        }
        note.velocity = static_cast<std::uint8_t>(velocity);
        placements.push_back({.index = index, .note = note});
    }
    if (placements.empty()) {
        return whole_area(); // nothing changed; the preview goes
    }
    session_.editor().edit(chance ? "Change Chance" : "Change Velocity", [&] {
        session_.project().place_midi_notes(place.clip->id, placements, false);
    });
    audition(place.track, placements);
    return whole_area();
}

NoteEditorModel::Result NoteEditorModel::set_velocity(const Target& target, int value)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    try {
        gesture_ = {};
        const int wanted = std::clamp(value, static_cast<int>(MidiNote::min_velocity),
                                      static_cast<int>(MidiNote::max_velocity));
        std::vector<engine::NotePlacement> placements;
        for (std::size_t index = 0; index < place->clip->notes.size(); ++index) {
            MidiNote note = place->clip->notes[index];
            if (selection_.contains(key_of(note)) && note.velocity != wanted) {
                note.velocity = static_cast<std::uint8_t>(wanted);
                placements.push_back({.index = index, .note = note});
            }
        }
        if (placements.empty()) {
            return {};
        }
        session_.editor().edit("Change Velocity", [&] {
            session_.project().place_midi_notes(place->clip->id, placements, false);
        });
        audition(place->track, placements);
        return whole_area();
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

std::optional<int> NoteEditorModel::playing_x() const
{
    const MidiClip* const clip = clip_now();
    const auto at = clip != nullptr ? session_.grid().place_playing(clip->id) : std::nullopt;
    return at ? std::optional(x_of(static_cast<Tick>(std::llround(*at)))) : std::nullopt;
}

std::string NoteEditorModel::selection_text() const
{
    constexpr std::size_t most_named = 4;
    const MidiClip* const clip = clip_now();
    if (clip == nullptr || selection_.empty()) {
        return {};
    }
    std::set<int> pitches;
    for (const MidiNote& note : clip->notes) {
        if (selection_.contains(key_of(note))) {
            pitches.insert(note.pitch);
        }
    }
    std::string text = std::to_string(selection_.size())
                       + (selection_.size() == 1 ? " note chosen" : " notes chosen");
    if (pitches.empty() || pitches.size() > most_named) {
        return text;
    }
    std::size_t n = 0;
    for (const int pitch : pitches) {
        text += n == 0 ? ": " : n + 1 == pitches.size() ? " and " : ", ";
        text += pitch_name(pitch);
        ++n;
    }
    return text;
}

std::optional<int> NoteEditorModel::selected_velocity() const
{
    const MidiClip* clip = clip_now();
    if (clip == nullptr) {
        return std::nullopt;
    }
    std::optional<int> shared;
    for (const MidiNote& note : clip->notes) {
        if (!selection_.contains(key_of(note))) {
            continue;
        }
        if (shared && *shared != note.velocity) {
            return std::nullopt;
        }
        shared = note.velocity;
    }
    return shared;
}

NoteEditorModel::Result NoteEditorModel::nudge(const Target& target, int steps, int semitones)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    try {
        const Change change = clamped(*place->clip, Gesture::Kind::move,
                                      static_cast<Tick>(steps) * grid_step(), semitones);
        return apply(*place, change, false);
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

std::vector<MidiNote> NoteEditorModel::selected_notes() const
{
    std::vector<MidiNote> notes;
    if (const MidiClip* const clip = clip_now()) {
        std::ranges::copy_if(clip->notes, std::back_inserter(notes),
                             [this](const MidiNote& note) { return is_selected(note); });
    }
    return notes;
}

Tick NoteEditorModel::behind_selected(const MidiClip& clip) const
{
    const auto [from, to] = time_of(clip, worked_on(clip));
    const Tick beat = view_.signature.ticks_per_beat();
    const Tick unit = to - from > beat ? beat : std::min(grid_step(), beat);
    return from + (to - from + unit - 1) / unit * unit;
}

NoteEditorModel::Result NoteEditorModel::put(const Target& target,
                                             const std::vector<MidiNote>& notes, const char* step)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    if (notes.empty()) {
        return {};
    }
    gesture_ = {};
    try {
        const MidiClip& clip = *place->clip;
        const Tick at = selection_.empty() ? std::ranges::min(notes, {}, &MidiNote::start).start
                                           : behind_selected(clip);
        engine::ChangedNotes changed = engine::put_notes(clip.notes, notes, at, clip.length);
        if (changed.chosen.empty()) {
            return refused("There is no room for them before the clip's end.");
        }
        const std::size_t left_out = notes.size() - changed.chosen.size();
        session_.editor().edit(step, [&] {
            session_.project().set_midi_notes(target.clip, std::move(changed.notes));
        });
        std::vector<engine::NotePlacement> heard;
        selection_.clear();
        for (const MidiNote& note : changed.chosen) {
            selection_.insert(key_of(note));
            heard.push_back({.index = 0, .note = note});
        }
        audition(place->track, heard);
        reveal(changed.chosen.front());
        Result result = whole_area();
        if (left_out > 0) {
            result.message = left_out == 1 ? "1 note did not fit before the clip's end."
                                           : std::to_string(left_out)
                                                 + " notes did not fit before the clip's end.";
        }
        return result;
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

NoteEditorModel::Result NoteEditorModel::paste(const Target& target,
                                               const std::vector<MidiNote>& notes)
{
    return put(target, notes, "Paste Notes");
}

NoteEditorModel::Result NoteEditorModel::duplicate_selected(const Target& target)
{
    return put(target, selected_notes(), "Duplicate Notes");
}

NoteEditorModel::Result NoteEditorModel::delete_selected(const Target& target, const char* step)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    try {
        std::vector<std::size_t> indices;
        for (std::size_t index = 0; index < place->clip->notes.size(); ++index) {
            if (selection_.contains(key_of(place->clip->notes[index]))) {
                indices.push_back(index);
            }
        }
        if (indices.empty()) {
            return {};
        }
        session_.editor().edit(step, [&] {
            session_.project().remove_midi_notes(place->clip->id, indices);
        });
        selection_.clear();
        return whole_area();
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

std::vector<std::size_t> NoteEditorModel::worked_on(const MidiClip& clip) const
{
    std::vector<std::size_t> indices;
    for (std::size_t index = 0; index < clip.notes.size(); ++index) {
        if (selection_.empty() || selection_.contains(key_of(clip.notes[index]))) {
            indices.push_back(index);
        }
    }
    return indices;
}

NoteEditorModel::Result NoteEditorModel::work(
    const Target& target, const char* step,
    const std::function<engine::ChangedNotes(const MidiClip&, std::span<const std::size_t>)>&
        change,
    app::Gesture drag)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    gesture_ = {};
    try {
        engine::ChangedNotes changed = change(*place->clip, worked_on(*place->clip));
        if (changed.notes == place->clip->notes) {
            return {};
        }
        session_.editor().edit(step, [&] {
            session_.project().set_midi_notes(place->clip->id, std::move(changed.notes));
        }, drag);
        if (!selection_.empty()) {
            selection_.clear();
            for (const MidiNote& note : changed.chosen) {
                selection_.insert(key_of(note));
            }
        }
        return whole_area();
    } catch (const std::out_of_range&) {
        return refused("A note would leave the pitches there are.");
    } catch (const std::length_error&) {
        return refused("The clip is too short for that.");
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

NoteEditorModel::Result
NoteEditorModel::work_on_clip(const Target& target, const char* step,
                              const std::function<void(engine::Project&)>& change,
                              app::Gesture gesture)
{
    if (!usable(target)) {
        return refused("That clip is no longer in the Project.");
    }
    gesture_ = {};
    try {
        session_.editor().edit(step, [&] { change(session_.project()); }, gesture);
        return whole_area();
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

// ---- Rows (NOTE-8) ---------------------------------------------------------------

void NoteEditorModel::place_rows()
{
    std::array<bool, static_cast<std::size_t>(pitch_count)> shown{};
    const MidiClip* const clip = clip_now();
    if (fold_ == Fold::scale && view_.scale) {
        for (int pitch = 0; pitch < pitch_count; ++pitch) {
            shown[static_cast<std::size_t>(pitch)] = view_.scale->has(pitch);
        }
    }
    if (clip != nullptr && (fold_ == Fold::used || (fold_ == Fold::scale && view_.scale))) {
        for (const MidiNote& note : clip->notes) {
            shown[note.pitch] = true;
        }
    }
    const bool all = std::ranges::none_of(shown, std::identity{});
    rows_.clear();
    for (int pitch = pitch_count - 1; pitch >= 0; --pitch) {
        if (all || shown[static_cast<std::size_t>(pitch)]) {
            rows_.push_back(static_cast<std::uint8_t>(pitch));
        }
    }
}

int NoteEditorModel::row_of(int pitch) const
{
    // One without a row is where the next lower one is.
    const auto row = std::ranges::lower_bound(rows_, pitch, std::greater{},
                                              [](std::uint8_t each) { return int{each}; });
    return static_cast<int>(std::min(row - rows_.begin(), std::ssize(rows_) - 1));
}

void NoteEditorModel::set_fold(Fold fold)
{
    if (fold == fold_) {
        return;
    }
    // What is in the middle stays there.
    // Where the rows do not reach it, all of them are in sight.
    const int middle = pitch_at(height_ / 2).value_or(rows_[rows_.size() / 2]);
    fold_ = fold;
    place_rows();
    centre_pitch_ = middle;
    centre_on_pitch();
    clamp_view();
}

// ---- Grooves (GRV-2 to GRV-5) ------------------------------------------------------

std::string NoteEditorModel::groove_name() const
{
    const engine::Groove* const its = its_groove();
    return its != nullptr ? its->name : std::string();
}

const engine::Groove* NoteEditorModel::its_groove() const
{
    return view_.groove ? session_.project().groove(view_.groove->groove) : nullptr;
}

NoteEditorModel::Result NoteEditorModel::set_groove(const Target& target,
                                                    const std::optional<engine::Groove>& groove)
{
    return work_on_clip(target, "Change Groove", [&](engine::Project& project) {
        if (!groove) {
            project.set_clip_groove(target.clip, std::nullopt);
            return;
        }
        engine::GrooveUse use = view_.groove.value_or(engine::GrooveUse{});
        use.groove = project.add_groove(*groove);
        project.set_clip_groove(target.clip, use);
    });
}

NoteEditorModel::Result NoteEditorModel::change_groove(const Target& target,
                                                       const engine::GrooveUse& use,
                                                       app::Gesture gesture)
{
    return work_on_clip(
        target, "Change Groove Amounts",
        [&](engine::Project& project) { project.set_clip_groove(target.clip, use); }, gesture);
}

NoteEditorModel::Result NoteEditorModel::write_groove(const Target& target)
{
    return work_on_clip(target, "Write Groove", [&](engine::Project& project) {
        project.write_groove(target.clip, grooves_.heard_amount());
    });
}

NoteEditorModel::Result NoteEditorModel::take_groove(const Target& target, const Grid& grid)
{
    if (!usable(target)) {
        return refused("That clip is no longer in the Project.");
    }
    return refused(grooves_.take(target.clip, step_of(grid), grid_name(grid)));
}

std::vector<NoteEditorModel::Rect> NoteEditorModel::heard_outlines() const
{
    std::vector<Rect> outlines;
    const MidiClip* const clip = clip_now();
    const engine::Groove* const groove =
        view_.groove ? session_.project().groove(view_.groove->groove) : nullptr;
    if (clip == nullptr || groove == nullptr) {
        return outlines;
    }
    const Tick begins = session_.project().groove_begins(view_.target.clip);
    const double heard_amount = grooves_.heard_amount();
    for (const NoteBox& note : visible_notes()) {
        if (note.off || note.silent) {
            continue;
        }
        const double ticks =
            engine::groove_move(*groove, *view_.groove, note.start - begins, 0.0).ticks
            * heard_amount;
        const Tick start = std::max(note.start + static_cast<Tick>(std::llround(ticks)), clip->start);
        if (start != note.start) {
            outlines.push_back({.x = x_of(start),
                                .y = note.rect.y,
                                .width = std::max(1, x_of(start + note.length) - x_of(start)),
                                .height = note.rect.height});
        }
    }
    return outlines;
}

// ---- Scale and transforms (NOTE-5, NOTE-9) -----------------------------------------

NoteEditorModel::Result NoteEditorModel::set_scale(const Target& target,
                                                   const std::optional<engine::Scale>& scale)
{
    return work_on_clip(target, "Change Scale", [&](engine::Project& project) {
        project.set_midi_clip_scale(target.clip, scale);
    });
}

std::optional<engine::Scale> NoteEditorModel::project_scale() const
{
    return session_.project().scale();
}

NoteEditorModel::Result
NoteEditorModel::set_project_scale(const std::optional<engine::Scale>& scale)
{
    session_.editor().edit("Change Scale of New Clips",
                           [&] { session_.project().set_scale(scale); });
    return {};
}

NoteEditorModel::Result NoteEditorModel::fit_to_scale(const Target& target)
{
    return work(target, "Fit Notes to Scale", [](const MidiClip& clip, auto chosen) {
        return engine::fit_notes(clip.scale.value_or(engine::Scale{}), clip.notes, chosen);
    });
}

NoteEditorModel::Result NoteEditorModel::transpose(const Target& target, int semitones)
{
    return work(target, "Transpose Notes", [semitones](const MidiClip& clip, auto chosen) {
        return engine::transpose_notes(clip.notes, chosen, semitones);
    });
}

NoteEditorModel::Result NoteEditorModel::transpose_in_scale(const Target& target, int steps)
{
    return work(target, "Transpose Notes", [steps](const MidiClip& clip, auto chosen) {
        return engine::transpose_notes_in(clip.scale.value_or(engine::Scale{}), clip.notes, chosen,
                                          steps);
    });
}

NoteEditorModel::Result NoteEditorModel::turn_over(const Target& target, std::optional<int> pitch)
{
    return work(target, "Turn Notes Upside Down", [pitch](const MidiClip& clip, auto chosen) {
        int low = MidiNote::max_pitch;
        int high = 0;
        for (const std::size_t index : chosen) {
            low = std::min<int>(low, clip.notes[index].pitch);
            high = std::max<int>(high, clip.notes[index].pitch);
        }
        return engine::invert_notes(clip.notes, chosen, pitch.value_or(low), pitch.value_or(high));
    });
}

NoteEditorModel::Result NoteEditorModel::reverse(const Target& target)
{
    if (selection_.empty()) {
        return work_on_clip(target, "Reverse Clip", [&](engine::Project& project) {
            project.reverse_midi_clip(target.clip);
        });
    }
    return work(target, "Reverse Notes", [](const MidiClip& clip, auto chosen) {
        const auto [from, to] = time_of(clip, chosen);
        return engine::reverse_notes(clip.notes, chosen, from, to);
    });
}

NoteEditorModel::Result NoteEditorModel::stretch(const Target& target, int times, int parts)
{
    const char* const step = times > parts ? "Make Notes Longer" : "Make Notes Shorter";
    if (selection_.empty()) {
        return work_on_clip(target, step, [&](engine::Project& project) {
            project.stretch_midi_clip(target.clip, times, parts);
        });
    }
    return work(target, step, [times, parts](const MidiClip& clip, auto chosen) {
        const auto [from, to] = time_of(clip, chosen);
        if (times > parts && from + (to - from) * times / parts > clip.length) {
            throw std::length_error("they would go on behind the clip's end");
        }
        return engine::stretch_notes(clip.notes, chosen, from, times, parts);
    });
}

NoteEditorModel::Result NoteEditorModel::notes_to_clip(const Target& target)
{
    for (const engine::Track& track : session_.project().tracks()) {
        for (std::size_t scene = 0; scene < track.slots.size(); ++scene) {
            const MidiClip* const clip = track.slots[scene].clip.midi();
            if (clip == nullptr || clip->id != target.clip) {
                continue;
            }
            if (engine::instrument_place(track.devices) == 0) {
                return refused("The track has no MIDI effects.");
            }
            return work_on_clip(target, "Notes to Clip",
                                [id = track.id, scene](engine::Project& project) {
                                    project.notes_to_clip(id, scene);
                                });
        }
    }
    return refused("Only a clip in a Slot has another below it.");
}

NoteEditorModel::Result NoteEditorModel::make_legato(const Target& target)
{
    return work(target, "Make Notes Legato", [](const MidiClip& clip, auto chosen) {
        return engine::make_legato(clip.notes, chosen);
    });
}

NoteEditorModel::Result NoteEditorModel::set_lengths(const Target& target, Tick length)
{
    return work(target, "Set Lengths", [length](const MidiClip& clip, auto chosen) {
        return engine::set_lengths(clip.notes, chosen, std::max<Tick>(length, 1));
    });
}

NoteEditorModel::Result NoteEditorModel::change_velocities(const Target& target, int percent,
                                                           int more)
{
    return work(target, "Change Velocity", [percent, more](const MidiClip& clip, auto chosen) {
        return engine::change_velocities(clip.notes, chosen, percent, more);
    });
}

NoteEditorModel::Result NoteEditorModel::draw_velocities(const Target& target,
                                                         std::optional<Line> line)
{
    return work(target, "Change Velocity", [line](const MidiClip& clip, auto chosen) {
        Line drawn = line.value_or(Line{});
        if (!line && !chosen.empty()) {
            drawn = {.first = clip.notes[chosen.front()].velocity,
                     .last = clip.notes[chosen.back()].velocity};
        }
        return engine::draw_velocities(clip.notes, chosen, drawn.first, drawn.last);
    });
}

// ---- Making notes (NOTE-10) --------------------------------------------------------

std::optional<engine::Scale> NoteEditorModel::scale_to_make_in() const
{
    return view_.scale ? view_.scale : session_.project().scale();
}

NoteEditorModel::Result
NoteEditorModel::make(const Target& target, const char* step_name, Tick step,
                      const std::function<std::vector<MidiNote>(Tick from, Tick to)>& maker)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    const MidiClip& clip = *place->clip;
    gesture_ = {};
    const bool again =
        made_ && made_->target == target && made_->after.notes == clip.notes
        && selection_.size() == made_->after.chosen.size()
        && std::ranges::all_of(made_->after.chosen, [this](const MidiNote& note) {
               return selection_.contains(key_of(note));
           });
    if (!again) {
        Made next;
        next.target = target;
        next.before = clip.notes;
        next.from = clip.start;
        next.to = clip.region_end();
        if (!selection_.empty()) {
            const auto [from, to] = time_of(clip, worked_on(clip));
            next.from = from / step * step;
            next.to = std::min((to + step - 1) / step * step, clip.length);
        } else if (clip.loop && clip.loop_end() > clip.loop_begin()) {
            next.from = std::min(clip.start, clip.loop_begin());
            next.to = clip.loop_end();
        }
        made_ = std::move(next);
    }
    try {
        engine::ChangedNotes changed =
            engine::with_made(made_->before, maker(made_->from, made_->to));
        if (changed.notes != clip.notes) {
            session_.editor().edit(
                step_name,
                [&] { session_.project().set_midi_notes(target.clip, changed.notes); },
                made_->step);
        }
        selection_.clear();
        for (const MidiNote& note : changed.chosen) {
            selection_.insert(key_of(note));
        }
        made_->after = std::move(changed);
        return whole_area();
    } catch (const std::out_of_range&) {
        return refused("A note would leave the pitches there are.");
    } catch (const std::exception&) {
        return refused("No notes can be made with these settings.");
    }
}

NoteEditorModel::Result NoteEditorModel::make_rhythm(const Target& target)
{
    return make(target, "Make Rhythm", rhythm_settings.step, [this](Tick from, Tick to) {
        return engine::make_rhythm(rhythm_settings, from, to);
    });
}

NoteEditorModel::Result NoteEditorModel::make_line(const Target& target)
{
    return make(target, "Make Line", line_settings.step, [this](Tick from, Tick to) {
        return engine::make_line(line_settings, scale_to_make_in().value_or(engine::Scale{}), from, to,
                                 lines_++);
    });
}

NoteEditorModel::Result NoteEditorModel::make_chords(const Target& target)
{
    const auto scale = scale_to_make_in();
    if (!scale) {
        return refused("Choose a scale for the clip first.");
    }
    return make(target, "Make Chords", chord_settings.step, [this, &scale](Tick from, Tick to) {
        return engine::make_chords(chord_settings, *scale, from, to);
    });
}

std::vector<NoteEditorModel::Grid> NoteEditorModel::quantize_grids()
{
    std::vector<Grid> grids = grid_choices();
    std::erase_if(grids, [](const Grid& grid) { return grid.division < 4; });
    return grids;
}

void NoteEditorModel::set_quantizing(const Quantize& how)
{
    const std::vector<Grid> grids = quantize_grids();
    const Grid to = std::ranges::find(grids, how.to) != grids.end() ? how.to : quantize_.to;
    quantize_ = how;
    quantize_.to = to;
    quantize_.strength = std::clamp(how.strength, 0, 100);
    quantize_.swing = std::clamp(how.swing, 50, 75);
    quantize_.leave = std::clamp(how.leave, 0, 50);
}

NoteEditorModel::Result NoteEditorModel::quantize(const Target& target)
{
    const engine::QuantizeNotes how{.step = step_of(quantize_.to),
                                    .starts = quantize_.starts,
                                    .ends = quantize_.ends,
                                    .strength = quantize_.strength / 100.0,
                                    .swing = quantize_.swing / 100.0,
                                    .leave = quantize_.leave / 100.0};
    return work(target, "Quantize Notes", [&](const MidiClip& clip, auto chosen) {
        return engine::quantize_notes(clip.notes, chosen, how, clip.length);
    });
}

void NoteEditorModel::set_humanizing(const Humanize& how)
{
    humanize_ = {.milliseconds = std::clamp(how.milliseconds, 0, 30),
                 .velocities = std::clamp(how.velocities, 0, 30)};
}

NoteEditorModel::Result NoteEditorModel::humanize(const Target& target)
{
    const double quarters = humanize_.milliseconds / 1000.0 * session_.project().tempo().bpm() / 60.0;
    const engine::HumanizeNotes how{
        .starts = std::llround(quarters * static_cast<double>(engine::ticks_per_quarter_note)),
        .velocities = humanize_.velocities};
    return work(target, "Humanize Notes", [&](const MidiClip& clip, auto chosen) {
        return engine::humanize_notes(clip.notes, chosen, how, clip.length, random_());
    });
}

bool NoteEditorModel::all_off() const
{
    const MidiClip* const clip = clip_now();
    if (clip == nullptr || clip->notes.empty()) {
        return false;
    }
    return std::ranges::all_of(worked_on(*clip),
                               [clip](std::size_t index) { return clip->notes[index].off; });
}

NoteEditorModel::Result NoteEditorModel::switch_off(const Target& target, bool off)
{
    return work(target, off ? "Switch Notes Off" : "Switch Notes On",
                [off](const MidiClip& clip, auto chosen) {
                    return engine::switch_notes(clip.notes, chosen, off);
                });
}

bool NoteEditorModel::has_expression() const
{
    const MidiClip* const clip = clip_now();
    return clip != nullptr
           && std::ranges::any_of(worked_on(*clip), [clip](std::size_t index) {
                  return !clip->notes[index].curves.none();
              });
}

NoteEditorModel::Result NoteEditorModel::clear_expression(const Target& target)
{
    return work(target, "Clear Expression", [](const MidiClip& clip, auto chosen) {
        return engine::clear_expression(clip.notes, chosen);
    });
}

NoteEditorModel::Result NoteEditorModel::thin_expression(const Target& target, double tolerance)
{
    return work(target, "Thin Expression", [tolerance](const MidiClip& clip, auto chosen) {
        return engine::thin_expression(clip.notes, chosen, tolerance);
    });
}

NoteEditorModel::Result NoteEditorModel::set_chance(const Target& target, int percent,
                                                     app::Gesture drag)
{
    return work(target, "Change Chance", [percent](const MidiClip& clip, auto chosen) {
        return engine::set_chance(clip.notes, chosen, percent);
    }, drag);
}

NoteEditorModel::Result NoteEditorModel::set_velocity_spread(const Target& target, int spread,
                                                     app::Gesture drag)
{
    return work(target, "Change Velocity Spread", [spread](const MidiClip& clip, auto chosen) {
        return engine::set_velocity_spread(clip.notes, chosen, spread);
    }, drag);
}

NoteEditorModel::Result NoteEditorModel::set_repeats(const Target& target, int repeats,
                                                     app::Gesture drag)
{
    return work(target, "Change Repeats", [repeats](const MidiClip& clip, auto chosen) {
        return engine::set_repeats(clip.notes, chosen, repeats);
    }, drag);
}

NoteEditorModel::Result NoteEditorModel::group(const Target& target, bool together)
{
    return work(target, together ? "Make Chance Group" : "Leave Chance Group",
                [together](const MidiClip& clip, auto chosen) {
                    return engine::group_notes(clip.notes, chosen, together);
                });
}

NoteEditorModel::Odds NoteEditorModel::odds() const
{
    Odds odds;
    const MidiClip* const clip = clip_now();
    if (clip == nullptr) {
        return odds;
    }
    bool first = true;
    const auto agree = [&first](std::optional<int>& all, int value) {
        all = first || all == value ? std::optional(value) : std::nullopt;
    };
    for (const MidiNote& note : clip->notes) {
        if (!selection_.empty() && !selection_.contains(key_of(note))) {
            continue;
        }
        agree(odds.chance, note.chance);
        agree(odds.velocity_spread, note.velocity_spread);
        agree(odds.repeats, note.repeats);
        odds.grouped = odds.grouped || note.group != 0;
        first = false;
    }
    return odds;
}

NoteEditorModel::Result NoteEditorModel::split_at(const Target& target, int x, bool free)
{
    const Tick step = grid_step();
    const Tick there = tick_at(x);
    const Tick tick = snap_ && !free ? (there + step / 2) / step * step : there;
    return work(target, "Split Notes", [tick](const MidiClip& clip, auto chosen) {
        return engine::split_notes_at(clip.notes, chosen, tick);
    });
}

NoteEditorModel::Result NoteEditorModel::split_into(const Target& target, int parts)
{
    const auto count = static_cast<std::size_t>(std::clamp(parts, 2, most_parts));
    return work(target, "Split Notes", [count](const MidiClip& clip, auto chosen) {
        return engine::split_notes_into(clip.notes, chosen, count);
    });
}

NoteEditorModel::Result NoteEditorModel::join(const Target& target)
{
    return work(target, "Join Notes", [this](const MidiClip& clip, auto chosen) {
        return engine::join_notes(clip.notes, chosen, !selection_.empty());
    });
}

NoteEditorModel::Result NoteEditorModel::crop(const Target& target)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    const engine::MidiClip& clip = *place->clip;
    Tick first = clip.length;
    Tick last = 0;
    for (const MidiNote& note : clip.notes) {
        if (selection_.contains(key_of(note))) {
            first = std::min(first, note.start);
            last = std::max(last, note.end());
        }
    }
    if (first >= last) {
        return refused("Select the notes to crop to first.");
    }
    const Tick step = grid_step();
    clip_region::Region region{.start = first / step * step,
                               .end = std::min((last + step - 1) / step * step,
                                               clip.length),
                               .limit = clip.length,
                               .loop = clip.loop,
                               .loop_start = clip.loop_start,
                               .loop_length = clip.loop_length};
    region = clip_region::normalised(region);
    try {
        session_.editor().edit("Crop", [&] {
            engine::Project& project = session_.project();
            const engine::ClipId id = place->clip->id;
            project.set_midi_clip_region(id, region.start, region.end);
            project.set_midi_clip_loop(id, region.loop, region.loop_start, region.loop_length);
        });
        return whole_area();
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

} // namespace evenflow::app
