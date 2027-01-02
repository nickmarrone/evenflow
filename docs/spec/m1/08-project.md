# Projects, saving and undo

The format is set by [ADR 0008](../../adr/0008-project-folder-json.md); this file says how it behaves.

## The Project folder

- **PRJ-1** A Project is a folder holding one document, `project.json`, a `media/` folder, a `state/` folder of plugin state files and an `autosave/` folder.
- **PRJ-2** `project.json` has a schema version. A newer Evenflow opens an older document by migrating it in memory, and asks before saving over it. An older Evenflow refuses a newer document with a clear message.
- **PRJ-3** Keys are written in a stable order and each note, Anchor or automation point takes one line, so saving an unchanged Project produces an identical file and small edits produce small diffs.
- **PRJ-4** Every media reference is a path relative to the Project folder, or an absolute path for files referenced in place.
- **PRJ-5** Calibration, device settings, plugin scan results and caches are never stored in a Project; they belong to the user's settings ([CV-3](07-cv-and-sync.md)).

## Saving

- **PRJ-10** Save writes each changed file to a temporary name, flushes it to disk, then renames it over the old one, so a crash during save leaves either the old or the new Project, never a mixture.
- **PRJ-11** *Save As* creates a new Project folder holding one document, and copies the media into it, using hard links where the file system allows.
  - *Clarification (proposed): Save As with offline media (AUD-50).* A clip that is offline never fails Save As and never loses its reference. Its file is copied (or hard-linked) like any other if it exists, even if it cannot be decoded; if it does not exist, or cannot be copied, nothing is made up and the reference is written as it was, so the clip is still offline in the new folder and is found again if a file is put at that path. A file referenced in place by an absolute path stays where it is.
- **PRJ-57** *Open Recent* lists the ten Projects that were opened or saved last, the last one first. The list is in the user's settings. One that is no longer there says so when it is chosen, and goes from the list *(proposed)*.
- **PRJ-58** *Save as Template* keeps a copy of the open Project, with its media and the state of its plugins, in the user's settings. From then on a new Project, and the one Evenflow starts with, is a copy of it: untitled, without unsaved changes, with the launch quantization it has. There is one template; *Forget the Template* goes back to an empty Project. One that cannot be opened is said, and the new Project is empty *(proposed)*.
- **PRJ-12** *Collect* copies every file referenced in place into `media/` and updates the references.
  - *Clarification (proposed): Collect with offline media (AUD-50).* Collect leaves a clip that is offline as it is, its reference included, and does not fail because of it; only the clips that changed are counted.
- **PRJ-13** Plugin state is written to `state/<id>.bin` when the Project is saved and when autosaved. A plugin whose state cannot be read is loaded with its defaults and flagged.
  - *Clarification (proposed).* "When autosaved" means into the recovery copy, `autosave/state/<id>.bin`, never over `state/`, which holds what the user saved (PRJ-22); restoring the copy reads it first. A plugin that is missing, or whose state was refused, has its file left exactly as it is by every save and autosave. So has one that crashed ([PLG-12](06-plugins.md)), except that a save, which discards the recovery copy, first keeps the state that copy holds of it, if it was written since the last save. Where modulation moves a parameter by its value ([PLG-23](06-plugins.md)), the file also holds the value the user set, before the plugin's own bytes, and loading puts it back.
  - *Clarification (proposed).* A new device never gets the id of a state file that is there already, as after its adding was undone and the Project saved: it would load another plugin's state.

## Autosave and recovery

- **PRJ-20** While a Project has unsaved changes, Evenflow writes a recovery copy into `autosave/` every 60 seconds *(proposed)*, or at the interval chosen in the settings ([UI-10](10-ui.md)), using the same crash-safe write, without blocking the audio thread or the UI. *From milestone 4: a Project never saved has one from its first recording on ([REC-28](../m4/02-recording.md)).*
  - *Decided in review (2026-12-13).* A Project that was never saved has no folder, and no recovery copy is kept of it. Autosave begins with the first save.
- **PRJ-21** On opening a Project whose recovery copy is newer than its last save, Evenflow offers to restore it, open the saved version, or show both.
  - *Decided (2026-12-22).* Choosing *Don't save* when a Project is closed gives up its changes for good: the recovery copy is removed with them, and nothing is offered the next time.
- **PRJ-22** Autosave never replaces the user's saved document by itself.

## Undo

- **PRJ-30** Every change to the document is undoable, including parameter moves; one drag or one continuous gesture is one undo step. Selection changes, view changes, transport and clip launches are not undoable.
  - *Clarification (proposed).* This holds for a plugin's own settings too, though they are in its state and not in the document (PRJ-13): a parameter changed in Evenflow's panel or in the plugin's window is a step and an unsaved change, and is put back in the plugin. From the plugin's window, a step is what is done from taking hold of a control to letting go; values that come without that are one step if they follow each other within a second.
  - *Clarification (proposed).* What a plugin changes of itself while its window is closed, or in answer to what it was just sent, is neither a step nor an unsaved change. Nor is what it does not report as a parameter: the next Save has it, but nothing asks for one.
- **PRJ-31** The history lives in memory only, starts empty when a Project opens, and has no fixed limit.
- **PRJ-32** A history list lets the user jump to any earlier or later step.
