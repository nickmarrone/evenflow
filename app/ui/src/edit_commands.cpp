// SPDX-License-Identifier: AGPL-3.0-or-later

#include <evenflow/app/edit_commands.hpp>

#include <evenflow/app/project_models.hpp>
#include <evenflow/app/project_session.hpp>

#include <exception>
#include <utility>

namespace evenflow::app {

using Kind = GridModel::Selection::Kind;

bool EditCommands::clips_selected() const
{
    return window_.part() == Part::clips && open_.timeline_editor.anything_selected();
}

bool EditCommands::time_selected() const
{
    return window_.part() == Part::clips && open_.timeline_editor.time().has_value();
}

bool EditCommands::slot_selected() const
{
    return window_.part() == Part::grid && !window_.timeline_shows()
           && !open_.grid.selected_slots().empty();
}

bool EditCommands::grid_has_some() const
{
    // A clip or a Scene of the Grid is out of sight in the Timeline: no key is to change it.
    const Kind kind = open_.grid.selection().kind;
    return kind == Kind::track
           || ((!open_.grid.selected_slots().empty() || kind == Kind::scene)
               && !window_.timeline_chosen());
}

bool EditCommands::notes_selected() const
{
    return window_.part() == Part::notes && notes_.selected_count() > 0;
}

bool EditCommands::clip_of_timeline() const
{
    return window_.part() == Part::clip && window_.timeline_chosen()
           && open_.timeline_editor.anything_selected();
}

std::vector<engine::TrackId> EditCommands::tracks() const
{
    std::vector<engine::TrackId> tracks;
    for (const std::size_t track : open_.grid.selected_tracks()) {
        tracks.push_back(open_.grid.track_id(track));
    }
    return tracks;
}

bool EditCommands::can_copy() const
{
    switch (window_.part()) {
    case Part::takes: return open_.takes.selected().has_value();
    case Part::clips: return clips_selected();
    case Part::grid: return open_.grid.selection().kind == Kind::track || slot_selected();
    case Part::chain: return true; // it says what to select first
    case Part::modulation: return window_.module_selected().has_value();
    case Part::notes: return notes_selected();
    case Part::clip:
    case Part::other: break;
    }
    return false;
}

std::string EditCommands::pastes() const { return open_.clipboard.holds(); }

bool EditCommands::can(Edit edit) const
{
    const Part part = window_.part();
    switch (edit) {
    case Edit::copy: return can_copy();
    case Edit::cut: return clips_selected() || slot_selected() || notes_selected();
    case Edit::paste: return !pastes().empty();
    case Edit::duplicate:
        if (part == Part::notes) {
            return notes_selected();
        }
        return grid_has_some() || part == Part::chain || part == Part::modulation
               || part == Part::clips;
    case Edit::remove:
        if (part == Part::chain || part == Part::modulation || part == Part::notes) {
            return can_copy();
        }
        return grid_has_some() || clips_selected()
               || (part == Part::takes && open_.takes.selected().has_value());
    case Edit::split:
    case Edit::crossfade:
    case Edit::reverse:
    case Edit::consolidate:
    case Edit::take_tempo: return clips_selected();
    case Edit::dismiss_dropout_marks: return open_.timeline_editor.can_dismiss_gaps();
    case Edit::crop:
        return time_selected()
               || ((part == Part::notes || part == Part::clip) && window_.can_crop_clip());
    case Edit::insert_time:
    case Edit::remove_time: return time_selected();
    case Edit::next_take:
    case Edit::previous_take:
        return window_.timeline_shows()
               && (open_.takes.selected().has_value() || open_.timeline_editor.anything_selected());
    case Edit::remove_unused_takes: return open_.takes.can_remove_unused(tracks());
    case Edit::loop_range:
        return window_.timeline_chosen() && open_.timeline_editor.selected_range().has_value();
    case Edit::select_all:
    case Edit::quantize: // these say what they are for
    case Edit::arm: break;
    }
    return true;
}

bool EditCommands::perform(Edit edit)
{
    TimelineEditor& timeline = open_.timeline_editor;
    const Part part = window_.part();
    switch (edit) {
    case Edit::copy: copy(); break;
    case Edit::cut: cut(); break;
    case Edit::paste: paste(); break;
    case Edit::duplicate:
        if (part == Part::notes) {
            window_.show_notes(notes_.duplicate_selected(notes_.view().target));
        } else if (part == Part::clips || clip_of_timeline()) {
            say(timeline.duplicate());
        } else if (part == Part::chain || part == Part::modulation) {
            window_.duplicate(part);
        } else {
            return false;
        }
        break;
    case Edit::remove:
        if (part == Part::chain || part == Part::modulation) {
            window_.remove(part);
        } else if (part == Part::notes) {
            window_.show_notes(notes_.delete_selected(notes_.view().target));
        } else if (part == Part::takes) {
            say(open_.takes.remove_selected());
        } else if (part == Part::clips || clip_of_timeline()) {
            // Never the track under them, when no clip is selected.
            say(timeline.remove());
        } else {
            return false;
        }
        break;
    case Edit::select_all:
        if (part == Part::notes) {
            window_.show_notes(notes_.select_all(notes_.view().target));
        } else if (!(window_.timeline_chosen() ? timeline.select_all()
                                               : open_.grid.select_all_clips())) {
            say("There is no clip to select.");
        }
        break;
    case Edit::split: say(timeline.split()); break;
    case Edit::crossfade: say(timeline.crossfade()); break;
    case Edit::reverse: say(timeline.reverse()); break;
    case Edit::dismiss_dropout_marks: say(timeline.dismiss_gaps()); break;
    case Edit::consolidate: consolidate(); break;
    case Edit::take_tempo: say(timeline.take_tempo()); break;
    case Edit::crop:
        // What is selected of the Timeline's time, or in the clip that the lower area shows.
        if (time_selected()) {
            say(timeline.crop());
        } else {
            window_.crop_clip();
        }
        break;
    case Edit::insert_time: say(timeline.insert_time()); break;
    case Edit::remove_time: say(timeline.remove_time()); break;
    case Edit::quantize:
        if (window_.can_quantize_clip()) {
            window_.quantize_clip();
        } else {
            say("Quantize is for the audio clip that the Clip tab shows.");
        }
        break;
    case Edit::next_take: say(open_.takes.use_next(true)); break;
    case Edit::previous_take: say(open_.takes.use_next(false)); break;
    case Edit::remove_unused_takes: say(open_.takes.remove_unused(tracks())); break;
    case Edit::arm:
        if (const std::string refused = open_.inputs.switch_armed(tracks()); !refused.empty()) {
            say(refused);
        }
        break;
    case Edit::loop_range: loop_range(); break;
    }
    return true;
}

void EditCommands::copy_take()
{
    if (CopiedClips clips = open_.takes.copied(); !clips.rows.empty()) {
        open_.clipboard.copy_clips(std::move(clips));
        say({});
    } else {
        say("No take is selected.");
    }
}

void EditCommands::copy()
{
    const Part part = window_.part();
    switch (part) {
    case Part::takes: copy_take(); break;
    case Part::clips:
        if (CopiedClips clips = open_.timeline_editor.copied(); !clips.rows.empty()) {
            open_.clipboard.copy_clips(std::move(clips));
            say({});
        } else {
            say("No clip is selected.");
        }
        break;
    case Part::chain: window_.say(part, open_.clipboard.copy_devices()); break;
    case Part::modulation:
        if (const auto module = window_.module_selected()) {
            window_.say(part, open_.clipboard.copy_modulator(*module));
        }
        break;
    case Part::grid:
        if (!slot_selected()) {
            say(open_.clipboard.copy_tracks());
        } else if (CopiedClips clips = open_.grid.copied_slots(); !clips.rows.empty()) {
            open_.clipboard.copy_clips(std::move(clips));
            say({});
        } else {
            say("A clip whose file is missing cannot be copied.");
        }
        break;
    case Part::notes:
        if (notes_selected()) {
            open_.clipboard.copy_notes(notes_.selected_notes());
        }
        break;
    case Part::clip:
    case Part::other: break;
    }
}

void EditCommands::cut()
{
    if (session_.edit_lock().holds_back()) {
        return;
    }
    if (window_.part() == Part::notes) {
        copy();
        window_.show_notes(notes_.delete_selected(notes_.view().target, "Cut Notes"));
        return;
    }
    if (!slot_selected()) {
        copy();
        say(open_.timeline_editor.remove("Cut"));
        return;
    }
    if (open_.grid.copied_slots().count() < open_.grid.selected_slots().size()) {
        say("A clip whose file is missing cannot be cut.");
        return;
    }
    copy();
    window_.remove(Part::grid);
}

void EditCommands::paste()
{
    if (session_.edit_lock().holds_back()) {
        return;
    }
    if (const CopiedClips* const clips = open_.clipboard.clips();
        clips != nullptr && window_.timeline_shows()) {
        say(open_.timeline_editor.paste(*clips));
        return;
    }
    if (const auto* const notes = open_.clipboard.notes();
        notes != nullptr && window_.notes_show()) {
        window_.show_notes(notes_.paste(notes_.view().target, *notes));
        return;
    }
    std::string message;
    try {
        message = open_.clipboard.paste();
    } catch (const std::exception& problem) {
        window_.log(std::string("Paste: ") + problem.what());
        message = "It could not be pasted.";
    }
    if (const auto module = open_.clipboard.pasted_modulator()) {
        open_.modulation.select(*module);
    }
    window_.pasted(message);
}

void EditCommands::loop_range()
{
    if (const auto range = open_.timeline_editor.selected_range()) {
        say(open_.timeline.set_loop_range(*range));
    }
}

void EditCommands::consolidate()
{
    const std::string refusal = open_.consolidator.begin();
    say(!refusal.empty()               ? refusal
        : open_.consolidator.running() ? "The clips are consolidated in the background."
                                       : "");
}

} // namespace evenflow::app
