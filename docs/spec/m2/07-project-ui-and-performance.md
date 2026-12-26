# Project, window and performance

## Project

- **PRJ-40** A Project made in milestone 1 opens with the same tracks, clips and mappings, and sounds the same. What this milestone adds to the document is optional, and the document's schema version stays as it is.
- **PRJ-41** Everything this milestone adds is saved, autosaved, undone and redone as the rest is ([Projects, saving and undo](../m1/08-project.md)), save for what its file calls not saved or not an undo step.
- **PRJ-42** Copying, pasting and duplicating work for devices, Stacks, Layers, Modulators, tracks and Groups, within a Project. Where the thing pasted brings a plugin, it comes with that plugin's state. *Copy*, *Duplicate* and *Delete*, from the menu and the keys, take what is selected in the part of the window that was clicked last; on a slider the Delete key resets it.
  - *Detail (proposed).* *Copy* (Ctrl+C, Cmd+C on macOS) and *Duplicate* take what is selected in the part of the window clicked last: tracks in the Grid, devices in the chain, or a Modulator; a Layer is copied from its menu. What is copied is as it was then, and stays so when the original changes or goes.
  - *Detail (proposed).* *Paste* (Ctrl+V) goes by what was copied: tracks after those selected, devices after those selected in the chain or at its end, a Layer after the one shown, a Modulator to the Stack or track shown. An Instrument takes the place of the one there; if one of several devices cannot go in the chain, none does. Mappings are copied as with a Stack ([STK-31](03-stacks.md)), so a pasted Modulator moves nothing yet. A route to a track that is gone, or that would now close a loop, is dropped.

## Window

- **UI-30** The Grid shows Groups as columns that can be folded ([GRP-5](02-routing.md)), with their tracks beside them; Returns stand to the right of the tracks, left of Main.
- **UI-31** Each mixer strip shows the track's Sends, its output, and, on Audio Tracks, its input. Each of these rows can be hidden for all strips at once. Pre-fader Sends look different from post-fader ones. The controls that hide rows are in Main's strip, and what is hidden is not saved. Strips taller than their place in the window scroll up and down together, Main's staying *(proposed)*.
- **UI-32** The detail area shows a Stack as a list of its Layers with their strips and zones, the chain of the selected Layer, and the Stack's Macros and Modulators. A path at the top says which Stack in which Stack is shown, and leads back out.
- **UI-33** Zones of keys, velocities and the Layer Selector are edited by dragging, over a keyboard strip or a ruler, and by typing ([UI-21](../m1/10-ui.md)).
- **UI-34** Each Modulator has a display of its output over time, with a moving mark; for a per-voice one, a mark for each voice.
- **UI-35** A Slot shows its clip's launch mode when it is not Trigger, whether it has a Next Action, and its stop mark when it is empty. A playing clip with a Next Action shows how long it is until the action is due.
- **UI-36** The clip's detail area has a section for launching: mode, quantization, Legato and Next Action. The selected Scene has one for its tempo, time signature and Next Action.
- **UI-37** The modulation panel shows for each Amount whether it is per voice or mono ([VOX-5](04-modulators.md)), and how late it is, if it is ([FOL-7](04-modulators.md)).
- ~~**UI-38** As in milestone 1, the window is plain: everything is reachable and legible, and Evenflow's own look comes later. Every action added here can be reached by mouse ([UI-20](../m1/10-ui.md)), and is listed in the [window tests](../../../tests/ui/controls.md).~~ Dropped for the new look: [UI-66](../look/01-window.md) takes its place.
- **UI-39** When Evenflow crashes, on whichever thread, it leaves a report: its version and commit, the system, the kind of crash, the stack of every thread, the audio and the display, the Project's plugins with their versions, the problems listed, dropouts, CPU load, and the names of the last 20 undo steps. It is written without allocating memory or taking a lock, and Evenflow ends within ten seconds even if writing it fails. The next start shows the report and offers to save it as a file, once. The user can write down there what they were doing and what is broken, which goes at the top of the file; nothing is ever sent. Lines that can name a folder, a file or a track are left out, and it says so, unless the user ticks a box. The last ten reports are kept in Evenflow's folder. Linux only for now *(proposed)*.
- **UI-40** *Export Report...* in the File menu shows the same of the running app, without a crash and so without stacks, to write about and save in the same way *(proposed)*.

## Performance

On the development machine of [PERF-1](../m1/01-engine-and-audio-io.md), at 48 kHz and 128 frames:

- **PERF-4** 64 Audio Tracks in 8 Groups, each track with a stretched clip, a parametric EQ and a compressor, and Sends to 4 Returns with a reverb or a delay each, play without dropouts *(proposed)*.
- **PERF-5** 64 voices with two per-voice envelopes and one per-voice LFO each, every one driving a Destination, cost less than 10 % of one core, not counting the plugin *(proposed)*.
- **PERF-6** One parametric EQ with eight bands costs less than 0.5 %, a compressor less than 0.3 %, and a reverb less than 2 % of one core *(proposed)*.
- **PERF-7** With nothing of this milestone in use, a Project costs no more than it did in milestone 1, within 5 %.

## Decided in review

1. **The schema version** (PRJ-40). An Evenflow of milestone 1 would open a Project with Groups and drop them on saving, without a warning. *Decided:* accept that, as there has been no release; raise the version with the first change that an older version would misread, or before the first release.
