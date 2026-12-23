// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/note_editor_model.hpp>

#include <evenflow/app/clip_region.hpp>
#include <evenflow/app/pitch_names.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <exception>

namespace evenflow::app {

namespace {

using engine::MidiClip;
using engine::MidiNote;
using engine::Tick;

constexpr Tick whole_note = 4 * engine::ticks_per_quarter_note;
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

NoteEditorModel::Result refused(const char* message)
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

NoteEditorModel::NoteEditorModel(ProjectSession& session, engine::Engine& engine)
    : session_(session), engine_(engine)
{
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
    }
    return mix(hash, clip.notes.size());
}

bool NoteEditorModel::refresh()
{
    View view;
    std::uint64_t print = 0;
    const GridModel::Selection selection = session_.grid().selection();
    const auto& tracks = session_.project().tracks();
    if (selection.kind == GridModel::Selection::Kind::clip && selection.track < tracks.size()
        && selection.scene < tracks[selection.track].slots.size()
        && tracks[selection.track].slots[selection.scene].midi_clip) {
        const MidiClip& clip = *tracks[selection.track].slots[selection.scene].midi_clip;
        view.shown = true;
        view.target = {.project = session_.generation(), .clip = clip.id};
        view.name = clip.name;
        view.length = clip.length;
        view.region_start = clip.start;
        view.region_end = clip.region_end();
        view.signature = clip.time_signature.value_or(session_.project().time_signature());
        view.note_count = clip.notes.size();
        view.colour = clip.colour ? clip.colour : tracks[selection.track].colour;
        print = fingerprint(clip);
        if (!view_.shown || view_.target != view.target) {
            view_ = view; // the area is for the new clip from here
            selection_.clear();
            gesture_ = {};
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
    scroll_y_ = (pitch_count - 1 - *centre_pitch_) * row_height + row_height / 2.0 - height_ / 2.0;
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
    return std::max(0.0, static_cast<double>(pitch_count * row_height - height_));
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
    return (pitch_count - 1 - pitch) * row_height - round_to_int(scroll_y_);
}

std::optional<int> NoteEditorModel::pitch_at(int y) const
{
    if (y < 0 || y >= height_) {
        return std::nullopt;
    }
    const int row = static_cast<int>(std::floor((y + std::round(scroll_y_)) / row_height));
    if (row < 0 || row >= pitch_count) {
        return std::nullopt;
    }
    return pitch_count - 1 - row;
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
    for (int pitch = pitch_count - 1; pitch >= 0; --pitch) {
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
                        .label = pitch % 12 == 0 ? pitch_name(pitch) : std::string()});
    }
    return rows;
}

NoteEditorModel::NoteBox NoteEditorModel::box_of(const MidiNote& note) const
{
    const int x = x_of(note.start);
    const bool selected = selection_.contains(key_of(note));
    int velocity = note.velocity;
    if (selected && gesture_.started && gesture_.kind == Gesture::Kind::velocity) {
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

std::optional<NoteEditorModel::NoteBox> NoteEditorModel::note_at(int x, int y) const
{
    const MidiClip* clip = clip_now();
    if (clip == nullptr) {
        return std::nullopt;
    }
    const auto index = note_index_at(*clip, x, y);
    if (!index) {
        return std::nullopt;
    }
    return box_of(clip->notes[*index]);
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
    const double top = (127 - note.pitch) * row_height;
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
            note.start += change.dt;
            note.length -= change.dt;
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
            return finish_velocity(*place, velocity_change(gesture));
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
        const int top = height_ + lane_height - velocity_bar_height(note.velocity, bar_room);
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
    return begin_velocity(target, *found, y,
                          static_cast<double>(MidiNote::max_velocity) / bar_room);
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

NoteEditorModel::Result NoteEditorModel::finish_velocity(const Place& place, int delta)
{
    std::vector<engine::NotePlacement> placements;
    for (std::size_t index = 0; index < place.clip->notes.size(); ++index) {
        MidiNote note = place.clip->notes[index];
        if (!selection_.contains(key_of(note))) {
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
    session_.editor().edit("Change Velocity", [&] {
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
    const GridModel::Selection selection = session_.grid().selection();
    if (clip == nullptr || selection.kind != GridModel::Selection::Kind::clip) {
        return std::nullopt;
    }
    const GridModel::SlotView slot = session_.grid().slot(selection.track, selection.scene);
    if (!slot.playing) {
        return std::nullopt;
    }
    // Its progress is through what plays: to the loop's end, if it loops.
    const Tick end = clip->loop ? clip->loop_end() : clip->region_end();
    return x_of(view_.region_start
                + static_cast<Tick>(std::llround(slot.progress
                                                 * static_cast<double>(end - view_.region_start))));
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

NoteEditorModel::Result NoteEditorModel::delete_selected(const Target& target)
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
        session_.editor().edit("Delete Notes", [&] {
            session_.project().remove_midi_notes(place->clip->id, indices);
        });
        selection_.clear();
        return whole_area();
    } catch (const std::exception&) {
        return refused("That cannot be done to this clip.");
    }
}

NoteEditorModel::Result NoteEditorModel::crop(const Target& target)
{
    const auto place = usable(target);
    if (!place) {
        return refused("That clip is no longer in the Project.");
    }
    const engine::MidiClip& clip = *place->clip;
    std::optional<std::pair<Tick, Tick>> around;
    for (const MidiNote& note : clip.notes) {
        if (selection_.contains(key_of(note))) {
            const auto [first, last] = around.value_or(std::pair(note.start, note.end()));
            around = {std::min(first, note.start), std::max(last, note.end())};
        }
    }
    if (!around) {
        return refused("Select the notes to crop to first.");
    }
    const Tick step = grid_step();
    clip_region::Region region{.start = around->first / step * step,
                               .end = std::min((around->second + step - 1) / step * step,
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
