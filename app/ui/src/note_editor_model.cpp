// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/note_editor_model.hpp>

#include <algorithm>
#include <cmath>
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
    for (const engine::Track& track : session_.project().tracks()) {
        for (std::size_t scene = 0; scene < track.slots.size(); ++scene) {
            const engine::Slot& slot = track.slots[scene];
            if (slot.midi_clip && slot.midi_clip->id == target.clip) {
                return Place{.track = track.id, .scene = scene, .clip = &*slot.midi_clip};
            }
        }
    }
    return std::nullopt;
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
        print = fingerprint(clip);
        if (!view_.shown || view_.target != view.target) {
            view_ = view; // the area is for the new clip from here
            reset_for_new_clip(clip);
            fingerprint_ = print;
            return true;
        }
    }
    const bool changed = !(view == view_) || print != fingerprint_;
    view_ = std::move(view);
    fingerprint_ = print;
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

Tick NoteEditorModel::grid_step() const
{
    return step_for(ticks_per_pixel_);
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
    const Tick unit = !beats ? bar : std::min(grid_step(), beat);
    const double unit_pixels = static_cast<double>(unit) / ticks_per_pixel_;
    if (unit_pixels < min_line_spacing && unit == bar) {
        return lines;
    }
    const bool label_beats = static_cast<double>(beat) / ticks_per_pixel_ >= min_label_spacing;
    const Tick last = std::min(view_.length, tick_at(width_));
    for (Tick tick = floor_tick(scroll_x_ / static_cast<double>(unit)) * unit; tick <= last;
         tick += unit) {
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

std::string NoteEditorModel::pitch_name(int pitch)
{
    static constexpr const char* names[] = {"C",  "C#", "D",  "D#", "E",  "F",
                                            "F#", "G",  "G#", "A",  "A#", "B"};
    return std::string(names[pitch % 12]) + std::to_string(pitch / 12 - 1);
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
    return NoteBox{.rect = {.x = x,
                            .y = y_of(note.pitch),
                            .width = std::max(1, x_of(note.end()) - x),
                            .height = row_height},
                   .pitch = note.pitch,
                   .velocity = note.velocity,
                   .start = note.start,
                   .silent = note.end() <= view_.region_start || note.start >= view_.region_end};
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

// ---- Edits -----------------------------------------------------------------------

NoteEditorModel::Result NoteEditorModel::double_click(const Target& target, int x, int y)
{
    const auto place = find(target);
    if (!place || !(view_.shown && view_.target == target)) {
        return refused("That clip is no longer in the Project.");
    }
    try {
        if (const auto index = note_index_at(*place->clip, x, y)) {
            return remove_note(*place, *index);
        }
        return add_note(*place, x, y);
    } catch (const std::exception&) {
        // What the Project refuses is refused here first; this is for what was
        // missed, so that it is a message and not the end of the app.
        return refused("That cannot be done to this clip.");
    }
}

NoteEditorModel::Result NoteEditorModel::remove_note(const Place& place, std::size_t index)
{
    const MidiNote note = place.clip->notes.at(index);
    Rect dirty = box_of(note).rect;
    dirty.width = std::max(dirty.width, min_note_width);
    session_.project().remove_midi_note(place.track, place.scene, index);
    engine_.update(session_.project());
    return changed(dirty);
}

NoteEditorModel::Result NoteEditorModel::add_note(const Place& place, int x, int y)
{
    const MidiClip& clip = *place.clip;
    const auto pitch = pitch_at(y);
    if (!pitch) {
        return {.message = {}, .dirty = std::nullopt};
    }
    const Tick clicked = std::max<Tick>(tick_at(x), 0);
    if (clicked >= clip.length) {
        return refused("That is past the end of the clip.");
    }
    const Tick step = grid_step();
    Tick start = clicked / step * step;
    // Nothing already there is touched: start after an earlier note of this
    // pitch that the step's start falls in, and end where the next one starts.
    for (const MidiNote& other : clip.notes) {
        if (other.pitch == *pitch && other.start <= start && start < other.end()) {
            start = other.end();
        }
    }
    Tick length = std::min(step, clip.length - start);
    for (const MidiNote& other : clip.notes) {
        if (other.pitch == *pitch && other.start > start) {
            length = std::min(length, other.start - start);
        }
    }
    if (length <= 0) {
        return refused("There is no room for a note there.");
    }
    const MidiNote note{.pitch = static_cast<std::uint8_t>(*pitch),
                        .start = start,
                        .length = length,
                        .velocity = default_velocity};
    session_.project().add_midi_note(place.track, place.scene, note);
    engine_.update(session_.project());
    Rect dirty = box_of(note).rect;
    dirty.width = std::max(dirty.width, min_note_width);
    return changed(dirty);
}

} // namespace evenflow::app
